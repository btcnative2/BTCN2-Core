// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_journal.h>
#include <dna/rx_store.h>
#include <dna/rx_utxo.h>

#include <chain.h>
#include <chainparams.h>
#include <coins.h>
#include <consensus/consensus.h>
#include <consensus/validation.h>
#include <hash.h>
#include <key.h>
#include <policy/policy.h>
#include <script/interpreter.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(dna_utxo_tests, BasicTestingSetup)

namespace {

using Body = std::vector<CTransactionRef>;

COutPoint Prevout(uint8_t id)
{
    return COutPoint{Txid::FromUint256(uint256{id}), 0};
}

CTransactionRef Spend(const COutPoint& input, CAmount amount, const CScript& output_script = {})
{
    CMutableTransaction tx;
    tx.vin.emplace_back(input);
    tx.vout.emplace_back(amount, output_script);
    return MakeTransactionRef(std::move(tx));
}

CTransactionRef LockedSpend(const COutPoint& input, CAmount amount, uint32_t locktime, uint32_t sequence)
{
    CMutableTransaction tx;
    tx.version = 2;
    tx.nLockTime = locktime;
    tx.vin.emplace_back(input);
    tx.vin[0].nSequence = sequence;
    tx.vout.emplace_back(amount, CScript{});
    return MakeTransactionRef(std::move(tx));
}

CTransactionRef Coinbase(CAmount amount)
{
    CMutableTransaction tx;
    tx.vin.resize(1);
    tx.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    tx.vout.emplace_back(amount, CScript{});
    return MakeTransactionRef(std::move(tx));
}

void Fund(CCoinsViewCache& cache, uint8_t id, CAmount amount, int height = 1,
          bool coinbase = false, const CScript& script = {})
{
    cache.AddCoin(Prevout(id), Coin{CTxOut{amount, script}, height, coinbase}, false);
}

std::vector<dna::RXHeader> Headers(const uint256& anchor, const std::vector<Body>& bodies)
{
    std::vector<dna::RXHeader> headers;
    for (const auto& body : bodies) {
        dna::RXHeader header;
        header.sha_anchor = anchor;
        header.seed_id = dna::RXPrototypeSeed(anchor);
        header.sequence = headers.size();
        header.time = 1795000000 + static_cast<uint32_t>(headers.size()) * 30;
        header.nonce = header.sequence + 1;
        header.target_be.fill(0xff);
        if (!headers.empty()) header.prev_rx = dna::RXBlockId(headers.back());
        const auto root = dna::ComputeRXBodyRoot(body);
        if (!root) return {};
        header.tx_merkle_root = *root;
        headers.push_back(header);
    }
    return headers;
}

struct Fixture {
    const uint256 anchor{uint8_t{77}};
    const Consensus::Params consensus;
    CCoinsView base;
    CCoinsViewCache parent{&base};

    explicit Fixture(const Consensus::Params& params) : consensus{params} { parent.SetBestBlock(anchor); }
};

std::optional<dna::RXUTXOAccounting> Evaluate(
    Fixture& fixture,
    const std::vector<Body>& bodies,
    const std::vector<CTransactionRef>& sha,
    int height = 201,
    const uint256* anchor_override = nullptr)
{
    const auto& anchor = anchor_override ? *anchor_override : fixture.anchor;
    const auto headers = Headers(anchor, bodies);
    return dna::CheckRXUTXOAmountsPrototype(anchor, headers, bodies, sha, fixture.parent, height, fixture.consensus);
}

std::optional<dna::RXUTXOAccounting> EvaluateContextual(
    Fixture& fixture,
    const std::vector<Body>& bodies,
    const std::vector<CTransactionRef>& sha,
    int height = 201,
    int locktime_flags = LOCKTIME_VERIFY_SEQUENCE,
    bool wrong_parent_hash = false,
    int first_history_height = 0,
    std::optional<size_t> max_rx_blocks = std::nullopt,
    std::optional<size_t> max_combined_tx_weight = std::nullopt)
{
    // Fabricate a continuous SHA ancestry with known timestamps. Its parent
    // tip hash is the exact same anchor held by the SHA-parent coins view.
    std::vector<std::unique_ptr<CBlockIndex>> history;
    for (int i = first_history_height; i < height; ++i) {
        auto index = std::make_unique<CBlockIndex>(CBlockHeader{});
        index->nHeight = i;
        index->nTime = 1795000000 + static_cast<uint32_t>(i) * 600;
        if (!history.empty()) index->pprev = history.back().get();
        history.push_back(std::move(index));
    }
    if (history.empty()) return std::nullopt;
    const uint256 wrong{uint8_t{88}};
    history.back()->phashBlock = wrong_parent_hash ? &wrong : &fixture.anchor;
    CBlockIndex candidate{CBlockHeader{}};
    candidate.nHeight = height;
    candidate.pprev = history.back().get();
    const auto headers = Headers(fixture.anchor, bodies);
    const dna::RXContextualValidation context{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        locktime_flags, max_rx_blocks, max_combined_tx_weight};
    return dna::CheckRXUTXOContextualPrototype(fixture.anchor, headers, bodies, sha,
        fixture.parent, height, fixture.consensus, context);
}

std::optional<dna::RXUTXOTransition> EvaluateTransition(
    Fixture& fixture, const std::vector<Body>& bodies,
    const std::vector<CTransactionRef>& sha, int height = 201)
{
    std::vector<std::unique_ptr<CBlockIndex>> history;
    for (int i = 0; i < height; ++i) {
        auto index = std::make_unique<CBlockIndex>(CBlockHeader{});
        index->nHeight = i;
        index->nTime = 1795000000 + static_cast<uint32_t>(i) * 600;
        if (!history.empty()) index->pprev = history.back().get();
        history.push_back(std::move(index));
    }
    history.back()->phashBlock = &fixture.anchor;
    CBlockIndex candidate{CBlockHeader{}};
    candidate.nHeight = height;
    candidate.pprev = history.back().get();
    const auto headers = Headers(fixture.anchor, bodies);
    const dna::RXContextualValidation context{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        LOCKTIME_VERIFY_SEQUENCE};
    return dna::BuildRXUTXOTransitionPrototype(fixture.anchor, headers, bodies, sha,
        fixture.parent, height, fixture.consensus, context);
}

// Synthetic, explicit checkpoint delta: enough to exercise persistence and
// reorg independently of the still-unapproved SHA/RX fork-choice policy.
dna::RXUTXOJournal SyntheticJournal(const uint256& parent, const uint256& settled,
    const COutPoint& source, const Coin& before, uint8_t payout_id, uint8_t reward_id,
    int height, CAmount fee)
{
    dna::RXUTXOJournal journal;
    journal.sha_parent = parent;
    journal.sha_settlement = settled;
    auto& t = journal.transition;
    t.accounting.prefix.sha_parent = parent;
    t.accounting.prefix.count = 1;
    t.accounting.rx_transactions = 1;
    t.accounting.rx_fees = fee;
    t.accounting.coinbase_claim = 50 * COIN + fee;
    const CScript script{CScript{} << OP_TRUE};
    t.changes.push_back({source, before, std::nullopt});
    t.changes.push_back({Prevout(payout_id), std::nullopt,
        Coin{CTxOut{before.out.nValue - fee, script}, height, false}});
    t.changes.push_back({Prevout(reward_id), std::nullopt,
        Coin{CTxOut{50 * COIN + fee, script}, height, true}});
    std::sort(t.changes.begin(), t.changes.end(), [](const auto& a, const auto& b) {
        return a.outpoint < b.outpoint;
    });
    return journal;
}

fs::path StoredJournalPath(const fs::path& dir, const dna::RXUTXOJournal& record)
{
    const auto digest = dna::RXUTXOJournalDigestPrototype(record);
    if (!digest) return {};
    return dir / fs::u8path("rx-" + digest->GetHex() + ".dat");
}

} // namespace

BOOST_AUTO_TEST_CASE(rx_and_sha_fees_are_counted_once_without_modifying_parent)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 1, 3000);
    Fund(fixture.parent, 2, 4000);
    const auto rx = Spend(Prevout(1), 2500); // 500 fee
    const auto sha_tx = Spend(Prevout(2), 3000); // 1000 fee
    const std::vector<Body> bodies{{rx}};
    const std::vector<CTransactionRef> sha{Coinbase(50 * COIN + 1500), sha_tx};

    const auto first = Evaluate(fixture, bodies, sha);
    BOOST_REQUIRE(first);
    BOOST_CHECK_EQUAL(first->rx_fees, 500);
    BOOST_CHECK_EQUAL(first->sha_fees, 1000);
    BOOST_CHECK_EQUAL(first->coinbase_claim, 50 * COIN + 1500);
    BOOST_CHECK_EQUAL(first->rx_transactions, 1U);
    BOOST_CHECK_EQUAL(first->sha_transactions, 1U);
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(1)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(2)));
    BOOST_CHECK(!fixture.parent.HaveCoin(COutPoint{rx->GetHash(), 0}));
    BOOST_CHECK(!fixture.parent.HaveCoin(COutPoint{sha_tx->GetHash(), 0}));

    const auto second = Evaluate(fixture, bodies, sha);
    BOOST_REQUIRE(second);
    BOOST_CHECK_EQUAL(second->rx_fees + second->sha_fees, 1500);
    BOOST_CHECK(fixture.parent.GetBestBlock() == fixture.anchor);
}

BOOST_AUTO_TEST_CASE(missing_spent_and_overspending_inputs_fail)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 3, 1000);
    const auto coinbase = Coinbase(50 * COIN);
    BOOST_CHECK(!Evaluate(fixture, {{Spend(Prevout(4), 500)}}, {coinbase}));
    BOOST_CHECK(!Evaluate(fixture, {{Spend(Prevout(3), 1001)}}, {coinbase}));

    BOOST_CHECK(fixture.parent.SpendCoin(Prevout(3)));
    BOOST_CHECK(!Evaluate(fixture, {{Spend(Prevout(3), 500)}}, {coinbase}));
}

BOOST_AUTO_TEST_CASE(coinbase_maturity_uses_sha_height_not_rx_count)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 11, 1000, /*height=*/101, /*coinbase=*/true);
    Fund(fixture.parent, 12, 1000);
    Fund(fixture.parent, 13, 1000);
    Fund(fixture.parent, 14, 1000);

    const std::vector<Body> bodies{
        {Spend(Prevout(12), 900)},
        {Spend(Prevout(13), 900)},
        {Spend(Prevout(14), 900)},
        {Spend(Prevout(11), 900)},
    };
    const auto coinbase = Coinbase(50 * COIN + 400);
    BOOST_CHECK(!Evaluate(fixture, bodies, {coinbase}, /*height=*/200)); // 99 SHA confirmations
    const auto mature = Evaluate(fixture, bodies, {coinbase}, /*height=*/201);
    BOOST_REQUIRE(mature);
    BOOST_CHECK_EQUAL(mature->rx_transactions, 4U);
    BOOST_CHECK_EQUAL(mature->rx_fees, 400);
}

BOOST_AUTO_TEST_CASE(conflicts_and_duplicates_across_strands_fail)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 21, 3000);
    const auto rx = Spend(Prevout(21), 2000);
    const auto conflicting = Spend(Prevout(21), 1500);
    const auto coinbase = Coinbase(50 * COIN);
    BOOST_CHECK(!Evaluate(fixture, {{rx}, {conflicting}}, {coinbase}));
    BOOST_CHECK(!Evaluate(fixture, {{rx}}, {coinbase, conflicting}));
    BOOST_CHECK(!Evaluate(fixture, {{rx}, {rx}}, {coinbase}));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(21)));
}

BOOST_AUTO_TEST_CASE(sha_coinbase_cannot_overclaim_rx_fees)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 31, 1000);
    const std::vector<Body> bodies{{Spend(Prevout(31), 500)}};
    BOOST_CHECK(!Evaluate(fixture, bodies, {Coinbase(50 * COIN + 501)}));
    const auto below = Evaluate(fixture, bodies, {Coinbase(50 * COIN + 499)});
    BOOST_REQUIRE(below);
    BOOST_CHECK_EQUAL(below->rx_fees, 500);
}

BOOST_AUTO_TEST_CASE(uncommitted_rx_outputs_cannot_be_spent_by_either_strand)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 41, 3000);
    const auto rx = Spend(Prevout(41), 2000);
    const auto next = Spend(COutPoint{rx->GetHash(), 0}, 1500);
    const auto coinbase = Coinbase(50 * COIN);
    BOOST_CHECK(!Evaluate(fixture, {{rx}, {next}}, {coinbase}));
    BOOST_CHECK(!Evaluate(fixture, {{rx}}, {coinbase, next}));
}

BOOST_AUTO_TEST_CASE(sha_transaction_can_spend_earlier_sha_output)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 51, 3000);
    const auto first = Spend(Prevout(51), 2000);
    const auto second = Spend(COutPoint{first->GetHash(), 0}, 1500);
    const auto checked = Evaluate(fixture, {}, {Coinbase(50 * COIN + 1500), first, second});
    BOOST_REQUIRE(checked);
    BOOST_CHECK_EQUAL(checked->sha_fees, 1500);
    BOOST_CHECK_EQUAL(checked->sha_transactions, 2U);
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(51)));
}

BOOST_AUTO_TEST_CASE(parent_anchor_and_sha_candidate_are_required)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    const auto coinbase = Coinbase(50 * COIN);
    const uint256 wrong{uint8_t{78}};
    BOOST_CHECK(!Evaluate(fixture, {}, {coinbase}, 201, &wrong));
    BOOST_CHECK(!Evaluate(fixture, {}, {}, 201));
    BOOST_CHECK(!Evaluate(fixture, {}, {coinbase}, 0));
    BOOST_CHECK(!Evaluate(fixture, {}, {coinbase}, -1));
    BOOST_CHECK(Evaluate(fixture, {}, {coinbase}, 201));
}

BOOST_AUTO_TEST_CASE(contextual_verifies_scripts_on_both_strands)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 61, 1000, 1, false, CScript{} << OP_TRUE);
    Fund(fixture.parent, 62, 1000, 1, false, CScript{} << OP_FALSE);
    Fund(fixture.parent, 63, 1000, 1, false, CScript{} << OP_TRUE);
    const auto rx_good = Spend(Prevout(61), 900);
    const auto sha_good = Spend(Prevout(63), 900);
    const auto coinbase = Coinbase(50 * COIN);

    BOOST_CHECK(EvaluateContextual(fixture, {{rx_good}}, {coinbase, sha_good}));
    // The previous amount-only prototype cannot catch these invalid scripts.
    BOOST_CHECK(Evaluate(fixture, {{Spend(Prevout(62), 900)}}, {coinbase}));
    BOOST_CHECK(!EvaluateContextual(fixture, {{Spend(Prevout(62), 900)}}, {coinbase}));
    BOOST_CHECK(!EvaluateContextual(fixture, {{rx_good}}, {coinbase, Spend(Prevout(62), 900)}));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(61)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(62)));
}

BOOST_AUTO_TEST_CASE(contextual_verifies_real_p2pk_signature)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    CKey key;
    key.MakeNewKey(true);
    const CScript locking = CScript{} << ToByteVector(key.GetPubKey()) << OP_CHECKSIG;
    Fund(fixture.parent, 71, 2000, 1, false, locking);

    CMutableTransaction spending;
    spending.vin.emplace_back(Prevout(71));
    spending.vout.emplace_back(1800, CScript{});
    const uint256 sighash = SignatureHash(locking, CTransaction{spending}, 0,
                                           SIGHASH_ALL, 2000, SigVersion::BASE);
    std::vector<unsigned char> signature;
    BOOST_REQUIRE(key.Sign(sighash, signature));
    signature.push_back(SIGHASH_ALL);
    spending.vin[0].scriptSig = CScript{} << signature;
    const auto valid = MakeTransactionRef(spending);
    BOOST_CHECK(EvaluateContextual(fixture, {{valid}}, {Coinbase(50 * COIN)}));

    // Tampering with the signed output changes the sighash; fee accounting
    // still passes but signature validation must reject it.
    spending.vout[0].nValue = 1700;
    const auto tampered = MakeTransactionRef(std::move(spending));
    BOOST_CHECK(Evaluate(fixture, {{tampered}}, {Coinbase(50 * COIN)}));
    BOOST_CHECK(!EvaluateContextual(fixture, {{tampered}}, {Coinbase(50 * COIN)}));
}

BOOST_AUTO_TEST_CASE(contextual_absolute_height_and_sha_mtp_locks)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 81, 1000, 1, false, CScript{} << OP_TRUE);
    Fund(fixture.parent, 82, 1000, 1, false, CScript{} << OP_TRUE);
    const auto coinbase = Coinbase(50 * COIN);
    const auto height_locked = LockedSpend(Prevout(81), 900, 201, CTxIn::SEQUENCE_FINAL - 1);
    const auto time_locked = LockedSpend(Prevout(82), 900, 1795000000 + 195 * 600,
                                          CTxIn::SEQUENCE_FINAL - 1);
    BOOST_CHECK(!EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 201));
    BOOST_CHECK(EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 202));
    BOOST_CHECK(!EvaluateContextual(fixture, {{time_locked}}, {coinbase}, 201));
    BOOST_CHECK(EvaluateContextual(fixture, {{time_locked}}, {coinbase}, 202));
}

BOOST_AUTO_TEST_CASE(contextual_bip68_uses_only_sha_ancestry)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 91, 1000, 200, false, CScript{} << OP_TRUE);
    Fund(fixture.parent, 92, 1000, 200, false, CScript{} << OP_TRUE);
    const auto coinbase = Coinbase(50 * COIN);
    const auto height_locked = LockedSpend(Prevout(91), 900, 0, 2);
    const auto time_locked = LockedSpend(Prevout(92), 900, 0,
                                         CTxIn::SEQUENCE_LOCKTIME_TYPE_FLAG | 3); // 3 * 512 seconds

    BOOST_CHECK(!EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 201));
    BOOST_CHECK(EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 202));
    BOOST_CHECK(!EvaluateContextual(fixture, {{time_locked}}, {coinbase}, 201));
    BOOST_CHECK(EvaluateContextual(fixture, {{time_locked}}, {coinbase}, 203));
    // Explicit activation flags matter; do not infer them from RX height.
    BOOST_CHECK(EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 201, 0));
    BOOST_CHECK(!EvaluateContextual(fixture, {{time_locked}}, {coinbase}, 201,
                                    LOCKTIME_VERIFY_SEQUENCE, false, 200));
    BOOST_CHECK(!EvaluateContextual(fixture, {{height_locked}}, {coinbase}, 201,
                                    LOCKTIME_VERIFY_SEQUENCE, true));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(91)));
}

BOOST_AUTO_TEST_CASE(contextual_enforces_explicit_rx_resource_budgets)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    for (uint8_t id : {uint8_t{101}, uint8_t{102}, uint8_t{103}}) {
        Fund(fixture.parent, id, 1000, 1, false, CScript{} << OP_TRUE);
    }
    const auto rx_first = Spend(Prevout(101), 900);
    const auto rx_second = Spend(Prevout(102), 900);
    const auto sha_spend = Spend(Prevout(103), 900);
    const auto coinbase = Coinbase(50 * COIN);
    const std::vector<Body> bodies{{rx_first}, {rx_second}};
    const std::vector<CTransactionRef> sha{coinbase, sha_spend};
    const size_t exact_weight = static_cast<size_t>(GetTransactionWeight(*rx_first)) +
        GetTransactionWeight(*rx_second) + GetTransactionWeight(*sha_spend) +
        GetTransactionWeight(*coinbase);

    BOOST_CHECK(EvaluateContextual(fixture, bodies, sha, 201, LOCKTIME_VERIFY_SEQUENCE,
                                   false, 0, 2, exact_weight));
    BOOST_CHECK(!EvaluateContextual(fixture, bodies, sha, 201, LOCKTIME_VERIFY_SEQUENCE,
                                    false, 0, 1, exact_weight));
    BOOST_CHECK(!EvaluateContextual(fixture, bodies, sha, 201, LOCKTIME_VERIFY_SEQUENCE,
                                    false, 0, 2, exact_weight - 1));
    BOOST_CHECK(!EvaluateContextual(fixture, bodies, sha, 201, LOCKTIME_VERIFY_SEQUENCE,
                                    false, 0, 2, 0));
    BOOST_CHECK(EvaluateContextual(fixture, bodies, sha));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(101)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(102)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(103)));
}

BOOST_AUTO_TEST_CASE(contextual_net_delta_is_deterministic_and_reversible)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 111, 3000, 1, false, CScript{} << OP_TRUE);
    Fund(fixture.parent, 112, 3000, 1, false, CScript{} << OP_TRUE);
    const auto rx = Spend(Prevout(111), 2400);
    const auto sha_first = Spend(Prevout(112), 2500, CScript{} << OP_TRUE);
    const auto sha_next = Spend(COutPoint{sha_first->GetHash(), 0}, 2000);
    const auto issuance = Coinbase(50 * COIN + 1600);
    const std::vector<Body> bodies{{rx}};
    const std::vector<CTransactionRef> sha{issuance, sha_first, sha_next};

    const auto one = EvaluateTransition(fixture, bodies, sha);
    const auto two = EvaluateTransition(fixture, bodies, sha);
    BOOST_REQUIRE(one);
    BOOST_REQUIRE(two);
    BOOST_CHECK_EQUAL(one->accounting.rx_fees, 600);
    BOOST_CHECK_EQUAL(one->accounting.sha_fees, 1000);
    // Two original spends, one settled RX output, the last SHA output, coinbase.
    // The intermediate SHA-created, SHA-spent output has no net effect.
    BOOST_REQUIRE_EQUAL(one->changes.size(), 5U);
    BOOST_REQUIRE_EQUAL(one->changes.size(), two->changes.size());
    const COutPoint intermediate{sha_first->GetHash(), 0};
    size_t old_count{0};
    size_t new_count{0};
    for (size_t i = 0; i < one->changes.size(); ++i) {
        const auto& a = one->changes[i];
        const auto& b = two->changes[i];
        BOOST_CHECK(a.outpoint == b.outpoint);
        BOOST_CHECK_EQUAL(a.before.has_value(), b.before.has_value());
        BOOST_CHECK_EQUAL(a.after.has_value(), b.after.has_value());
        if (a.before) ++old_count;
        if (a.after) {
            ++new_count;
            BOOST_CHECK_EQUAL(a.after->nHeight, 201U);
        }
        BOOST_CHECK(a.outpoint != intermediate);
    }
    BOOST_CHECK_EQUAL(old_count, 2U);
    BOOST_CHECK_EQUAL(new_count, 3U);

    CCoinsViewCache scratch{&fixture.parent};
    const uint256 settled{uint8_t{88}};
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *one, fixture.anchor, settled, /*undo=*/false));
    BOOST_CHECK(!scratch.HaveCoin(Prevout(111)));
    BOOST_CHECK(!scratch.HaveCoin(Prevout(112)));
    BOOST_CHECK(scratch.HaveCoin(COutPoint{rx->GetHash(), 0}));
    BOOST_CHECK(scratch.HaveCoin(COutPoint{sha_next->GetHash(), 0}));
    BOOST_CHECK(scratch.AccessCoin(COutPoint{issuance->GetHash(), 0}).IsCoinBase());
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *one, settled, fixture.anchor, /*undo=*/true));
    BOOST_CHECK(scratch.HaveCoin(Prevout(111)));
    BOOST_CHECK(scratch.HaveCoin(Prevout(112)));
    BOOST_CHECK_EQUAL(scratch.AccessCoin(Prevout(111)).out.nValue, 3000);
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{rx->GetHash(), 0}));
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{issuance->GetHash(), 0}));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(111)));
    BOOST_CHECK(!fixture.parent.HaveCoin(COutPoint{issuance->GetHash(), 0}));
}

BOOST_AUTO_TEST_CASE(competing_rx_prefixes_can_be_replayed_from_same_parent)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 113, 3000, 1, false, CScript{} << OP_TRUE);
    const auto branch_a = Spend(Prevout(113), 2400);
    const auto branch_b = Spend(Prevout(113), 2300);
    const auto coinbase = Coinbase(50 * COIN);
    const auto a = EvaluateTransition(fixture, {{branch_a}}, {coinbase});
    const auto b = EvaluateTransition(fixture, {{branch_b}}, {coinbase});
    BOOST_REQUIRE(a);
    BOOST_REQUIRE(b);
    BOOST_CHECK_EQUAL(a->accounting.rx_fees, 600);
    BOOST_CHECK_EQUAL(b->accounting.rx_fees, 700);

    CCoinsViewCache scratch{&fixture.parent};
    const uint256 settled_a{uint8_t{88}};
    const uint256 settled_b{uint8_t{89}};
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *a, fixture.anchor, settled_a, /*undo=*/false));
    BOOST_CHECK(scratch.HaveCoin(COutPoint{branch_a->GetHash(), 0}));
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *a, settled_a, fixture.anchor, /*undo=*/true));
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *b, fixture.anchor, settled_b, /*undo=*/false));
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{branch_a->GetHash(), 0}));
    BOOST_CHECK(scratch.HaveCoin(COutPoint{branch_b->GetHash(), 0}));
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *b, settled_b, fixture.anchor, /*undo=*/true));
    BOOST_CHECK(scratch.HaveCoin(Prevout(113)));
    BOOST_CHECK_EQUAL(scratch.AccessCoin(Prevout(113)).out.nValue, 3000);
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(113)));
    BOOST_CHECK(!fixture.parent.HaveCoin(COutPoint{branch_b->GetHash(), 0}));
}

BOOST_AUTO_TEST_CASE(net_delta_replay_rejects_stale_tampered_and_duplicate_entries)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 114, 3000, 1, false, CScript{} << OP_TRUE);
    const auto spend = Spend(Prevout(114), 2400);
    const auto coinbase = Coinbase(50 * COIN);
    const auto original = EvaluateTransition(fixture, {{spend}}, {coinbase});
    BOOST_REQUIRE(original);
    BOOST_REQUIRE(!original->changes.empty());
    const uint256 settled{uint8_t{91}};

    CCoinsViewCache scratch{&fixture.parent};
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *original, settled, fixture.anchor, /*undo=*/false));
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *original, fixture.anchor, settled, /*undo=*/true));

    auto wrong_anchor = *original;
    wrong_anchor.accounting.prefix.sha_parent = settled;
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, wrong_anchor, fixture.anchor, settled, /*undo=*/false));

    auto duplicate = *original;
    duplicate.changes.push_back(duplicate.changes.front());
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, duplicate, fixture.anchor, settled, /*undo=*/false));

    auto tampered = *original;
    for (auto& change : tampered.changes) {
        if (change.before) {
            ++change.before->out.nValue;
            break;
        }
    }
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, tampered, fixture.anchor, settled, /*undo=*/false));
    BOOST_CHECK(scratch.HaveCoin(Prevout(114)));
    BOOST_CHECK_EQUAL(scratch.AccessCoin(Prevout(114)).out.nValue, 3000);
    BOOST_CHECK(scratch.GetBestBlock() == fixture.anchor);

    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *original, fixture.anchor, settled, /*undo=*/false));
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *original, fixture.anchor, settled, /*undo=*/false));

    auto corrupted_undo = *original;
    for (auto& change : corrupted_undo.changes) {
        if (change.after) {
            ++change.after->out.nValue;
            break;
        }
    }
    BOOST_CHECK(!dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, corrupted_undo, settled, fixture.anchor, /*undo=*/true));
    BOOST_CHECK(scratch.GetBestBlock() == settled);
    BOOST_CHECK(!scratch.HaveCoin(Prevout(114)));

    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *original, settled, fixture.anchor, /*undo=*/true));
    BOOST_CHECK(scratch.HaveCoin(Prevout(114)));
    BOOST_CHECK(scratch.GetBestBlock() == fixture.anchor);
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(114)));
}

BOOST_AUTO_TEST_CASE(branch_switch_preflights_all_steps_and_preserves_failed_branch)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 115, 3000, 1, false, CScript{} << OP_TRUE);
    const auto tx_a = Spend(Prevout(115), 2400);
    const auto tx_b = Spend(Prevout(115), 2300);
    const auto coinbase = Coinbase(50 * COIN);
    const auto a = EvaluateTransition(fixture, {{tx_a}}, {coinbase});
    const auto b = EvaluateTransition(fixture, {{tx_b}}, {coinbase});
    BOOST_REQUIRE(a);
    BOOST_REQUIRE(b);

    CCoinsViewCache scratch{&fixture.parent};
    const uint256 settled_a{uint8_t{95}};
    const uint256 settled_b{uint8_t{96}};
    BOOST_REQUIRE(dna::ReplayRXUTXOTransitionInCachePrototype(
        scratch, *a, fixture.anchor, settled_a, /*undo=*/false));

    // A stale/tampered second step is rejected before even the first undo.
    auto tampered_b = *b;
    for (auto& entry : tampered_b.changes) {
        if (entry.before) {
            ++entry.before->out.nValue;
            break;
        }
    }
    const std::array<dna::RXUTXOReplayStep, 2> invalid{{
        {&*a, settled_a, fixture.anchor, true},
        {&tampered_b, fixture.anchor, settled_b, false},
    }};
    BOOST_CHECK(!dna::ReplayRXUTXOBranchSwitchInCachePrototype(scratch, invalid));
    BOOST_CHECK(scratch.GetBestBlock() == settled_a);
    BOOST_CHECK(scratch.HaveCoin(COutPoint{tx_a->GetHash(), 0}));
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{tx_b->GetHash(), 0}));
    BOOST_CHECK(!scratch.HaveCoin(Prevout(115)));

    const std::array<dna::RXUTXOReplayStep, 2> switch_to_b{{
        {&*a, settled_a, fixture.anchor, true},
        {&*b, fixture.anchor, settled_b, false},
    }};
    BOOST_REQUIRE(dna::ReplayRXUTXOBranchSwitchInCachePrototype(scratch, switch_to_b));
    BOOST_CHECK(scratch.GetBestBlock() == settled_b);
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{tx_a->GetHash(), 0}));
    BOOST_CHECK(scratch.HaveCoin(COutPoint{tx_b->GetHash(), 0}));
    BOOST_CHECK(!scratch.HaveCoin(Prevout(115)));

    const std::array<dna::RXUTXOReplayStep, 2> switch_to_a{{
        {&*b, settled_b, fixture.anchor, true},
        {&*a, fixture.anchor, settled_a, false},
    }};
    BOOST_REQUIRE(dna::ReplayRXUTXOBranchSwitchInCachePrototype(scratch, switch_to_a));
    BOOST_CHECK(scratch.GetBestBlock() == settled_a);
    BOOST_CHECK(scratch.HaveCoin(COutPoint{tx_a->GetHash(), 0}));
    BOOST_CHECK(!scratch.HaveCoin(COutPoint{tx_b->GetHash(), 0}));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(115)));

    const std::array<dna::RXUTXOReplayStep, 1> null_transition{{
        {nullptr, settled_a, settled_b, false},
    }};
    BOOST_CHECK(!dna::ReplayRXUTXOBranchSwitchInCachePrototype(scratch, null_transition));
    BOOST_CHECK(!dna::ReplayRXUTXOBranchSwitchInCachePrototype(
        scratch, std::span<const dna::RXUTXOReplayStep>{}));
    BOOST_CHECK(scratch.GetBestBlock() == settled_a);
}

BOOST_AUTO_TEST_CASE(rx_journal_roundtrip_restart_and_idempotent_recovery)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 116, 3000, 1, false, CScript{} << OP_TRUE);
    const auto rx = Spend(Prevout(116), 2400);
    const auto issuance = Coinbase(50 * COIN + 600);
    const auto transition = EvaluateTransition(fixture, {{rx}}, {issuance});
    BOOST_REQUIRE(transition);
    const uint256 settled{uint8_t{101}};
    const fs::path path{m_path_root / "dna-rx-journal-roundtrip.dat"};
    BOOST_REQUIRE(dna::WriteRXUTXOJournalPrototype(path, *transition, fixture.anchor, settled));
    // The research journal is append-once and must not overwrite an existing file.
    BOOST_CHECK(!dna::WriteRXUTXOJournalPrototype(path, *transition, fixture.anchor, settled));
    const auto disk = dna::ReadRXUTXOJournalPrototype(path, fixture.anchor, settled);
    BOOST_REQUIRE(disk);
    BOOST_CHECK(disk->sha_parent == fixture.anchor);
    BOOST_CHECK(disk->sha_settlement == settled);
    BOOST_CHECK_EQUAL(disk->transition.accounting.rx_fees, 600);
    BOOST_CHECK_EQUAL(disk->transition.accounting.coinbase_claim, 50 * COIN + 600);
    BOOST_REQUIRE_EQUAL(disk->transition.changes.size(), transition->changes.size());
    for (size_t i = 0; i < transition->changes.size(); ++i) {
        BOOST_CHECK(disk->transition.changes[i].outpoint == transition->changes[i].outpoint);
        BOOST_CHECK_EQUAL(disk->transition.changes[i].before.has_value(), transition->changes[i].before.has_value());
        BOOST_CHECK_EQUAL(disk->transition.changes[i].after.has_value(), transition->changes[i].after.has_value());
    }

    // Simulate a restart using a new, disposable cache over the unchanged parent.
    CCoinsViewCache restored{&fixture.parent};
    BOOST_REQUIRE(dna::RecoverRXUTXOJournalInCachePrototype(restored, path, fixture.anchor, settled));
    BOOST_CHECK(restored.GetBestBlock() == settled);
    BOOST_CHECK(!restored.HaveCoin(Prevout(116)));
    BOOST_CHECK_EQUAL(restored.AccessCoin(COutPoint{rx->GetHash(), 0}).out.nValue, 2400);
    BOOST_CHECK(restored.AccessCoin(COutPoint{issuance->GetHash(), 0}).IsCoinBase());
    BOOST_REQUIRE(dna::RecoverRXUTXOJournalInCachePrototype(restored, path, fixture.anchor, settled));
    BOOST_CHECK(restored.GetBestBlock() == settled);

    // Wrong anchor and a stale snapshot must both fail without mutating scratch.
    const uint256 wrong{uint8_t{102}};
    BOOST_CHECK(!dna::ReadRXUTXOJournalPrototype(path, fixture.anchor, wrong));
    BOOST_CHECK(!dna::RecoverRXUTXOJournalInCachePrototype(restored, path, fixture.anchor, wrong));
    CCoinsViewCache stale{&fixture.parent};
    stale.SetBestBlock(wrong);
    BOOST_CHECK(!dna::RecoverRXUTXOJournalInCachePrototype(stale, path, fixture.anchor, settled));
    BOOST_CHECK(stale.GetBestBlock() == wrong);
    BOOST_CHECK(stale.HaveCoin(Prevout(116)));
    BOOST_CHECK(fixture.parent.GetBestBlock() == fixture.anchor);
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(116)));
    BOOST_CHECK(!fixture.parent.HaveCoin(COutPoint{rx->GetHash(), 0}));
}

BOOST_AUTO_TEST_CASE(rx_journal_rejects_corruption_truncation_and_unknown_version)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    Fund(fixture.parent, 117, 3000, 1, false, CScript{} << OP_TRUE);
    const auto rx = Spend(Prevout(117), 2400);
    const auto transition = EvaluateTransition(fixture, {{rx}}, {Coinbase(50 * COIN)});
    BOOST_REQUIRE(transition);
    const uint256 settled{uint8_t{103}};
    const fs::path original{m_path_root / "dna-rx-journal-original.dat"};
    BOOST_REQUIRE(dna::WriteRXUTXOJournalPrototype(original, *transition, fixture.anchor, settled));
    std::ifstream input{original, std::ios::binary};
    BOOST_REQUIRE(input.good());
    const std::vector<char> pristine{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    BOOST_REQUIRE(pristine.size() > 48U);

    auto write = [&](const char* name, const std::vector<char>& contents) {
        const auto path = m_path_root / name;
        std::ofstream output{path, std::ios::binary | std::ios::trunc};
        BOOST_REQUIRE(output.good());
        output.write(contents.data(), contents.size());
        BOOST_REQUIRE(output.good());
        output.close();
        return path;
    };

    auto tampered = pristine;
    tampered[20] ^= 0x01;
    const auto tampered_path = write("dna-rx-journal-tampered.dat", tampered);
    BOOST_CHECK(!dna::ReadRXUTXOJournalPrototype(tampered_path, fixture.anchor, settled));

    auto truncated = pristine;
    truncated.resize(truncated.size() - 1);
    const auto truncated_path = write("dna-rx-journal-truncated.dat", truncated);
    BOOST_CHECK(!dna::ReadRXUTXOJournalPrototype(truncated_path, fixture.anchor, settled));

    auto future = pristine;
    future[8] = 2; // Version at byte 8, immediately following the 8-byte magic.
    HashWriter checksum;
    checksum.write(std::span<const std::byte>{reinterpret_cast<const std::byte*>(future.data()), future.size() - 32});
    const auto hash = checksum.GetHash();
    std::copy(hash.begin(), hash.end(), future.end() - 32);
    const auto future_path = write("dna-rx-journal-version2.dat", future);
    BOOST_CHECK(!dna::ReadRXUTXOJournalPrototype(future_path, fixture.anchor, settled));

    // None of the failed reads may modify a fresh disposable SHA-parent cache.
    CCoinsViewCache scratch{&fixture.parent};
    BOOST_CHECK(!dna::RecoverRXUTXOJournalInCachePrototype(scratch, tampered_path, fixture.anchor, settled));
    BOOST_CHECK(!dna::RecoverRXUTXOJournalInCachePrototype(scratch, truncated_path, fixture.anchor, settled));
    BOOST_CHECK(!dna::RecoverRXUTXOJournalInCachePrototype(scratch, future_path, fixture.anchor, settled));
    BOOST_CHECK(scratch.GetBestBlock() == fixture.anchor);
    BOOST_CHECK(scratch.HaveCoin(Prevout(117)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(117)));

    auto invalid = *transition;
    invalid.accounting.prefix.sha_parent = settled;
    BOOST_CHECK(!dna::WriteRXUTXOJournalPrototype(
        m_path_root / "dna-rx-journal-invalid.dat", invalid, fixture.anchor, settled));
    BOOST_CHECK(!dna::WriteRXUTXOJournalPrototype(
        m_path_root / "dna-rx-journal-null.dat", *transition, {}, settled));
}

BOOST_AUTO_TEST_CASE(rx_store_restart_and_two_height_sha_rx_reorg)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    const CScript script{CScript{} << OP_TRUE};
    Fund(fixture.parent, 118, 3000, 1, false, script);
    const Coin funding{CTxOut{3000, script}, 1, false};
    const uint256 a1_hash{uint8_t{150}}, a2_hash{uint8_t{151}};
    const uint256 b1_hash{uint8_t{152}}, b2_hash{uint8_t{153}};
    const auto a1 = SyntheticJournal(fixture.anchor, a1_hash, Prevout(118), funding, 200, 201, 201, 600);
    const auto a2 = SyntheticJournal(a1_hash, a2_hash, Prevout(200),
        Coin{CTxOut{2400, script}, 201, false}, 202, 203, 202, 500);
    const auto b1 = SyntheticJournal(fixture.anchor, b1_hash, Prevout(118), funding, 210, 211, 201, 700);
    const auto b2 = SyntheticJournal(b1_hash, b2_hash, Prevout(210),
        Coin{CTxOut{2300, script}, 201, false}, 212, 213, 202, 400);
    const std::vector<dna::RXUTXOJournal> branch_a{a1, a2};
    const std::vector<dna::RXUTXOJournal> branch_b{b1, b2};
    const fs::path directory{m_path_root / "dna-rx-store-reorg"};

    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_a, 0));
    CCoinsViewCache first_restart{&fixture.parent};
    const auto state_a = dna::ReadRXStorePrototype(directory, first_restart, fixture.anchor);
    BOOST_REQUIRE(state_a);
    BOOST_CHECK_EQUAL(state_a->generation, 1U);
    BOOST_CHECK(state_a->sha_tip == a2_hash);
    BOOST_CHECK_EQUAL(state_a->active.size(), 2U);
    BOOST_CHECK_EQUAL(state_a->rx_fees_total, 1100);
    BOOST_CHECK_EQUAL(state_a->coinbase_claim_total, 100 * COIN + 1100);
    BOOST_CHECK(!first_restart.HaveCoin(Prevout(118)));
    BOOST_CHECK(!first_restart.HaveCoin(Prevout(200)));
    BOOST_CHECK_EQUAL(first_restart.AccessCoin(Prevout(202)).out.nValue, 1900);
    BOOST_CHECK(first_restart.AccessCoin(Prevout(201)).IsCoinBase());
    BOOST_CHECK(first_restart.AccessCoin(Prevout(203)).IsCoinBase());
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(118)));

    BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_b, 0));
    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_b, 1));
    CCoinsViewCache second_restart{&fixture.parent};
    const auto state_b = dna::ReadRXStorePrototype(directory, second_restart, fixture.anchor);
    BOOST_REQUIRE(state_b);
    BOOST_CHECK_EQUAL(state_b->generation, 2U);
    BOOST_CHECK(state_b->sha_tip == b2_hash);
    BOOST_CHECK_EQUAL(state_b->rx_fees_total, 1100);
    BOOST_CHECK(!second_restart.HaveCoin(Prevout(202)));
    BOOST_CHECK(!second_restart.HaveCoin(Prevout(201)));
    BOOST_CHECK(!second_restart.HaveCoin(Prevout(200)));
    BOOST_CHECK_EQUAL(second_restart.AccessCoin(Prevout(212)).out.nValue, 1900);
    BOOST_CHECK(second_restart.AccessCoin(Prevout(211)).IsCoinBase());
    BOOST_CHECK(std::filesystem::exists(StoredJournalPath(directory, a1)));
    BOOST_CHECK(std::filesystem::exists(StoredJournalPath(directory, a2)));

    // Roll back B2/B1 and replay A1/A2 from immutable undo journals.
    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_a, 2));
    CCoinsViewCache third_restart{&fixture.parent};
    const auto state_recovered = dna::ReadRXStorePrototype(directory, third_restart, fixture.anchor);
    BOOST_REQUIRE(state_recovered);
    BOOST_CHECK_EQUAL(state_recovered->generation, 3U);
    BOOST_CHECK(state_recovered->sha_tip == a2_hash);
    BOOST_CHECK(third_restart.HaveCoin(Prevout(202)));
    BOOST_CHECK(!third_restart.HaveCoin(Prevout(212)));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(118)));
    BOOST_CHECK(fixture.parent.GetBestBlock() == fixture.anchor);

    // Full undo to the trusted SHA base publishes an empty active path.
    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
        std::span<const dna::RXUTXOJournal>{}, 3));
    CCoinsViewCache base_restart{&fixture.parent};
    const auto base = dna::ReadRXStorePrototype(directory, base_restart, fixture.anchor);
    BOOST_REQUIRE(base);
    BOOST_CHECK_EQUAL(base->generation, 4U);
    BOOST_CHECK(base->sha_tip == fixture.anchor);
    BOOST_CHECK(base->active.empty());
    BOOST_CHECK(base_restart.HaveCoin(Prevout(118)));
}

BOOST_AUTO_TEST_CASE(rx_store_crash_boundaries_and_idempotent_accounting)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    const CScript script{CScript{} << OP_TRUE};
    Fund(fixture.parent, 119, 3000, 1, false, script);
    const auto record = SyntheticJournal(fixture.anchor, uint256{uint8_t{154}}, Prevout(119),
        Coin{CTxOut{3000, script}, 1, false}, 220, 221, 201, 600);
    const std::vector<dna::RXUTXOJournal> chosen{record};
    const fs::path directory{m_path_root / "dna-rx-store-crashes"};

    CCoinsViewCache empty{&fixture.parent};
    const auto initial = dna::ReadRXStorePrototype(directory, empty, fixture.anchor);
    BOOST_REQUIRE(initial);
    BOOST_CHECK_EQUAL(initial->generation, 0U);
    BOOST_CHECK(empty.GetBestBlock() == fixture.anchor);

    BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
        chosen, 0, dna::RXStoreFault::AFTER_JOURNALS));
    CCoinsViewCache after_records{&fixture.parent};
    const auto uncommitted = dna::ReadRXStorePrototype(directory, after_records, fixture.anchor);
    BOOST_REQUIRE(uncommitted);
    BOOST_CHECK_EQUAL(uncommitted->generation, 0U);
    BOOST_CHECK(after_records.HaveCoin(Prevout(119)));

    BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
        chosen, 0, dna::RXStoreFault::AFTER_MANIFEST_SYNC));
    CCoinsViewCache after_sync{&fixture.parent};
    const auto unswitched = dna::ReadRXStorePrototype(directory, after_sync, fixture.anchor);
    BOOST_REQUIRE(unswitched);
    BOOST_CHECK_EQUAL(unswitched->generation, 0U);
    BOOST_CHECK(after_sync.HaveCoin(Prevout(119)));

    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, chosen, 0));
    CCoinsViewCache published{&fixture.parent};
    const auto first = dna::ReadRXStorePrototype(directory, published, fixture.anchor);
    BOOST_REQUIRE(first);
    BOOST_CHECK_EQUAL(first->rx_fees_total, 600);
    BOOST_CHECK_EQUAL(first->coinbase_claim_total, 50 * COIN + 600);
    BOOST_CHECK_EQUAL(first->generation, 1U);

    // Repeating an identical request cannot count the same SHA/RX fees twice.
    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, chosen, 1));
    CCoinsViewCache repeated{&fixture.parent};
    const auto same = dna::ReadRXStorePrototype(directory, repeated, fixture.anchor);
    BOOST_REQUIRE(same);
    BOOST_CHECK_EQUAL(same->generation, 1U);
    BOOST_CHECK_EQUAL(same->rx_fees_total, 600);

    BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
        std::span<const dna::RXUTXOJournal>{}, 1, dna::RXStoreFault::AFTER_MANIFEST_PUBLISH));
    CCoinsViewCache after_publish{&fixture.parent};
    const auto second = dna::ReadRXStorePrototype(directory, after_publish, fixture.anchor);
    BOOST_REQUIRE(second);
    BOOST_CHECK_EQUAL(second->generation, 2U);
    BOOST_CHECK(second->active.empty());
    BOOST_CHECK(after_publish.HaveCoin(Prevout(119)));
}

BOOST_AUTO_TEST_CASE(rx_store_fail_closed_on_corrupt_manifest_or_journal)
{
    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    const CScript script{CScript{} << OP_TRUE};
    Fund(fixture.parent, 120, 3000, 1, false, script);
    const auto record = SyntheticJournal(fixture.anchor, uint256{uint8_t{155}}, Prevout(120),
        Coin{CTxOut{3000, script}, 1, false}, 230, 231, 201, 600);
    const std::vector<dna::RXUTXOJournal> chosen{record};
    const fs::path directory{m_path_root / "dna-rx-store-tamper"};
    BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, chosen, 0));

    const auto modify_byte = [](const fs::path& path) {
        std::fstream f{path, std::ios::binary | std::ios::in | std::ios::out};
        if (!f.good()) return false;
        char value{};
        f.read(&value, 1);
        f.seekp(0);
        value ^= 0x01;
        f.write(&value, 1);
        return f.good();
    };
    const fs::path journal_path{StoredJournalPath(directory, record)};
    BOOST_REQUIRE(modify_byte(journal_path));
    CCoinsViewCache journal_fail{&fixture.parent};
    BOOST_CHECK(!dna::ReadRXStorePrototype(directory, journal_fail, fixture.anchor));
    BOOST_CHECK(journal_fail.GetBestBlock() == fixture.anchor);
    BOOST_CHECK(journal_fail.HaveCoin(Prevout(120)));
    BOOST_CHECK(!journal_fail.HaveCoin(Prevout(230)));
    BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, chosen, 1));

    // The published manifest itself is also checksummed and fail-closed.
    const fs::path other{m_path_root / "dna-rx-store-manifest-tamper"};
    BOOST_REQUIRE(dna::CommitRXStorePrototype(other, fixture.parent, fixture.anchor, chosen, 0));
    BOOST_REQUIRE(modify_byte(other / "active.manifest"));
    CCoinsViewCache manifest_fail{&fixture.parent};
    BOOST_CHECK(!dna::ReadRXStorePrototype(other, manifest_fail, fixture.anchor));
    BOOST_CHECK(manifest_fail.GetBestBlock() == fixture.anchor);
    BOOST_CHECK(manifest_fail.HaveCoin(Prevout(120)));

    const fs::path wrong{m_path_root / "dna-rx-store-wrong-anchor"};
    auto wrong_record = record;
    wrong_record.sha_parent = uint256{uint8_t{156}};
    BOOST_CHECK(!dna::CommitRXStorePrototype(wrong, fixture.parent, fixture.anchor,
        std::span<const dna::RXUTXOJournal>{&wrong_record, 1}, 0));
    BOOST_CHECK(!std::filesystem::exists(wrong / "active.manifest"));
    BOOST_CHECK(fixture.parent.HaveCoin(Prevout(120)));
}

// The Windows driver runs ONLY this test in separate test_bitcoin processes,
// one stage per process. Its directory is outside BasicTestingSetup's temporary
// root and is explicitly passed by the driver; no production node is involved.
BOOST_AUTO_TEST_CASE(rx_store_external_restart_phase)
{
    const char* stage_env{std::getenv("BTCN2_RX_RESTART_PHASE")};
    if (!stage_env) return; // Ordinary unit-test runs do not touch a shared path.
    const char* directory_env{std::getenv("BTCN2_RX_RESTART_DIR")};
    BOOST_REQUIRE(directory_env && *directory_env);
    const std::string stage{stage_env};
    const fs::path directory{fs::u8path(directory_env)};

    Fixture fixture{CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus()};
    const CScript script{CScript{} << OP_TRUE};
    Fund(fixture.parent, 118, 3000, 1, false, script);
    const Coin funding{CTxOut{3000, script}, 1, false};
    const uint256 a1_hash{uint8_t{150}}, a2_hash{uint8_t{151}};
    const uint256 b1_hash{uint8_t{152}}, b2_hash{uint8_t{153}};
    const auto a1 = SyntheticJournal(fixture.anchor, a1_hash, Prevout(118), funding, 200, 201, 201, 600);
    const auto a2 = SyntheticJournal(a1_hash, a2_hash, Prevout(200),
        Coin{CTxOut{2400, script}, 201, false}, 202, 203, 202, 500);
    const auto b1 = SyntheticJournal(fixture.anchor, b1_hash, Prevout(118), funding, 210, 211, 201, 700);
    const auto b2 = SyntheticJournal(b1_hash, b2_hash, Prevout(210),
        Coin{CTxOut{2300, script}, 201, false}, 212, 213, 202, 400);
    const std::vector<dna::RXUTXOJournal> branch_a{a1, a2};
    const std::vector<dna::RXUTXOJournal> branch_b{b1, b2};

    const auto check_state = [&](uint64_t generation, char branch) {
        CCoinsViewCache scratch{&fixture.parent};
        const auto state = dna::ReadRXStorePrototype(directory, scratch, fixture.anchor);
        BOOST_REQUIRE(state);
        BOOST_CHECK_EQUAL(state->generation, generation);
        BOOST_CHECK(state->base_sha == fixture.anchor);
        BOOST_CHECK_EQUAL(state->sha_fees_total, 0);
        BOOST_CHECK(scratch.GetBestBlock() == state->sha_tip);
        BOOST_CHECK(fixture.parent.HaveCoin(Prevout(118)));
        BOOST_CHECK(fixture.parent.GetBestBlock() == fixture.anchor);
        if (branch == '0') {
            BOOST_CHECK(state->sha_tip == fixture.anchor);
            BOOST_CHECK(state->active.empty());
            BOOST_CHECK_EQUAL(state->rx_fees_total, 0);
            BOOST_CHECK_EQUAL(state->coinbase_claim_total, 0);
            BOOST_CHECK(scratch.HaveCoin(Prevout(118)));
            BOOST_CHECK(!scratch.HaveCoin(Prevout(202)));
            BOOST_CHECK(!scratch.HaveCoin(Prevout(212)));
        } else {
            BOOST_CHECK_EQUAL(state->active.size(), 2U);
            BOOST_CHECK_EQUAL(state->rx_fees_total, 1100);
            BOOST_CHECK_EQUAL(state->coinbase_claim_total, 100 * COIN + 1100);
            BOOST_CHECK(!scratch.HaveCoin(Prevout(118)));
            if (branch == 'A') {
                BOOST_CHECK(state->sha_tip == a2_hash);
                BOOST_CHECK_EQUAL(scratch.AccessCoin(Prevout(202)).out.nValue, 1900);
                BOOST_CHECK(scratch.AccessCoin(Prevout(201)).IsCoinBase());
                BOOST_CHECK(scratch.AccessCoin(Prevout(203)).IsCoinBase());
                BOOST_CHECK(!scratch.HaveCoin(Prevout(212)));
            } else {
                BOOST_CHECK(state->sha_tip == b2_hash);
                BOOST_CHECK_EQUAL(scratch.AccessCoin(Prevout(212)).out.nValue, 1900);
                BOOST_CHECK(scratch.AccessCoin(Prevout(211)).IsCoinBase());
                BOOST_CHECK(scratch.AccessCoin(Prevout(213)).IsCoinBase());
                BOOST_CHECK(!scratch.HaveCoin(Prevout(202)));
            }
        }
    };

    if (stage == "publish_a") {
        // A legacy, abandoned .tmp from a crashed writer must not block retry.
        BOOST_REQUIRE(std::filesystem::exists(directory));
        fs::path orphan{StoredJournalPath(directory, a1)};
        orphan += ".tmp";
        std::ofstream leftover{orphan, std::ios::binary};
        leftover << "interrupted writer";
        leftover.close();
        BOOST_REQUIRE(std::filesystem::exists(orphan));
        BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_a, 0));
        check_state(1, 'A');
    } else if (stage == "read_a_1") {
        check_state(1, 'A');
    } else if (stage == "fail_after_journals_b") {
        BOOST_REQUIRE(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
            branch_b, 1, dna::RXStoreFault::AFTER_JOURNALS));
        std::_Exit(77); // Abrupt termination; the next process must recover branch A.
    } else if (stage == "fail_after_sync_b") {
        BOOST_REQUIRE(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
            branch_b, 1, dna::RXStoreFault::AFTER_MANIFEST_SYNC));
        std::_Exit(77); // Manifest staged and synced, but not published.
    } else if (stage == "publish_b") {
        BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_b, 1));
        check_state(2, 'B');
    } else if (stage == "read_b_2") {
        check_state(2, 'B');
    } else if (stage == "reject_stale") {
        BOOST_CHECK(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_a, 1));
        check_state(2, 'B');
    } else if (stage == "fail_after_publish_a") {
        BOOST_REQUIRE(!dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
            branch_a, 2, dna::RXStoreFault::AFTER_MANIFEST_PUBLISH));
        std::_Exit(77); // Manifest published; a fresh process must observe A.
    } else if (stage == "read_a_3") {
        check_state(3, 'A');
    } else if (stage == "idempotent_a") {
        BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor, branch_a, 3));
        check_state(3, 'A');
    } else if (stage == "undo_to_base") {
        BOOST_REQUIRE(dna::CommitRXStorePrototype(directory, fixture.parent, fixture.anchor,
            std::span<const dna::RXUTXOJournal>{}, 3));
        check_state(4, '0');
    } else if (stage == "read_base_4") {
        check_state(4, '0');
    } else {
        BOOST_FAIL("Unknown external restart stage: " << stage);
    }
}

BOOST_AUTO_TEST_SUITE_END()
