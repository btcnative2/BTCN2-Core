// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_history.h>

#include <consensus/consensus.h>
#include <consensus/validation.h>
#include <dna/rx_randomx.h>
#include <dna/sha_checkpoint.h>
#include <coins.h>
#include <pow.h>
#include <validation.h>

#include <algorithm>
#include <limits>
#include <set>

namespace dna {
namespace {

// Bitcoin SHA MTP = median of the SHA parent and up to ten predecessors.
uint32_t AuditedParentMTP(std::span<const CBlockHeader> sha_headers, size_t parent_index)
{
    std::vector<uint32_t> times;
    const size_t first = parent_index > 10 ? parent_index - 10 : 0;
    times.reserve(parent_index - first + 1);
    for (size_t i = first; i <= parent_index; ++i) times.push_back(sha_headers[i].nTime);
    std::sort(times.begin(), times.end());
    return times[times.size() / 2];
}

} // namespace

std::optional<RXVerifiedHistoryPrototype> VerifyRXCheckpointedHistoryPrototype(
    std::span<const CBlockHeader> sha_headers_from_genesis,
    std::span<const RXCheckpointedEpochPrototype> epochs,
    const RXTarget& initial_target, const RXTarget& pow_limit,
    const RXWindowRetargetConfig& window,
    const RXHistoricalVerificationBudgetPrototype& budget,
    const Consensus::Params& consensus)
{
    // An empty RX-only history is valid only when backed by actual contiguous
    // SHA checkpoint blocks; no caller can silently omit an anchor epoch.
    if (sha_headers_from_genesis.size() < 2 ||
        sha_headers_from_genesis.size() > budget.max_sha_headers ||
        epochs.size() != sha_headers_from_genesis.size() - 1 ||
        !budget.max_total_rx_headers || !budget.max_total_rx_tx_weight ||
        budget.validation_time_seconds < 0 ||
        budget.validation_time_seconds > std::numeric_limits<uint32_t>::max() ||
        !BuildRXWindowTargetSchedulePrototype({}, initial_target, pow_limit, window)) {
        return std::nullopt;
    }

    const auto audited = AuditSHAHeadersFromTrustedGenesisPrototype(
        sha_headers_from_genesis, budget.validation_time_seconds, consensus);
    if (!audited || audited->height != static_cast<int>(epochs.size())) return std::nullopt;

    RXVerifiedHistoryPrototype result;
    result.sha_tip = audited->hash;
    result.targets_by_epoch.reserve(epochs.size());
    RXTarget current = initial_target;
    std::vector<uint32_t> history;
    history.reserve(budget.max_total_rx_headers);
    size_t total_weight{0};
    // Context-free checks within one SHA epoch cannot catch a historical
    // double-spend in a later epoch. Keep both namespaces across ALL anchors.
    // This remains only a necessary condition, not proof of UTXO validity.
    std::set<Txid> historical_txids;
    std::set<COutPoint> historical_spends;
    const auto record_historical_tx = [&](const CTransactionRef& tx) {
        if (!historical_txids.insert(tx->GetHash()).second) return false;
        if (!tx->IsCoinBase()) {
            for (const auto& input : tx->vin) {
                if (!historical_spends.insert(input.prevout).second) return false;
            }
        }
        return true;
    };

    for (size_t epoch_index = 0; epoch_index < epochs.size(); ++epoch_index) {
        const auto& epoch = epochs[epoch_index];
        const auto& sha = epoch.settlement_block;
        if (!sha || epoch.rx_headers.size() != epoch.rx_bodies.size() ||
            epoch.rx_headers.size() > budget.max_total_rx_headers - result.total_rx_blocks ||
            sha->GetHash() != sha_headers_from_genesis[epoch_index + 1].GetHash() ||
            GetBlockWeight(*sha) > MAX_BLOCK_WEIGHT) return std::nullopt;

        BlockValidationState state;
        if (!CheckBlock(*sha, state, consensus)) return std::nullopt;
        const uint256 anchor = sha_headers_from_genesis[epoch_index].GetHash();
        const auto checkpoint = BuildRXPrefixCommitment(anchor, epoch.rx_headers);
        if (!checkpoint || !VerifySHAProofCheckpointPrototype(
                *sha, *checkpoint, sha_headers_from_genesis[epoch_index + 1].nBits,
                consensus)) return std::nullopt;

        std::vector<uint32_t> epoch_times;
        epoch_times.reserve(epoch.rx_headers.size());
        std::vector<RXTarget> epoch_targets;
        epoch_targets.reserve(epoch.rx_headers.size());
        for (size_t index = 0; index < epoch.rx_headers.size(); ++index) {
            const auto& rx = epoch.rx_headers[index];
            const RXHeader* parent = index ? &epoch.rx_headers[index - 1] : nullptr;
            if (!CheckRXHeaderLink(rx, parent, anchor) ||
                (!history.empty() && rx.time < history.back())) return std::nullopt;

            // Every *previous* window_blocks intervals determines the next
            // candidate's target, including those from another SHA anchor.
            if (history.size() > window.window_blocks) {
                const auto from = history.end() - (static_cast<size_t>(window.window_blocks) + 1);
                const auto next = CalculateRXWindowTargetPrototype(current, pow_limit,
                    std::span<const uint32_t>{&*from, static_cast<size_t>(window.window_blocks) + 1}, window);
                if (!next) return std::nullopt;
                current = *next;
            }
            if (rx.target_be != current) return std::nullopt;
            history.push_back(rx.time);
            epoch_times.push_back(rx.time);
            epoch_targets.push_back(current);
        }

        if (!CheckRXTimestampCandidatePrototype(epoch_times,
                AuditedParentMTP(sha_headers_from_genesis, epoch_index),
                static_cast<uint32_t>(budget.validation_time_seconds), budget.timestamp_policy)) {
            return std::nullopt;
        }

        for (const auto& body : epoch.rx_bodies) {
            for (const auto& tx : body) {
                if (!tx) return std::nullopt;
                const size_t weight = static_cast<size_t>(GetTransactionWeight(*tx));
                if (weight > budget.max_total_rx_tx_weight - total_weight) return std::nullopt;
                total_weight += weight;
            }
        }

        // Reject invalid bodies and intra-epoch SHA/RX conflicts before the
        // costly RandomX light hashing pass. A malicious late epoch must not
        // force redoing all earlier proofs before a cheap target check.
        if (!CheckRXPrefixBodiesContextFree(anchor, epoch.rx_headers,
                                           epoch.rx_bodies, sha->vtx)) return std::nullopt;
        for (const auto& body : epoch.rx_bodies) {
            for (const auto& tx : body) {
                if (!record_historical_tx(tx)) return std::nullopt;
            }
        }
        for (const auto& tx : sha->vtx) {
            if (!record_historical_tx(tx)) return std::nullopt;
        }
        result.total_rx_blocks += epoch.rx_headers.size();
        result.targets_by_epoch.push_back(std::move(epoch_targets));
    }

    // All historical nBits, checkpoint hashes, target schedules, timestamps,
    // bodies, and explicit budgets have passed. Now verify the actual RX PoW.
    for (size_t epoch_index = 0; epoch_index < epochs.size(); ++epoch_index) {
        const auto& epoch = epochs[epoch_index];
        if (epoch.rx_headers.empty()) continue;
        RXLightVerifier verifier{sha_headers_from_genesis[epoch_index].GetHash()};
        if (!verifier.VerifyPrefixWithTargets(
                epoch.rx_headers, result.targets_by_epoch[epoch_index])) return std::nullopt;
    }

    return result;
}

std::optional<RXVerifiedUTXOHistoryPrototype> VerifyRXCheckpointedUTXOHistoryPrototype(
    std::span<const CBlockHeader> sha_headers_from_genesis,
    std::span<const RXCheckpointedEpochPrototype> epochs,
    const RXTarget& initial_target, const RXTarget& pow_limit,
    const RXWindowRetargetConfig& window,
    const RXHistoricalVerificationBudgetPrototype& budget,
    std::span<const RXHistoricalUTXORulesPrototype> epoch_rules,
    const Consensus::Params& consensus)
{
    if (epoch_rules.size() != epochs.size()) return std::nullopt;
    for (const auto& rules : epoch_rules) {
        if (!rules.max_rx_blocks || !rules.max_combined_tx_weight ||
            (rules.locktime_flags & ~LOCKTIME_VERIFY_SEQUENCE) != 0) return std::nullopt;
    }

    auto proofs = VerifyRXCheckpointedHistoryPrototype(sha_headers_from_genesis,
        epochs, initial_target, pow_limit, window, budget, consensus);
    if (!proofs) return std::nullopt;

    // Reconstruct SHA ancestry from the *audited* header bytes, not caller
    // metadata. Reserve both contiguous arrays before assigning pointers.
    std::vector<CBlockIndex> ancestry(sha_headers_from_genesis.size());
    std::vector<uint256> hashes(sha_headers_from_genesis.size());
    for (size_t i = 0; i < hashes.size(); ++i) {
        hashes[i] = sha_headers_from_genesis[i].GetHash();
    }
    for (size_t i = 0; i < ancestry.size(); ++i) {
        const auto& header = sha_headers_from_genesis[i];
        auto& entry = ancestry[i];
        entry.nVersion = header.nVersion;
        entry.hashMerkleRoot = header.hashMerkleRoot;
        entry.nTime = header.nTime;
        entry.nBits = header.nBits;
        entry.nNonce = header.nNonce;
        entry.nHeight = static_cast<int>(i);
        entry.phashBlock = &hashes[i];
        entry.pprev = i ? &ancestry[i - 1] : nullptr;
        const arith_uint256 prev_work = i ? ancestry[i - 1].nChainWork : arith_uint256{0};
        entry.nChainWork = prev_work + GetBlockProof(entry);
        if (entry.nChainWork <= prev_work) return std::nullopt;
    }

    // Genesis coinbase is intentionally not spendable in Bitcoin. Start from
    // an empty standalone CCoinsView, NOT a caller-provided funded snapshot.
    // Scratch is never flushed, and all UTXO mutations die at function exit.
    CCoinsView empty_genesis;
    CCoinsViewCache scratch{&empty_genesis};
    scratch.SetBestBlock(hashes.front());
    RXVerifiedUTXOHistoryPrototype result;
    result.proofs = std::move(*proofs);
    result.settlements.reserve(epochs.size());
    const auto accumulate = [](CAmount& total, CAmount increment) {
        if (!MoneyRange(increment) || !MoneyRange(total) ||
            increment > MAX_MONEY - total) return false;
        total += increment;
        return true;
    };

    for (size_t i = 0; i < epochs.size(); ++i) {
        const auto& epoch = epochs[i];
        const auto& rules = epoch_rules[i];
        const CBlock& block = *epoch.settlement_block;
        const CBlockIndex& candidate = ancestry[i + 1];
        if (epoch.rx_headers.size() > rules.max_rx_blocks ||
            !CheckSHAContextualPrototype(block, ancestry[i],
                budget.validation_time_seconds, consensus) ||
            !CheckSHAWitnessCommitmentPrototype(block, rules.sha_segwit_active)) {
            return std::nullopt;
        }

        const RXContextualValidation context{
            candidate, rules.script_flags, rules.locktime_flags,
            rules.max_rx_blocks, rules.max_combined_tx_weight,
            rules.sha_segwit_active, budget.validation_time_seconds};
        const auto transition = BuildRXUTXOTransitionPrototype(hashes[i],
            epoch.rx_headers, epoch.rx_bodies, block.vtx, scratch,
            candidate.nHeight, consensus, context);
        if (!transition || !ReplayRXUTXOTransitionInCachePrototype(scratch,
                *transition, hashes[i], hashes[i + 1], /*undo=*/false)) return std::nullopt;

        const auto& accounting = transition->accounting;
        if (!accumulate(result.total_coinbase_claimed, accounting.coinbase_claim) ||
            !accumulate(result.total_rx_fees, accounting.rx_fees) ||
            !accumulate(result.total_sha_fees, accounting.sha_fees)) return std::nullopt;
        result.settlements.push_back(accounting);
    }
    if (scratch.GetBestBlock() != result.proofs.sha_tip) return std::nullopt;
    return result;
}

} // namespace dna
