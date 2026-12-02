// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_history.h>
#include <dna/rx_randomx.h>
#include <dna/sha_checkpoint.h>

#include <chainparams.h>
#include <consensus/merkle.h>
#include <consensus/tx_verify.h>
#include <policy/policy.h>
#include <pow.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <stdexcept>

BOOST_FIXTURE_TEST_SUITE(dna_rx_history_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(audited_checkpoints_preserve_rx_difficulty_over_empty_sha_epoch)
{
    const auto chain = CreateChainParams(*m_node.args, ChainType::REGTEST);
    const auto& consensus = chain->GetConsensus();
    const CBlockHeader genesis = chain->GenesisBlock().GetBlockHeader();
    const dna::RXWindowRetargetConfig window{30, 2, 4};

    dna::RXTarget initial{};
    initial.fill(0xff);
    initial[0] = 0x1f;
    dna::RXTarget cap{};
    cap.fill(0xff);

    const auto make_rx = [&](const uint256& anchor,
                             std::span<const uint32_t> timestamps,
                             std::span<const dna::RXTarget> targets,
                             std::span<const std::vector<CTransactionRef>> bodies = {}) {
        std::vector<dna::RXHeader> result;
        dna::RXLightVerifier verifier{anchor};
        if (!verifier.Ready() || timestamps.size() != targets.size() ||
            (!bodies.empty() && bodies.size() != timestamps.size())) {
            throw std::runtime_error("no RandomX VM or mismatched fixture");
        }
        for (size_t i = 0; i < timestamps.size(); ++i) {
            dna::RXHeader header;
            header.sha_anchor = anchor;
            header.seed_id = dna::RXPrototypeSeed(anchor);
            header.sequence = i;
            header.time = timestamps[i];
            header.target_be = targets[i];
            if (!bodies.empty()) {
                const auto root = dna::ComputeRXBodyRoot(bodies[i]);
                if (!root) throw std::runtime_error("invalid RX transaction fixture");
                header.tx_merkle_root = *root;
            }
            if (i) header.prev_rx = dna::RXBlockId(result.back());
            bool found{false};
            for (uint64_t nonce = 0; nonce < 512; ++nonce) {
                header.nonce = nonce;
                dna::RXTarget digest{};
                if (!verifier.Calculate(header, digest)) break;
                if (digest <= header.target_be) {
                    found = true;
                    break;
                }
            }
            if (!found) throw std::runtime_error("could not mine regtest RX fixture");
            result.push_back(header);
        }
        return result;
    };

    const auto make_sha = [&](const uint256& parent, uint32_t time, int height,
                              std::span<const dna::RXHeader> prefix,
                              std::span<const CTransactionRef> extra_txs = {}) {
        const auto commitment = dna::BuildRXPrefixCommitment(parent, prefix);
        if (!commitment) throw std::runtime_error("invalid fixture commitment");
        CMutableTransaction coinbase;
        coinbase.vin.resize(1);
        coinbase.vin[0].scriptSig = CScript{} << height << OP_2;
        coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
        coinbase.vout.emplace_back(0, dna::BuildSHACheckpointScriptPrototype(*commitment));
        CBlock block;
        block.nVersion = 4;
        block.hashPrevBlock = parent;
        block.nTime = time;
        block.nBits = genesis.nBits; // Easy regtest PoW, not Bitcoin difficulty 1.
        block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
        for (const auto& tx : extra_txs) block.vtx.push_back(tx);
        block.hashMerkleRoot = BlockMerkleRoot(block);
        bool mined{false};
        for (uint32_t nonce = 0; nonce < 100000; ++nonce) {
            block.nNonce = nonce;
            if (CheckProofOfWork(block.GetHash(), block.nBits, consensus)) {
                mined = true;
                break;
            }
        }
        if (!mined) throw std::runtime_error("could not mine regtest SHA fixture");
        return block;
    };

    const std::array<uint32_t, 3> first_times{
        genesis.nTime + 30, genesis.nTime + 60, genesis.nTime + 150};
    const std::array<dna::RXTarget, 3> first_targets{initial, initial, initial};
    const auto first = make_rx(genesis.GetHash(), first_times, first_targets);
    const CBlock sha1 = make_sha(genesis.GetHash(), genesis.nTime + 600, 1, first);

    // Even an empty SHA checkpoint MUST be accounted for in the contiguous
    // ancestry: it does not reset or advance the RX retarget window.
    const std::vector<dna::RXHeader> empty;
    const CBlock sha2 = make_sha(sha1.GetHash(), sha1.nTime + 600, 2, empty);

    const auto target3 = dna::CalculateRXWindowTargetPrototype(initial, cap, first_times, window);
    BOOST_REQUIRE(target3);
    const std::array<uint32_t, 2> second_times{sha2.nTime + 30, sha2.nTime + 60};
    const std::array<uint32_t, 3> crossing_times{
        first_times[1], first_times[2], second_times[0]};
    const auto target4 = dna::CalculateRXWindowTargetPrototype(*target3, cap, crossing_times, window);
    BOOST_REQUIRE(target4);
    const std::array<dna::RXTarget, 2> second_targets{*target3, *target4};
    const auto second = make_rx(sha2.GetHash(), second_times, second_targets);
    const CBlock sha3 = make_sha(sha2.GetHash(), sha2.nTime + 600, 3, second);

    const std::array<std::vector<CTransactionRef>, 3> first_bodies{};
    const std::array<std::vector<CTransactionRef>, 2> second_bodies{};
    const std::array<CBlockHeader, 4> headers{
        genesis, sha1.GetBlockHeader(), sha2.GetBlockHeader(), sha3.GetBlockHeader()};
    const std::array<dna::RXCheckpointedEpochPrototype, 3> epochs{{
        {&sha1, first, first_bodies},
        {&sha2, empty, {}},
        {&sha3, second, second_bodies},
    }};
    const dna::RXHistoricalVerificationBudgetPrototype budget{
        /*max_sha_headers=*/4, /*max_total_rx_headers=*/5,
        /*max_total_rx_tx_weight=*/10000,
        /*validation_time_seconds=*/sha3.nTime,
        /*timestamp_policy=*/dna::RXTimestampCandidateConfig{}};

    const auto verify = [&](const auto& h, const auto& e, const auto& b,
                            const auto& difficulty_window) {
        return dna::VerifyRXCheckpointedHistoryPrototype(
            h, e, initial, cap, difficulty_window, b, consensus);
    };
    const auto accepted = verify(headers, epochs, budget, window);
    BOOST_REQUIRE(accepted);
    BOOST_CHECK(accepted->sha_tip == sha3.GetHash());
    BOOST_CHECK_EQUAL(accepted->total_rx_blocks, 5U);
    BOOST_CHECK_EQUAL(accepted->targets_by_epoch.size(), 3U);
    BOOST_CHECK(accepted->targets_by_epoch[1].empty());
    BOOST_CHECK(accepted->targets_by_epoch[2][0] == *target3);
    BOOST_CHECK(accepted->targets_by_epoch[2][1] == *target4);
    BOOST_CHECK(*target3 != initial); // RX difficulty was not reset at anchor.

    // The stronger audit independently builds every settled UTXO from an
    // empty genesis state and checks SHA height/script/fee/coinbase context.
    const dna::RXHistoricalUTXORulesPrototype rule{
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE,
        /*sha_segwit_active=*/true, /*max_rx_blocks=*/8,
        /*max_combined_tx_weight=*/MAX_BLOCK_WEIGHT};
    const std::array<dna::RXHistoricalUTXORulesPrototype, 3> rules{rule, rule, rule};
    const auto settled = dna::VerifyRXCheckpointedUTXOHistoryPrototype(
        headers, epochs, initial, cap, window, budget, rules, consensus);
    BOOST_REQUIRE(settled);
    BOOST_CHECK_EQUAL(settled->settlements.size(), 3U);
    BOOST_CHECK_EQUAL(settled->total_coinbase_claimed, 3 * 50 * COIN);
    BOOST_CHECK_EQUAL(settled->total_rx_fees, 0);
    BOOST_CHECK(settled->proofs.sha_tip == sha3.GetHash());
    auto missing_rules = rules;
    missing_rules[1].max_combined_tx_weight = 0;
    BOOST_CHECK(!dna::VerifyRXCheckpointedUTXOHistoryPrototype(
        headers, epochs, initial, cap, window, budget, missing_rules, consensus));

    // Missing/reordered SHA epochs, even empty ones, must fail.
    BOOST_CHECK(!verify(std::span<const CBlockHeader>{headers.data(), 3}, epochs, budget, window));
    BOOST_CHECK(!verify(headers, std::span<const dna::RXCheckpointedEpochPrototype>{epochs.data(), 2}, budget, window));
    auto swapped = epochs;
    std::swap(swapped[1], swapped[2]);
    BOOST_CHECK(!verify(headers, swapped, budget, window));

    // Tampering with a validated SHA header or any RX proof/target changes
    // the SHA checkpoint commitment and must be detected.
    auto changed_headers = headers;
    changed_headers[1].nTime++;
    BOOST_CHECK(!verify(changed_headers, epochs, budget, window));
    auto changed_rx = first;
    changed_rx[0].nonce++;
    auto changed_epochs = epochs;
    changed_epochs[0].rx_headers = changed_rx;
    BOOST_CHECK(!verify(headers, changed_epochs, budget, window));
    auto changed_second = second;
    changed_second[0].target_be = initial;
    changed_epochs = epochs;
    changed_epochs[2].rx_headers = changed_second;
    BOOST_CHECK(!verify(headers, changed_epochs, budget, window));

    // A resource cap, invalid timestamp policy, or retarget configuration
    // cannot be silently bypassed by the apparent SHA checkpoint hash.
    auto limited = budget;
    limited.max_total_rx_headers = 4;
    BOOST_CHECK(!verify(headers, epochs, limited, window));
    limited = budget;
    limited.max_sha_headers = 3;
    BOOST_CHECK(!verify(headers, epochs, limited, window));
    limited = budget;
    limited.max_total_rx_tx_weight = 0;
    BOOST_CHECK(!verify(headers, epochs, limited, window));
    limited = budget;
    limited.timestamp_policy.median_window = 0;
    BOOST_CHECK(!verify(headers, epochs, limited, window));
    auto invalid_window = window;
    invalid_window.window_blocks = 1;
    BOOST_CHECK(!verify(headers, epochs, budget, invalid_window));

    // Distinct transactions in different SHA epochs can spend the same
    // historical outpoint, even though each isolated epoch passes its own
    // context-free transaction checks. The complete history must reject it.
    CMutableTransaction tx_a;
    tx_a.vin.emplace_back(COutPoint{Txid::FromUint256(genesis.GetHash()), 7}, CScript{} << OP_TRUE);
    tx_a.vout.emplace_back(1, CScript{} << OP_TRUE);
    CMutableTransaction tx_b = tx_a;
    tx_b.vout[0].nValue = 2;
    const std::array<CTransactionRef, 1> a_txs{MakeTransactionRef(std::move(tx_a))};
    const std::array<CTransactionRef, 1> b_txs{MakeTransactionRef(std::move(tx_b))};
    const CBlock spent_once = make_sha(genesis.GetHash(), genesis.nTime + 600, 1,
                                       empty, a_txs);
    const CBlock no_repeat = make_sha(spent_once.GetHash(), spent_once.nTime + 600,
                                      2, empty);
    const std::array<CBlockHeader, 3> valid_headers{genesis,
        spent_once.GetBlockHeader(), no_repeat.GetBlockHeader()};
    const std::array<dna::RXCheckpointedEpochPrototype, 2> valid_epochs{{
        {&spent_once, empty, {}}, {&no_repeat, empty, {}}
    }};
    BOOST_CHECK(verify(valid_headers, valid_epochs, budget, window));

    const CBlock repeated_spend = make_sha(spent_once.GetHash(), spent_once.nTime + 600,
                                            2, empty, b_txs);
    const std::array<CBlockHeader, 3> conflicting_headers{genesis,
        spent_once.GetBlockHeader(), repeated_spend.GetBlockHeader()};
    const std::array<dna::RXCheckpointedEpochPrototype, 2> conflicting_epochs{{
        {&spent_once, empty, {}}, {&repeated_spend, empty, {}}
    }};
    BOOST_CHECK(!verify(conflicting_headers, conflicting_epochs, budget, window));

    // A real spend of SHA coinbase at height 100 is too early (99 SHA blocks).
    // The same outpoint becomes valid for an RX transaction settled at height
    // 101, demonstrating that RX block count never advances coinbase maturity.
    std::vector<CBlock> issuance;
    issuance.reserve(101);
    std::vector<CBlockHeader> maturity_headers{genesis};
    maturity_headers.reserve(102);
    std::vector<dna::RXCheckpointedEpochPrototype> maturity_epochs;
    maturity_epochs.reserve(101);
    std::vector<dna::RXHistoricalUTXORulesPrototype> maturity_rules(101, rule);
    for (int height = 1; height < 100; ++height) {
        const auto parent = maturity_headers.back().GetHash();
        issuance.push_back(make_sha(parent, maturity_headers.back().nTime + 600,
                                    height, empty));
        maturity_headers.push_back(issuance.back().GetBlockHeader());
        maturity_epochs.push_back({&issuance.back(), empty, {}});
    }

    CMutableTransaction spend;
    spend.vin.emplace_back(COutPoint{issuance.front().vtx[0]->GetHash(), 0});
    spend.vout.emplace_back(50 * COIN - 500, CScript{} << OP_TRUE);
    const auto spending_tx = MakeTransactionRef(std::move(spend));
    const std::array<CTransactionRef, 1> spend_in_sha{spending_tx};
    const CBlock premature = make_sha(maturity_headers.back().GetHash(),
        maturity_headers.back().nTime + 600, 100, empty, spend_in_sha);
    issuance.push_back(premature);
    maturity_headers.push_back(premature.GetBlockHeader());
    maturity_epochs.push_back({&issuance.back(), empty, {}});
    auto maturity_budget = budget;
    maturity_budget.max_sha_headers = 102;
    maturity_budget.max_total_rx_headers = 1;
    maturity_budget.validation_time_seconds = premature.nTime + 600;
    BOOST_CHECK(!dna::VerifyRXCheckpointedUTXOHistoryPrototype(
        maturity_headers, maturity_epochs, initial, cap, window,
        maturity_budget, std::span{maturity_rules}.first(100), consensus));

    // Replace only the experimental branch tip; reserve() keeps all block
    // pointers in maturity_epochs valid after the new SHA/RX checkpoint.
    issuance.back() = make_sha(maturity_headers[99].GetHash(), premature.nTime,
                               100, empty);
    maturity_headers.back() = issuance.back().GetBlockHeader();
    const std::array<std::vector<CTransactionRef>, 1> mature_body{{{spending_tx}}};
    const std::array<uint32_t, 1> mature_time{issuance.back().nTime + 30};
    const std::array<dna::RXTarget, 1> mature_target{initial};
    const auto mature_rx = make_rx(issuance.back().GetHash(), mature_time,
                                   mature_target, mature_body);
    issuance.push_back(make_sha(issuance[99].GetHash(), issuance[99].nTime + 600,
                                101, mature_rx));
    maturity_headers.push_back(issuance.back().GetBlockHeader());
    maturity_epochs.push_back({&issuance.back(), mature_rx, mature_body});
    maturity_budget.validation_time_seconds = issuance.back().nTime;
    const auto mature_history = dna::VerifyRXCheckpointedUTXOHistoryPrototype(
        maturity_headers, maturity_epochs, initial, cap, window,
        maturity_budget, maturity_rules, consensus);
    BOOST_REQUIRE(mature_history);
    BOOST_CHECK_EQUAL(mature_history->settlements.size(), 101U);
    BOOST_CHECK_EQUAL(mature_history->settlements.back().rx_transactions, 1U);
    BOOST_CHECK_EQUAL(mature_history->total_rx_fees, 500);
    BOOST_CHECK_EQUAL(mature_history->total_coinbase_claimed, 101 * 50 * COIN);
}

BOOST_AUTO_TEST_SUITE_END()
