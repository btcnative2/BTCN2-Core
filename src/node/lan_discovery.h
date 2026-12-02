// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#ifndef BITCOIN_NODE_LAN_DISCOVERY_H
#define BITCOIN_NODE_LAN_DISCOVERY_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

class AddrMan;
class CConnman;
class CThreadInterrupt;

namespace node {

static constexpr size_t MAX_LAN_ANNOUNCEMENT_SIZE{512};

struct LanAnnouncement {
    int version{1};
    std::string network;
    std::string genesis;
    uint16_t p2p_port{0};
    std::string nonce;
};

class LanAnnouncementRateLimiter
{
public:
    bool Accept(const std::string& source, int64_t now);

private:
    std::unordered_map<std::string, int64_t> m_last_seen;
};

std::string EncodeLanAnnouncement(const LanAnnouncement& announcement);
LanAnnouncement DecodeLanAnnouncement(const std::string& payload, const std::string& expected_network,
                                      const std::string& expected_genesis);

class LanDiscoveryService
{
public:
    LanDiscoveryService(CConnman& connman, AddrMan& addrman, std::string network, std::string genesis,
                        uint16_t p2p_port, uint16_t udp_port, std::string multicast_group);
    ~LanDiscoveryService();

    bool Start();
    void Interrupt();
    void Stop();

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace node

#endif // BITCOIN_NODE_LAN_DISCOVERY_H
