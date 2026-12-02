// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/sha_checkpoint.h>

#include <chain.h>
#include <consensus/merkle.h>
#include <consensus/tx_verify.h>
#include <consensus/validation.h>
#include <hash.h>
#include <pow.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace dna {
namespace {

constexpr std::array<unsigned char, 8> CHECKPOINT_MARKER{'B','T','C','N','2','D','N','A'};
constexpr unsigned char CHECKPOINT_VERSION{1};

// Recognize the reserved marker in any OP_RETURN push, including a later
// push or an embedded marker. Otherwise an additional noncanonical DNA
// commitment could bypass the exactly-one-checkpoint rule.
bool IsCheckpointLike(const CScript& script)
{
    if (script.empty() || script.front() != OP_RETURN) return false;
    auto it = script.begin();
    opcodetype opcode;
    std::vector<unsigned char> push;
    if (!script.GetOp(it, opcode) || opcode != OP_RETURN) return false;
    while (it != script.end()) {
        if (!script.GetOp(it, opcode, push)) return false;
        if (std::search(push.begin(), push.end(), CHECKPOINT_MARKER.begin(),
                        CHECKPOINT_MARKER.end()) != push.end()) return true;
    }
    return false;
}

} // namespace

CScript BuildSHACheckpointScriptPrototype(const RXPrefixCommitment& prefix)
{
    std::vector<unsigned char> payload(CHECKPOINT_MARKER.begin(), CHECKPOINT_MARKER.end());
    payload.push_back(CHECKPOINT_VERSION);
    const uint256 digest = RXPrefixDigest(prefix);
    payload.insert(payload.end(), digest.begin(), digest.end());
    return CScript{} << OP_RETURN << payload;
}

bool CheckSHACheckpointMerklePrototype(const CBlock& block, const RXPrefixCommitment& prefix)
{
    if (block.hashPrevBlock != prefix.sha_parent || block.vtx.empty() ||
        !block.vtx[0] || !block.vtx[0]->IsCoinBase()) return false;
    for (size_t i = 1; i < block.vtx.size(); ++i) {
        if (!block.vtx[i] || block.vtx[i]->IsCoinBase()) return false;
    }
    bool mutated{false};
    if (BlockMerkleRoot(block, &mutated) != block.hashMerkleRoot || mutated) return false;

    const CScript expected = BuildSHACheckpointScriptPrototype(prefix);
    size_t matches{0};
    for (const CTxOut& output : block.vtx[0]->vout) {
        if (!IsCheckpointLike(output.scriptPubKey)) continue;
        if (output.nValue != 0 || output.scriptPubKey != expected) return false;
        if (++matches != 1) return false;
    }
    return matches == 1;
}

bool VerifySHAProofCheckpointPrototype(const CBlock& block, const RXPrefixCommitment& prefix,
                                       uint32_t expected_bits, const Consensus::Params& consensus)
{
    return block.nBits == expected_bits &&
           CheckSHACheckpointMerklePrototype(block, prefix) &&
           CheckProofOfWork(block.GetHash(), block.nBits, consensus);
}

bool CheckSHAWitnessCommitmentPrototype(const CBlock& block, bool segwit_active)
{
    if (block.vtx.empty() || !block.vtx[0] || block.vtx[0]->vin.empty()) return false;

    if (segwit_active) {
        const int commitment_index = GetWitnessCommitmentIndex(block);
        if (commitment_index != NO_WITNESS_COMMITMENT) {
            const auto& witness_stack = block.vtx[0]->vin[0].scriptWitness.stack;
            if (witness_stack.size() != 1 || witness_stack[0].size() != 32) return false;

            uint256 commitment_hash = BlockWitnessMerkleRoot(block);
            CHash256().Write(commitment_hash).Write(witness_stack[0]).Finalize(commitment_hash);
            const CScript& commitment_script = block.vtx[0]->vout[commitment_index].scriptPubKey;
            return std::memcmp(commitment_hash.begin(), &commitment_script[6], 32) == 0;
        }
    }

    // No witness data may be present when SegWit is inactive, or when an
    // active block does not carry a witness commitment.
    for (const auto& tx : block.vtx) {
        if (!tx || tx->HasWitness()) return false;
    }
    return true;
}

bool CheckSHAContextualPrototype(const CBlock& block,
                                 const CBlockIndex& sha_parent,
                                 int64_t validation_time_seconds,
                                 const Consensus::Params& consensus)
{
    if (sha_parent.nHeight < 0 || sha_parent.nHeight == std::numeric_limits<int>::max() ||
        validation_time_seconds < 0 || block.vtx.empty() || !block.vtx[0] ||
        !block.vtx[0]->IsCoinBase() || block.vtx[0]->vin.empty()) return false;

    const int height = sha_parent.nHeight + 1;
    if (block.GetBlockTime() <= sha_parent.GetMedianTimePast() ||
        block.GetBlockTime() - validation_time_seconds > MAX_FUTURE_BLOCK_TIME) return false;

    if (consensus.enforce_BIP94 && consensus.DifficultyAdjustmentInterval() > 0 &&
        height % consensus.DifficultyAdjustmentInterval() == 0 &&
        block.GetBlockTime() < sha_parent.GetBlockTime() - MAX_TIMEWARP) return false;

    if ((height >= consensus.BIP34Height && block.nVersion < 2) ||
        (height >= consensus.BIP66Height && block.nVersion < 3) ||
        (height >= consensus.BIP65Height && block.nVersion < 4)) return false;

    if (height >= consensus.BIP34Height) {
        const CScript required_prefix = CScript{} << height;
        const CScript& script = block.vtx[0]->vin[0].scriptSig;
        if (script.size() < required_prefix.size() ||
            !std::equal(required_prefix.begin(), required_prefix.end(), script.begin())) return false;
    }

    // BIP113 activates with CSV on the SHA strand. Prior blocks use nTime.
    const int64_t locktime_cutoff = height >= consensus.CSVHeight ?
        sha_parent.GetMedianTimePast() : block.GetBlockTime();
    for (const auto& tx : block.vtx) {
        if (!tx || !IsFinalTx(*tx, height, locktime_cutoff)) return false;
    }
    return true;
}

bool CheckSHAPowSchedulePrototype(const CBlockHeader& proposed,
                                  const CBlockIndex& sha_parent,
                                  uint32_t caller_expected_bits,
                                  const Consensus::Params& consensus)
{
    const int interval = consensus.DifficultyAdjustmentInterval();
    if (sha_parent.nHeight < 0 || interval <= 0 ||
        !DeriveTarget(sha_parent.nBits, consensus.powLimit) ||
        proposed.GetBlockTime() <= sha_parent.GetMedianTimePast()) return false;

    // GetNextWorkRequired uses GetAncestor() at a retarget boundary and may
    // walk backward for testnet minimum-difficulty rules. Verify that its
    // entire possible lookback window exists before calling it; incomplete
    // in-memory fixtures must fail closed rather than triggering an assert.
    const int first_height = sha_parent.nHeight - (sha_parent.nHeight % interval);
    const CBlockIndex* ancestor = &sha_parent;
    while (ancestor->nHeight > first_height) {
        if (!ancestor->pprev || ancestor->pprev->nHeight != ancestor->nHeight - 1) {
            return false;
        }
        ancestor = ancestor->pprev;
    }
    if (ancestor->nHeight != first_height) return false;

    return proposed.nBits == caller_expected_bits &&
           proposed.nBits == GetNextWorkRequired(&sha_parent, &proposed, consensus);
}

std::optional<SHAAuditedHeaderTip> AuditSHAHeadersFromTrustedGenesisPrototype(
    std::span<const CBlockHeader> headers,
    int64_t validation_time_seconds,
    const Consensus::Params& consensus)
{
    if (headers.empty() || headers.size() > static_cast<size_t>(std::numeric_limits<int>::max()) ||
        validation_time_seconds < 0 || consensus.hashGenesisBlock.IsNull() ||
        consensus.nPowTargetSpacing <= 0 || consensus.nPowTargetTimespan <= 0 ||
        consensus.DifficultyAdjustmentInterval() <= 0) return std::nullopt;

    // Both arrays are fully allocated before any CBlockIndex references them.
    // This prevents pointer invalidation while GetNextWorkRequired walks back.
    std::vector<CBlockIndex> index(headers.size());
    std::vector<uint256> hashes(headers.size());
    for (size_t i = 0; i < headers.size(); ++i) {
        const CBlockHeader& header = headers[i];
        const int height = static_cast<int>(i);
        hashes[i] = header.GetHash();
        if (!DeriveTarget(header.nBits, consensus.powLimit) ||
            !CheckProofOfWork(hashes[i], header.nBits, consensus) ||
            header.GetBlockTime() - validation_time_seconds > MAX_FUTURE_BLOCK_TIME) {
            return std::nullopt;
        }

        if (i == 0) {
            if (!header.hashPrevBlock.IsNull() || hashes[i] != consensus.hashGenesisBlock) {
                return std::nullopt;
            }
        } else {
            const CBlockIndex& parent = index[i - 1];
            if (header.hashPrevBlock != hashes[i - 1] ||
                !CheckSHAPowSchedulePrototype(header, parent, header.nBits, consensus) ||
                (height >= consensus.BIP34Height && header.nVersion < 2) ||
                (height >= consensus.BIP66Height && header.nVersion < 3) ||
                (height >= consensus.BIP65Height && header.nVersion < 4) ||
                (consensus.enforce_BIP94 && height % consensus.DifficultyAdjustmentInterval() == 0 &&
                 header.GetBlockTime() < parent.GetBlockTime() - MAX_TIMEWARP)) {
                return std::nullopt;
            }
        }

        CBlockIndex& entry = index[i];
        entry.nVersion = header.nVersion;
        entry.hashMerkleRoot = header.hashMerkleRoot;
        entry.nTime = header.nTime;
        entry.nBits = header.nBits;
        entry.nNonce = header.nNonce;
        entry.nHeight = height;
        entry.pprev = i ? &index[i - 1] : nullptr;
        entry.phashBlock = &hashes[i];
        const arith_uint256 prev_work = i ? index[i - 1].nChainWork : arith_uint256{0};
        entry.nChainWork = prev_work + GetBlockProof(entry);
        if (entry.nChainWork <= prev_work) return std::nullopt;
    }

    return SHAAuditedHeaderTip{index.back().nHeight, hashes.back(), index.back().nChainWork};
}

} // namespace dna
