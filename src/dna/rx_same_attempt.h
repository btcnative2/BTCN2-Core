// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_SAME_ATTEMPT_H
#define BITCOIN_DNA_RX_SAME_ATTEMPT_H

#include <dna/rx.h>
#include <primitives/block.h>

struct randomx_cache;
struct randomx_vm;

namespace dna {

/**
 * Regtest V3: a RandomX proof is the hash of the exact 80-byte SHA header.
 * There is no detachable proof or separate RandomX nonce. The RandomX key
 * is domain-separated and anchored to this header's SHA parent.
 */
class RXSameAttemptVerifier final {
public:
    explicit RXSameAttemptVerifier(const uint256& sha_parent);
    ~RXSameAttemptVerifier();

    RXSameAttemptVerifier(const RXSameAttemptVerifier&) = delete;
    RXSameAttemptVerifier& operator=(const RXSameAttemptVerifier&) = delete;

    bool Ready() const { return m_vm != nullptr; }
    bool Calculate(const CBlockHeader& header, RXTarget& digest_be);
    bool Verify(const CBlockHeader& header, const RXTarget& expected_target);

private:
    const uint256 m_parent;
    randomx_cache* m_cache{nullptr};
    randomx_vm* m_vm{nullptr};
};

/** Fixed experimental V3 regtest target, independent of Bitcoin nBits. */
std::optional<RXTarget> RXSameAttemptRegtestTarget();

} // namespace dna

#endif // BITCOIN_DNA_RX_SAME_ATTEMPT_H
