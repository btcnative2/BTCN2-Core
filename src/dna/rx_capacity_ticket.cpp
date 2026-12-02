// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_capacity_ticket.h>

#include <consensus/merkle.h>
#include <crypto/common.h>
#include <hash.h>

#include <randomx.h>

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace dna {
namespace {
constexpr std::string_view SEED_DOMAIN{"BTCN2/RX/CAPACITY/SEED/V1"};
constexpr std::string_view INPUT_DOMAIN{"BTCN2/RX/CAPACITY/TICKET/V1"};
constexpr std::array<uint8_t, 8> MARKER{'B', 'T', 'C', 'N', '2', 'R', 'C', 'T'};
constexpr uint8_t VERSION{1};
constexpr size_t PAYLOAD_SIZE{MARKER.size() + 1 + sizeof(uint64_t)};

uint256 CapacitySeed(const uint256& parent)
{
    std::vector<uint8_t> bytes(SEED_DOMAIN.begin(), SEED_DOMAIN.end());
    bytes.push_back(0);
    bytes.insert(bytes.end(), parent.begin(), parent.end());
    return Hash(bytes);
}

// Detect duplicate or malformed capacity markers even when they use a
// noncanonical push, rather than permitting them as extra ticket outputs.
bool HasCapacityMarker(const CScript& script)
{
    if (script.empty() || script.front() != OP_RETURN) return false;
    auto it = script.begin();
    opcodetype op;
    std::vector<unsigned char> data;
    if (!script.GetOp(it, op) || op != OP_RETURN) return false;
    while (it != script.end()) {
        if (!script.GetOp(it, op, data)) return false;
        if (std::search(data.begin(), data.end(), MARKER.begin(), MARKER.end()) != data.end()) return true;
    }
    return false;
}

std::optional<RXCapacityTicket> Decode(const CScript& script)
{
    if (script.empty() || script.front() != OP_RETURN) return std::nullopt;
    auto it = script.begin();
    opcodetype op;
    std::vector<unsigned char> bytes;
    if (!script.GetOp(it, op) || op != OP_RETURN ||
        !script.GetOp(it, op, bytes) || it != script.end() ||
        bytes.size() != PAYLOAD_SIZE || bytes[MARKER.size()] != VERSION ||
        !std::equal(MARKER.begin(), MARKER.end(), bytes.begin())) return std::nullopt;
    return RXCapacityTicket{ReadLE64(bytes.data() + MARKER.size() + 1)};
}
} // namespace

CScript BuildRXCapacityTicketScript(const RXCapacityTicket& ticket)
{
    std::vector<unsigned char> bytes(MARKER.begin(), MARKER.end());
    bytes.push_back(VERSION);
    std::array<uint8_t, 8> nonce{};
    WriteLE64(nonce.data(), ticket.nonce);
    bytes.insert(bytes.end(), nonce.begin(), nonce.end());
    return CScript{} << OP_RETURN << bytes;
}

std::optional<RXCapacityTicket> ReadRXCapacityTicket(const CBlock& block)
{
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase() ||
        block.vtx[0]->vout.empty()) return std::nullopt;
    const auto& outputs{block.vtx[0]->vout};
    if (outputs.back().nValue != 0) return std::nullopt;
    const auto ticket{Decode(outputs.back().scriptPubKey)};
    if (!ticket) return std::nullopt;
    for (size_t i{0}; i + 1 < outputs.size(); ++i) {
        if (HasCapacityMarker(outputs[i].scriptPubKey)) return std::nullopt;
    }
    return ticket;
}

std::optional<uint256> RXCapacityJobId(const CBlock& block)
{
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase()) return std::nullopt;
    CMutableTransaction coinbase{*block.vtx[0]};
    if (!coinbase.vout.empty() && HasCapacityMarker(coinbase.vout.back().scriptPubKey)) {
        if (!ReadRXCapacityTicket(block)) return std::nullopt;
        coinbase.vout.pop_back();
    }
    if (coinbase.vout.empty()) return std::nullopt;

    HashWriter writer;
    writer << std::string{"BTCN2/RX/CAPACITY/JOB/V1"}
           << block.hashPrevBlock << block.nVersion << block.nBits
           << (block.nTime & ~(CAPACITY_TIME_SLOTS - 1))
           << uint64_t{block.vtx.size()} << TX_WITH_WITNESS(coinbase);
    for (size_t i{1}; i < block.vtx.size(); ++i) {
        if (!block.vtx[i]) return std::nullopt;
        writer << TX_WITH_WITNESS(*block.vtx[i]);
    }
    return writer.GetHash();
}

RXCapacityVerifier::RXCapacityVerifier(const uint256& parent) : m_parent{parent}
{
    m_cache = randomx_alloc_cache(RANDOMX_FLAG_DEFAULT);
    if (!m_cache) return;
    const uint256 seed{CapacitySeed(parent)};
    randomx_init_cache(m_cache, seed.data(), seed.size());
    m_vm = randomx_create_vm(RANDOMX_FLAG_DEFAULT, m_cache, nullptr);
}

RXCapacityVerifier::~RXCapacityVerifier()
{
    if (m_vm) randomx_destroy_vm(m_vm);
    if (m_cache) randomx_release_cache(m_cache);
}

bool RXCapacityVerifier::Calculate(const uint256& job_id, uint64_t ticket_nonce, RXTarget& digest_be)
{
    if (!Ready()) return false;
    std::vector<uint8_t> bytes(INPUT_DOMAIN.begin(), INPUT_DOMAIN.end());
    bytes.push_back(0);
    bytes.insert(bytes.end(), m_parent.begin(), m_parent.end());
    bytes.insert(bytes.end(), job_id.begin(), job_id.end());
    std::array<uint8_t, 8> nonce{};
    WriteLE64(nonce.data(), ticket_nonce);
    bytes.insert(bytes.end(), nonce.begin(), nonce.end());
    randomx_calculate_hash(m_vm, bytes.data(), bytes.size(), digest_be.data());
    return true;
}

bool RXCapacityVerifier::Verify(const uint256& job_id, uint64_t ticket_nonce, const RXTarget& target)
{
    RXTarget digest{};
    return Calculate(job_id, ticket_nonce, digest) && CheckRXDigestTarget(digest, target, target);
}

std::optional<RXTarget> RXCapacityRegtestTarget()
{
    return RXDifficultyOneTarget(/*reference_hashrate=*/1);
}

bool CheckRXCapacityBlock(const CBlock& block)
{
    bool mutated{false};
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated) return false;
    const auto ticket{ReadRXCapacityTicket(block)};
    const auto job{RXCapacityJobId(block)};
    const auto target{RXCapacityRegtestTarget()};
    if (!ticket || !job || !target) return false;
    RXCapacityVerifier verifier{block.hashPrevBlock};
    return verifier.Verify(*job, ticket->nonce, *target);
}
} // namespace dna
