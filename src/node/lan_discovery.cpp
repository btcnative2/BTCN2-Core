// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <node/lan_discovery.h>

#include <addrman.h>
#include <common/netif.h>
#include <logging.h>
#include <net.h>
#include <protocol.h>
#include <random.h>
#include <util/sock.h>
#include <util/threadinterrupt.h>
#include <util/time.h>
#include <univalue.h>
#include <util/strencodings.h>

#include <array>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <vector>

namespace node {
namespace {

static constexpr uint32_t LAN_MULTICAST_TTL{1};
static constexpr auto LAN_ANNOUNCE_INTERVAL{std::chrono::seconds{30}};
static constexpr int64_t LAN_SOURCE_MIN_INTERVAL{10};
static constexpr auto LAN_SEEN_TTL{std::chrono::minutes{5}};
static constexpr size_t LAN_MAX_SEEN_PEERS{256};
static constexpr size_t LAN_MAX_PACKET_SIZE{MAX_LAN_ANNOUNCEMENT_SIZE};

bool IsLanSource(const CNetAddr& source)
{
    return source.IsRFC1918() || source.IsRFC6598() || source.IsRFC3927();
}

in_addr ParseMulticastAddress(const std::string& address)
{
    in_addr result{};
    if (inet_pton(AF_INET, address.c_str(), &result) != 1 ||
        (ntohl(result.s_addr) & 0xf0000000U) != 0xe0000000U) {
        throw std::runtime_error("LAN discovery group must be an IPv4 multicast address");
    }
    return result;
}

void Validate(const LanAnnouncement& announcement)
{
    if (announcement.version != 1) throw std::runtime_error("Unsupported LAN discovery version");
    if (announcement.network.empty()) throw std::runtime_error("Missing LAN discovery network");
    if (announcement.genesis.size() != 64 || !IsHex(announcement.genesis)) throw std::runtime_error("Invalid LAN discovery genesis hash");
    if (announcement.p2p_port == 0) throw std::runtime_error("Invalid LAN discovery P2P port");
    if (announcement.nonce.size() != 32 || !IsHex(announcement.nonce)) throw std::runtime_error("Invalid LAN discovery nonce");
}

} // namespace

bool LanAnnouncementRateLimiter::Accept(const std::string& source, int64_t now)
{
    for (auto it = m_last_seen.begin(); it != m_last_seen.end();) {
        if (now - it->second >= std::chrono::duration_cast<std::chrono::seconds>(LAN_SEEN_TTL).count()) {
            it = m_last_seen.erase(it);
        } else {
            ++it;
        }
    }
    const auto existing{m_last_seen.find(source)};
    if (existing != m_last_seen.end() && now - existing->second < LAN_SOURCE_MIN_INTERVAL) return false;
    if (existing == m_last_seen.end() && m_last_seen.size() >= LAN_MAX_SEEN_PEERS) return false;
    m_last_seen[source] = now;
    return true;
}

class LanDiscoveryService::Impl
{
public:
    Impl(CConnman& connman, AddrMan& addrman, std::string network, std::string genesis,
         uint16_t p2p_port, uint16_t udp_port, std::string multicast_group)
        : m_connman{connman}, m_addrman{addrman}, m_network{std::move(network)}, m_genesis{std::move(genesis)},
          m_p2p_port{p2p_port}, m_udp_port{udp_port}
    {
        try {
            m_multicast_group = ParseMulticastAddress(multicast_group);
        } catch (const std::exception&) {
            m_group_valid = false;
        }
    }

    bool Start()
    {
        if (!m_group_valid) return false;
        if (m_thread.joinable()) return true;
        m_socket = CreateSock(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (!m_socket) return false;

        const int reuse{1};
        if (m_socket->SetSockOpt(SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == SOCKET_ERROR) return false;
        const int broadcast{1};
        if (m_socket->SetSockOpt(SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast)) == SOCKET_ERROR) return false;

        sockaddr_in bind_addr{};
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
        bind_addr.sin_port = htons(m_udp_port);
        if (m_socket->Bind(reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) == SOCKET_ERROR) return false;

        for (const CNetAddr& local_address : GetLocalAddresses()) {
            if (!local_address.IsIPv4() || !local_address.IsRFC1918()) continue;
            in_addr interface_address{};
            if (!local_address.GetInAddr(&interface_address)) continue;

            ip_mreq membership{};
            membership.imr_multiaddr = m_multicast_group;
            membership.imr_interface = interface_address;
            if (m_socket->SetSockOpt(IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof(membership)) == SOCKET_ERROR) {
                LogPrintLevel(BCLog::NET, BCLog::Level::Warning,
                              "LAN discovery could not join multicast on %s\n", local_address.ToStringAddr());
                continue;
            }
            m_interfaces.push_back(interface_address);
            LogPrintLevel(BCLog::NET, BCLog::Level::Info,
                          "LAN discovery using IPv4 interface %s\n", local_address.ToStringAddr());
        }

        if (m_interfaces.empty()) {
            ip_mreq membership{};
            membership.imr_multiaddr = m_multicast_group;
            membership.imr_interface.s_addr = htonl(INADDR_ANY);
            if (m_socket->SetSockOpt(IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof(membership)) == SOCKET_ERROR) return false;
            m_interfaces.push_back(membership.imr_interface);
        }

        const uint8_t ttl{LAN_MULTICAST_TTL};
        if (m_socket->SetSockOpt(IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) == SOCKET_ERROR) return false;

        m_interrupt.reset();
        m_thread = std::thread([this] { Run(); });
        LogPrintf("LAN discovery enabled on UDP port %u\n", m_udp_port);
        return true;
    }

    void Interrupt() { m_interrupt(); }

    void Stop()
    {
        m_interrupt();
        if (m_thread.joinable()) m_thread.join();
        m_socket.reset();
    }

private:
    void Run()
    {
        const std::string nonce{GetRandHash().ToString().substr(0, 32)};
        const LanAnnouncement announcement{1, m_network, m_genesis, m_p2p_port, nonce};
        const std::string payload{EncodeLanAnnouncement(announcement)};
        sockaddr_in destination{};
        destination.sin_family = AF_INET;
        destination.sin_addr = m_multicast_group;
        destination.sin_port = htons(m_udp_port);
        auto next_announce = std::chrono::steady_clock::now();
        std::unordered_map<std::string, NodeSeconds> seen;
        LanAnnouncementRateLimiter source_limiter;

        while (!m_interrupt) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= next_announce) {
                for (const in_addr& interface_address : m_interfaces) {
                    (void)m_socket->SetSockOpt(IPPROTO_IP, IP_MULTICAST_IF, &interface_address, sizeof(interface_address));
                    (void)m_socket->SendTo(payload.data(), payload.size(), 0, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination));
                }
                next_announce = now + LAN_ANNOUNCE_INTERVAL;
            }

            if (!m_socket->Wait(std::chrono::milliseconds{1000}, Sock::RECV)) continue;
            std::array<char, LAN_MAX_PACKET_SIZE + 1> buffer{};
            sockaddr_storage source_addr{};
            socklen_t source_len{sizeof(source_addr)};
            const ssize_t received{m_socket->RecvFrom(buffer.data(), LAN_MAX_PACKET_SIZE + 1, 0,
                                                       reinterpret_cast<sockaddr*>(&source_addr), &source_len)};
            if (received <= 0 || static_cast<size_t>(received) > LAN_MAX_PACKET_SIZE) continue;
            try {
                CService source_service;
                if (!source_service.SetSockAddr(reinterpret_cast<const sockaddr*>(&source_addr), source_len) ||
                    !source_service.IsValid() || !IsLanSource(source_service)) continue;
                const NodeSeconds now_seconds{Now<NodeSeconds>()};
                if (!source_limiter.Accept(source_service.ToStringAddr(), now_seconds.time_since_epoch().count())) continue;
                const LanAnnouncement peer{DecodeLanAnnouncement(std::string(buffer.data(), received), m_network, m_genesis)};
                const CService peer_service{static_cast<const CNetAddr&>(source_service), peer.p2p_port};
                const std::string key{peer_service.ToStringAddrPort()};
                for (auto it = seen.begin(); it != seen.end();) {
                    if (now_seconds - it->second >= LAN_SEEN_TTL) {
                        it = seen.erase(it);
                    } else {
                        ++it;
                    }
                }
                const auto it = seen.find(key);
                if (it != seen.end() && now_seconds - it->second < LAN_SEEN_TTL) continue;
                if (seen.size() >= LAN_MAX_SEEN_PEERS) {
                    const auto oldest = std::min_element(seen.begin(), seen.end(),
                        [](const auto& left, const auto& right) { return left.second < right.second; });
                    seen.erase(oldest);
                }
                seen[key] = now_seconds;
                (void)m_addrman.Add({CAddress{peer_service, NODE_NETWORK}}, static_cast<const CNetAddr&>(source_service));
                m_connman.AddConnection(key, ConnectionType::OUTBOUND_FULL_RELAY, true);
            } catch (const std::exception&) {
                continue;
            }
        }
    }

    CConnman& m_connman;
    AddrMan& m_addrman;
    const std::string m_network;
    const std::string m_genesis;
    const uint16_t m_p2p_port;
    const uint16_t m_udp_port;
    in_addr m_multicast_group{};
    bool m_group_valid{true};
    std::unique_ptr<Sock> m_socket;
    std::vector<in_addr> m_interfaces;
    CThreadInterrupt m_interrupt;
    std::thread m_thread;
};

LanDiscoveryService::LanDiscoveryService(CConnman& connman, AddrMan& addrman, std::string network, std::string genesis,
                                         uint16_t p2p_port, uint16_t udp_port, std::string multicast_group)
    : m_impl{std::make_unique<Impl>(connman, addrman, std::move(network), std::move(genesis), p2p_port, udp_port, std::move(multicast_group))} {}

LanDiscoveryService::~LanDiscoveryService() { Stop(); }

bool LanDiscoveryService::Start() { return m_impl->Start(); }
void LanDiscoveryService::Interrupt() { m_impl->Interrupt(); }
void LanDiscoveryService::Stop() { m_impl->Stop(); }

std::string EncodeLanAnnouncement(const LanAnnouncement& announcement)
{
    Validate(announcement);
    UniValue value{UniValue::VOBJ};
    value.pushKV("version", announcement.version);
    value.pushKV("network", announcement.network);
    value.pushKV("genesis", announcement.genesis);
    value.pushKV("p2p_port", announcement.p2p_port);
    value.pushKV("nonce", announcement.nonce);
    const std::string payload{value.write()};
    if (payload.size() > MAX_LAN_ANNOUNCEMENT_SIZE) throw std::runtime_error("LAN discovery payload is too large");
    return payload;
}

LanAnnouncement DecodeLanAnnouncement(const std::string& payload, const std::string& expected_network,
                                      const std::string& expected_genesis)
{
    if (payload.size() > MAX_LAN_ANNOUNCEMENT_SIZE) throw std::runtime_error("LAN discovery payload is too large");
    UniValue value;
    if (!value.read(payload) || !value.isObject()) throw std::runtime_error("Malformed LAN discovery payload");
    const std::set<std::string> expected_keys{"version", "network", "genesis", "p2p_port", "nonce"};
    const std::set<std::string> actual_keys{value.getKeys().begin(), value.getKeys().end()};
    if (actual_keys != expected_keys || value.getKeys().size() != expected_keys.size()) {
        throw std::runtime_error("LAN discovery payload has missing, duplicate, or unknown fields");
    }
    if (!value["version"].isNum() || !value["network"].isStr() || !value["genesis"].isStr() ||
        !value["p2p_port"].isNum() || !value["nonce"].isStr()) {
        throw std::runtime_error("LAN discovery field type is invalid");
    }

    const int port{value["p2p_port"].getInt<int>()};
    if (port <= 0 || port > 65535) throw std::runtime_error("Invalid LAN discovery P2P port");
    LanAnnouncement announcement{
        .version = value["version"].getInt<int>(),
        .network = value["network"].get_str(),
        .genesis = value["genesis"].get_str(),
        .p2p_port = static_cast<uint16_t>(port),
        .nonce = value["nonce"].get_str(),
    };
    Validate(announcement);
    if (announcement.network != expected_network) throw std::runtime_error("LAN peer is on a different network");
    if (announcement.genesis != expected_genesis) throw std::runtime_error("LAN peer has a different genesis block");
    return announcement;
}

} // namespace node
