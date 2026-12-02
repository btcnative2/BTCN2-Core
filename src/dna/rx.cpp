// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx.h>

#include <arith_uint256.h>
#include <consensus/merkle.h>
#include <crypto/common.h>
#include <hash.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>

namespace dna {
namespace {

constexpr std::string_view BLOCK_DOMAIN{"BTCN2/RX/BLOCK/V1"};
constexpr std::string_view PROOF_DOMAIN{"BTCN2/RX/POW/V1"};
constexpr std::string_view SEED_DOMAIN{"BTCN2/RX/SEED/V1"};
constexpr std::string_view PREFIX_DOMAIN{"BTCN2/RX/PREFIX/V1"};

void Append32(std::vector<uint8_t>& dst, uint32_t value)
{
    std::array<uint8_t, 4> bytes{};
    WriteLE32(bytes.data(), value);
    dst.insert(dst.end(), bytes.begin(), bytes.end());
}

void Append64(std::vector<uint8_t>& dst, uint64_t value)
{
    std::array<uint8_t, 8> bytes{};
    WriteLE64(bytes.data(), value);
    dst.insert(dst.end(), bytes.begin(), bytes.end());
}

void AppendHash(std::vector<uint8_t>& dst, const uint256& value)
{
    dst.insert(dst.end(), value.begin(), value.end());
}

std::vector<uint8_t> DomainBytes(std::string_view domain)
{
    std::vector<uint8_t> result(domain.begin(), domain.end());
    result.push_back(0); // Explicit separator, not an implicit C string terminator.
    return result;
}

uint256 DomainHash(std::string_view domain, std::span<const uint8_t> payload)
{
    auto input = DomainBytes(domain);
    input.insert(input.end(), payload.begin(), payload.end());
    return Hash(input);
}

RXTarget ArithToBigEndianTarget(const arith_uint256& value)
{
    const uint256 blob = ArithToUint256(value);
    RXTarget target{};
    std::reverse_copy(blob.begin(), blob.end(), target.begin());
    return target;
}

arith_uint256 BigEndianTargetToArith(const RXTarget& target)
{
    std::array<uint8_t, 32> little_endian{};
    std::reverse_copy(target.begin(), target.end(), little_endian.begin());
    return UintToArith256(uint256{little_endian});
}

uint256 ReadHash(std::span<const uint8_t> input, size_t offset)
{
    return uint256{input.subspan(offset, 32)};
}

bool NonzeroTarget(const RXTarget& target)
{
    return std::any_of(target.begin(), target.end(), [](uint8_t b) { return b != 0; });
}

bool ValidRXWindowConfig(const RXWindowRetargetConfig& config)
{
    return config.spacing_seconds >= 1 && config.spacing_seconds <= 3600 &&
           config.window_blocks >= 2 && config.window_blocks <= 2016 &&
           config.adjustment_factor >= 2 && config.adjustment_factor <= 16;
}

} // namespace

std::vector<uint8_t> EncodeRXHeader(const RXHeader& header)
{
    std::vector<uint8_t> bytes;
    bytes.reserve(RX_HEADER_V1_SIZE);
    Append32(bytes, header.version);
    AppendHash(bytes, header.prev_rx);
    AppendHash(bytes, header.sha_anchor);
    Append64(bytes, header.sequence);
    AppendHash(bytes, header.tx_merkle_root);
    Append32(bytes, header.time);
    bytes.insert(bytes.end(), header.target_be.begin(), header.target_be.end());
    AppendHash(bytes, header.seed_id);
    Append64(bytes, header.nonce);
    return bytes;
}

std::optional<RXHeader> DecodeRXHeader(std::span<const uint8_t> bytes)
{
    if (bytes.size() != RX_HEADER_V1_SIZE) return std::nullopt;
    RXHeader header;
    header.version = ReadLE32(bytes.data());
    if (header.version != 1) return std::nullopt;
    header.prev_rx = ReadHash(bytes, 4);
    header.sha_anchor = ReadHash(bytes, 36);
    header.sequence = ReadLE64(bytes.data() + 68);
    header.tx_merkle_root = ReadHash(bytes, 76);
    header.time = ReadLE32(bytes.data() + 108);
    std::copy_n(bytes.begin() + 112, 32, header.target_be.begin());
    header.seed_id = ReadHash(bytes, 144);
    header.nonce = ReadLE64(bytes.data() + 176);
    return header;
}

uint256 RXBlockId(const RXHeader& header)
{
    const auto bytes = EncodeRXHeader(header);
    return DomainHash(BLOCK_DOMAIN, bytes);
}

std::vector<uint8_t> RXProofInput(const RXHeader& header)
{
    auto result = DomainBytes(PROOF_DOMAIN);
    const auto bytes = EncodeRXHeader(header);
    result.insert(result.end(), bytes.begin(), bytes.end());
    return result;
}

uint256 RXPrototypeSeed(const uint256& sha_anchor)
{
    return DomainHash(SEED_DOMAIN, {sha_anchor.data(), sha_anchor.size()});
}

std::optional<RXTarget> RXDifficultyOneTarget(uint64_t reference_hashrate)
{
    if (reference_hashrate == 0 || reference_hashrate > std::numeric_limits<uint64_t>::max() / 30) {
        return std::nullopt;
    }
    const arith_uint256 maximum = ~arith_uint256{0};
    const arith_uint256 divisor{reference_hashrate * 30};
    const arith_uint256 target = maximum / divisor;
    if (target == 0) return std::nullopt;
    return ArithToBigEndianTarget(target);
}

std::optional<RXTarget> CalculateRXWindowTargetPrototype(
    const RXTarget& previous_target, const RXTarget& pow_limit,
    std::span<const uint32_t> timestamps, const RXWindowRetargetConfig& config)
{
    // Deliberate bounded inputs: the 64-bit remainder product and all
    // intermediate integer timespans fit without overflow.
    if (!ValidRXWindowConfig(config) ||
        timestamps.size() != static_cast<size_t>(config.window_blocks) + 1) {
        return std::nullopt;
    }

    const arith_uint256 old_target = BigEndianTargetToArith(previous_target);
    const arith_uint256 maximum = BigEndianTargetToArith(pow_limit);
    if (old_target == 0 || maximum == 0 || old_target > maximum) return std::nullopt;

    for (size_t i = 1; i < timestamps.size(); ++i) {
        if (timestamps[i] < timestamps[i - 1]) return std::nullopt;
    }
    if (timestamps.back() == timestamps.front()) return std::nullopt;

    const uint32_t expected = config.spacing_seconds * config.window_blocks;
    const uint32_t elapsed = timestamps.back() - timestamps.front();
    const uint32_t bounded = std::clamp(elapsed,
        std::max(uint32_t{1}, expected / config.adjustment_factor),
        expected * config.adjustment_factor);

    // 256-bit multiplication can silently wrap. First divide, then multiply
    // only when the quotient fits; fractional part uses bounded 64-bit maths.
    const arith_uint256 quotient = old_target / arith_uint256{expected};
    if (quotient > maximum / arith_uint256{bounded}) return pow_limit;
    arith_uint256 next = quotient * bounded;
    const arith_uint256 remainder = old_target - quotient * expected;
    const uint64_t fractional = (remainder.GetLow64() * bounded) / expected;
    if (arith_uint256{fractional} > maximum ||
        next > maximum - arith_uint256{fractional}) return pow_limit;
    next += arith_uint256{fractional};
    if (next == 0) next = arith_uint256{1};
    return ArithToBigEndianTarget(next);
}

std::optional<std::vector<RXTarget>> BuildRXWindowTargetSchedulePrototype(
    std::span<const RXHeader> headers, const RXTarget& initial_target,
    const RXTarget& pow_limit, const RXWindowRetargetConfig& config)
{
    if (!ValidRXWindowConfig(config) || !NonzeroTarget(initial_target) ||
        !NonzeroTarget(pow_limit) || initial_target > pow_limit) return std::nullopt;

    std::vector<RXTarget> targets;
    targets.reserve(headers.size());
    RXTarget current_target = initial_target;
    std::vector<uint32_t> times;
    times.reserve(static_cast<size_t>(config.window_blocks) + 1);

    for (size_t i = 0; i < headers.size(); ++i) {
        const RXHeader* parent = i == 0 ? nullptr : &headers[i - 1];
        if (!CheckRXHeaderLink(headers[i], parent, headers[0].sha_anchor) ||
            (parent && headers[i].time < parent->time)) return std::nullopt;

        // N+1 accepted timestamps contain N elapsed intervals. First adjust
        // the target of candidate i=N+1; all i<=N use the initial target.
        if (i > config.window_blocks) {
            times.clear();
            for (size_t j = i - config.window_blocks - 1; j < i; ++j) {
                times.push_back(headers[j].time);
            }
            const auto next = CalculateRXWindowTargetPrototype(
                current_target, pow_limit, times, config);
            if (!next) return std::nullopt;
            current_target = *next;
        }
        if (headers[i].target_be != current_target) return std::nullopt;
        targets.push_back(current_target);
    }
    return targets;
}

bool CheckRXTimestampCandidatePrototype(std::span<const uint32_t> rx_times,
                                        uint32_t sha_parent_mtp, uint32_t evaluation_time,
                                        const RXTimestampCandidateConfig& config)
{
    // Bound median sorting work, and avoid 32-bit overflow of the future cap.
    if (config.median_window == 0 || config.median_window > 101) return false;
    const uint64_t future_limit = uint64_t{evaluation_time} + config.future_leeway_seconds;
    std::array<uint32_t, 101> previous{};

    for (size_t i = 0; i < rx_times.size(); ++i) {
        const size_t count = std::min(i, config.median_window);
        size_t length{0};
        if (count < config.median_window) previous[length++] = sha_parent_mtp;
        for (size_t j = i - count; j < i; ++j) previous[length++] = rx_times[j];
        std::sort(previous.begin(), previous.begin() + length);
        const uint32_t median = previous[length / 2];
        if (rx_times[i] <= sha_parent_mtp || rx_times[i] <= median ||
            uint64_t{rx_times[i]} > future_limit) return false;
    }
    return true;
}

bool CheckRXDigestTarget(const RXTarget& raw_digest_be, const RXTarget& advertised_target,
                         const RXTarget& expected_target)
{
    return NonzeroTarget(expected_target) && advertised_target == expected_target &&
           raw_digest_be <= expected_target;
}

bool CheckRXHeaderLink(const RXHeader& child, const RXHeader* parent, const uint256& sha_anchor)
{
    if (child.version != 1 || child.sha_anchor != sha_anchor) return false;
    if (child.seed_id != RXPrototypeSeed(sha_anchor)) return false;
    if (!parent) return child.sequence == 0 && child.prev_rx.IsNull();
    if (parent->sha_anchor != sha_anchor || parent->version != 1) return false;
    if (parent->sequence == std::numeric_limits<uint64_t>::max()) return false;
    return child.sequence == parent->sequence + 1 && child.prev_rx == RXBlockId(*parent);
}

std::optional<RXPrefixCommitment> BuildRXPrefixCommitment(const uint256& sha_parent,
                                                         std::span<const RXHeader> headers)
{
    if (headers.size() > std::numeric_limits<uint32_t>::max()) return std::nullopt;
    RXPrefixCommitment commitment;
    commitment.sha_parent = sha_parent;
    commitment.count = static_cast<uint32_t>(headers.size());
    if (headers.empty()) return commitment;
    std::vector<uint256> ids;
    ids.reserve(headers.size());
    for (size_t index = 0; index < headers.size(); ++index) {
        const RXHeader* parent = index == 0 ? nullptr : &headers[index - 1];
        if (!CheckRXHeaderLink(headers[index], parent, sha_parent)) return std::nullopt;
        ids.push_back(RXBlockId(headers[index]));
    }
    bool mutated{false};
    commitment.merkle_root = ComputeMerkleRoot(std::move(ids), &mutated);
    if (mutated) return std::nullopt;
    commitment.tip = RXBlockId(headers.back());
    return commitment;
}

std::vector<uint8_t> EncodeRXPrefixCommitment(const RXPrefixCommitment& commitment)
{
    auto result = DomainBytes(PREFIX_DOMAIN);
    AppendHash(result, commitment.sha_parent);
    Append64(result, commitment.first_sequence);
    Append32(result, commitment.count);
    AppendHash(result, commitment.tip);
    AppendHash(result, commitment.merkle_root);
    return result;
}

uint256 RXPrefixDigest(const RXPrefixCommitment& commitment)
{
    return Hash(EncodeRXPrefixCommitment(commitment));
}

} // namespace dna
