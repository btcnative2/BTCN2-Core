// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_prevalidation.h>

#include <dna/rx_body.h>
#include <consensus/merkle.h>
#include <crypto/common.h>
#include <hash.h>

#include <randomx.h>

#include <algorithm>
#include <array>
#include <string_view>

namespace dna {
namespace {
constexpr std::string_view SEED_DOMAIN{"BTCN2/RX/TXSEED/V1"};
constexpr std::string_view PROOF_DOMAIN{"BTCN2/RX/TXPROOF/V1"};
constexpr std::string_view PROOF_DOMAIN_V2{"BTCN2/RX/TXPROOF/V2"};
constexpr std::array<unsigned char, 8> MARKER{'B', 'T', 'C', 'N', '2', 'R', 'X', 'P'};
constexpr size_t PAYLOAD_V1_SIZE{8 + 1 + 32 + 8};
constexpr size_t PAYLOAD_V2_SIZE{PAYLOAD_V1_SIZE + 32};

uint256 PrevalidationSeed(const uint256& sha_parent)
{
    std::vector<uint8_t> bytes(SEED_DOMAIN.begin(), SEED_DOMAIN.end());
    bytes.push_back(0);
    bytes.insert(bytes.end(), sha_parent.begin(), sha_parent.end());
    return Hash(bytes);
}

bool IsMarkerLike(const CScript& script)
{
    if (script.empty() || script.front() != OP_RETURN) return false;
    auto it = script.begin();
    opcodetype op;
    std::vector<unsigned char> push;
    if (!script.GetOp(it, op) || op != OP_RETURN) return false;
    while (it != script.end()) {
        if (!script.GetOp(it, op, push)) return false;
        if (std::search(push.begin(), push.end(), MARKER.begin(), MARKER.end()) != push.end()) return true;
    }
    return false;
}

std::optional<RXTxPrevalidationProof> DecodeScript(const CScript& script, const uint256& parent)
{
    if (script.empty() || script.front() != OP_RETURN) return std::nullopt;
    auto it = script.begin();
    opcodetype op;
    std::vector<unsigned char> bytes;
    if (!script.GetOp(it, op) || op != OP_RETURN || !script.GetOp(it, op, bytes) ||
        it != script.end() ||
        !((bytes.size() == PAYLOAD_V1_SIZE && bytes[8] == 1) ||
          (bytes.size() == PAYLOAD_V2_SIZE && bytes[8] == 2)) ||
        !std::equal(MARKER.begin(), MARKER.end(), bytes.begin())) return std::nullopt;

    RXTxPrevalidationProof proof;
    proof.version = bytes[8];
    proof.sha_parent = parent;
    std::copy_n(bytes.begin() + 9, 32, proof.target_be.begin());
    proof.nonce = ReadLE64(bytes.data() + 41);
    if (proof.version == 2) std::copy_n(bytes.begin() + 49, 32, proof.job_id.begin());
    return proof;
}
} // namespace

std::optional<uint256> RXPrevalidatedTransactionRoot(std::span<const CTransactionRef> transactions)
{
    return ComputeRXBodyRoot(transactions);
}

std::optional<uint256> RXPrevalidationMiningJobId(const CBlock& block)
{
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase()) return std::nullopt;
    const auto root = RXPrevalidatedTransactionRoot(
        {block.vtx.data() + 1, block.vtx.size() - 1});
    if (!root) return std::nullopt;
    std::vector<CTxOut> outputs;
    bool has_spendable{false};
    for (const auto& out : block.vtx[0]->vout) {
        if (IsMarkerLike(out.scriptPubKey)) continue;
        outputs.push_back(out);
        if (!out.scriptPubKey.IsUnspendable() && out.nValue > 0) has_spendable = true;
    }
    if (!has_spendable) return std::nullopt;
    HashWriter writer;
    writer << std::string{"BTCN2/RX/JOB/V2"} << block.hashPrevBlock
           << block.nVersion << block.nBits << *root << outputs;
    return writer.GetHash();
}

bool SplitRXMiningCoinbasePrototype(CBlock& block, const CScript& rx_payout,
                                    uint16_t rx_share_bps)
{
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase() ||
        rx_payout.empty() || rx_payout.IsUnspendable() ||
        rx_share_bps == 0 || rx_share_bps >= 10000) return false;
    CMutableTransaction coinbase{*block.vtx[0]};
    if (coinbase.vout.empty() || coinbase.vout[0].nValue <= 0 ||
        coinbase.vout[0].scriptPubKey.IsUnspendable()) return false;
    for (size_t i = 1; i < coinbase.vout.size(); ++i) {
        if (!coinbase.vout[i].scriptPubKey.IsUnspendable()) return false;
    }
    const CAmount total{coinbase.vout[0].nValue};
    const CAmount rx_amount{(total / 10000) * rx_share_bps +
                            ((total % 10000) * rx_share_bps) / 10000};
    if (rx_amount <= 0 || rx_amount >= total) return false;
    coinbase.vout[0].nValue = total - rx_amount;
    coinbase.vout.emplace_back(rx_amount, rx_payout);
    block.vtx[0] = MakeTransactionRef(std::move(coinbase));
    return true;
}

std::vector<uint8_t> RXTxPrevalidationInput(const RXTxPrevalidationProof& proof)
{
    const std::string_view domain{proof.version == 2 ? PROOF_DOMAIN_V2 : PROOF_DOMAIN};
    std::vector<uint8_t> bytes(domain.begin(), domain.end());
    bytes.push_back(0);
    std::array<uint8_t, 8> integer{};
    WriteLE32(integer.data(), proof.version);
    bytes.insert(bytes.end(), integer.begin(), integer.begin() + 4);
    bytes.insert(bytes.end(), proof.sha_parent.begin(), proof.sha_parent.end());
    bytes.insert(bytes.end(), proof.transaction_root.begin(), proof.transaction_root.end());
    if (proof.version == 2) bytes.insert(bytes.end(), proof.job_id.begin(), proof.job_id.end());
    bytes.insert(bytes.end(), proof.target_be.begin(), proof.target_be.end());
    WriteLE64(integer.data(), proof.nonce);
    bytes.insert(bytes.end(), integer.begin(), integer.end());
    return bytes;
}

CScript BuildRXTxPrevalidationScript(const RXTxPrevalidationProof& proof)
{
    std::vector<unsigned char> payload(MARKER.begin(), MARKER.end());
    payload.push_back(static_cast<unsigned char>(proof.version));
    payload.insert(payload.end(), proof.target_be.begin(), proof.target_be.end());
    std::array<uint8_t, 8> nonce{};
    WriteLE64(nonce.data(), proof.nonce);
    payload.insert(payload.end(), nonce.begin(), nonce.end());
    if (proof.version == 2) payload.insert(payload.end(), proof.job_id.begin(), proof.job_id.end());
    return CScript{} << OP_RETURN << payload;
}

std::optional<RXTxPrevalidationProof> ReadRXTxPrevalidationProof(const CBlock& block)
{
    if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase()) return std::nullopt;
    std::optional<RXTxPrevalidationProof> found;
    for (const auto& output : block.vtx[0]->vout) {
        if (!IsMarkerLike(output.scriptPubKey)) continue;
        if (found || output.nValue != 0) return std::nullopt;
        found = DecodeScript(output.scriptPubKey, block.hashPrevBlock);
        if (!found) return std::nullopt;
    }
    if (!found) return std::nullopt;
    const auto root = RXPrevalidatedTransactionRoot(
        {block.vtx.data() + 1, block.vtx.size() - 1});
    if (!root) return std::nullopt;
    found->transaction_root = *root;
    return found;
}

bool CheckRXTxPrevalidationCommitment(const CBlock& block,
                                     const RXTxPrevalidationProof& proof)
{
    bool mutated{false};
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated) return false;
    const auto decoded = ReadRXTxPrevalidationProof(block);
    if (!decoded || (decoded->version == 2 &&
        RXPrevalidationMiningJobId(block) != std::optional<uint256>{decoded->job_id})) return false;
    return decoded->version == proof.version &&
           decoded->sha_parent == proof.sha_parent &&
           decoded->transaction_root == proof.transaction_root &&
           decoded->target_be == proof.target_be && decoded->nonce == proof.nonce &&
           decoded->job_id == proof.job_id;
}

bool RXPrevalidationProofMatchesCandidate(const RXTxPrevalidationProof& proof,
                                          const uint256& sha_parent,
                                          std::span<const CTransactionRef> transactions,
                                          const RXTarget& expected_target,
                                          std::optional<uint256> expected_job_id)
{
    if ((proof.version != 1 && proof.version != 2) ||
        (proof.version == 2 && (!expected_job_id || *expected_job_id != proof.job_id)) ||
        (proof.version == 1 && expected_job_id) || proof.sha_parent != sha_parent ||
        proof.target_be != expected_target) return false;
    const auto root = RXPrevalidatedTransactionRoot(transactions);
    return root && *root == proof.transaction_root;
}

RXTxPrevalidationVerifier::RXTxPrevalidationVerifier(const uint256& sha_parent)
    : m_anchor{sha_parent}
{
    m_cache = randomx_alloc_cache(RANDOMX_FLAG_DEFAULT);
    if (!m_cache) return;
    const auto seed = PrevalidationSeed(m_anchor);
    randomx_init_cache(m_cache, seed.data(), seed.size());
    m_vm = randomx_create_vm(RANDOMX_FLAG_DEFAULT, m_cache, nullptr);
}

RXTxPrevalidationVerifier::~RXTxPrevalidationVerifier()
{
    if (m_vm) randomx_destroy_vm(m_vm);
    if (m_cache) randomx_release_cache(m_cache);
}

bool RXTxPrevalidationVerifier::Calculate(const RXTxPrevalidationProof& proof,
                                         RXTarget& digest_be)
{
    if (!Ready() || (proof.version != 1 && proof.version != 2) ||
        proof.sha_parent != m_anchor) return false;
    const auto input = RXTxPrevalidationInput(proof);
    randomx_calculate_hash(m_vm, input.data(), input.size(), digest_be.data());
    return true;
}

bool RXTxPrevalidationVerifier::Verify(const RXTxPrevalidationProof& proof,
                                      std::span<const CTransactionRef> transactions,
                                      const RXTarget& expected_target)
{
    const auto root = RXPrevalidatedTransactionRoot(transactions);
    if (!root || *root != proof.transaction_root) return false;
    RXTarget digest{};
    return Calculate(proof, digest) &&
           CheckRXDigestTarget(digest, proof.target_be, expected_target);
}

} // namespace dna
