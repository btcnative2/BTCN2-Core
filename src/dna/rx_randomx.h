// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_RANDOMX_H
#define BITCOIN_DNA_RX_RANDOMX_H

#include <dna/rx_body.h>

struct randomx_cache;
struct randomx_vm;

namespace dna {

/**
 * Experimental, single-threaded, light-mode RandomX proof verifier.
 * The key is the 32-byte wire-order RXPrototypeSeed(sha_anchor).
 * No consensus activation, network relay, or UTXO changes are implied.
 */
class RXLightVerifier final {
public:
    explicit RXLightVerifier(const uint256& sha_anchor);
    ~RXLightVerifier();

    RXLightVerifier(const RXLightVerifier&) = delete;
    RXLightVerifier& operator=(const RXLightVerifier&) = delete;

    bool Ready() const { return m_vm != nullptr; }

    /** Calculate the actual RandomX digest; bytes are interpreted big endian. */
    bool Calculate(const RXHeader& header, RXTarget& digest_be);

    /** Verify linkage, expected target and real RandomX proof. */
    bool Verify(const RXHeader& header, const RXTarget& expected_target,
                const RXHeader* parent = nullptr);

    /**
     * Check all linked RandomX proofs before constructing a header commitment.
     * This is a standalone prototype: it does not validate transaction bodies,
     * fees, timestamps, or a production retarget algorithm.
     */
    std::optional<RXPrefixCommitment> VerifyPrefix(std::span<const RXHeader> headers,
                                                  const RXTarget& expected_target);

    /**
     * Verify a caller-computed target for every RX header. This permits
     * isolated testing of proposed difficulty schedules; the caller must
     * independently derive all targets from an approved history. This API
     * does not choose or activate a retarget policy.
     */
    std::optional<RXPrefixCommitment> VerifyPrefixWithTargets(
        std::span<const RXHeader> headers,
        std::span<const RXTarget> expected_targets);

    /**
     * Combine real RandomX proof verification with context-free RX body and
     * RX/SHA transaction-conflict checks. No UTXO/script/fee/settlement checks;
     * a successful result is NOT a consensus-valid checkpoint.
     */
    std::optional<RXPrefixCommitment> VerifyPrefixWithBodies(
        std::span<const RXHeader> headers,
        std::span<const std::vector<CTransactionRef>> bodies,
        std::span<const CTransactionRef> sha_transactions,
        const RXTarget& expected_target);

    /** As above, with one externally derived expected target per RX header. */
    std::optional<RXPrefixCommitment> VerifyPrefixWithBodiesAndTargets(
        std::span<const RXHeader> headers,
        std::span<const std::vector<CTransactionRef>> bodies,
        std::span<const CTransactionRef> sha_transactions,
        std::span<const RXTarget> expected_targets);

    /**
     * D-07 OPEN: compose the experimental sliding-window target candidate,
     * real RandomX PoW, RX body commitments and RX/SHA context-free conflict
     * checks. The caller MUST supply an explicit resource cap and the initial
     * target from independently validated ancestry. This same-anchor warmup
     * cannot validate cross-anchor history, SHA PoW or shared chainstate.
     */
    std::optional<RXPrefixCommitment> VerifyWindowPrefixWithBodiesPrototype(
        std::span<const RXHeader> headers,
        std::span<const std::vector<CTransactionRef>> bodies,
        std::span<const CTransactionRef> sha_transactions,
        const RXTarget& initial_target, const RXTarget& pow_limit,
        const RXWindowRetargetConfig& config, size_t max_rx_headers);

private:
    const uint256 m_anchor;
    randomx_cache* m_cache{nullptr};
    randomx_vm* m_vm{nullptr};
};

} // namespace dna

#endif // BITCOIN_DNA_RX_RANDOMX_H
