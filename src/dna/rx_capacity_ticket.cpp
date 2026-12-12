// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_capacity_ticket.h>

#include <consensus/merkle.h>
#include <crypto/common.h>
#include <hash.h>

#include <randomx.h>

#include <algorithm>
#include <array>
#include <future>
#include <memory>
#include <stdexcept>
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
        bytes.size() < MARKER.size() + 1 ||
        (bytes[MARKER.size()] < VERSION || bytes[MARKER.size()] > 3) ||
        bytes.size() != PAYLOAD_SIZE + (bytes[MARKER.size()] == 3 ? sizeof(uint32_t) : 0) ||
        !std::equal(MARKER.begin(), MARKER.end(), bytes.begin())) return std::nullopt;
    return RXCapacityTicket{ReadLE64(bytes.data() + MARKER.size() + 1), bytes[MARKER.size()],
        bytes[MARKER.size()] == 3 ? ReadLE32(bytes.data() + PAYLOAD_SIZE) : 0};
}
} // namespace

CScript BuildRXCapacityTicketScript(const RXCapacityTicket& ticket)
{
    std::vector<unsigned char> bytes(MARKER.begin(), MARKER.end());
    bytes.push_back(ticket.version);
    std::array<uint8_t, 8> nonce{};
    WriteLE64(nonce.data(), ticket.nonce);
    bytes.insert(bytes.end(), nonce.begin(), nonce.end());
    if (ticket.version == 3) {
        std::array<uint8_t, 4> time_base{};
        WriteLE32(time_base.data(), ticket.time_base);
        bytes.insert(bytes.end(), time_base.begin(), time_base.end());
    }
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

std::optional<uint256> RXCapacityJobId(const CBlock& block, uint8_t version)
{
    if (version < 1 || version > 3) return std::nullopt;
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase()) return std::nullopt;
    CMutableTransaction coinbase{*block.vtx[0]};
    std::optional<RXCapacityTicket> ticket;
    if (!coinbase.vout.empty() && HasCapacityMarker(coinbase.vout.back().scriptPubKey)) {
        ticket = ReadRXCapacityTicket(block);
        if (!ticket || ticket->version != version) return std::nullopt;
        coinbase.vout.pop_back();
    }
    if (coinbase.vout.empty()) return std::nullopt;

    const uint32_t time_base{version == 3 && ticket ? ticket->time_base : block.nTime};
    if (version == 3 && (block.nTime < time_base || block.nTime - time_base >= CAPACITY_TIME_SLOTS)) return std::nullopt;

    if (version >= 2) {
        // Only the last two bytes of a canonical final ten-byte push may change.
        // The eight-byte prefix, height, payout outputs and witness stay committed.
        auto& script{coinbase.vin[0].scriptSig};
        const CScript& view{script};
        auto it{view.begin()};
        size_t last{0};
        opcodetype opcode;
        std::vector<unsigned char> data;
        while (it != view.end()) {
            last = it - view.begin();
            if (!script.GetOp(it, opcode, data)) return std::nullopt;
        }
        if (script.size() < 11 || last != script.size() - 11 || script[last] != 10) return std::nullopt;
        script[script.size() - 2] = 0;
        script[script.size() - 1] = 0;
    }

    HashWriter writer;
    writer << std::string{version == 1 ? "BTCN2/RX/CAPACITY/JOB/V1" :
                         version == 2 ? "BTCN2/RX/CAPACITY/JOB/V2-LAB" : "BTCN2/RX/CAPACITY/JOB/V3-LAB"}
           << block.hashPrevBlock
           << (version == 1 ? block.nVersion : static_cast<int32_t>(static_cast<uint32_t>(block.nVersion) & ~CAPACITY_V2_VERSION_MASK))
           << block.nBits
           << (version == 1 ? (block.nTime & ~(CAPACITY_TIME_SLOTS - 1)) : time_base)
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
    return CalculateWithVM(m_vm, job_id, ticket_nonce, digest_be);
}

bool RXCapacityVerifier::CalculateWithVM(randomx_vm* vm, const uint256& job_id, uint64_t ticket_nonce, RXTarget& digest_be)
{
    if (!vm) return false;
    std::vector<uint8_t> bytes(INPUT_DOMAIN.begin(), INPUT_DOMAIN.end());
    bytes.push_back(0);
    bytes.insert(bytes.end(), m_parent.begin(), m_parent.end());
    bytes.insert(bytes.end(), job_id.begin(), job_id.end());
    std::array<uint8_t, 8> nonce{};
    WriteLE64(nonce.data(), ticket_nonce);
    bytes.insert(bytes.end(), nonce.begin(), nonce.end());
    randomx_calculate_hash(vm, bytes.data(), bytes.size(), digest_be.data());
    return true;
}

std::optional<uint64_t> RXCapacityVerifier::SearchMiningBatch(const uint256& job_id, uint64_t start, uint64_t count, unsigned threads, const RXTarget& target)
{
    if (!Ready() || !count || count > 32 || threads < 2 || threads > 32) throw std::runtime_error("Invalid parallel RX batch");
    const unsigned workers = static_cast<unsigned>(std::min<uint64_t>(threads, count));
    std::vector<std::future<std::optional<uint64_t>>> tasks;
    tasks.reserve(workers);
    // Each task owns its VM; initialized cache is read-only while tasks run.
    // Complete every nonce in the batch so next_rx_nonce remains exact.
    for (unsigned i = 0; i < workers; ++i) {
        tasks.emplace_back(std::async(std::launch::async, [&, i] {
            std::unique_ptr<randomx_vm, decltype(&randomx_destroy_vm)> vm{randomx_create_vm(RANDOMX_FLAG_DEFAULT, m_cache, nullptr), randomx_destroy_vm};
            if (!vm) throw std::runtime_error("Cannot allocate RX mining VM");
            std::optional<uint64_t> first;
            RXTarget digest{};
            for (uint64_t offset = i; offset < count; offset += workers) {
                const uint64_t nonce = start + offset;
                if (!CalculateWithVM(vm.get(), job_id, nonce, digest)) throw std::runtime_error("RX mining calculation failed");
                if (CheckRXDigestTarget(digest, target, target) && !first) first = nonce;
            }
            return first;
        }));
    }
    std::optional<uint64_t> first;
    for (auto& task : tasks) {
        const auto result = task.get();
        if (result && (!first || *result < *first)) first = result;
    }
    return first;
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

bool CheckRXCapacityVersion(const CBlock& block, const Consensus::Params& params, int height)
{
    const auto ticket{ReadRXCapacityTicket(block)};
    if (!ticket) return false;
    if (params.allow_dna_capacity_v2_lab) return ticket->version >= 1 && ticket->version <= 3;
    return ticket->version == (params.CapacityV3Active(height) ? 3 : 1);
}

bool CheckRXCapacityBlock(const CBlock& block, bool allow_v2)
{
    bool mutated{false};
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated) return false;
    const auto ticket{ReadRXCapacityTicket(block)};
    const auto job{RXCapacityJobId(block, ticket && ticket->version >= 2 && allow_v2 ? ticket->version : 1)};
    const auto target{RXCapacityRegtestTarget()};
    if (!ticket || !job || !target) return false;
    RXCapacityVerifier verifier{block.hashPrevBlock};
    return verifier.Verify(*job, ticket->nonce, *target);
}
} // namespace dna
