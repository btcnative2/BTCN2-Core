// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_randomx.h>

#include <randomx.h>

namespace dna {

RXLightVerifier::RXLightVerifier(const uint256& sha_anchor) : m_anchor{sha_anchor}
{
    // Interpreter/light verification deliberately uses deterministic, portable
    // default flags. JIT and the >2GiB full dataset are mining optimizations.
    m_cache = randomx_alloc_cache(RANDOMX_FLAG_DEFAULT);
    if (!m_cache) return;

    const uint256 seed = RXPrototypeSeed(m_anchor);
    randomx_init_cache(m_cache, seed.data(), seed.size());
    m_vm = randomx_create_vm(RANDOMX_FLAG_DEFAULT, m_cache, nullptr);
}

RXLightVerifier::~RXLightVerifier()
{
    if (m_vm) randomx_destroy_vm(m_vm);
    if (m_cache) randomx_release_cache(m_cache);
}

bool RXLightVerifier::Calculate(const RXHeader& header, RXTarget& digest_be)
{
    if (!Ready() || header.version != 1 || header.sha_anchor != m_anchor ||
        header.seed_id != RXPrototypeSeed(m_anchor)) {
        return false;
    }
    const auto payload = RXProofInput(header);
    // This raw 32-byte output is the canonical big-endian RX digest for BTCN2.
    randomx_calculate_hash(m_vm, payload.data(), payload.size(), digest_be.data());
    return true;
}

bool RXLightVerifier::Verify(const RXHeader& header, const RXTarget& expected_target,
                             const RXHeader* parent)
{
    if (!CheckRXHeaderLink(header, parent, m_anchor)) return false;
    RXTarget digest{};
    return Calculate(header, digest) &&
           CheckRXDigestTarget(digest, header.target_be, expected_target);
}

std::optional<RXPrefixCommitment> RXLightVerifier::VerifyPrefix(
    std::span<const RXHeader> headers, const RXTarget& expected_target)
{
    if (!Ready()) return std::nullopt;
    for (size_t index = 0; index < headers.size(); ++index) {
        const RXHeader* parent = index == 0 ? nullptr : &headers[index - 1];
        if (!Verify(headers[index], expected_target, parent)) return std::nullopt;
    }
    return BuildRXPrefixCommitment(m_anchor, headers);
}

std::optional<RXPrefixCommitment> RXLightVerifier::VerifyPrefixWithTargets(
    std::span<const RXHeader> headers, std::span<const RXTarget> expected_targets)
{
    if (!Ready() || headers.size() != expected_targets.size()) return std::nullopt;
    for (size_t index = 0; index < headers.size(); ++index) {
        const RXHeader* parent = index == 0 ? nullptr : &headers[index - 1];
        if (!Verify(headers[index], expected_targets[index], parent)) return std::nullopt;
    }
    return BuildRXPrefixCommitment(m_anchor, headers);
}

std::optional<RXPrefixCommitment> RXLightVerifier::VerifyPrefixWithBodies(
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    const RXTarget& expected_target)
{
    if (!CheckRXPrefixBodiesContextFree(m_anchor, headers, bodies, sha_transactions)) {
        return std::nullopt;
    }
    return VerifyPrefix(headers, expected_target);
}

std::optional<RXPrefixCommitment> RXLightVerifier::VerifyPrefixWithBodiesAndTargets(
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    std::span<const RXTarget> expected_targets)
{
    if (!CheckRXPrefixBodiesContextFree(m_anchor, headers, bodies, sha_transactions)) {
        return std::nullopt;
    }
    return VerifyPrefixWithTargets(headers, expected_targets);
}

std::optional<RXPrefixCommitment> RXLightVerifier::VerifyWindowPrefixWithBodiesPrototype(
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    const RXTarget& initial_target, const RXTarget& pow_limit,
    const RXWindowRetargetConfig& config, size_t max_rx_headers)
{
    if (!Ready() || headers.size() > max_rx_headers || headers.size() != bodies.size()) {
        return std::nullopt;
    }
    const auto targets = BuildRXWindowTargetSchedulePrototype(
        headers, initial_target, pow_limit, config);
    if (!targets) return std::nullopt;
    return VerifyPrefixWithBodiesAndTargets(headers, bodies, sha_transactions, *targets);
}

} // namespace dna
