// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_UTXO_H
#define BITCOIN_DNA_RX_UTXO_H

#include <consensus/amount.h>
#include <coins.h>
#include <dna/rx_body.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class CCoinsViewCache;
class CBlockIndex;
namespace Consensus { struct Params; }

namespace dna {

struct RXUTXOAccounting {
    RXPrefixCommitment prefix;
    CAmount rx_fees{0};
    CAmount sha_fees{0};
    CAmount coinbase_claim{0};
    size_t rx_transactions{0};
    size_t sha_transactions{0}; // Excludes SHA coinbase.
};

/** A net UTXO transition calculated against the immutable SHA-parent view.
 * Entries are ordered by COutPoint; before/after refer to settled coins, not
 * provisional RX outputs. This is a read-only journal *candidate*, never a
 * persisted undo record or an authorization to commit chainstate.
 */
struct RXUTXOChange {
    COutPoint outpoint;
    std::optional<Coin> before;
    std::optional<Coin> after;
};

struct RXUTXOTransition {
    RXUTXOAccounting accounting;
    std::vector<RXUTXOChange> changes;
};

/** Explicit SHA context for the stronger, still-isolated prototype check.
 * sha_candidate must be linked to the actual SHA-parent ancestry. Consensus
 * script flags and BIP68 activation must be selected by the test caller;
 * deriving them from an RX height would be incorrect.
 */
struct RXContextualValidation {
    const CBlockIndex& sha_candidate;
    unsigned int script_flags;
    int locktime_flags;
    // Optional experiment-only budgets. The actual network limits require
    // consensus specification; none are activated implicitly here.
    std::optional<size_t> max_rx_blocks;
    std::optional<size_t> max_combined_tx_weight;
    // Required by the composite settlement gate, derived from SHA history.
    // Nullopt means activation is unknown and the composite gate fails closed.
    std::optional<bool> sha_segwit_active;
    // Required by the composite gate: trusted SHA validation clock, seconds
    // since epoch, for Bitcoin's two-hour future timestamp bound.
    std::optional<int64_t> sha_validation_time_seconds;
};

/**
 * Isolated experimental UTXO/amount precheck at one SHA settlement height.
 * The caller must supply an immutable, height-consistent SHA-parent snapshot
 * whose best block equals sha_parent. The function creates a child cache,
 * applies RX transactions followed by SHA non-coinbase transactions and
 * deliberately NEVER flushes/syncs the child to the caller's view.
 *
 * RX inputs must exist in the settled SHA-parent snapshot. Neither RX nor
 * SHA transactions may spend an RX output created in the same candidate.
 * SHA transactions may spend earlier SHA outputs in their own candidate.
 * RX fees can only augment this candidate's SHA coinbase subsidy once.
 *
 * This is NOT a consensus validator: it does not check PoW, scripts/signatures,
 * locktimes/BIP68, block weight/sigops, RX resource limits, BIP30 exceptions,
 * witness commitments, reorgs or atomic persistence. Never call this from
 * block acceptance, mining or production chainstate code.
 */
std::optional<RXUTXOAccounting> CheckRXUTXOAmountsPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus);

/** Extends the amount precheck with IsFinalTx (SHA parent MTP), BIP68
 * SequenceLocks (SHA ancestry), real VerifyScript signatures/witnesses and
 * optional caller-provided RX-block/combined transaction-weight budgets.
 * Requires a fully connected SHA index for time-based sequence locks.
 * Still no PoW, resource limits, BIP30 exceptions, persistence or reorg logic.
 */
std::optional<RXUTXOAccounting> CheckRXUTXOContextualPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus,
    const RXContextualValidation& context);

/** Run the contextual precheck and return a deterministic, reversible net
 * delta, including newly minted SHA coinbase outputs. Neither the parent nor
 * any global chainstate is changed. Intra-candidate SHA spends which create
 * and then consume the same outpoint are elided from the net delta.
 * This does not implement atomic writes, crash recovery or chain reorgs.
 */
std::optional<RXUTXOTransition> BuildRXUTXOTransitionPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus,
    const RXContextualValidation& context);

/** Replay a deterministic net delta in a CALLER-OWNED, DISPOSABLE child cache.
 * On ordinary validation failure, leave the child cache unchanged. Require
 * exact coin metadata, strictly sorted unique outpoints and the expected SHA
 * best-block marker before applying or undoing. The caller must never Flush()
 * the experimental cache to a live chainstate. This is not crash-atomic or a
 * replacement for Bitcoin's block-undo and reorganization machinery.
 */
bool ReplayRXUTXOTransitionInCachePrototype(
    CCoinsViewCache& scratch, const RXUTXOTransition& transition,
    const uint256& expected_best_block, const uint256& new_best_block,
    bool undo);

/** A caller-supplied RAM-only branch switch: disconnect old candidate(s),
 * then connect other candidate(s). These steps are not authenticated by
 * chainwork, SHA headers, or checkpoint ancestry.
 */
struct RXUTXOReplayStep {
    const RXUTXOTransition* transition;
    uint256 expected_best_block;
    uint256 new_best_block;
    bool undo;
};

/** Validate ALL replay steps against a disposable child cache first, so an
 * ordinary stale/tampered intermediate step cannot leave a partially switched
 * branch in scratch. Only after this preflight do we replay into scratch.
 * Neither cache is flushed; memory allocation failures are not crash-atomic.
 * Never use with production chainstate or treat this as a consensus reorg.
 */
bool ReplayRXUTXOBranchSwitchInCachePrototype(
    CCoinsViewCache& scratch, std::span<const RXUTXOReplayStep> steps);

} // namespace dna

#endif // BITCOIN_DNA_RX_UTXO_H
