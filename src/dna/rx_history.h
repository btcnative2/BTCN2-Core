// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_HISTORY_H
#define BITCOIN_DNA_RX_HISTORY_H

#include <dna/rx.h>
#include <dna/rx_utxo.h>
#include <primitives/block.h>

#include <optional>
#include <span>
#include <vector>

namespace Consensus { struct Params; }

namespace dna {

/** One SHA-settled RX prefix, INCLUDING empty prefixes. Each entry matches
 * exactly one consecutive SHA header after genesis; skipped SHA blocks are
 * forbidden because they could hide earlier RX target transitions.
 */
struct RXCheckpointedEpochPrototype {
    const CBlock* settlement_block{nullptr};
    std::span<const RXHeader> rx_headers;
    std::span<const std::vector<CTransactionRef>> rx_bodies;
};

struct RXHistoricalVerificationBudgetPrototype {
    size_t max_sha_headers{0};
    size_t max_total_rx_headers{0};
    size_t max_total_rx_tx_weight{0};
    int64_t validation_time_seconds{-1};
    RXTimestampCandidateConfig timestamp_policy{};
};

struct RXVerifiedHistoryPrototype {
    uint256 sha_tip;
    size_t total_rx_blocks{0};
    // One expected target per RX header, in each successive SHA epoch.
    std::vector<std::vector<RXTarget>> targets_by_epoch;
};

/** Research-only full-prefix proof audit across SHA anchors (D-01/D-07 OPEN).
 * Audit ALL SHA headers from pinned genesis through the final settlement;
 * require the complete corresponding SHA blocks, coinbase checkpoints, RX
 * bodies, and actual RandomX proofs. Derive RX window targets from the entire
 * ordered RX timestamp history without resetting at each SHA checkpoint.
 * Reject duplicate transactions and spent outpoints across every SHA/RX epoch.
 * An explicit budget bounds memory/CPU work. Monotonic RX timestamps and a
 * per-anchor MTP/future policy are experimental, not network consensus.
 * This does NOT authenticate UTXO inputs, scripts, fees, BIP9 activation,
 * SHA contextual block acceptance, fork choice, or database state.
 */
std::optional<RXVerifiedHistoryPrototype> VerifyRXCheckpointedHistoryPrototype(
    std::span<const CBlockHeader> sha_headers_from_genesis,
    std::span<const RXCheckpointedEpochPrototype> epochs,
    const RXTarget& initial_target, const RXTarget& pow_limit,
    const RXWindowRetargetConfig& window,
    const RXHistoricalVerificationBudgetPrototype& budget,
    const Consensus::Params& consensus);

/** Explicit research-only SHA activation/validation settings at ONE SHA height.
 * The caller must choose these for every epoch: no BIP9/deployment state is
 * inferred or silently enabled. Resource limits are required even for empty RX
 * epochs; this must never be wired into production block acceptance.
 */
struct RXHistoricalUTXORulesPrototype {
    unsigned int script_flags{0};
    int locktime_flags{0};
    bool sha_segwit_active{false};
    size_t max_rx_blocks{0};
    size_t max_combined_tx_weight{0};
};

struct RXVerifiedUTXOHistoryPrototype {
    RXVerifiedHistoryPrototype proofs;
    std::vector<RXUTXOAccounting> settlements;
    CAmount total_coinbase_claimed{0};
    CAmount total_rx_fees{0};
    CAmount total_sha_fees{0};
};

/** Rebuild a disposable UTXO state from EMPTY genesis coins through every
 * SHA checkpoint, after auditing the ENTIRE SHA+RX proof history. For each
 * checkpoint, use its SHA height/index to validate scripts, fees, maturity,
 * settlement delta and exact UTXO replay. No caller-provided funded snapshot
 * or trusted CBlockIndex can inject coins into the replay.
 *
 * Does not infer deployment flags, implement complete Bitcoin ConnectBlock,
 * derive chain selection, persist state, or enable DNA consensus. Any returned
 * result is a research report, not a committed chainstate or finality claim.
 */
std::optional<RXVerifiedUTXOHistoryPrototype> VerifyRXCheckpointedUTXOHistoryPrototype(
    std::span<const CBlockHeader> sha_headers_from_genesis,
    std::span<const RXCheckpointedEpochPrototype> epochs,
    const RXTarget& initial_target, const RXTarget& pow_limit,
    const RXWindowRetargetConfig& window,
    const RXHistoricalVerificationBudgetPrototype& budget,
    std::span<const RXHistoricalUTXORulesPrototype> epoch_rules,
    const Consensus::Params& consensus);

} // namespace dna

#endif // BITCOIN_DNA_RX_HISTORY_H
