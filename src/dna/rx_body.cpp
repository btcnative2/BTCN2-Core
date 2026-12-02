// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_body.h>

#include <consensus/merkle.h>
#include <consensus/tx_check.h>
#include <consensus/validation.h>

#include <set>
#include <vector>

namespace dna {

std::optional<uint256> ComputeRXBodyRoot(std::span<const CTransactionRef> transactions)
{
    std::vector<uint256> witness_hashes;
    witness_hashes.reserve(transactions.size());
    std::set<Txid> txids;
    std::set<COutPoint> spent_outpoints;

    for (const auto& tx : transactions) {
        if (!tx || tx->IsCoinBase()) return std::nullopt;

        TxValidationState state;
        if (!CheckTransaction(*tx, state)) return std::nullopt;
        if (!txids.insert(tx->GetHash()).second) return std::nullopt;
        for (const auto& input : tx->vin) {
            if (!spent_outpoints.insert(input.prevout).second) return std::nullopt;
        }
        // Unlike a txid-only root, a wtxid root commits to witness bytes too.
        // RX has no coinbase witness-reserved commitment field.
        witness_hashes.push_back(tx->GetWitnessHash().ToUint256());
    }

    bool mutated{false};
    const uint256 root = ComputeMerkleRoot(std::move(witness_hashes), &mutated);
    if (mutated) return std::nullopt;
    return root;
}

bool CheckRXBodyCommitment(const RXHeader& header, std::span<const CTransactionRef> transactions)
{
    const auto root = ComputeRXBodyRoot(transactions);
    return root.has_value() && *root == header.tx_merkle_root;
}

std::optional<RXPrefixCommitment> CheckRXPrefixBodiesContextFree(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions)
{
    if (headers.size() != bodies.size()) return std::nullopt;
    const auto commitment = BuildRXPrefixCommitment(sha_parent, headers);
    if (!commitment) return std::nullopt;

    std::set<Txid> seen_txids;
    std::set<COutPoint> seen_spends;
    const auto record = [&](const CTransactionRef& tx, bool allow_coinbase) {
        if (!tx || (tx->IsCoinBase() && !allow_coinbase)) return false;
        TxValidationState state;
        if (!CheckTransaction(*tx, state)) return false;
        if (!seen_txids.insert(tx->GetHash()).second) return false;
        if (!tx->IsCoinBase()) {
            for (const auto& input : tx->vin) {
                if (!seen_spends.insert(input.prevout).second) return false;
            }
        }
        return true;
    };

    for (size_t i = 0; i < headers.size(); ++i) {
        if (!CheckRXBodyCommitment(headers[i], bodies[i])) return std::nullopt;
        for (const auto& tx : bodies[i]) {
            if (!record(tx, /*allow_coinbase=*/false)) return std::nullopt;
        }
    }

    for (size_t i = 0; i < sha_transactions.size(); ++i) {
        // A nonempty SHA candidate contains exactly one coinbase, at index 0.
        if (!sha_transactions[i] || sha_transactions[i]->IsCoinBase() != (i == 0) ||
            !record(sha_transactions[i], /*allow_coinbase=*/i == 0)) {
            return std::nullopt;
        }
    }
    return commitment;
}

} // namespace dna
