// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_SETTLEMENT_H
#define BITCOIN_DNA_SETTLEMENT_H

#include <dna/rx_randomx.h>
#include <dna/rx_utxo.h>
#include <primitives/block.h>

namespace dna {

/**
 * Experimental, read-only SHA/RX checkpoint composition. The caller must
 * independently authenticate the SHA ancestry, RX target schedule, UTXO
 * parent snapshot, SegWit activation, trusted validation time (epoch seconds)
 * and contextual script/locktime flags. SHA nBits is checked against Bitcoin's
 * GetNextWorkRequired on the supplied parent ancestry.
 * An explicit RX block cap and combined transaction-weight cap are required.
 *
 * The returned UTXO delta is a candidate only. It calls Bitcoin CheckBlock
 * for context-free SHA validation, checks SHA witness commitments under
 * explicit activation, and prechecks SHA timestamps, buried-version heights,
 * BIP34 coinbase height and BIP113 locktime cutoff. It does not validate
 * all the remaining SHA contextual rules or authenticated deployment history,
 * decide RX fork choice, persist coins, or activate
 * any DNA consensus or network validation path (D-01/D-07/D-10 still OPEN).
 */
std::optional<RXUTXOTransition> VerifyDNASettlementCandidatePrototype(
    const CBlock& sha_block,
    std::span<const RXHeader> rx_headers,
    std::span<const std::vector<CTransactionRef>> rx_bodies,
    std::span<const RXTarget> expected_rx_targets,
    uint32_t expected_sha_bits,
    RXLightVerifier& verifier,
    CCoinsViewCache& sha_parent_coins,
    const Consensus::Params& consensus,
    const RXContextualValidation& context);

/** Experimental target schedule for a SINGLE SHA-anchored RX prefix.
 * These parameters are caller-selected research inputs while D-06/D-07 are
 * OPEN. In particular, this does not authenticate RX history across anchors.
 */
struct RXWindowTargetPolicyPrototype {
    RXTarget initial_target;
    RXTarget pow_limit;
    RXWindowRetargetConfig window;
};

/** Explicit caller policy for the SHA-history-audited experiment. Unlike
 * RXContextualValidation, this does not accept a fabricated CBlockIndex.
 * Activation/script flags and resource limits remain research inputs, not
 * consensus rules. The SHA-header budget bounds this O(history) RAM audit.
 */
struct SHAAuditedSettlementPolicyPrototype {
    unsigned int script_flags;
    int locktime_flags;
    size_t max_sha_headers;
    size_t max_rx_blocks;
    size_t max_combined_tx_weight;
    std::optional<bool> sha_segwit_active;
    int64_t validation_time_seconds;
    // Explicit experimental RX timestamp policy (D-07 remains OPEN).
    // Required here so SHA-authenticated parent MTP bounds the RX history.
    std::optional<RXTimestampCandidateConfig> rx_timestamp_policy;
    // Required: derive each expected RX target instead of accepting an
    // arbitrary per-header target array from the caller.
    std::optional<RXWindowTargetPolicyPrototype> rx_window_target_policy;
};

/** Audit every SHA header from consensus.hashGenesisBlock THROUGH the
 * candidate block, then reconstruct its own SHA CBlockIndex and invoke the
 * existing read-only SHA/RX/UTXO gate. This binds the gate's SHA ancestry,
 * nBits, timestamp, height and chainwork to actual checked SHA256d proofs.
 * It also checks RX timestamps against the audited SHA parent MTP using a
 * mandatory, caller-selected experimental policy. The expected RX targets
 * are calculated from a mandatory single-anchor window policy and checked
 * against the RX headers and real proofs, not supplied as a trusted array.
 * It still depends on a caller-supplied UTXO snapshot, activation/script flags
 * and DNA fork-choice policy. Never flush the delta.
 */
std::optional<RXUTXOTransition> VerifyDNASettlementWithAuditedSHAHeadersPrototype(
    const CBlock& sha_block,
    std::span<const CBlockHeader> sha_headers_through_candidate,
    std::span<const RXHeader> rx_headers,
    std::span<const std::vector<CTransactionRef>> rx_bodies,
    RXLightVerifier& verifier,
    CCoinsViewCache& sha_parent_coins,
    const Consensus::Params& consensus,
    const SHAAuditedSettlementPolicyPrototype& policy);

} // namespace dna

#endif // BITCOIN_DNA_SETTLEMENT_H
