// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_same_attempt.h>

#include <hash.h>
#include <streams.h>

#include <randomx.h>

#include <cstddef>
#include <string_view>
#include <vector>

namespace dna {
namespace {
constexpr std::string_view SEED_DOMAIN{"BTCN2/RX/SEED/V3"};
constexpr std::string_view INPUT_DOMAIN{"BTCN2/RX/SAME-ATTEMPT/V3"};

uint256 SameAttemptSeed(const uint256& parent)
{
    std::vector<uint8_t> input(SEED_DOMAIN.begin(), SEED_DOMAIN.end());
    input.push_back(0);
    input.insert(input.end(), parent.begin(), parent.end());
    return Hash(input);
}
} // namespace

RXSameAttemptVerifier::RXSameAttemptVerifier(const uint256& sha_parent) : m_parent{sha_parent}
{
    m_cache = randomx_alloc_cache(RANDOMX_FLAG_DEFAULT);
    if (!m_cache) return;
    const uint256 seed{SameAttemptSeed(m_parent)};
    randomx_init_cache(m_cache, seed.data(), seed.size());
    m_vm = randomx_create_vm(RANDOMX_FLAG_DEFAULT, m_cache, nullptr);
}

RXSameAttemptVerifier::~RXSameAttemptVerifier()
{
    if (m_vm) randomx_destroy_vm(m_vm);
    if (m_cache) randomx_release_cache(m_cache);
}

bool RXSameAttemptVerifier::Calculate(const CBlockHeader& header, RXTarget& digest_be)
{
    if (!Ready() || header.hashPrevBlock != m_parent) return false;

    DataStream stream{};
    stream << header;
    if (stream.size() != 80) return false;

    std::vector<uint8_t> input(INPUT_DOMAIN.begin(), INPUT_DOMAIN.end());
    input.push_back(0);
    for (std::byte value : stream) {
        input.push_back(std::to_integer<uint8_t>(value));
    }
    randomx_calculate_hash(m_vm, input.data(), input.size(), digest_be.data());
    return true;
}

bool RXSameAttemptVerifier::Verify(const CBlockHeader& header, const RXTarget& expected_target)
{
    RXTarget digest{};
    return Calculate(header, digest) && CheckRXDigestTarget(digest, expected_target, expected_target);
}

std::optional<RXTarget> RXSameAttemptRegtestTarget()
{
    return RXDifficultyOneTarget(/*reference_hashrate=*/1);
}
} // namespace dna
