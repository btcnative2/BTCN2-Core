package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/binary"
	"encoding/json"
	"errors"

	"io"
	"log"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestRejectRPCAndUnsafeConfiguration(t *testing.T) {
	base := config{Enabled: true, Backend: "tsnet", LoginServer: "https://control.example", EnrollmentURL: "https://join.example/v1/enroll", P2PPort: 30552}
	for _, mutation := range []func(*config){
		func(c *config) { c.LocalTarget = "127.0.0.1:30551" },
		func(c *config) { c.LocalTarget = "127.0.0.1:30581" },
		func(c *config) { c.LocalTarget = "0.0.0.0:30552" },
		func(c *config) { c.LoginServer = "http://control.example" },
		func(c *config) { c.EnrollmentURL = "https://secret@join.example/v1/enroll" },
		func(c *config) { c.P2PPort = 30551 },
		func(c *config) { c.ExcludePeers = []string{"8.8.8.8"} },
	} {
		c := base
		mutation(&c)
		b, _ := json.Marshal(c)
		p := filepath.Join(t.TempDir(), "config.json")
		os.WriteFile(p, b, 0600)
		if _, err := loadConfig(p); err == nil {
			t.Fatalf("unsafe config accepted: %s", b)
		}
	}
}

func TestQtP2PTarget(t *testing.T) {
	c := config{Enabled: true, Backend: "tsnet", LoginServer: "https://control.example", EnrollmentURL: "https://join.example/v1/enroll", P2PPort: 30552, LocalTarget: "127.0.0.1:30582"}
	b, _ := json.Marshal(c)
	p := filepath.Join(t.TempDir(), "config.json")
	if err := os.WriteFile(p, b, 0600); err != nil {
		t.Fatal(err)
	}
	if _, err := loadConfig(p); err != nil {
		t.Fatal(err)
	}
}

func TestLogsRedactRegistrationCredentials(t *testing.T) {
	var output bytes.Buffer
	previous := log.Writer()
	log.SetOutput(&output)
	defer log.SetOutput(previous)
	networkLog("registration hskey-secret-123 and privkey:abcdef")
	if strings.Contains(output.String(), "hskey-secret") || strings.Contains(output.String(), "privkey:abcdef") {
		t.Fatal("credential leaked to logs")
	}
	if !strings.Contains(output.String(), "[REDACTED]") {
		t.Fatal("missing log redaction")
	}
}

func TestEnrollmentApprovalAndNoRedirect(t *testing.T) {
	for _, code := range []int{403, 409, 429, 200} {
		s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			if r.Method != "POST" {
				t.Error("enrollment must be POST")
			}
			w.WriteHeader(code)
			if code == 200 {
				io.WriteString(w, `{"auth_key":"hskey-test-only"}`)
			}
		}))
		key, state, err := enroll(context.Background(), enrollmentClient(), s.URL, "12345678-1234-4234-8234-123456789abc")
		if code == 200 && (err != nil || key != "hskey-test-only") {
			t.Fatalf("approved enrollment failed: %s %v", state, err)
		}
		if code != 200 && (err == nil || key != "") {
			t.Fatal("unapproved enrollment returned key")
		}
		s.Close()
	}
	var leaked bool
	destination := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { leaked = true }))
	defer destination.Close()
	source := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { http.Redirect(w, r, destination.URL, 307) }))
	defer source.Close()
	if _, _, err := enroll(context.Background(), enrollmentClient(), source.URL, "test"); err == nil {
		t.Fatal("redirect accepted")
	}
	if leaked {
		t.Fatal("installation credential followed cross-origin redirect")
	}
}

type failedEnrollmentTransport struct{}

func (failedEnrollmentTransport) RoundTrip(*http.Request) (*http.Response, error) {
	return nil, errors.New("TLS handshake timeout hskey-test-secret")
}

func TestEnrollmentReportsTransportCauseWithoutCredentials(t *testing.T) {
	client := &http.Client{Transport: failedEnrollmentTransport{}}
	key, state, err := enroll(context.Background(), client, "https://join.example/v1/enroll", "test")
	if key != "" || state != "Recovering" || err == nil {
		t.Fatalf("unexpected failure result: %q %s %v", key, state, err)
	}
	if !strings.Contains(err.Error(), "TLS handshake timeout") || strings.Contains(err.Error(), "hskey-test-secret") {
		t.Fatalf("missing cause or exposed credential: %v", err)
	}
}

func TestDeviceIdentityAndExclusiveLock(t *testing.T) {
	dir := t.TempDir()
	one, err := installationID(dir)
	if err != nil {
		t.Fatal(err)
	}
	two, err := installationID(dir)
	if err != nil || one != two || len(one) != 36 || one[14] != '4' {
		t.Fatal("device identity was not preserved")
	}
	unlock, err := lockDirectory(dir)
	if err != nil {
		t.Fatal(err)
	}
	if second, err := lockDirectory(dir); err == nil {
		second()
		t.Fatal("duplicate state owner accepted")
	}
	unlock()
	unlock, err = lockDirectory(dir)
	if err != nil {
		t.Fatal("state could not be reopened after stop", err)
	}
	unlock()
}

func TestStreamBridgeBothDirections(t *testing.T) {
	left, insideLeft := net.Pipe()
	insideRight, right := net.Pipe()
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	defer left.Close()
	defer right.Close()
	go bridge(ctx, insideLeft, insideRight)
	left.SetDeadline(time.Now().Add(3 * time.Second))
	right.SetDeadline(time.Now().Add(3 * time.Second))
	go left.Write([]byte("block"))
	b := make([]byte, 5)
	if _, err := io.ReadFull(right, b); err != nil || string(b) != "block" {
		t.Fatalf("forward stream failed %q %v", b, err)
	}
	go right.Write([]byte("reply"))
	if _, err := io.ReadFull(left, b); err != nil || string(b) != "reply" {
		t.Fatalf("reverse stream failed %q %v", b, err)
	}
}

// Opt-in integration test uses a real loopback peer bridge, never a wallet or mining RPC.
func TestLiveBTCN2Handshake(t *testing.T) {
	target := os.Getenv("BTCN2_TEST_TARGET")
	if target == "" {
		t.Skip("set BTCN2_TEST_TARGET to an embedded loopback bridge")
	}
	host, _, err := net.SplitHostPort(target)
	if err != nil || host != "127.0.0.1" {
		t.Fatal("test target must be a loopback bridge")
	}
	c, err := net.DialTimeout("tcp", target, 10*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(15 * time.Second))
	var payload bytes.Buffer
	binary.Write(&payload, binary.LittleEndian, int32(70016))
	binary.Write(&payload, binary.LittleEndian, uint64(0))
	binary.Write(&payload, binary.LittleEndian, time.Now().Unix())
	for range 2 {
		payload.Write(make([]byte, 26))
	}
	binary.Write(&payload, binary.LittleEndian, uint64(0x12348765))
	agent := []byte("/BTCN2-tsnet-test:0.1/")
	payload.WriteByte(byte(len(agent)))
	payload.Write(agent)
	binary.Write(&payload, binary.LittleEndian, int32(0))
	payload.WriteByte(0)
	msg := func(command string, b []byte) []byte {
		var packet bytes.Buffer
		packet.Write([]byte{0xd7, 0x6a, 0x92, 0x4e})
		name := make([]byte, 12)
		copy(name, command)
		packet.Write(name)
		binary.Write(&packet, binary.LittleEndian, uint32(len(b)))
		first := sha256.Sum256(b)
		hash := sha256.Sum256(first[:])
		packet.Write(hash[:4])
		packet.Write(b)
		return packet.Bytes()
	}
	if _, err := c.Write(msg("version", payload.Bytes())); err != nil {
		t.Fatal(err)
	}
	header := make([]byte, 24)
	if _, err := io.ReadFull(c, header); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(header[:4], []byte{0xd7, 0x6a, 0x92, 0x4e}) || string(bytes.TrimRight(header[4:16], "\x00")) != "version" {
		t.Fatalf("wrong BTCN2 response: %x", header)
	}
	length := binary.LittleEndian.Uint32(header[16:20])
	if length < 4 || length > 4096 {
		t.Fatal("invalid version payload length")
	}
	body := make([]byte, length)
	if _, err := io.ReadFull(c, body); err != nil {
		t.Fatal(err)
	}
	first := sha256.Sum256(body)
	hash := sha256.Sum256(first[:])
	if !bytes.Equal(hash[:4], header[20:24]) {
		t.Fatal("bad checksum")
	}
	if binary.LittleEndian.Uint32(body[:4]) != 70016 {
		t.Fatal("unexpected protocol version")
	}
	c.Write(msg("verack", nil))
	t.Log("BTCN2 version/verack through embedded tsnet: protocol 70016, magic D76A924E")
}
