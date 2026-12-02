// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/settlement.h>

#include <chain.h>
#include <consensus/consensus.h>
#include <consensus/validation.h>
#include <dna/sha_checkpoint.h>
#include <pow.h>
#include <validation.h>

#include <limits>
#include <vector>

namespace dna {

std::optional<RXUTXOTransition> VerifyDNASettlementCandidatePrototype(
    const CBlock& sha_block,
    std::span<const RXHeader> rx_headers,
    std::span<const std::vector<CTransactionRef>> rx_bodies,
    std::span<const RXTarget> expected_rx_targets,
    uint32_t expected_sha_bits,
    RXLightVerifier& verifier,
    CCoinsViewCache& sha_parent_coins,
    const Consensus::Params& consensus,
    const RXContextualValidation& context)
{
    // No implicit resource limits or invented RX target policy in the shared
    // candidate gate. A production validator must supply more complete limits.
    if (!context.max_rx_blocks || !context.max_combined_tx_weight ||
        !context.sha_segwit_active.has_value() ||
        !context.sha_validation_time_seconds.has_value() ||
        rx_headers.size() > *context.max_rx_blocks ||
        rx_headers.size() != rx_bodies.size() ||
        rx_headers.size() != expected_rx_targets.size()) return std::nullopt;

    // Reuse Bitcoin Core's actual context-free SHA block checks (coinbase
    // script, transaction sanity, base size and legacy sigop limits) before
    // considering the RX checkpoint or settlement delta. Contextual checks
    // below use caller-supplied SHA metadata; authenticated deployment history
    // and full block connection still require a real SHA chainstate.
    BlockValidationState sha_state;
    if (!CheckBlock(sha_block, sha_state, consensus)) return std::nullopt;

    // Bitcoin checks actual weight after its contextual witness checks. The
    // prototype has no activated SegWit schedule yet, but it must reject an
    // oversized candidate even when a huge witness leaves txids/PoW intact.
    if (GetBlockWeight(sha_block) > MAX_BLOCK_WEIGHT) return std::nullopt;

    if (!CheckSHAWitnessCommitmentPrototype(sha_block, *context.sha_segwit_active)) {
        return std::nullopt;
    }

    const CBlockIndex& candidate = context.sha_candidate;
    if (!candidate.pprev || !candidate.pprev->phashBlock || candidate.nHeight <= 0 ||
        candidate.pprev->nHeight != candidate.nHeight - 1 ||
        candidate.pprev->GetBlockHash() != sha_block.hashPrevBlock ||
        candidate.GetBlockHeader().GetHash() != sha_block.GetHash()) return std::nullopt;

    if (!CheckSHAContextualPrototype(sha_block, *candidate.pprev,
                                    *context.sha_validation_time_seconds, consensus)) return std::nullopt;

    if (!CheckSHAPowSchedulePrototype(sha_block.GetBlockHeader(), *candidate.pprev,
                                     expected_sha_bits, consensus)) return std::nullopt;

    // The SHA proof binds one immutable, already-selected RX prefix to the
    // SHA transaction root, with nBits checked against supplied SHA ancestry.
    const auto prefix = BuildRXPrefixCommitment(sha_block.hashPrevBlock, rx_headers);
    if (!prefix || !VerifySHAProofCheckpointPrototype(sha_block, *prefix,
                                                       expected_sha_bits, consensus)) {
        return std::nullopt;
    }

    if (!verifier.VerifyPrefixWithBodiesAndTargets(rx_headers, rx_bodies, sha_block.vtx,
                                                   expected_rx_targets)) return std::nullopt;

    auto transition = BuildRXUTXOTransitionPrototype(sha_block.hashPrevBlock,
        rx_headers, rx_bodies, sha_block.vtx, sha_parent_coins, candidate.nHeight,
        consensus, context);
    if (!transition) return std::nullopt;

    const auto& actual = transition->accounting.prefix;
    if (actual.sha_parent != prefix->sha_parent ||
        actual.first_sequence != prefix->first_sequence ||
        actual.count != prefix->count || actual.tip != prefix->tip ||
        actual.merkle_root != prefix->merkle_root) return std::nullopt;

    return transition;
}

std::optional<RXUTXOTransition> VerifyDNASettlementWithAuditedSHAHeadersPrototype(
    const CBlock& sha_block,
    std::span<const CBlockHeader> sha_headers_through_candidate,
    std::span<const RXHeader> rx_headers,
    std::span<const std::vector<CTransactionRef>> rx_bodies,
    RXLightVerifier& verifier,
    CCoinsViewCache& sha_parent_coins,
    const Consensus::Params& consensus,
    const SHAAuditedSettlementPolicyPrototype& policy)
{
    const auto& headers = sha_headers_through_candidate;
    if (headers.size() < 2 || policy.max_sha_headers < 2 ||
        headers.size() > policy.max_sha_headers || !policy.max_rx_blocks ||
        !policy.max_combined_tx_weight || !policy.sha_segwit_active.has_value() ||
        !policy.rx_timestamp_policy.has_value() ||
        !policy.rx_window_target_policy.has_value() ||
        rx_headers.size() > policy.max_rx_blocks ||
        policy.validation_time_seconds < 0 ||
        headers.back().GetHash() != sha_block.GetHash()) return std::nullopt;

    // Prototype only: the supplied policy specifies the RX target scale and
    // window, while the function independently derives every advertised
    // target within this SHA-anchored prefix. Cross-anchor RX history, warmup
    // and D-07 consensus selection are deliberately not implemented here.
    const auto& rx_targets = *policy.rx_window_target_policy;
    const auto expected_rx_targets = BuildRXWindowTargetSchedulePrototype(
        rx_headers, rx_targets.initial_target, rx_targets.pow_limit, rx_targets.window);
    if (!expected_rx_targets) return std::nullopt;

    const auto audited = AuditSHAHeadersFromTrustedGenesisPrototype(
        headers, policy.validation_time_seconds, consensus);
    if (!audited || audited->height != static_cast<int>(headers.size()) - 1 ||
        audited->hash != sha_block.GetHash()) return std::nullopt;

    // AuditSHAHeadersFromTrustedGenesisPrototype has checked every header and
    // schedule from the pinned genesis. Rebuild the indexes locally so neither
    // height, MTP, nBits nor CBlockIndex pointers can be supplied by a caller.
    std::vector<CBlockIndex> ancestry(headers.size());
    std::vector<uint256> hashes(headers.size());
    for (size_t i = 0; i < headers.size(); ++i) hashes[i] = headers[i].GetHash();
    for (size_t i = 0; i < headers.size(); ++i) {
        const CBlockHeader& header = headers[i];
        CBlockIndex& index = ancestry[i];
        index.nVersion = header.nVersion;
        index.hashMerkleRoot = header.hashMerkleRoot;
        index.nTime = header.nTime;
        index.nBits = header.nBits;
        index.nNonce = header.nNonce;
        index.nHeight = static_cast<int>(i);
        index.pprev = i ? &ancestry[i - 1] : nullptr;
        index.phashBlock = &hashes[i];
        index.nChainWork = (i ? ancestry[i - 1].nChainWork : arith_uint256{0}) + GetBlockProof(index);
    }
    if (ancestry.back().nChainWork != audited->chainwork) return std::nullopt;

    const int64_t sha_parent_mtp = ancestry[ancestry.size() - 2].GetMedianTimePast();
    if (sha_parent_mtp < 0 ||
        sha_parent_mtp > std::numeric_limits<uint32_t>::max() ||
        policy.validation_time_seconds > std::numeric_limits<uint32_t>::max()) {
        return std::nullopt;
    }
    std::vector<uint32_t> rx_times;
    rx_times.reserve(rx_headers.size());
    for (const RXHeader& rx : rx_headers) rx_times.push_back(rx.time);
    if (!CheckRXTimestampCandidatePrototype(rx_times,
            static_cast<uint32_t>(sha_parent_mtp),
            static_cast<uint32_t>(policy.validation_time_seconds),
            *policy.rx_timestamp_policy)) return std::nullopt;

    const RXContextualValidation context{
        ancestry.back(), policy.script_flags, policy.locktime_flags,
        policy.max_rx_blocks, policy.max_combined_tx_weight,
        policy.sha_segwit_active, policy.validation_time_seconds};
    // No CBlockIndex escapes: the returned transition owns only values.
    return VerifyDNASettlementCandidatePrototype(sha_block, rx_headers, rx_bodies,
        *expected_rx_targets, sha_block.nBits, verifier, sha_parent_coins, consensus, context);
}

} // namespace dna
