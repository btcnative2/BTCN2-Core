// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_SHA_CHECKPOINT_H
#define BITCOIN_DNA_SHA_CHECKPOINT_H

#include <dna/rx.h>
#include <arith_uint256.h>
#include <primitives/block.h>
#include <script/script.h>

#include <optional>
#include <span>

namespace Consensus { struct Params; }
class CBlockIndex;

namespace dna {

/**
 * An isolated SHA coinbase commitment experiment (D-01/D-10 still OPEN).
 * Payload = "BTCN2DNA" || version(0x01) || RXPrefixDigest(prefix), inside
 * exactly one canonical OP_RETURN push. This is not an activated script rule.
 * The 80-byte SHA header commits to this script through the transaction root.
 */
CScript BuildSHACheckpointScriptPrototype(const RXPrefixCommitment& prefix);

/** Check canonical coinbase marker, SHA-parent binding and unmutated tx root.
 * The caller must independently validate the RX prefix, bodies, state and fees.
 * This API does not validate SHA PoW or the network's consensus transitions.
 */
bool CheckSHACheckpointMerklePrototype(const CBlock& block, const RXPrefixCommitment& prefix);

/** Additionally require caller-derived SHA nBits and real SHA256d proof.
 * expected_bits must come from independently verified SHA ancestry and policy.
 * This is still not a full CBlock validation or a DNA consensus rule.
 */
bool VerifySHAProofCheckpointPrototype(const CBlock& block, const RXPrefixCommitment& prefix,
                                       uint32_t expected_bits, const Consensus::Params& consensus);

/** Contextual witness-commitment precheck with activation supplied explicitly
 * by the caller's authenticated SHA history. Follows Bitcoin's highest-index
 * commitment rule, reserved nonce and witness Merkle hash. Before activation,
 * no witness data is allowed. Does not choose a SegWit activation height.
 */
bool CheckSHAWitnessCommitmentPrototype(const CBlock& block, bool segwit_active);

/** A standalone subset of Bitcoin's SHA contextual block checks. The caller
 * supplies a trusted validation clock (seconds since epoch), since this
 * prototype must remain deterministic and must not use a node's wall clock.
 * Uses SHA height and consensus buried-deployment heights for block versions,
 * BIP34 coinbase height, BIP113 locktime cutoff, BIP94 and future timestamps.
 * Does not authenticate the SHA index or implement full ContextualCheckBlock.
 */
bool CheckSHAContextualPrototype(const CBlock& block,
                                 const CBlockIndex& sha_parent,
                                 int64_t validation_time_seconds,
                                 const Consensus::Params& consensus);

/** Derive the SHA candidate's expected nBits from its linked SHA parent using
 * Bitcoin Core's existing difficulty calculation. Reject missing ancestry in
 * the current 2016-block window, a mismatched caller expectation, and a header
 * timestamp at/before SHA median-time-past. Assumes the supplied SHA ancestry
 * was independently authenticated (no chainwork/fork-choice checks here).
 */
bool CheckSHAPowSchedulePrototype(const CBlockHeader& proposed,
                                  const CBlockIndex& sha_parent,
                                  uint32_t caller_expected_bits,
                                  const Consensus::Params& consensus);

/** A header-only, in-memory audit pinned to consensus.hashGenesisBlock.
 * The input MUST begin with that exact genesis header and contain every
 * consecutive SHA header through its tip. Validate linked hashes, each real
 * SHA256d proof, the Bitcoin difficulty schedule, MTP, future-time bound,
 * BIP94 boundary timestamps when enabled, and buried version floors.
 * Rebuild the block index and cumulative work from the validated bytes; never
 * trust caller-supplied index metadata. No transactions, RX checkpoints,
 * activation state, UTXOs or fork-choice are authenticated by this API.
 */
struct SHAAuditedHeaderTip {
    int height;
    uint256 hash;
    arith_uint256 chainwork;
};

std::optional<SHAAuditedHeaderTip> AuditSHAHeadersFromTrustedGenesisPrototype(
    std::span<const CBlockHeader> headers,
    int64_t validation_time_seconds,
    const Consensus::Params& consensus);

} // namespace dna

#endif // BITCOIN_DNA_SHA_CHECKPOINT_H
