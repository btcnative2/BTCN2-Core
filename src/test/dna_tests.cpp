// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx.h>
#include <dna/rx_body.h>
#include <dna/sha_checkpoint.h>

#include <arith_uint256.h>
#include <chain.h>
#include <chainparams.h>
#include <consensus/merkle.h>
#include <consensus/consensus.h>
#include <hash.h>
#include <pow.h>
#include <primitives/block.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(dna_tests, BasicTestingSetup)

static dna::RXHeader MakeRXHeader(const uint256& anchor)
{
    dna::RXHeader h;
    h.sha_anchor = anchor;
    h.seed_id = dna::RXPrototypeSeed(anchor);
    h.time = 1795000000;
    h.target_be.fill(0xff);
    h.nonce = 1;
    return h;
}

static dna::RXTarget SmallRXTarget(uint64_t value)
{
    dna::RXTarget result{};
    for (size_t i = 0; i < 8; ++i) {
        result[31 - i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
    return result;
}

BOOST_AUTO_TEST_CASE(sha_witness_commitment_uses_explicit_activation_and_bip141_hash)
{
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);

    CBlock block;
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    BOOST_CHECK(dna::CheckSHAWitnessCommitmentPrototype(block, false));
    BOOST_CHECK(dna::CheckSHAWitnessCommitmentPrototype(block, true));

    CMutableTransaction spend;
    spend.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{38}), 0});
    spend.vout.emplace_back(1, CScript{} << OP_TRUE);
    spend.vin[0].scriptWitness.stack.push_back({0x01});
    block.vtx.push_back(MakeTransactionRef(std::move(spend)));
    BOOST_CHECK(!dna::CheckSHAWitnessCommitmentPrototype(block, false));
    BOOST_CHECK(!dna::CheckSHAWitnessCommitmentPrototype(block, true));

    const std::vector<unsigned char> reserved(32, 0x42);
    uint256 digest = BlockWitnessMerkleRoot(block);
    CHash256().Write(digest).Write(reserved).Finalize(digest);
    std::vector<unsigned char> payload{0xaa, 0x21, 0xa9, 0xed};
    payload.insert(payload.end(), digest.begin(), digest.end());

    CMutableTransaction with_commitment{*block.vtx[0]};
    with_commitment.vin[0].scriptWitness.stack.push_back(reserved);
    with_commitment.vout.emplace_back(0, CScript{} << OP_RETURN << payload);
    block.vtx[0] = MakeTransactionRef(std::move(with_commitment));
    BOOST_CHECK(dna::CheckSHAWitnessCommitmentPrototype(block, true));
    BOOST_CHECK(!dna::CheckSHAWitnessCommitmentPrototype(block, false));

    CBlock modified_witness = block;
    CMutableTransaction changed_spend{*modified_witness.vtx[1]};
    changed_spend.vin[0].scriptWitness.stack[0][0] ^= 1;
    modified_witness.vtx[1] = MakeTransactionRef(std::move(changed_spend));
    BOOST_CHECK(!dna::CheckSHAWitnessCommitmentPrototype(modified_witness, true));
    BOOST_CHECK(block.vtx[1]->GetHash() == modified_witness.vtx[1]->GetHash());

    CBlock wrong_nonce = block;
    CMutableTransaction changed_coinbase{*wrong_nonce.vtx[0]};
    changed_coinbase.vin[0].scriptWitness.stack[0].pop_back();
    wrong_nonce.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    BOOST_CHECK(!dna::CheckSHAWitnessCommitmentPrototype(wrong_nonce, true));

    CBlock highest_wins = block;
    CMutableTransaction multiple{*highest_wins.vtx[0]};
    multiple.vout.emplace_back(0, multiple.vout.back().scriptPubKey);
    multiple.vout[1].scriptPubKey[9] ^= 1;
    highest_wins.vtx[0] = MakeTransactionRef(std::move(multiple));
    BOOST_CHECK(dna::CheckSHAWitnessCommitmentPrototype(highest_wins, true));
}

BOOST_AUTO_TEST_CASE(sha_contextual_height_version_time_and_finality_use_sha_parent)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();
    BOOST_REQUIRE_EQUAL(consensus.BIP34Height, 1);
    BOOST_REQUIRE_EQUAL(consensus.CSVHeight, 1);

    CBlockIndex parent{CBlockHeader{}};
    parent.nHeight = 0;
    parent.nTime = 1795000000;
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    CBlock block;
    block.nTime = parent.nTime + 600;
    block.nVersion = 4;
    block.vtx.push_back(MakeTransactionRef(coinbase));
    const auto passes = [&] {
        return dna::CheckSHAContextualPrototype(block, parent, block.nTime, consensus);
    };
    BOOST_CHECK(passes());
    BOOST_CHECK(!dna::CheckSHAContextualPrototype(block, parent,
        static_cast<int64_t>(block.nTime) - MAX_FUTURE_BLOCK_TIME - 1, consensus));

    block.nVersion = 1;
    BOOST_CHECK(!passes()); // BIP34/BIP66/BIP65 require modern version on regtest.
    block.nVersion = 2;
    BOOST_CHECK(!passes());
    block.nVersion = 3;
    BOOST_CHECK(!passes());
    block.nVersion = 4;

    CMutableTransaction wrong_coinbase{*block.vtx[0]};
    wrong_coinbase.vin[0].scriptSig = CScript{} << OP_2 << OP_2;
    block.vtx[0] = MakeTransactionRef(wrong_coinbase);
    BOOST_CHECK(!passes()); // Correctly sized script with a wrong BIP34 height.
    block.vtx[0] = MakeTransactionRef(coinbase);

    block.nTime = parent.nTime;
    BOOST_CHECK(!passes()); // SHA median-time-past is exclusive.
    block.nTime = parent.nTime + 600;

    CMutableTransaction nonfinal;
    nonfinal.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{7}), 0});
    nonfinal.vin[0].nSequence = 0;
    nonfinal.vout.emplace_back(1, CScript{} << OP_TRUE);
    nonfinal.nLockTime = parent.nTime + 1;
    block.vtx.push_back(MakeTransactionRef(nonfinal));
    BOOST_CHECK(!passes()); // BIP113 uses SHA parent's MTP, not RX time.
    consensus.CSVHeight = 10;
    BOOST_CHECK(passes()); // Before CSV, Bitcoin uses the candidate SHA nTime.
    consensus.CSVHeight = 1;
    nonfinal.nLockTime = parent.nTime - 1;
    block.vtx.back() = MakeTransactionRef(nonfinal);
    BOOST_CHECK(passes());
}

BOOST_AUTO_TEST_CASE(sha_contextual_bip94_rejects_timewarp_only_at_boundary)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();
    // Native2's proposed SHA schedule is 2,016 blocks.  Stock Bitcoin
    // regtest uses a shorter 144-block retarget interval, so isolate the
    // proposed schedule in this fixture without changing network params.
    consensus.nPowTargetSpacing = 10 * 60;
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.enforce_BIP94 = true; // Standalone candidate policy, not a network change.
    BOOST_REQUIRE_EQUAL(consensus.DifficultyAdjustmentInterval(), 2016);

    // A synthetically late SHA parent can still have a much earlier MTP.
    // Thus the BIP94 rule is an independent check, not merely MTP validation.
    std::array<CBlockIndex, 11> history{};
    for (size_t i = 0; i < history.size(); ++i) {
        history[i].nHeight = 2005 + static_cast<int>(i);
        history[i].nTime = 1795000000 + static_cast<uint32_t>(i) * 60;
        history[i].pprev = i ? &history[i - 1] : nullptr;
    }
    const CBlockIndex& parent = history.back();
    history.back().nTime += 5000;

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << 2016 << OP_1;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);

    CBlock block;
    block.nVersion = 4;
    block.nTime = parent.nTime - MAX_TIMEWARP - 1;
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    BOOST_REQUIRE(block.GetBlockTime() > parent.GetMedianTimePast());
    BOOST_CHECK(!dna::CheckSHAContextualPrototype(block, parent, parent.nTime, consensus));

    block.nTime = parent.nTime - MAX_TIMEWARP;
    BOOST_CHECK(dna::CheckSHAContextualPrototype(block, parent, parent.nTime, consensus));

    consensus.enforce_BIP94 = false;
    block.nTime = parent.nTime - MAX_TIMEWARP - 1;
    BOOST_CHECK(dna::CheckSHAContextualPrototype(block, parent, parent.nTime, consensus));
}

BOOST_AUTO_TEST_CASE(sha_candidate_bits_come_from_2016_sha_ancestors)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    BOOST_REQUIRE_EQUAL(consensus.DifficultyAdjustmentInterval(), 2016);

    // Isolated synthetic SHA index: these entries illustrate the schedule,
    // not authenticated blocks or a connected mainnet chain.
    std::vector<CBlockIndex> history(4032);
    for (int height = 0; height < 4032; ++height) {
        history[height].nHeight = height;
        history[height].pprev = height ? &history[height - 1] : nullptr;
        history[height].nBits = 0x1e01ffff;
        history[height].nTime = 1793942580 + height * 600;
    }
    CBlockHeader proposed;
    proposed.nTime = history.back().nTime + 600;

    proposed.nBits = 0x1e01ffff;
    BOOST_CHECK(dna::CheckSHAPowSchedulePrototype(proposed, history[2014],
                                                 proposed.nBits, consensus)); // Child 2015.
    BOOST_CHECK(!dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                  proposed.nBits, consensus)); // Child 2016.

    proposed.nBits = 0x1e01ffbd;
    BOOST_CHECK(dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                 proposed.nBits, consensus)); // First retarget.
    BOOST_CHECK(dna::CheckSHAPowSchedulePrototype(proposed, history[4031],
                                                 proposed.nBits, consensus)); // Second retarget.
    BOOST_CHECK(!dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                  0x1e01ffff, consensus)); // Caller cannot override.

    // A broken index path must fail without relying on GetAncestor assertions.
    CBlockIndex* saved = history[2015].pprev;
    history[2015].pprev = nullptr;
    BOOST_CHECK(!dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                  proposed.nBits, consensus));
    history[2015].pprev = saved;

    proposed.nTime = history[2015].GetMedianTimePast();
    BOOST_CHECK(!dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                  proposed.nBits, consensus));
    proposed.nTime = history.back().nTime + 600;
    history[2015].nBits = 0;
    BOOST_CHECK(!dna::CheckSHAPowSchedulePrototype(proposed, history[2015],
                                                  proposed.nBits, consensus));
}

static bool MineRegtestSHAHeader(CBlockHeader& header, const Consensus::Params& consensus)
{
    for (uint32_t nonce = 0; nonce < 100000; ++nonce) {
        header.nNonce = nonce;
        if (CheckProofOfWork(header.GetHash(), header.nBits, consensus)) return true;
    }
    return false;
}

BOOST_AUTO_TEST_CASE(sha_header_audit_pins_genesis_and_rejects_unverified_ancestry)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::REGTEST);
    const auto& consensus = params->GetConsensus();
    const CBlockHeader genesis = params->GenesisBlock().GetBlockHeader();
    const int64_t clock = genesis.GetBlockTime() + 600;

    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype({}, clock, consensus));
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype({&genesis, 1}, -1, consensus));

    std::vector<CBlockHeader> headers{genesis};
    auto audited = dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus);
    BOOST_REQUIRE(audited);
    BOOST_CHECK_EQUAL(audited->height, 0);
    BOOST_CHECK(audited->hash == consensus.hashGenesisBlock);
    BOOST_CHECK(audited->chainwork == GetBlockProof(CBlockIndex{genesis}));

    auto mismatched_consensus = consensus;
    mismatched_consensus.hashGenesisBlock = uint256{45};
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock,
                                                                 mismatched_consensus));

    CBlockHeader child;
    child.nVersion = 4;
    child.hashPrevBlock = genesis.GetHash();
    child.hashMerkleRoot = uint256{17};
    child.nTime = genesis.nTime + 600;
    child.nBits = genesis.nBits;
    BOOST_REQUIRE(MineRegtestSHAHeader(child, consensus));
    headers.push_back(child);
    audited = dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus);
    BOOST_REQUIRE(audited);
    BOOST_CHECK_EQUAL(audited->height, 1);
    BOOST_CHECK(audited->hash == child.GetHash());
    BOOST_CHECK(audited->chainwork == GetBlockProof(CBlockIndex{genesis}) +
                                         GetBlockProof(CBlockIndex{child}));
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype({&child, 1}, clock, consensus));

    CBlockHeader invalid = child;
    invalid.hashPrevBlock = uint256{19};
    BOOST_REQUIRE(MineRegtestSHAHeader(invalid, consensus));
    headers[1] = invalid;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    invalid = child;
    invalid.nBits = 0x207ffffe; // Almost identical work, but not the expected schedule.
    BOOST_REQUIRE(MineRegtestSHAHeader(invalid, consensus));
    headers[1] = invalid;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    invalid = child;
    invalid.nVersion = 3; // Regtest buried BIP65 requires version >= 4 at SHA height 1.
    BOOST_REQUIRE(MineRegtestSHAHeader(invalid, consensus));
    headers[1] = invalid;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    invalid = child;
    invalid.nTime = genesis.nTime; // Equal to the parent's median-time-past.
    BOOST_REQUIRE(MineRegtestSHAHeader(invalid, consensus));
    headers[1] = invalid;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    invalid = child;
    while (CheckProofOfWork(invalid.GetHash(), invalid.nBits, consensus)) ++invalid.nNonce;
    headers[1] = invalid;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    headers[1] = child;
    const int64_t too_early_clock = child.GetBlockTime() - MAX_FUTURE_BLOCK_TIME - 1;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, too_early_clock, consensus));
    BOOST_CHECK(dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers,
        child.GetBlockTime() - MAX_FUTURE_BLOCK_TIME, consensus));
}

BOOST_AUTO_TEST_CASE(sha_header_audit_verifies_real_2016_retarget_and_bip94)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::REGTEST);
    auto consensus = params->GetConsensus();
    consensus.nPowTargetSpacing = 600;
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.fPowAllowMinDifficultyBlocks = false;
    consensus.fPowNoRetargeting = false;
    consensus.enforce_BIP94 = true;
    BOOST_REQUIRE_EQUAL(consensus.DifficultyAdjustmentInterval(), 2016);

    std::vector<CBlockHeader> headers{params->GenesisBlock().GetBlockHeader()};
    headers.reserve(2017);
    for (int height = 1; height < 2016; ++height) {
        CBlockHeader child;
        child.nVersion = 4;
        child.hashPrevBlock = headers.back().GetHash();
        child.hashMerkleRoot = uint256{static_cast<uint8_t>(height % 256)};
        child.nTime = headers.back().nTime + 600;
        child.nBits = headers.back().nBits;
        BOOST_REQUIRE(MineRegtestSHAHeader(child, consensus));
        headers.push_back(child);
    }

    const int64_t clock = static_cast<int64_t>(headers.back().nTime) + 10000;
    auto audit = dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus);
    BOOST_REQUIRE(audit);
    BOOST_CHECK_EQUAL(audit->height, 2015);

    // BIP94's reference target comes from GetAncestor(0). Give the fixture
    // the full SHA index chain instead of a standalone height-2015 index.
    std::vector<CBlockIndex> schedule(2016);
    for (int height = 0; height < 2016; ++height) {
        schedule[height].nHeight = height;
        schedule[height].nTime = headers[height].nTime;
        schedule[height].nBits = headers[height].nBits;
        schedule[height].pprev = height ? &schedule[height - 1] : nullptr;
    }
    const uint32_t boundary_bits = CalculateNextWorkRequired(&schedule.back(), headers.front().nTime, consensus);
    BOOST_CHECK_NE(boundary_bits, headers.back().nBits);

    CBlockHeader boundary;
    boundary.nVersion = 4;
    boundary.hashPrevBlock = headers.back().GetHash();
    boundary.hashMerkleRoot = uint256{16};
    boundary.nTime = headers.back().nTime + 600;
    boundary.nBits = boundary_bits;
    BOOST_REQUIRE(MineRegtestSHAHeader(boundary, consensus));
    headers.push_back(boundary);
    audit = dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus);
    BOOST_REQUIRE(audit);
    BOOST_CHECK_EQUAL(audit->height, 2016);
    BOOST_CHECK(audit->hash == boundary.GetHash());

    CBlockHeader bad_bits = boundary;
    bad_bits.nBits = headers[2015].nBits;
    BOOST_REQUIRE(MineRegtestSHAHeader(bad_bits, consensus));
    headers.back() = bad_bits;
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));

    // Re-mine the parent with a late timestamp, then propose a child 601s
    // earlier. Its MTP still passes, but BIP94's boundary guard rejects it.
    headers.pop_back();
    headers.back().nTime += 3600;
    BOOST_REQUIRE(MineRegtestSHAHeader(headers.back(), consensus));
    boundary.hashPrevBlock = headers.back().GetHash();
    boundary.nTime = headers.back().nTime - MAX_TIMEWARP - 1;
    schedule.back().nTime = headers.back().nTime;
    boundary.nBits = CalculateNextWorkRequired(&schedule.back(), headers.front().nTime, consensus);
    BOOST_REQUIRE(MineRegtestSHAHeader(boundary, consensus));
    headers.push_back(boundary);
    BOOST_CHECK(!dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));
    consensus.enforce_BIP94 = false;
    BOOST_CHECK(dna::AuditSHAHeadersFromTrustedGenesisPrototype(headers, clock, consensus));
}

BOOST_AUTO_TEST_CASE(sha_coinbase_checkpoint_commits_rx_prefix_through_real_sha_pow)
{
    const uint256 anchor{210};
    dna::RXHeader rx = MakeRXHeader(anchor);
    const auto prefix = dna::BuildRXPrefixCommitment(anchor, std::array{rx});
    BOOST_REQUIRE(prefix);
    const CScript marker = dna::BuildSHACheckpointScriptPrototype(*prefix);
    BOOST_CHECK_EQUAL(marker.size(), 43U); // OP_RETURN, 41-byte push, marker/v1/digest.
    BOOST_CHECK_EQUAL(marker[0], OP_RETURN);
    BOOST_CHECK_EQUAL(marker[1], 41U);

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    coinbase.vout.emplace_back(0, marker);
    // Unrelated OP_RETURN (e.g. an ordinary witness commitment) is permitted.
    coinbase.vout.emplace_back(0, CScript{} << OP_RETURN << std::vector<unsigned char>{0xaa, 0x21, 0xa9, 0xed});
    CBlock block;
    block.nVersion = 4;
    block.hashPrevBlock = anchor;
    block.nTime = 1795000600;
    block.nBits = 0x207fffff; // Explicitly easy REGTEST difficulty, never called SHA D1.
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BOOST_CHECK(dna::CheckSHACheckpointMerklePrototype(block, *prefix));
    const auto params = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();
    bool mined{false};
    for (uint32_t nonce = 0; nonce < 10000; ++nonce) {
        block.nNonce = nonce;
        if (CheckProofOfWork(block.GetHash(), block.nBits, params)) {
            mined = true;
            break;
        }
    }
    BOOST_REQUIRE(mined);
    BOOST_CHECK(dna::VerifySHAProofCheckpointPrototype(block, *prefix, block.nBits, params));
    BOOST_CHECK(!dna::VerifySHAProofCheckpointPrototype(block, *prefix, 0x1d00ffff, params));

    auto wrong_prefix = *prefix;
    wrong_prefix.count++;
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(block, wrong_prefix));
    ++rx.nonce;
    const auto other_rx_prefix = dna::BuildRXPrefixCommitment(anchor, std::array{rx});
    BOOST_REQUIRE(other_rx_prefix);
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(block, *other_rx_prefix));
    const auto wrong_parent = dna::BuildRXPrefixCommitment(uint256{211}, std::span<const dna::RXHeader>{});
    BOOST_REQUIRE(wrong_parent);
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(block, *wrong_parent));

    auto replace_coinbase = [&](auto edit) {
        CBlock changed = block;
        CMutableTransaction cb{*changed.vtx[0]};
        edit(cb);
        changed.vtx[0] = MakeTransactionRef(std::move(cb));
        changed.hashMerkleRoot = BlockMerkleRoot(changed);
        return changed;
    };

    auto duplicate = replace_coinbase([&](CMutableTransaction& cb) {
        cb.vout.emplace_back(0, marker);
    });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(duplicate, *prefix));

    // A second DNA marker hidden behind an unrelated first push must also
    // be rejected. Otherwise the first-push-only scanner misses ambiguity.
    const std::vector<unsigned char> payload(marker.begin() + 2, marker.end());
    auto hidden_second_push = replace_coinbase([&](CMutableTransaction& cb) {
        cb.vout.emplace_back(0, CScript{} << OP_RETURN << std::vector<unsigned char>{0xaa} << payload);
    });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(hidden_second_push, *prefix));

    auto hidden_inside_push = replace_coinbase([&](CMutableTransaction& cb) {
        std::vector<unsigned char> disguised{0xbb};
        disguised.insert(disguised.end(), payload.begin(), payload.end());
        cb.vout.emplace_back(0, CScript{} << OP_RETURN << disguised);
    });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(hidden_inside_push, *prefix));

    auto paid_marker = replace_coinbase([](CMutableTransaction& cb) { cb.vout[1].nValue = 1; });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(paid_marker, *prefix));

    auto wrong_version = replace_coinbase([](CMutableTransaction& cb) {
        cb.vout[1].scriptPubKey[10] = 2;
    });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(wrong_version, *prefix));

    auto extra_opcode = replace_coinbase([](CMutableTransaction& cb) {
        cb.vout[1].scriptPubKey.push_back(OP_NOP);
    });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(extra_opcode, *prefix));

    auto truncated_root = block;
    truncated_root.hashMerkleRoot = uint256{1};
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(truncated_root, *prefix));

    auto absent = replace_coinbase([](CMutableTransaction& cb) { cb.vout.erase(cb.vout.begin() + 1); });
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(absent, *prefix));

    auto second_coinbase = block;
    second_coinbase.vtx.push_back(block.vtx[0]);
    second_coinbase.hashMerkleRoot = BlockMerkleRoot(second_coinbase);
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(second_coinbase, *prefix));

    auto empty_sha = block;
    empty_sha.vtx.clear();
    BOOST_CHECK(!dna::CheckSHACheckpointMerklePrototype(empty_sha, *prefix));
}

BOOST_AUTO_TEST_CASE(rx_window_candidate_handles_uniform_fast_slow_and_rounding)
{
    // Deliberately tiny window for deterministic timestamp vectors. The
    // production RX retarget algorithm and activation are still undecided.
    const dna::RXWindowRetargetConfig config{30, 2, 4};
    const auto prev = SmallRXTarget(1001);
    const auto limit = SmallRXTarget(10000);
    auto target_for = [&](std::array<uint32_t, 3> t) {
        return dna::CalculateRXWindowTargetPrototype(prev, limit, t, config);
    };

    BOOST_CHECK(target_for({1000, 1030, 1060}) == prev);
    BOOST_CHECK(target_for({1000, 1060, 1120}) == SmallRXTarget(2002));
    BOOST_CHECK(target_for({1000, 1001, 1002}) == SmallRXTarget(250)); // 1/4 clamp.
    BOOST_CHECK(target_for({1000, 2000, 3000}) == SmallRXTarget(4004)); // 4x clamp.
    BOOST_CHECK(target_for({1000, 1030, 1091}) == SmallRXTarget(1518)); // floor.

    // Exact threshold values, including a positive elapsed time below clamp.
    BOOST_CHECK(target_for({1000, 1007, 1015}) == SmallRXTarget(250));
    BOOST_CHECK(target_for({1000, 1120, 1240}) == SmallRXTarget(4004));
}

BOOST_AUTO_TEST_CASE(rx_timestamp_candidate_tests_mtp_future_and_overflow)
{
    const dna::RXTimestampCandidateConfig policy{11, 120};
    auto check = [&](std::span<const uint32_t> times) {
        return dna::CheckRXTimestampCandidatePrototype(times, 1000, 1000, policy);
    };
    BOOST_CHECK(check(std::array<uint32_t, 0>{}));
    BOOST_CHECK(check(std::array<uint32_t, 4>{1010, 1020, 1030, 1040}));
    BOOST_CHECK(!check(std::array<uint32_t, 1>{1000})); // SHA parent MTP.
    BOOST_CHECK(!check(std::array<uint32_t, 2>{1001, 1001})); // RX median.
    BOOST_CHECK(!check(std::array<uint32_t, 3>{1010, 1020, 1009}));
    BOOST_CHECK(check(std::array<uint32_t, 1>{1120})); // Exact future bound.
    BOOST_CHECK(!check(std::array<uint32_t, 1>{1121}));

    // MTP alone can admit a short backwards timestamp; the simple retarget
    // window currently rejects it. They must not be combined as consensus
    // without a deliberate timestamp-policy decision.
    BOOST_CHECK(check(std::array<uint32_t, 4>{1010, 1020, 1015, 1030}));
    BOOST_CHECK(!dna::CheckRXTimestampCandidatePrototype(
        std::array<uint32_t, 1>{1010}, 1000, 1000,
        dna::RXTimestampCandidateConfig{0, 120}));
    BOOST_CHECK(!dna::CheckRXTimestampCandidatePrototype(
        std::array<uint32_t, 1>{1010}, 1000, 1000,
        dna::RXTimestampCandidateConfig{102, 120}));

    // Future comparisons use uint64; UINT32_MAX + drift must not wrap.
    const uint32_t max = std::numeric_limits<uint32_t>::max();
    BOOST_CHECK(dna::CheckRXTimestampCandidatePrototype(
        std::array<uint32_t, 1>{max}, max - 100, max - 30, policy));
    BOOST_CHECK(!dna::CheckRXTimestampCandidatePrototype(
        std::array<uint32_t, 1>{max}, max, max - 30, policy));
}

BOOST_AUTO_TEST_CASE(rx_window_candidate_rejects_invalid_or_missing_history)
{
    const dna::RXWindowRetargetConfig config{30, 2, 4};
    const std::array<uint32_t, 3> times{1000, 1030, 1060};
    const auto prev = SmallRXTarget(1000);
    const auto cap = SmallRXTarget(2000);

    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(SmallRXTarget(0), cap, times, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, SmallRXTarget(0), times, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(cap, prev, times, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap,
        std::array<uint32_t, 2>{1000, 1060}, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap,
        std::array<uint32_t, 3>{1000, 1050, 1040}, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap,
        std::array<uint32_t, 3>{1000, 1000, 1000}, config));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{0, 2, 4}));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{30, 1, 4}));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{30, 2, 1}));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{3601, 2, 4}));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{30, 2017, 4}));
    BOOST_CHECK(!dna::CalculateRXWindowTargetPrototype(prev, cap, times,
        dna::RXWindowRetargetConfig{30, 2, 17}));
}

BOOST_AUTO_TEST_CASE(rx_window_candidate_saturates_without_256bit_overflow)
{
    const dna::RXWindowRetargetConfig config{30, 2, 4};
    const std::array<uint32_t, 3> quick{1000, 1001, 1002};
    const std::array<uint32_t, 3> slow{1000, 2000, 3000};
    dna::RXTarget maximum{};
    maximum.fill(0xff);
    BOOST_CHECK(dna::CalculateRXWindowTargetPrototype(maximum, maximum, slow, config) == maximum);
    auto quarter = dna::CalculateRXWindowTargetPrototype(maximum, maximum, quick, config);
    BOOST_REQUIRE(quarter.has_value());
    BOOST_CHECK_EQUAL((*quarter)[0], 0x3f);
    BOOST_CHECK_EQUAL((*quarter)[31], 0xff);

    BOOST_CHECK(dna::CalculateRXWindowTargetPrototype(SmallRXTarget(1000),
        SmallRXTarget(1000), slow, config) == SmallRXTarget(1000));
    BOOST_CHECK(dna::CalculateRXWindowTargetPrototype(SmallRXTarget(1),
        SmallRXTarget(1), quick, config) == SmallRXTarget(1));

    // Crossing a SHA anchor cannot be modeled by resetting the window.
    // Timestamps provided by the caller remain explicit and deterministic.
    std::array<uint32_t, 121> regular{};
    for (size_t i = 0; i < regular.size(); ++i) regular[i] = 1795000000U + i * 30;
    const auto d1 = dna::RXDifficultyOneTarget(1);
    BOOST_REQUIRE(d1.has_value());
    BOOST_CHECK(dna::CalculateRXWindowTargetPrototype(*d1, *d1, regular) == *d1);
}

BOOST_AUTO_TEST_CASE(rx_window_schedule_uses_prior_validated_history_only)
{
    const dna::RXWindowRetargetConfig config{30, 2, 4};
    const uint256 anchor{123};
    const auto initial = SmallRXTarget(1001);
    const auto cap = SmallRXTarget(10000);
    const std::array<uint32_t, 5> times{1000, 1030, 1090, 1120, 1150};
    const std::array<dna::RXTarget, 5> expected{
        initial, initial, initial, SmallRXTarget(1501), SmallRXTarget(2251)};
    std::array<dna::RXHeader, 5> headers{};
    for (size_t i = 0; i < headers.size(); ++i) {
        headers[i] = MakeRXHeader(anchor);
        headers[i].time = times[i];
        headers[i].sequence = i;
        headers[i].target_be = expected[i];
        if (i != 0) headers[i].prev_rx = dna::RXBlockId(headers[i - 1]);
    }

    BOOST_CHECK(dna::BuildRXWindowTargetSchedulePrototype(headers, initial, cap, config) ==
                std::vector<dna::RXTarget>(expected.begin(), expected.end()));
    BOOST_CHECK(dna::BuildRXWindowTargetSchedulePrototype(
        std::span<const dna::RXHeader>{headers.data(), 3}, initial, cap, config) ==
        std::vector<dna::RXTarget>(expected.begin(), expected.begin() + 3));
    BOOST_CHECK(dna::BuildRXWindowTargetSchedulePrototype(
        std::span<const dna::RXHeader>{}, initial, cap, config) ==
        std::vector<dna::RXTarget>{});

    auto corrupt = headers;
    corrupt[3].target_be = initial; // Miner must not select an easier target.
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(corrupt, initial, cap, config));
    corrupt = headers;
    corrupt[2].prev_rx = uint256{1};
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(corrupt, initial, cap, config));
    corrupt = headers;
    corrupt[1].time = 999;
    corrupt[2].prev_rx = dna::RXBlockId(corrupt[1]);
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(corrupt, initial, cap, config));
    corrupt = headers;
    corrupt[2].sha_anchor = uint256{124};
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(corrupt, initial, cap, config));
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(headers,
        SmallRXTarget(0), cap, config));
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(headers,
        initial, SmallRXTarget(0), config));
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(headers,
        initial, SmallRXTarget(1000), config));
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(headers,
        initial, cap, dna::RXWindowRetargetConfig{30, 1, 4}));
}

BOOST_AUTO_TEST_CASE(rx_v1_canonical_wire_roundtrip)
{
    auto h = MakeRXHeader(uint256{5});
    h.sequence = 0x1122334455667788ULL;
    h.time = 0x12345678;
    h.nonce = 0x0102030405060708ULL;

    const auto bytes = dna::EncodeRXHeader(h);
    BOOST_CHECK_EQUAL(bytes.size(), dna::RX_HEADER_V1_SIZE);
    BOOST_CHECK_EQUAL(bytes[0], 1);
    BOOST_CHECK_EQUAL(bytes[1], 0);
    BOOST_CHECK_EQUAL(bytes[4 + 32], 5); // SHA anchor's first wire byte.
    BOOST_CHECK_EQUAL(bytes[68], 0x88);
    BOOST_CHECK_EQUAL(bytes[75], 0x11);
    BOOST_CHECK_EQUAL(bytes[108], 0x78);
    BOOST_CHECK_EQUAL(bytes[111], 0x12);
    BOOST_CHECK_EQUAL(bytes[112], 0xff); // Target is encoded big endian.
    BOOST_CHECK_EQUAL(bytes[176], 0x08);
    BOOST_CHECK_EQUAL(bytes[183], 0x01);

    const auto parsed = dna::DecodeRXHeader(bytes);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK(dna::EncodeRXHeader(*parsed) == bytes);

    auto shortened = bytes;
    shortened.pop_back();
    BOOST_CHECK(!dna::DecodeRXHeader(shortened));
    auto extended = bytes;
    extended.push_back(0);
    BOOST_CHECK(!dna::DecodeRXHeader(extended));
    auto future_version = bytes;
    future_version[0] = 2;
    BOOST_CHECK(!dna::DecodeRXHeader(future_version));
}

BOOST_AUTO_TEST_CASE(rx_proof_binding_and_linkage)
{
    const uint256 anchor{9};
    auto first = MakeRXHeader(anchor);
    BOOST_CHECK(dna::CheckRXHeaderLink(first, nullptr, anchor));
    const auto id = dna::RXBlockId(first);
    const auto bytes = dna::EncodeRXHeader(first);
    const auto proof = dna::RXProofInput(first);
    BOOST_CHECK(proof.size() > bytes.size());
    BOOST_CHECK(!std::equal(bytes.begin(), bytes.end(), proof.begin()));

    auto second = MakeRXHeader(anchor);
    second.sequence = 1;
    second.prev_rx = id;
    BOOST_CHECK(dna::CheckRXHeaderLink(second, &first, anchor));
    BOOST_CHECK(dna::RXBlockId(second) != id);
    BOOST_CHECK(dna::RXPrototypeSeed(anchor) != dna::RXPrototypeSeed(uint256{10}));

    ++second.sequence;
    BOOST_CHECK(!dna::CheckRXHeaderLink(second, &first, anchor));
    --second.sequence;
    second.prev_rx = uint256{11};
    BOOST_CHECK(!dna::CheckRXHeaderLink(second, &first, anchor));
    second.prev_rx = id;
    second.seed_id = uint256{12};
    BOOST_CHECK(!dna::CheckRXHeaderLink(second, &first, anchor));
    second.seed_id = dna::RXPrototypeSeed(anchor);
    BOOST_CHECK(!dna::CheckRXHeaderLink(second, &first, uint256{13}));
    BOOST_CHECK(!dna::CheckRXHeaderLink(second, nullptr, anchor));
}

BOOST_AUTO_TEST_CASE(rx_target_scale_and_digest_checks)
{
    BOOST_CHECK(!dna::RXDifficultyOneTarget(0));
    BOOST_CHECK(!dna::RXDifficultyOneTarget(UINT64_MAX));
    const auto d1 = dna::RXDifficultyOneTarget(1);
    const auto d2 = dna::RXDifficultyOneTarget(2);
    BOOST_REQUIRE(d1.has_value());
    BOOST_REQUIRE(d2.has_value());
    BOOST_CHECK_EQUAL((*d1)[0], 0x08); // floor((2^256-1)/30) begins 0x08...
    BOOST_CHECK(*d2 < *d1);
    BOOST_CHECK(dna::CheckRXDigestTarget(*d1, *d1, *d1));

    auto above = *d1;
    ++above.back();
    BOOST_CHECK(!dna::CheckRXDigestTarget(above, *d1, *d1));
    BOOST_CHECK(!dna::CheckRXDigestTarget(*d1, *d2, *d1));
    const dna::RXTarget zero{};
    BOOST_CHECK(!dna::CheckRXDigestTarget(zero, zero, zero));
}

BOOST_AUTO_TEST_CASE(rx_checkpoint_prefix_header_only)
{
    const uint256 anchor{33};
    auto first = MakeRXHeader(anchor);
    auto second = MakeRXHeader(anchor);
    second.sequence = 1;
    second.prev_rx = dna::RXBlockId(first);

    const std::array<dna::RXHeader, 2> prefix{first, second};
    const auto commitment = dna::BuildRXPrefixCommitment(anchor, prefix);
    BOOST_REQUIRE(commitment);
    BOOST_CHECK_EQUAL(commitment->count, 2U);
    BOOST_CHECK(commitment->tip == dna::RXBlockId(second));
    BOOST_CHECK(!commitment->merkle_root.IsNull());
    const auto digest = dna::RXPrefixDigest(*commitment);
    BOOST_CHECK(digest != commitment->merkle_root);

    const auto one = dna::BuildRXPrefixCommitment(anchor, std::span(prefix).first(1));
    BOOST_REQUIRE(one);
    BOOST_CHECK(one->merkle_root == dna::RXBlockId(first));
    BOOST_CHECK(dna::RXPrefixDigest(*one) != digest);

    const auto empty = dna::BuildRXPrefixCommitment(anchor, std::span<const dna::RXHeader>{});
    BOOST_REQUIRE(empty);
    BOOST_CHECK_EQUAL(empty->count, 0U);
    BOOST_CHECK(empty->tip.IsNull());
    BOOST_CHECK(empty->merkle_root.IsNull());

    auto bad = prefix;
    bad[1].prev_rx = uint256{44};
    BOOST_CHECK(!dna::BuildRXPrefixCommitment(anchor, bad));
    BOOST_CHECK(!dna::BuildRXPrefixCommitment(uint256{45}, prefix));
}

BOOST_AUTO_TEST_CASE(sha_bitcoin_difficulty_one_isolated_fixture)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    // Test a fresh proposed DNA chain's Bitcoin D1 without changing mainnet.
    consensus.powLimit = uint256{"00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    consensus.nPowTargetSpacing = 600;
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.fPowNoRetargeting = false;
    consensus.fPowAllowMinDifficultyBlocks = false;
    consensus.enforce_BIP94 = false;

    BOOST_CHECK_EQUAL(UintToArith256(consensus.powLimit).GetCompact(), 0x1d00ffffU);
    BOOST_CHECK(consensus.DifficultyAdjustmentInterval() == 2016);
    BOOST_CHECK(DeriveTarget(0x1d00ffff, consensus.powLimit).has_value());
    BOOST_CHECK(!DeriveTarget(0x1f00ffff, consensus.powLimit).has_value());
    BOOST_CHECK(CheckProofOfWork(uint256{1}, 0x1d00ffff, consensus));

    std::vector<CBlockIndex> history(2016);
    constexpr uint32_t start_time{1795000000};
    for (int height = 0; height < 2016; ++height) {
        auto& block = history[height];
        block.nHeight = height;
        block.pprev = height ? &history[height - 1] : nullptr;
        block.nBits = 0x1d00ffff;
        block.nTime = start_time + height * 600;
    }
    CBlockHeader next;
    next.nTime = history.back().nTime + 600;
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2014], &next, consensus), 0x1d00ffffU);
    // Bitcoin selects times at heights 2015 and 0 (2015 elapsed intervals).
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2015], &next, consensus), 0x1d00ffdeU);
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 2015, 0x1d00ffff, 0x1d00ffde));
    BOOST_CHECK(PermittedDifficultyTransition(consensus, 2016, 0x1d00ffff, 0x1d00ffde));

    history.back().nTime = start_time + consensus.nPowTargetTimespan / 2;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&history.back(), start_time, consensus), 0x1c7fff80U);
    history.back().nTime = start_time + 10 * consensus.nPowTargetTimespan;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&history.back(), start_time, consensus), 0x1d00ffffU);
}

BOOST_AUTO_TEST_CASE(sha_issuance_and_maturity_remain_bitcoin_style)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    BOOST_REQUIRE_EQUAL(consensus.nSubsidyHalvingInterval, 210000);
    BOOST_CHECK_EQUAL(COINBASE_MATURITY, 100);

    BOOST_CHECK_EQUAL(GetBlockSubsidy(1, consensus), 50 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(209999, consensus), 50 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(210000, consensus), 25 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(419999, consensus), 25 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(420000, consensus), 1250000000LL);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(32 * 210000, consensus), 1);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(33 * 210000, consensus), 0);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(64 * 210000, consensus), 0);

    // Nominal SHA issuance over all halving eras, including the unspendable
    // genesis subsidy. RX blocks have no minted output in this prototype.
    CAmount nominal_issuance{0};
    for (int era = 0; era < 33; ++era) {
        nominal_issuance += 210000LL * GetBlockSubsidy(era * 210000, consensus);
    }
    BOOST_CHECK_EQUAL(nominal_issuance, 2'099'999'997'690'000LL);
}

BOOST_AUTO_TEST_CASE(rx_body_commits_witness_and_rejects_duplicate_spends)
{
    auto make_tx = [](uint64_t input_id, uint64_t witness_id) {
        CMutableTransaction tx;
        tx.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{static_cast<uint8_t>(input_id)}), 0});
        tx.vout.emplace_back(1000, CScript{});
        tx.vin.front().scriptWitness.stack.emplace_back(std::vector<unsigned char>{static_cast<unsigned char>(witness_id)});
        return MakeTransactionRef(std::move(tx));
    };

    const CTransactionRef first = make_tx(11, 1);
    const CTransactionRef second = make_tx(22, 2);
    const std::vector<CTransactionRef> body{first, second};
    const auto root = dna::ComputeRXBodyRoot(body);
    BOOST_REQUIRE(root);
    auto header = MakeRXHeader(uint256{17});
    header.tx_merkle_root = *root;
    BOOST_CHECK(dna::CheckRXBodyCommitment(header, body));
    BOOST_CHECK(!dna::CheckRXBodyCommitment(header, std::vector<CTransactionRef>{second, first}));

    // Same txid but a different witness must change the RX header commitment.
    const CTransactionRef changed_witness = make_tx(11, 3);
    BOOST_CHECK(first->GetHash() == changed_witness->GetHash());
    BOOST_CHECK(first->GetWitnessHash() != changed_witness->GetWitnessHash());
    BOOST_CHECK(!dna::CheckRXBodyCommitment(header, std::vector<CTransactionRef>{changed_witness, second}));

    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{first, first}));
    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{first, changed_witness}));
    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{CTransactionRef{}}));

    // Distinct transactions spending the same UTXO are also invalid together.
    CMutableTransaction different_output;
    different_output.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{11}), 0});
    different_output.vout.emplace_back(2000, CScript{});
    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{first, MakeTransactionRef(std::move(different_output))}));

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin.front().scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{});
    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{MakeTransactionRef(std::move(coinbase))}));

    CMutableTransaction missing_inputs;
    missing_inputs.vout.emplace_back(1, CScript{});
    BOOST_CHECK(!dna::ComputeRXBodyRoot(std::vector<CTransactionRef>{MakeTransactionRef(std::move(missing_inputs))}));

    const std::vector<CTransactionRef> empty;
    BOOST_CHECK(dna::ComputeRXBodyRoot(empty).has_value());
    BOOST_CHECK(dna::CheckRXBodyCommitment(MakeRXHeader(uint256{17}), empty));
}

BOOST_AUTO_TEST_CASE(rx_prefix_rejects_cross_strand_duplicate_spends_and_missing_bodies)
{
    auto make_tx = [](uint8_t input_id, CAmount output_value) {
        CMutableTransaction tx;
        tx.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{input_id}), 0});
        tx.vout.emplace_back(output_value, CScript{});
        return MakeTransactionRef(std::move(tx));
    };

    const uint256 anchor{17};
    const CTransactionRef rx_first = make_tx(11, 1000);
    const CTransactionRef rx_second = make_tx(22, 2000);
    const CTransactionRef sha_third = make_tx(33, 3000);

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin.front().scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{});
    const CTransactionRef sha_coinbase = MakeTransactionRef(std::move(coinbase));

    std::array<std::vector<CTransactionRef>, 2> bodies{{{rx_first}, {rx_second}}};
    std::array<dna::RXHeader, 2> headers{MakeRXHeader(anchor), MakeRXHeader(anchor)};
    headers[0].tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[0]);
    headers[1].sequence = 1;
    headers[1].prev_rx = dna::RXBlockId(headers[0]);
    headers[1].tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[1]);

    const std::vector<CTransactionRef> sha_txs{sha_coinbase, sha_third};
    const auto valid = dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies, sha_txs);
    BOOST_REQUIRE(valid);
    BOOST_CHECK_EQUAL(valid->count, 2U);
    BOOST_CHECK(valid->tip == dna::RXBlockId(headers.back()));

    // Every header needs its exact body, even if the header proof was valid.
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers,
        std::span<const std::vector<CTransactionRef>>{bodies}.first(1), sha_txs));
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(uint256{18}, headers, bodies, sha_txs));
    bodies[1] = {sha_third};
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies, sha_txs)); // Root mismatch.

    // Two RX blocks with the same txid, or different txids spending one input.
    bodies[1] = {rx_first};
    headers[1].tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[1]);
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies, sha_txs));
    bodies[1] = {make_tx(11, 5000)};
    headers[1].tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[1]);
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies, sha_txs));

    // RX transactions and SHA transactions cannot claim one prevout twice.
    bodies[1] = {rx_second};
    headers[1].tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[1]);
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies,
        std::vector<CTransactionRef>{sha_coinbase, rx_first}));
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies,
        std::vector<CTransactionRef>{sha_coinbase, make_tx(22, 6000)}));

    // SHA needs exactly one coinbase at position 0; RX cannot contain any.
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies,
        std::vector<CTransactionRef>{sha_third}));
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies,
        std::vector<CTransactionRef>{sha_coinbase, sha_coinbase}));
    BOOST_CHECK(!dna::CheckRXPrefixBodiesContextFree(anchor, headers, bodies,
        std::vector<CTransactionRef>{sha_coinbase, CTransactionRef{}}));

    // An explicitly empty RX prefix is valid for this context-free precheck.
    const std::array<dna::RXHeader, 0> no_headers{};
    const std::array<std::vector<CTransactionRef>, 0> no_bodies{};
    const auto empty = dna::CheckRXPrefixBodiesContextFree(anchor, no_headers, no_bodies, sha_txs);
    BOOST_REQUIRE(empty);
    BOOST_CHECK_EQUAL(empty->count, 0U);
    BOOST_CHECK(empty->sha_parent == anchor);
}

BOOST_AUTO_TEST_SUITE_END()
