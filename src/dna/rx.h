// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_H
#define BITCOIN_DNA_RX_H

#include <uint256.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Experimental wire primitives, not activated on any BTC Native2 network.
// All integers are little endian. Bitcoin uint256 fields use their 32-byte
// internal wire order; RX target and raw RandomX digest are big endian.
namespace dna {

using RXTarget = std::array<uint8_t, 32>;

struct RXHeader {
    uint32_t version{1};
    uint256 prev_rx{};
    uint256 sha_anchor{};
    uint64_t sequence{0}; // Zero-based, local to the SHA anchor.
    uint256 tx_merkle_root{};
    uint32_t time{0};
    RXTarget target_be{};
    uint256 seed_id{};
    uint64_t nonce{0};
};

constexpr size_t RX_HEADER_V1_SIZE{184};

/** Fixed-length, unambiguous byte encoding. No network consensus is enabled. */
std::vector<uint8_t> EncodeRXHeader(const RXHeader& header);
std::optional<RXHeader> DecodeRXHeader(std::span<const uint8_t> bytes);

/** SHA256d of domain || 0x00 || header bytes. This is NOT the RandomX digest. */
uint256 RXBlockId(const RXHeader& header);

/** Canonical RandomX input: a distinct domain || 0x00 || header bytes. */
std::vector<uint8_t> RXProofInput(const RXHeader& header);

/** Prototype seed binding. Later epoch/key selection requires approval. */
uint256 RXPrototypeSeed(const uint256& sha_anchor);

/**
 * Proposed D=1 scale: floor((2^256 - 1) / (30 * H_ref)), as BE bytes.
 * H_ref is a positive measured RandomX hash rate in hashes/second.
 */
std::optional<RXTarget> RXDifficultyOneTarget(uint64_t reference_hashrate);

/**
 * EXPERIMENT ONLY: simple trailing-window RX retarget candidate (D-07 OPEN).
 * The caller supplies window_blocks+1 consecutive RX timestamps, oldest to
 * newest, including history across SHA anchors if applicable. The candidate
 * uses floor(previous_target * clamp(elapsed, expected/factor,
 * expected*factor) / expected), saturated at pow_limit and at least 1.
 * All arithmetic is exact integer arithmetic; no network uses this API.
 * This deliberately does not settle timestamp, anchor-boundary or fork-choice
 * rules. Missing/invalid history fails closed instead of silently resetting.
 */
struct RXWindowRetargetConfig {
    uint32_t spacing_seconds{30};
    uint32_t window_blocks{120};
    uint32_t adjustment_factor{4};
};

std::optional<RXTarget> CalculateRXWindowTargetPrototype(
    const RXTarget& previous_target, const RXTarget& pow_limit,
    std::span<const uint32_t> timestamps,
    const RXWindowRetargetConfig& config = {});

/**
 * D-07 OPEN: derive targets for an isolated linked RX prefix under one SHA
 * anchor. Initial target applies to the first window_blocks+1 headers, then
 * each next header is retargeted from the preceding window_blocks intervals.
 * Rejects advertised targets inconsistent with this candidate rule; it does
 * NOT check RandomX PoW, SHA cross-anchor history, or timestamp policy.
 */
std::optional<std::vector<RXTarget>> BuildRXWindowTargetSchedulePrototype(
    std::span<const RXHeader> headers, const RXTarget& initial_target,
    const RXTarget& pow_limit, const RXWindowRetargetConfig& config = {});

/**
 * EXPERIMENT ONLY (D-07/D-08 OPEN): explore an RX median-time-past and future
 * time rule without reading the node clock. The caller explicitly supplies the
 * authenticated SHA parent's median-time-past and the evaluation time.
 * The first RX timestamp must exceed SHA MTP; later timestamps must exceed
 * the median of up to median_window preceding RX timestamps, filling the
 * initial history with SHA MTP. Every timestamp must be <= evaluation_time +
 * future_leeway_seconds. This candidate permits some backward timestamps,
 * unlike BuildRXWindowTargetSchedulePrototype, and is NOT a consensus rule.
 */
struct RXTimestampCandidateConfig {
    size_t median_window{11};
    uint32_t future_leeway_seconds{7200};
};

bool CheckRXTimestampCandidatePrototype(std::span<const uint32_t> rx_times,
                                       uint32_t sha_parent_mtp, uint32_t evaluation_time,
                                       const RXTimestampCandidateConfig& config = {});

/** Only compares a previously computed 32-byte RandomX digest with target. */
bool CheckRXDigestTarget(const RXTarget& raw_digest_be, const RXTarget& advertised_target,
                         const RXTarget& expected_target);

/** Checks linkage and anchor, but not PoW, transactions, or UTXO state. */
bool CheckRXHeaderLink(const RXHeader& child, const RXHeader* parent, const uint256& sha_anchor);

struct RXPrefixCommitment {
    uint256 sha_parent{};
    uint64_t first_sequence{0};
    uint32_t count{0};
    uint256 tip{};
    uint256 merkle_root{};
};

/** Header-only commitment. Callers must validate RX PoW and transaction bodies. */
std::optional<RXPrefixCommitment> BuildRXPrefixCommitment(const uint256& sha_parent,
                                                         std::span<const RXHeader> headers);
std::vector<uint8_t> EncodeRXPrefixCommitment(const RXPrefixCommitment& commitment);
uint256 RXPrefixDigest(const RXPrefixCommitment& commitment);

} // namespace dna

#endif // BITCOIN_DNA_RX_H
