// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_BODY_H
#define BITCOIN_DNA_RX_BODY_H

#include <dna/rx.h>
#include <primitives/transaction.h>

#include <optional>
#include <span>
#include <vector>

namespace dna {

/**
 * Prototype body commitment: Bitcoin-style Merkle root over *wtxids*, in
 * transaction order, including the witness data of every RX transaction.
 * RX has no coinbase. Reject repeated txids and spent outpoints within the
 * same RX body. This is context-free only: UTXO, fees, signatures, maturity,
 * block-weight limits, ordering across strands and timestamp rules remain
 * unresolved and MUST be enforced before any consensus activation.
 * An empty body has the all-zero root in this isolated prototype.
 */
std::optional<uint256> ComputeRXBodyRoot(std::span<const CTransactionRef> transactions);

/** Compare the body against the root already bound by RX PoW. */
bool CheckRXBodyCommitment(const RXHeader& header, std::span<const CTransactionRef> transactions);

/**
 * Context-free precheck of an ordered RX prefix and the candidate SHA block.
 * Every RX body must match its header. A transaction or prevout may appear at
 * most once across all RX bodies and SHA transactions. If SHA transactions are
 * supplied, the first must be the sole SHA coinbase. RX has no coinbase.
 *
 * This does NOT verify RandomX/SHA PoW, UTXO existence, scripts, fees, coinbase
 * value or maturity, finality, timestamps, block limits or settlement. A
 * returned commitment MUST NOT be treated as a consensus-valid checkpoint.
 */
std::optional<RXPrefixCommitment> CheckRXPrefixBodiesContextFree(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions);

} // namespace dna

#endif // BITCOIN_DNA_RX_BODY_H
