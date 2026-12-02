// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_utxo.h>

#include <chain.h>
#include <coins.h>
#include <consensus/consensus.h>
#include <consensus/tx_verify.h>
#include <consensus/validation.h>
#include <script/interpreter.h>
#include <validation.h>

#include <algorithm>
#include <set>

namespace dna {

namespace {

std::optional<RXUTXOAccounting> CheckRXUTXOPrototypeImpl(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus,
    const RXContextualValidation* context,
    std::vector<RXUTXOChange>* changes = nullptr)
{
    if (sha_settlement_height <= 0 || sha_transactions.empty() ||
        sha_parent_coins.GetBestBlock() != sha_parent) return std::nullopt;

    if (context) {
        const auto& candidate = context->sha_candidate;
        if (!candidate.pprev || !candidate.pprev->phashBlock ||
            candidate.nHeight != sha_settlement_height ||
            candidate.pprev->nHeight != sha_settlement_height - 1 ||
            candidate.pprev->GetBlockHash() != sha_parent ||
            (context->locktime_flags & ~LOCKTIME_VERIFY_SEQUENCE) != 0) {
            return std::nullopt;
        }
        if (context->max_rx_blocks && headers.size() > *context->max_rx_blocks) return std::nullopt;
        if (context->max_combined_tx_weight) {
            const size_t limit = *context->max_combined_tx_weight;
            size_t accumulated{0};
            const auto account_weight = [&](const CTransactionRef& tx) {
                if (!tx) return false;
                const int32_t weight = GetTransactionWeight(*tx);
                if (weight <= 0 || static_cast<size_t>(weight) > limit - accumulated) return false;
                accumulated += static_cast<size_t>(weight);
                return true;
            };
            for (const auto& body : bodies) {
                for (const auto& tx : body) {
                    if (!account_weight(tx)) return std::nullopt;
                }
            }
            for (const auto& tx : sha_transactions) {
                if (!account_weight(tx)) return std::nullopt;
            }
        }
    }

    const auto prefix = CheckRXPrefixBodiesContextFree(sha_parent, headers, bodies, sha_transactions);
    if (!prefix) return std::nullopt;

    // Child cache only: no Flush() or Sync(). Rejecting a candidate does not
    // change even the unspent status of an input in the SHA-parent snapshot.
    CCoinsViewCache overlay{&sha_parent_coins};
    std::set<COutPoint> provisional_rx_outputs;
    std::set<COutPoint> touched;
    RXUTXOAccounting result;
    result.prefix = *prefix;

    const auto apply = [&](const CTransactionRef& tx, bool rx, CAmount& accumulated_fees) {
        if (rx) {
            // Proposed B1: RX must consume previously settled SHA-parent UTXOs.
            for (const auto& input : tx->vin) {
                if (!sha_parent_coins.HaveCoin(input.prevout)) return false;
            }
        } else {
            for (const auto& input : tx->vin) {
                if (provisional_rx_outputs.contains(input.prevout)) return false;
            }
        }

        // Do not overwrite a live output with an identical txid (BIP30-style
        // safety). Existing Bitcoin historical exceptions are out of scope.
        for (size_t i = 0; i < tx->vout.size(); ++i) {
            if (overlay.HaveCoin(COutPoint{tx->GetHash(), static_cast<uint32_t>(i)})) return false;
        }

        TxValidationState state;
        CAmount fee{0};
        if (!Consensus::CheckTxInputs(*tx, state, overlay, sha_settlement_height, fee) ||
            !MoneyRange(fee) || fee > MAX_MONEY - accumulated_fees) return false;

        if (context) {
            const auto& candidate = context->sha_candidate;
            // RX has no independent maturity or time axis: use the SHA
            // settlement height and the SHA parent's median time past.
            if (!IsFinalTx(*tx, sha_settlement_height, candidate.pprev->GetMedianTimePast())) {
                return false;
            }

            std::vector<int> previous_heights;
            std::vector<CTxOut> spent_outputs;
            previous_heights.reserve(tx->vin.size());
            spent_outputs.reserve(tx->vin.size());
            for (const auto& input : tx->vin) {
                const Coin& coin = overlay.AccessCoin(input.prevout);
                if (coin.IsSpent() || coin.nHeight > static_cast<unsigned int>(sha_settlement_height)) return false;
                if (tx->version >= 2 && (context->locktime_flags & LOCKTIME_VERIFY_SEQUENCE) &&
                    (input.nSequence & CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG) &&
                    !(input.nSequence & CTxIn::SEQUENCE_LOCKTIME_DISABLE_FLAG)) {
                    // CalculateSequenceLocks asserts on missing ancestors.
                    // Verify the path before calling it in this standalone
                    // prototype, including fixtures with incomplete history.
                    const int birth_parent_height = coin.nHeight == 0 ? 0 : static_cast<int>(coin.nHeight - 1);
                    const CBlockIndex* ancestor = &candidate;
                    while (ancestor && ancestor->nHeight > birth_parent_height) {
                        const CBlockIndex* previous = ancestor->pprev;
                        if (!previous || previous->nHeight != ancestor->nHeight - 1) return false;
                        ancestor = previous;
                    }
                    if (!ancestor || ancestor->nHeight != birth_parent_height) return false;
                }
                previous_heights.push_back(coin.nHeight);
                spent_outputs.push_back(coin.out);
            }
            if (!SequenceLocks(*tx, context->locktime_flags, previous_heights, candidate)) {
                return false;
            }

            PrecomputedTransactionData txdata;
            txdata.Init(*tx, std::move(spent_outputs));
            for (size_t i = 0; i < tx->vin.size(); ++i) {
                const auto& prevout = txdata.m_spent_outputs[i];
                const auto& input = tx->vin[i];
                const TransactionSignatureChecker checker{tx.get(), static_cast<unsigned int>(i),
                    prevout.nValue, txdata, MissingDataBehavior::FAIL};
                if (!VerifyScript(input.scriptSig, prevout.scriptPubKey, &input.scriptWitness,
                                  context->script_flags, checker)) {
                    return false;
                }
            }
        }

        for (const auto& input : tx->vin) {
            if (!overlay.SpendCoin(input.prevout)) return false;
            if (changes) touched.insert(input.prevout);
        }
        AddCoins(overlay, *tx, sha_settlement_height);
        if (changes) {
            for (size_t i = 0; i < tx->vout.size(); ++i) {
                touched.emplace(tx->GetHash(), static_cast<uint32_t>(i));
            }
        }
        accumulated_fees += fee;

        if (rx) {
            for (size_t i = 0; i < tx->vout.size(); ++i) {
                provisional_rx_outputs.emplace(tx->GetHash(), static_cast<uint32_t>(i));
            }
            ++result.rx_transactions;
        } else {
            ++result.sha_transactions;
        }
        return true;
    };

    for (const auto& body : bodies) {
        for (const auto& tx : body) {
            if (!apply(tx, /*rx=*/true, result.rx_fees)) return std::nullopt;
        }
    }
    for (size_t i = 1; i < sha_transactions.size(); ++i) {
        if (!apply(sha_transactions[i], /*rx=*/false, result.sha_fees)) return std::nullopt;
    }

    const CAmount subsidy = GetBlockSubsidy(sha_settlement_height, consensus);
    if (!MoneyRange(subsidy) || result.sha_fees > MAX_MONEY - result.rx_fees) {
        return std::nullopt;
    }
    const CAmount all_fees = result.sha_fees + result.rx_fees;
    if (subsidy > MAX_MONEY - all_fees) return std::nullopt;

    result.coinbase_claim = sha_transactions[0]->GetValueOut();
    if (!MoneyRange(result.coinbase_claim) || result.coinbase_claim > subsidy + all_fees) {
        return std::nullopt;
    }
    if (changes) {
        // Include the one and only SHA issuance in the proposed net delta.
        // The old amount-only precheck deliberately does not apply coinbase.
        for (size_t i = 0; i < sha_transactions[0]->vout.size(); ++i) {
            const COutPoint outpoint{sha_transactions[0]->GetHash(), static_cast<uint32_t>(i)};
            if (overlay.HaveCoin(outpoint)) return std::nullopt;
            touched.insert(outpoint);
        }
        AddCoins(overlay, *sha_transactions[0], sha_settlement_height);
        changes->clear();
        for (const auto& outpoint : touched) {
            const Coin& old_coin = sha_parent_coins.AccessCoin(outpoint);
            const Coin& new_coin = overlay.AccessCoin(outpoint);
            std::optional<Coin> before;
            std::optional<Coin> after;
            if (!old_coin.IsSpent()) before = old_coin;
            if (!new_coin.IsSpent()) after = new_coin;
            if (before || after) {
                changes->push_back(RXUTXOChange{outpoint, std::move(before), std::move(after)});
            }
        }
    }
    return result;
}

} // namespace

std::optional<RXUTXOAccounting> CheckRXUTXOAmountsPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus)
{
    return CheckRXUTXOPrototypeImpl(sha_parent, headers, bodies, sha_transactions,
                                    sha_parent_coins, sha_settlement_height, consensus, nullptr);
}

std::optional<RXUTXOAccounting> CheckRXUTXOContextualPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus,
    const RXContextualValidation& context)
{
    return CheckRXUTXOPrototypeImpl(sha_parent, headers, bodies, sha_transactions,
                                    sha_parent_coins, sha_settlement_height, consensus, &context);
}

std::optional<RXUTXOTransition> BuildRXUTXOTransitionPrototype(
    const uint256& sha_parent,
    std::span<const RXHeader> headers,
    std::span<const std::vector<CTransactionRef>> bodies,
    std::span<const CTransactionRef> sha_transactions,
    CCoinsViewCache& sha_parent_coins,
    int sha_settlement_height,
    const Consensus::Params& consensus,
    const RXContextualValidation& context)
{
    RXUTXOTransition transition;
    const auto accounting = CheckRXUTXOPrototypeImpl(sha_parent, headers, bodies,
        sha_transactions, sha_parent_coins, sha_settlement_height, consensus,
        &context, &transition.changes);
    if (!accounting) return std::nullopt;
    transition.accounting = *accounting;
    return transition;
}

bool ReplayRXUTXOTransitionInCachePrototype(
    CCoinsViewCache& scratch, const RXUTXOTransition& transition,
    const uint256& expected_best_block, const uint256& new_best_block,
    bool undo)
{
    if (expected_best_block.IsNull() || new_best_block.IsNull() ||
        expected_best_block == new_best_block ||
        scratch.GetBestBlock() != expected_best_block) return false;

    // A delta built for SHA parent A cannot silently be replayed onto
    // unrelated parent B, even if their UTXO contents happen to match.
    const uint256& anchor = transition.accounting.prefix.sha_parent;
    if (undo ? new_best_block != anchor : expected_best_block != anchor) return false;

    const auto coin_equal = [](const Coin& a, const Coin& b) {
        return !a.IsSpent() && !b.IsSpent() && a.out == b.out &&
               a.nHeight == b.nHeight && a.IsCoinBase() == b.IsCoinBase();
    };
    const auto valid_coin = [](const std::optional<Coin>& coin) {
        return !coin || (!coin->IsSpent() && MoneyRange(coin->out.nValue) &&
                         !coin->out.scriptPubKey.IsUnspendable());
    };

    // Preflight every entry before the first mutation. In particular, a
    // stale or tampered delta must never partially spend a valid snapshot.
    for (size_t i = 0; i < transition.changes.size(); ++i) {
        const RXUTXOChange& entry = transition.changes[i];
        if (i && !(transition.changes[i - 1].outpoint < entry.outpoint)) return false;
        if (!entry.before && !entry.after) return false;
        if (!valid_coin(entry.before) || !valid_coin(entry.after)) return false;
        if (entry.before && entry.after && coin_equal(*entry.before, *entry.after)) return false;

        const auto& source = undo ? entry.after : entry.before;
        const Coin& current = scratch.AccessCoin(entry.outpoint);
        if (source) {
            if (!coin_equal(current, *source)) return false;
        } else if (!current.IsSpent()) {
            return false;
        }
    }

    for (const RXUTXOChange& entry : transition.changes) {
        const auto& source = undo ? entry.after : entry.before;
        const auto& destination = undo ? entry.before : entry.after;
        if (source) scratch.SpendCoin(entry.outpoint);
        if (destination) scratch.AddCoin(entry.outpoint, Coin{*destination}, /*possible_overwrite=*/false);
    }
    scratch.SetBestBlock(new_best_block);
    return true;
}

bool ReplayRXUTXOBranchSwitchInCachePrototype(
    CCoinsViewCache& scratch, std::span<const RXUTXOReplayStep> steps)
{
    if (steps.empty()) return false;

    // A failed step must reject the whole branch switch before mutating the
    // caller's logical UTXO state or best-block marker.
    CCoinsViewCache preflight{&scratch};
    for (const auto& step : steps) {
        if (!step.transition || !ReplayRXUTXOTransitionInCachePrototype(
                preflight, *step.transition, step.expected_best_block,
                step.new_best_block, step.undo)) return false;
    }

    for (const auto& step : steps) {
        if (!ReplayRXUTXOTransitionInCachePrototype(
                scratch, *step.transition, step.expected_best_block,
                step.new_best_block, step.undo)) return false;
    }
    return true;
}

} // namespace dna
