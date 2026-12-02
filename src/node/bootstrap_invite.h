// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#ifndef BITCOIN_NODE_BOOTSTRAP_INVITE_H
#define BITCOIN_NODE_BOOTSTRAP_INVITE_H

#include <netaddress.h>

#include <cstdint>
#include <string>
#include <vector>

namespace node {

static constexpr size_t MAX_BOOTSTRAP_INVITE_SIZE{4096};
static constexpr size_t MAX_BOOTSTRAP_INVITE_ENDPOINTS{32};

struct BootstrapInvite {
    int version{1};
    std::string network;
    std::string genesis;
    std::vector<std::string> endpoints;
    int64_t created_at{0};
    int64_t expires_at{0};
};

std::string EncodeBootstrapInvite(BootstrapInvite invite, bool allow_private);
BootstrapInvite DecodeBootstrapInvite(const std::string& encoded, const std::string& expected_network,
                                      const std::string& expected_genesis, bool allow_private, int64_t now);
std::vector<CService> ResolveBootstrapEndpoint(const std::string& endpoint, bool allow_private);

} // namespace node

#endif // BITCOIN_NODE_BOOTSTRAP_INVITE_H
