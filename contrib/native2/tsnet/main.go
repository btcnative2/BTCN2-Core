// BTCN2 embeds a separate userspace Tailscale node. No system VPN is modified.
package main

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"os"
	"os/signal"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"sync"
	"time"

	"tailscale.com/envknob"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/net/netns"
	"tailscale.com/tsnet"
)

const version = "0.2.0"
const p2pPort = 30552

var secretLog = regexp.MustCompile(`(?i)(?:hskey-|tskey-|privkey:)[A-Za-z0-9_:\-]+`)

func networkLog(format string, args ...any) {
	line := secretLog.ReplaceAllString(fmt.Sprintf(format, args...), "[REDACTED]")
	if strings.Contains(line, "[v") || strings.IndexByte(line, 0) >= 0 || strings.Contains(strings.ToLower(line), "authurl") || strings.Contains(line, "/register/") {
		return
	}
	log.Print(line)
}

type config struct {
	Enabled       bool     `json:"enabled"`
	Backend       string   `json:"backend"`
	LoginServer   string   `json:"login_server"`
	EnrollmentURL string   `json:"enrollment_url"`
	P2PPort       int      `json:"p2p_port"`
	LocalTarget   string   `json:"local_p2p_target"`
	ExcludePeers  []string `json:"exclude_peers"`
}

type peerRoute struct {
	MeshIP string `json:"mesh_ip"`
	Local  string `json:"local"`
}

type status struct {
	Enabled   bool        `json:"enabled"`
	Backend   string      `json:"backend"`
	State     string      `json:"state"`
	IP        string      `json:"ip"`
	Peers     []string    `json:"peers"`
	Routes    []peerRoute `json:"routes"`
	Error     string      `json:"error"`
	InstallID string      `json:"install_id"`
	PID       int         `json:"pid"`
	UpdatedAt time.Time   `json:"updated_at"`
	Target    string      `json:"local_p2p_target"`
	Version   string      `json:"version"`
}

func validHTTPS(value string) bool {
	u, err := url.Parse(value)
	return err == nil && u.Scheme == "https" && u.Hostname() != "" && u.User == nil && u.Fragment == "" && u.RawQuery == ""
}

func loadConfig(path string) (config, error) {
	var c config
	b, err := os.ReadFile(path)
	if err != nil {
		return c, err
	}
	if err = json.Unmarshal(bytes.TrimPrefix(b, []byte{0xef, 0xbb, 0xbf}), &c); err != nil {
		return c, err
	}
	if c.Backend != "tsnet" {
		return c, errors.New("backend must be tsnet")
	}
	if !validHTTPS(c.LoginServer) || !validHTTPS(c.EnrollmentURL) {
		return c, errors.New("control and enrollment URLs must be HTTPS without credentials, query or fragment")
	}
	if c.P2PPort != p2pPort {
		return c, errors.New("this BTCN2 transport only supports P2P 30552")
	}
	if c.LocalTarget == "" {
		c.LocalTarget = "127.0.0.1:30552"
	}
	if c.LocalTarget != "127.0.0.1:30552" && c.LocalTarget != "127.0.0.1:30582" {
		return c, errors.New("local P2P target must be 127.0.0.1:30552 or 127.0.0.1:30582; RPC forwarding is forbidden")
	}
	for _, p := range c.ExcludePeers {
		if !meshIP(p) {
			return c, errors.New("excluded peers must be BTCN2 mesh IPv4 addresses")
		}
	}
	return c, nil
}

func meshIP(value string) bool {
	ip, err := netip.ParseAddr(value)
	return err == nil && netip.MustParsePrefix("100.120.0.0/16").Contains(ip)
}

func writeJSON(path string, value any) error {
	b, err := json.Marshal(value)
	if err != nil {
		return err
	}
	if err = os.WriteFile(path+".tmp", append(b, '\n'), 0600); err != nil {
		return err
	}
	return os.Rename(path+".tmp", path)
}

func installationID(dir string) (string, error) {
	p := filepath.Join(dir, "install-id")
	if b, err := os.ReadFile(p); err == nil {
		value := strings.TrimSpace(string(b))
		if len(value) != 36 {
			return "", errors.New("invalid stored installation ID")
		}
		return value, nil
	} else if !errors.Is(err, os.ErrNotExist) {
		return "", err
	}
	b := make([]byte, 16)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	b[6] = b[6]&0x0f | 0x40
	b[8] = b[8]&0x3f | 0x80
	value := fmt.Sprintf("%x-%x-%x-%x-%x", b[:4], b[4:6], b[6:8], b[8:10], b[10:])
	return value, os.WriteFile(p, []byte(value), 0600)
}

func enroll(ctx context.Context, client *http.Client, endpoint, id string) (string, string, error) {
	body := fmt.Sprintf(`{"install_id":%q,"network":"BTCN2-V4-PRIVATE-REGTEST"}`, id)
	r, err := http.NewRequestWithContext(ctx, http.MethodPost, endpoint, strings.NewReader(body))
	if err != nil {
		return "", "Unavailable", err
	}
	r.Header.Set("Content-Type", "application/json")
	resp, err := client.Do(r)
	if err != nil {
		return "", "Recovering", fmt.Errorf("enrollment server could not be reached: %s", secretLog.ReplaceAllString(err.Error(), "[REDACTED]"))
	}
	defer resp.Body.Close()
	if resp.StatusCode == 403 {
		return "", "AwaitingApproval", errors.New("administrator approval required for installation " + id)
	}
	if resp.StatusCode == 409 {
		return "", "Recovering", errors.New("registration key already issued; retrying after its 10-minute validity window")
	}
	if resp.StatusCode != 200 {
		return "", "Recovering", fmt.Errorf("enrollment returned HTTP %d", resp.StatusCode)
	}
	var reply struct {
		Key string `json:"auth_key"`
	}
	if err := json.NewDecoder(io.LimitReader(resp.Body, 8192)).Decode(&reply); err != nil {
		return "", "Unavailable", errors.New("invalid enrollment response")
	}
	if len(reply.Key) > 2048 || !(strings.HasPrefix(reply.Key, "hskey-") || strings.HasPrefix(reply.Key, "tskey-")) {
		return "", "Unavailable", errors.New("invalid enrollment key format")
	}
	return reply.Key, "Starting", nil
}

// Redirects must not send an installation credential to another origin or downgrade TLS.
func enrollmentClient() *http.Client {
	return &http.Client{Timeout: 25 * time.Second, CheckRedirect: func(_ *http.Request, _ []*http.Request) error { return http.ErrUseLastResponse }}
}

func bridge(ctx context.Context, a, b net.Conn) {
	defer a.Close()
	defer b.Close()
	stop := context.AfterFunc(ctx, func() { a.Close(); b.Close() })
	defer stop()
	var wg sync.WaitGroup
	copyHalf := func(dst, src net.Conn) {
		defer wg.Done()
		io.Copy(dst, src)
		if tcp, ok := dst.(interface{ CloseWrite() error }); ok {
			_ = tcp.CloseWrite()
		} else {
			_ = dst.Close()
		}
	}
	wg.Add(2)
	go copyHalf(a, b)
	go copyHalf(b, a)
	wg.Wait()
}

func serveProxy(ctx context.Context, listener net.Listener, limit chan struct{}, dial func(context.Context) (net.Conn, error)) {
	for {
		in, err := listener.Accept()
		if err != nil {
			return
		}
		select {
		case limit <- struct{}{}:
		default:
			in.Close()
			continue
		}
		go func() {
			defer func() { <-limit }()
			dialCtx, cancel := context.WithTimeout(ctx, 10*time.Second)
			out, err := dial(dialCtx)
			cancel()
			if err != nil {
				in.Close()
				return
			}
			bridge(ctx, in, out)
		}()
	}
}

type peerListeners struct {
	server *tsnet.Server
	active map[string]net.Listener
	limit  chan struct{}
}

func (p *peerListeners) sync(ctx context.Context, c config, st *ipnstate.Status) []peerRoute {
	wanted := map[string]bool{}
	excluded := map[string]bool{}
	for _, ip := range c.ExcludePeers {
		excluded[ip] = true
	}
	for _, peer := range st.Peer {
		if !peer.Online {
			continue
		}
		for _, ip := range peer.TailscaleIPs {
			value := ip.String()
			if meshIP(value) && !excluded[value] {
				wanted[value] = true
			}
		}
	}
	ips := make([]string, 0, len(wanted))
	for ip := range wanted {
		ips = append(ips, ip)
	}
	sort.Strings(ips)
	if len(ips) > 32 {
		ips = ips[:32]
	}
	selected := map[string]bool{}
	for _, ip := range ips {
		selected[ip] = true
	}
	for ip, listener := range p.active {
		if !selected[ip] {
			listener.Close()
			delete(p.active, ip)
		}
	}
	routes := make([]peerRoute, 0, len(ips))
	for _, ip := range ips {
		listener := p.active[ip]
		if listener == nil {
			var err error
			listener, err = net.Listen("tcp4", "127.0.0.1:0")
			if err != nil {
				continue
			}
			p.active[ip] = listener
			destination := net.JoinHostPort(ip, "30552")
			go serveProxy(ctx, listener, p.limit, func(ctx context.Context) (net.Conn, error) { return p.server.Dial(ctx, "tcp", destination) })
		}
		routes = append(routes, peerRoute{MeshIP: ip, Local: listener.Addr().String()})
	}
	return routes
}

func run(ctx context.Context, c config, dir string) error {
	if err := secureDirectory(dir); err != nil {
		return err
	}
	unlock, err := lockDirectory(dir)
	if err != nil {
		return err
	}
	defer unlock()
	id, err := installationID(dir)
	if err != nil {
		return err
	}
	statePath := filepath.Join(dir, "network-status.json")
	st := status{Enabled: true, Backend: "tsnet", State: "Starting", Peers: []string{}, Routes: []peerRoute{}, InstallID: id, PID: os.Getpid(), Target: c.LocalTarget, Version: version}
	publish := func() error {
		st.UpdatedAt = time.Now().UTC().Truncate(time.Millisecond)
		return writeJSON(statePath, st)
	}
	defer func() { st.State = "Stopped"; st.Peers = []string{}; st.Routes = []peerRoute{}; _ = publish() }()
	if err := publish(); err != nil {
		return err
	}
	key := ""
	if b, err := os.ReadFile(filepath.Join(dir, "enrolled.json")); err == nil {
		var saved struct {
			LoginServer string `json:"login_server"`
		}
		if json.Unmarshal(b, &saved) != nil || saved.LoginServer != c.LoginServer {
			return errors.New("stored device belongs to another control server; use a separate BTCN2 data directory")
		}
	} else if !errors.Is(err, os.ErrNotExist) {
		return err
	}
	if _, err := os.Stat(filepath.Join(dir, "enrolled.json")); errors.Is(err, os.ErrNotExist) {
		for {
			var state string
			key, state, err = enroll(ctx, enrollmentClient(), c.EnrollmentURL, id)
			st.State = state
			if err == nil {
				st.Error = ""
			} else {
				st.Error = err.Error()
			}
			if e := publish(); e != nil {
				return e
			}
			if err == nil {
				break
			}
			select {
			case <-ctx.Done():
				return nil
			case <-time.After(10 * time.Second):
			}
		}
	}
	// The application only uses its own approved key, never ambient system credentials.
	for _, name := range []string{"TS_AUTHKEY", "TS_AUTH_KEY", "TS_CLIENT_SECRET", "TS_CLIENT_ID", "TS_ID_TOKEN", "TS_AUDIENCE"} {
		_ = os.Unsetenv(name)
	}
	envknob.SetNoLogsNoSupport()
	// A userspace-only node installs no OS routes, so it can use the host's ordinary
	// sockets, including an existing VPN or a Funnel hosted on this same computer.
	netns.SetEnabled(false)
	var enrollmentDeadline time.Time
	if key != "" {
		enrollmentDeadline = time.Now().Add(10 * time.Minute)
	}
	s := &tsnet.Server{Dir: filepath.Join(dir, "node"), Hostname: "btcn2-" + id[:8], ControlURL: c.LoginServer, AuthKey: key, Logf: networkLog, UserLogf: networkLog}
	if err := s.Start(); err != nil {
		return fmt.Errorf("starting embedded network: %w", err)
	}
	key = ""
	defer s.Close()
	for {
		upCtx, cancel := context.WithTimeout(ctx, 60*time.Second)
		_, err := s.Up(upCtx)
		cancel()
		if err == nil {
			break
		}
		if ctx.Err() != nil {
			return nil
		}
		if !enrollmentDeadline.IsZero() && time.Now().After(enrollmentDeadline) {
			return errors.New("initial registration timed out; restarting automatic enrollment")
		}
		st.State, st.Error = "Recovering", "network unavailable or device requires administrator reauthorization"
		if err := publish(); err != nil {
			return err
		}
		select {
		case <-ctx.Done():
			return nil
		case <-time.After(10 * time.Second):
		}
	}
	if err := writeJSON(filepath.Join(dir, "enrolled.json"), map[string]string{"login_server": c.LoginServer}); err != nil {
		return err
	}
	listener, err := s.Listen("tcp", ":30552")
	if err != nil {
		return err
	}
	defer listener.Close()
	limit := make(chan struct{}, 64)
	dialer := &net.Dialer{Timeout: 5 * time.Second}
	go serveProxy(ctx, listener, limit, func(ctx context.Context) (net.Conn, error) { return dialer.DialContext(ctx, "tcp4", c.LocalTarget) })
	lc, err := s.LocalClient()
	if err != nil {
		return err
	}
	peers := peerListeners{server: s, active: map[string]net.Listener{}, limit: limit}
	defer func() {
		for _, listener := range peers.active {
			listener.Close()
		}
	}()
	ticker := time.NewTicker(5 * time.Second)
	defer ticker.Stop()
	for {
		queryCtx, cancel := context.WithTimeout(ctx, 5*time.Second)
		network, err := lc.Status(queryCtx)
		cancel()
		if err == nil && network.BackendState == "Running" {
			st.State, st.Error = "Connected", ""
			ip, _ := s.TailscaleIPs()
			st.IP = ip.String()
			st.Routes = peers.sync(ctx, c, network)
			st.Peers = []string{}
			for _, route := range st.Routes {
				st.Peers = append(st.Peers, route.Local)
			}
		} else {
			st.State, st.Error = "Recovering", "waiting for embedded network"
			st.Peers = []string{}
		}
		if err := publish(); err != nil {
			return err
		}
		select {
		case <-ctx.Done():
			return nil
		case <-ticker.C:
		}
	}
}

func main() {
	if len(os.Args) == 2 && os.Args[1] == "version" {
		fmt.Println("btcn2-network " + version)
		return
	}
	flags := flag.NewFlagSet("btcn2-network", flag.ExitOnError)
	configPath := flags.String("config", "btcn2-mesh-config.json", "BTCN2 configuration")
	dataDir := flags.String("data-dir", "", "BTCN2 node data directory")
	flags.Parse(os.Args[1:])
	if *dataDir == "" {
		log.Fatal("-data-dir is required")
	}
	c, err := loadConfig(*configPath)
	if err != nil {
		log.Fatal(err)
	}
	if !c.Enabled {
		log.Fatal("mesh is disabled")
	}
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt)
	defer cancel()
	if err := run(ctx, c, filepath.Join(*dataDir, "btcn2-tsnet")); err != nil {
		log.Fatal(err)
	}
}
