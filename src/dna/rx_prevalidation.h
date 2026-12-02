// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_PREVALIDATION_H
#define BITCOIN_DNA_RX_PREVALIDATION_H

#include <dna/rx.h>
#include <primitives/block.h>
#include <script/script.h>

#include <optional>
#include <span>
#include <vector>

struct randomx_cache;
struct randomx_vm;

namespace dna {

/** One SHA chain, one ordered SHA transaction list, one RandomX attestation.
 * There is no RX block, RX height, RX subsidy, or second UTXO state.
 * The SHA parent and the witness-aware ordered transaction root are included
 * in the PoW preimage; a miner must finish RX work before hashing SHA headers.
 * EXPERIMENTAL: the SHA chain does not yet enforce this commitment.
 */
struct RXTxPrevalidationProof {
    uint32_t version{1};
    uint256 sha_parent{};
    uint256 transaction_root{};
    // V2: sha job (header version/bits + full coinbase outputs except RX marker).
    // Does not include the coinbase txid/merkle root, which would be circular.
    uint256 job_id{};
    RXTarget target_be{};
    uint64_t nonce{0};
};

/** SHA-only ordered transactions, excluding coinbase. No UTXO/script check. */
std::optional<uint256> RXPrevalidatedTransactionRoot(std::span<const CTransactionRef> transactions);

/** V2 immutable SHA mining job. The SHA nonce, timestamp and coinbase
 * scriptSig are deliberately excluded; all coinbase outputs other than the
 * RX marker are bound, including the SHA/RX payout scripts and amounts.
 */
std::optional<uint256> RXPrevalidationMiningJobId(const CBlock& block);

/** Regtest-only example split chosen by the mining coordinator, not a
 * consensus-mandated reward ratio. Caller must recalculate Merkle root.
 */
bool SplitRXMiningCoinbasePrototype(CBlock& block, const CScript& rx_payout,
                                    uint16_t rx_share_bps);

/** Domain-separated canonical RandomX input, including proof target and nonce. */
std::vector<uint8_t> RXTxPrevalidationInput(const RXTxPrevalidationProof& proof);

/** Coinbase OP_RETURN V1: "BTCN2RXP" || 1 || targetBE || nonceLE.
 * V2 appends the 32-byte SHA job commitment, including coinbase payouts.
 * Parent and transaction root are derived from the actual SHA block.
 */
CScript BuildRXTxPrevalidationScript(const RXTxPrevalidationProof& proof);

/** Validates the exactly-one marker and SHA transaction Merkle commitment.
 * Does not verify PoW, scripts, UTXOs, or network consensus.
 */
bool CheckRXTxPrevalidationCommitment(const CBlock& block,
                                    const RXTxPrevalidationProof& proof);

/** Stateless extraction from a SHA block's coinbase; rejects duplicates. */
std::optional<RXTxPrevalidationProof> ReadRXTxPrevalidationProof(const CBlock& block);

/** Candidate binding for a proof prepared by a separate worker. No PoW check.
 * Call RXTxPrevalidationVerifier::Verify before using a matching proof.
 */
bool RXPrevalidationProofMatchesCandidate(const RXTxPrevalidationProof& proof,
                                          const uint256& sha_parent,
                                          std::span<const CTransactionRef> transactions,
                                          const RXTarget& expected_target,
                                          std::optional<uint256> expected_job_id = std::nullopt);

/** A single CPU light-mode RandomX VM; use on only one thread at a time. */
class RXTxPrevalidationVerifier final {
public:
    explicit RXTxPrevalidationVerifier(const uint256& sha_parent);
    ~RXTxPrevalidationVerifier();
    RXTxPrevalidationVerifier(const RXTxPrevalidationVerifier&) = delete;
    RXTxPrevalidationVerifier& operator=(const RXTxPrevalidationVerifier&) = delete;

    bool Ready() const { return m_vm != nullptr; }
    bool Calculate(const RXTxPrevalidationProof& proof, RXTarget& digest_be);
    bool Verify(const RXTxPrevalidationProof& proof,
                std::span<const CTransactionRef> transactions,
                const RXTarget& expected_target);

private:
    const uint256 m_anchor;
    randomx_cache* m_cache{nullptr};
    randomx_vm* m_vm{nullptr};
};

} // namespace dna
#endif // BITCOIN_DNA_RX_PREVALIDATION_H
