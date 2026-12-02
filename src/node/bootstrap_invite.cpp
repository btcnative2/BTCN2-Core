// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <node/bootstrap_invite.h>

#include <netbase.h>
#include <univalue.h>
#include <util/strencodings.h>

#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>

namespace node {
namespace {

constexpr std::string_view INVITE_PREFIX{"btcn2-bootstrap-v1:"};

bool ValidHostname(const std::string& host)
{
    if (host.empty() || host.size() > 253 || host.front() == '.' || host.back() == '.') return false;
    size_t label_size{0};
    for (size_t i = 0; i < host.size(); ++i) {
        const unsigned char ch{static_cast<unsigned char>(host[i])};
        if (ch == '.') {
            if (label_size == 0 || label_size > 63 || host[i - 1] == '-') return false;
            label_size = 0;
            continue;
        }
        if (!(std::isalnum(ch) || ch == '-')) return false;
        if (label_size == 0 && ch == '-') return false;
        ++label_size;
    }
    return label_size > 0 && label_size <= 63 && host.back() != '-';
}

bool ValidTorV3Hostname(const std::string& host)
{
    constexpr std::string_view suffix{".onion"};
    if (!host.ends_with(suffix)) return false;
    const std::string_view label{host.data(), host.size() - suffix.size()};
    if (label.size() != 56) return false;
    return std::all_of(label.begin(), label.end(), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '2' && ch <= '7');
    });
}

void CheckService(const CService& service, bool allow_private)
{
    const CNetAddr& address{service};
    if (!address.IsValid() || (!address.IsIPv4() && !address.IsIPv6() && !address.IsTor())) {
        throw std::runtime_error("Unsupported or invalid bootstrap endpoint");
    }
    const std::vector<unsigned char> bytes{address.GetAddrBytes()};
    const bool multicast{(address.IsIPv4() && bytes.size() >= 4 && (bytes[bytes.size() - 4] & 0xf0) == 0xe0) ||
                         (address.IsIPv6() && !bytes.empty() && bytes.front() == 0xff)};
    if (multicast) throw std::runtime_error("Multicast bootstrap endpoint is not allowed");
    if (!allow_private && !address.IsRoutable()) {
        throw std::runtime_error("Private or non-routable bootstrap endpoint requires explicit approval");
    }
}

std::string NormalizeEndpoint(const std::string& endpoint, bool allow_private)
{
    if (endpoint.empty() || endpoint.size() > 255) throw std::runtime_error("Invalid bootstrap endpoint length");

    uint16_t port{0};
    std::string host;
    if (!SplitHostPort(endpoint, port, host) || port == 0 || host.empty()) {
        throw std::runtime_error("Bootstrap endpoint must include a valid port");
    }

    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (const auto numeric{Lookup(host, port, /*fAllowLookup=*/false)}) {
        CheckService(*numeric, allow_private);
        return numeric->ToStringAddrPort();
    }

    if (host.ends_with(".onion")) {
        if (!ValidTorV3Hostname(host)) throw std::runtime_error("Invalid Tor v3 bootstrap endpoint");
        return host + ":" + std::to_string(port);
    }
    if (!ValidHostname(host)) throw std::runtime_error("Invalid bootstrap hostname");
    return host + ":" + std::to_string(port);
}

std::string EncodeBase64Url(std::string_view value)
{
    std::string encoded{EncodeBase64(value)};
    std::replace(encoded.begin(), encoded.end(), '+', '-');
    std::replace(encoded.begin(), encoded.end(), '/', '_');
    while (!encoded.empty() && encoded.back() == '=') encoded.pop_back();
    return encoded;
}

std::string DecodeBase64Url(std::string_view value)
{
    if (value.empty() || value.size() % 4 == 1) throw std::runtime_error("Malformed Bootstrap Invite encoding");
    std::string base64{value};
    for (char& ch : base64) {
        if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_')) {
            throw std::runtime_error("Malformed Bootstrap Invite encoding");
        }
        if (ch == '-') ch = '+';
        if (ch == '_') ch = '/';
    }
    while (base64.size() % 4) base64.push_back('=');
    const auto decoded{DecodeBase64(base64)};
    if (!decoded) throw std::runtime_error("Malformed Bootstrap Invite encoding");
    return {decoded->begin(), decoded->end()};
}

void NormalizeInvite(BootstrapInvite& invite, bool allow_private)
{
    if (invite.version != 1) throw std::runtime_error("Unsupported Bootstrap Invite version");
    if (invite.network.empty()) throw std::runtime_error("Missing Bootstrap Invite network");
    if (invite.genesis.size() != 64 || !IsHex(invite.genesis)) throw std::runtime_error("Invalid Bootstrap Invite genesis hash");
    if (invite.created_at < 0 || invite.expires_at < 0 || (invite.expires_at != 0 && invite.expires_at < invite.created_at)) {
        throw std::runtime_error("Invalid Bootstrap Invite timestamps");
    }
    if (invite.endpoints.empty() || invite.endpoints.size() > MAX_BOOTSTRAP_INVITE_ENDPOINTS) {
        throw std::runtime_error("Invalid Bootstrap Invite endpoint count");
    }

    std::set<std::string> unique;
    for (std::string& endpoint : invite.endpoints) {
        endpoint = NormalizeEndpoint(endpoint, allow_private);
        if (!unique.insert(endpoint).second) throw std::runtime_error("Duplicate Bootstrap Invite endpoint");
    }
}

} // namespace

std::string EncodeBootstrapInvite(BootstrapInvite invite, bool allow_private)
{
    NormalizeInvite(invite, allow_private);
    UniValue endpoints{UniValue::VARR};
    for (const std::string& endpoint : invite.endpoints) endpoints.push_back(endpoint);

    UniValue value{UniValue::VOBJ};
    value.pushKV("version", invite.version);
    value.pushKV("network", invite.network);
    value.pushKV("genesis", invite.genesis);
    value.pushKV("endpoints", std::move(endpoints));
    value.pushKV("created_at", invite.created_at);
    value.pushKV("expires_at", invite.expires_at);
    const std::string json{value.write()};
    if (json.size() > MAX_BOOTSTRAP_INVITE_SIZE) throw std::runtime_error("Bootstrap Invite is too large");
    return std::string{INVITE_PREFIX} + EncodeBase64Url(json);
}

BootstrapInvite DecodeBootstrapInvite(const std::string& encoded, const std::string& expected_network,
                                      const std::string& expected_genesis, bool allow_private, int64_t now)
{
    if (!encoded.starts_with(INVITE_PREFIX)) throw std::runtime_error("Invalid Bootstrap Invite prefix");
    constexpr size_t MAX_ENCODED_SIZE{(MAX_BOOTSTRAP_INVITE_SIZE + 2) / 3 * 4};
    if (encoded.size() - INVITE_PREFIX.size() > MAX_ENCODED_SIZE) {
        throw std::runtime_error("Bootstrap Invite is too large");
    }
    const std::string json{DecodeBase64Url(std::string_view{encoded}.substr(INVITE_PREFIX.size()))};
    if (json.size() > MAX_BOOTSTRAP_INVITE_SIZE) throw std::runtime_error("Bootstrap Invite is too large");

    UniValue value;
    if (!value.read(json) || !value.isObject()) throw std::runtime_error("Malformed Bootstrap Invite JSON");
    const std::set<std::string> expected_keys{"version", "network", "genesis", "endpoints", "created_at", "expires_at"};
    const std::set<std::string> actual_keys{value.getKeys().begin(), value.getKeys().end()};
    if (actual_keys != expected_keys || value.getKeys().size() != expected_keys.size()) {
        throw std::runtime_error("Bootstrap Invite has missing, duplicate, or unknown fields");
    }
    if (!value["version"].isNum() || !value["network"].isStr() || !value["genesis"].isStr() ||
        !value["endpoints"].isArray() || !value["created_at"].isNum() || !value["expires_at"].isNum()) {
        throw std::runtime_error("Bootstrap Invite field type is invalid");
    }

    BootstrapInvite invite;
    invite.version = value["version"].getInt<int>();
    invite.network = value["network"].get_str();
    invite.genesis = value["genesis"].get_str();
    invite.created_at = value["created_at"].getInt<int64_t>();
    invite.expires_at = value["expires_at"].getInt<int64_t>();
    for (const UniValue& endpoint : value["endpoints"].getValues()) {
        if (!endpoint.isStr()) throw std::runtime_error("Bootstrap Invite endpoint must be a string");
        invite.endpoints.push_back(endpoint.get_str());
    }
    NormalizeInvite(invite, allow_private);
    if (invite.network != expected_network) throw std::runtime_error("Bootstrap Invite is for a different network");
    if (invite.genesis != expected_genesis) throw std::runtime_error("Bootstrap Invite has a different genesis block");
    if (invite.expires_at != 0 && invite.expires_at < now) throw std::runtime_error("Bootstrap Invite has expired");
    return invite;
}

std::vector<CService> ResolveBootstrapEndpoint(const std::string& endpoint, bool allow_private)
{
    const std::string normalized{NormalizeEndpoint(endpoint, allow_private)};
    if (const auto address{Lookup(normalized, /*portDefault=*/0, /*fAllowLookup=*/false)}) return {*address};
    std::vector<CService> services{Lookup(normalized, /*portDefault=*/0, fNameLookup && !HaveNameProxy(), MAX_BOOTSTRAP_INVITE_ENDPOINTS)};
    if (services.empty()) throw std::runtime_error("Bootstrap endpoint could not be resolved");
    for (const CService& service : services) CheckService(service, allow_private);
    return services;
}

} // namespace node
