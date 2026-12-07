// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_randomx.h>
#include <dna/rx_same_attempt.h>
#include <dna/rx_capacity_ticket.h>
#include <dna/rx_prevalidation.h>
#include <dna/sha_checkpoint.h>
#include <dna/settlement.h>
#include <dna/rx_utxo.h>
#include <chain.h>
#include <chainparams.h>
#include <coins.h>
#include <consensus/consensus.h>
#include <consensus/validation.h>
#include <consensus/merkle.h>
#include <policy/policy.h>
#include <pow.h>
#include <script/interpreter.h>
#include <streams.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <memory>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(dna_randomx_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(same_attempt_v3_requires_both_hashes_on_same_sha_header)
{
    const auto target{dna::RXSameAttemptRegtestTarget()};
    BOOST_REQUIRE(target.has_value());

    const auto params{CreateChainParams(*m_node.args, ChainType::REGTEST)};
    CBlockHeader header{};
    header.nVersion = 4;
    header.hashPrevBlock = uint256{51};
    header.hashMerkleRoot = uint256{52};
    header.nTime = 1795000000;
    header.nBits = 0x207fffff;

    dna::RXSameAttemptVerifier verifier{header.hashPrevBlock};
    BOOST_REQUIRE(verifier.Ready());

    bool sha_only{false};
    bool rx_only{false};
    bool both{false};
    CBlockHeader valid_header{};
    dna::RXTarget valid_digest{};
    for (uint32_t nonce = 0; nonce < 4096 && !(sha_only && rx_only && both); ++nonce) {
        header.nNonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(header, digest));
        const bool sha_ok{CheckProofOfWork(header.GetHash(), header.nBits, params->GetConsensus())};
        const bool rx_ok{dna::CheckRXDigestTarget(digest, *target, *target)};
        BOOST_CHECK_EQUAL(verifier.Verify(header, *target), rx_ok);
        sha_only |= sha_ok && !rx_ok;
        rx_only |= rx_ok && !sha_ok;
        if (sha_ok && rx_ok) {
            both = true;
            valid_header = header;
            valid_digest = digest;
        }
    }
    BOOST_CHECK(sha_only);
    BOOST_CHECK(rx_only);
    BOOST_REQUIRE(both);

    DataStream encoded{};
    encoded << valid_header;
    BOOST_CHECK_EQUAL(encoded.size(), 80U);

    dna::RXTarget changed_digest{};
    auto changed = valid_header;
    ++changed.nNonce;
    BOOST_REQUIRE(verifier.Calculate(changed, changed_digest));
    BOOST_CHECK(changed_digest != valid_digest);
    changed = valid_header;
    ++changed.nTime;
    BOOST_REQUIRE(verifier.Calculate(changed, changed_digest));
    BOOST_CHECK(changed_digest != valid_digest);
    changed = valid_header;
    changed.hashMerkleRoot = uint256{53};
    BOOST_REQUIRE(verifier.Calculate(changed, changed_digest));
    BOOST_CHECK(changed_digest != valid_digest);
    changed = valid_header;
    ++changed.nVersion;
    BOOST_REQUIRE(verifier.Calculate(changed, changed_digest));
    BOOST_CHECK(changed_digest != valid_digest);
    changed = valid_header;
    changed.hashPrevBlock = uint256{54};
    BOOST_CHECK(!verifier.Calculate(changed, changed_digest));

    const dna::RXTarget zero{};
    BOOST_CHECK(!verifier.Verify(valid_header, zero));
}

BOOST_AUTO_TEST_CASE(capacity_v4_ticket_bounds_sha_work_to_one_immutable_template)
{
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    CBlock block;
    block.nVersion = 4;
    block.hashPrevBlock = uint256{176};
    block.nTime = 1795000001;
    block.nBits = 0x207fffff;
    block.vtx = {MakeTransactionRef(std::move(coinbase))};

    const auto job{dna::RXCapacityJobId(block)};
    const auto target{dna::RXCapacityRegtestTarget()};
    BOOST_REQUIRE(job && target);
    BOOST_CHECK_EQUAL(dna::CAPACITY_SHA_HEADERS_PER_TICKET, uint64_t{16} << 32);
    dna::RXCapacityVerifier verifier{block.hashPrevBlock};
    BOOST_REQUIRE(verifier.Ready());

    uint64_t ticket_nonce{0};
    bool solved{false};
    for (; ticket_nonce < 1024; ++ticket_nonce) {
        if (verifier.Verify(*job, ticket_nonce, *target)) {
            solved = true;
            break;
        }
    }
    BOOST_REQUIRE(solved);
    CMutableTransaction committed{*block.vtx[0]};
    committed.vout.emplace_back(0, dna::BuildRXCapacityTicketScript({ticket_nonce}));
    block.vtx[0] = MakeTransactionRef(std::move(committed));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    BOOST_CHECK(dna::RXCapacityJobId(block) == job);
    BOOST_REQUIRE(dna::ReadRXCapacityTicket(block));
    BOOST_CHECK(dna::CheckRXCapacityBlock(block));

    auto change{block};
    ++change.nNonce;
    BOOST_CHECK(dna::CheckRXCapacityBlock(change));
    change = block;
    change.nTime = (block.nTime & ~15U) + 15U;
    BOOST_CHECK(dna::CheckRXCapacityBlock(change));
    change.nTime = (block.nTime & ~15U) + 16U;
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    ++change.nVersion;
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    ++change.nBits;
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    change.hashPrevBlock = uint256{177};
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    change.hashMerkleRoot = uint256{178};
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    CMutableTransaction changed_coinbase{*change.vtx[0]};
    changed_coinbase.vout[0].nValue -= 1;
    change.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    change.hashMerkleRoot = BlockMerkleRoot(change);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    changed_coinbase = CMutableTransaction{*change.vtx[0]};
    changed_coinbase.vin[0].scriptSig = CScript{} << OP_3;
    change.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    change.hashMerkleRoot = BlockMerkleRoot(change);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    changed_coinbase = CMutableTransaction{*change.vtx[0]};
    changed_coinbase.vout.insert(changed_coinbase.vout.end() - 1, CTxOut{0, CScript{} << OP_TRUE});
    change.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    change.hashMerkleRoot = BlockMerkleRoot(change);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    changed_coinbase = CMutableTransaction{*change.vtx[0]};
    changed_coinbase.vout.push_back(CTxOut{0, dna::BuildRXCapacityTicketScript({ticket_nonce})});
    change.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    change.hashMerkleRoot = BlockMerkleRoot(change);
    BOOST_CHECK(!dna::ReadRXCapacityTicket(change));
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
    change = block;
    changed_coinbase = CMutableTransaction{*change.vtx[0]};
    changed_coinbase.vout.back().scriptPubKey << OP_TRUE;
    change.vtx[0] = MakeTransactionRef(std::move(changed_coinbase));
    change.hashMerkleRoot = BlockMerkleRoot(change);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(change));
}

BOOST_AUTO_TEST_CASE(capacity_v2_lab_mutation_bounds_and_legacy_rejection)
{
    CMutableTransaction cb;
    cb.vin.resize(1);
    cb.vin[0].scriptSig = CScript{} << OP_1 << std::vector<unsigned char>(10, 0);
    cb.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    CBlock block;
    block.nVersion = 0x20000000;
    block.hashPrevBlock = uint256{190};
    block.nTime = 1795000001;
    block.nBits = 0x207fffff;
    block.vtx = {MakeTransactionRef(cb)};
    const auto job{dna::RXCapacityJobId(block, 2)};
    BOOST_REQUIRE(job);
    BOOST_CHECK(dna::RXCapacityJobId(block) != job);
    auto change{block};
    change.nVersion ^= dna::CAPACITY_V2_VERSION_MASK;
    change.nNonce = 0xffffffff;
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) == job);
    cb.vin[0].scriptSig[cb.vin[0].scriptSig.size() - 2] = 0xff;
    cb.vin[0].scriptSig.back() = 0xff;
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) == job);
    change.nVersion ^= 1;
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    change = block;
    ++change.nTime;
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    change = block;
    ++change.nBits;
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    change = block;
    change.hashPrevBlock = uint256{191};
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    change = block;
    cb = CMutableTransaction{*block.vtx[0]};
    --cb.vout[0].nValue;
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    cb = CMutableTransaction{*block.vtx[0]};
    cb.vin[0].scriptSig[2] = 1; // Extranonce1 remains committed.
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    cb.vin[0].scriptSig << OP_TRUE; // Extra suffix is not a mutable field.
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(!dna::RXCapacityJobId(change, 2));
    BOOST_CHECK(!dna::RXCapacityJobId(block, 4));
    cb = CMutableTransaction{*block.vtx[0]};
    cb.vin[0].scriptSig = CScript{} << OP_1 << OP_PUSHDATA1;
    cb.vin[0].scriptSig.push_back(10);
    cb.vin[0].scriptSig.insert(cb.vin[0].scriptSig.end(), 10, 0);
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(!dna::RXCapacityJobId(change, 2)); // Same data, noncanonical push.
    cb = CMutableTransaction{*block.vtx[0]};
    cb.vin[0].scriptWitness.stack = {{1, 2, 3}};
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(dna::RXCapacityJobId(change, 2) != job);
    dna::RXCapacityVerifier verifier{block.hashPrevBlock};
    const auto target{dna::RXCapacityRegtestTarget()};
    BOOST_REQUIRE(verifier.Ready() && target);
    uint64_t nonce{0};
    while (nonce < 4096 && !verifier.Verify(*job, nonce, *target)) ++nonce;
    BOOST_REQUIRE(nonce < 4096);
    cb = CMutableTransaction{*block.vtx[0]};
    cb.vout.emplace_back(0, dna::BuildRXCapacityTicketScript({nonce, 2}));
    block.vtx[0] = MakeTransactionRef(cb);
    block.hashMerkleRoot = BlockMerkleRoot(block);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(block));
    BOOST_CHECK(dna::CheckRXCapacityBlock(block, true));
    BOOST_CHECK(!dna::RXCapacityJobId(block));
    block.nVersion ^= dna::CAPACITY_V2_VERSION_MASK;
    cb.vin[0].scriptSig.back() = 0x81;
    block.vtx[0] = MakeTransactionRef(cb);
    block.hashMerkleRoot = BlockMerkleRoot(block);
    BOOST_CHECK(dna::CheckRXCapacityBlock(block, true));
    block.hashMerkleRoot = uint256{192};
    BOOST_CHECK(!dna::CheckRXCapacityBlock(block, true));
}

BOOST_AUTO_TEST_CASE(capacity_v3_lab_binds_timestamp_window_anchor)
{
    CMutableTransaction cb;
    cb.vin.resize(1);
    cb.vin[0].scriptSig = CScript{} << OP_1 << std::vector<unsigned char>(10, 0);
    cb.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    CBlock block;
    block.nVersion = 0x20000000;
    block.hashPrevBlock = uint256{193};
    block.nTime = 1795000015; // A V1 bucket edge must not truncate this window.
    block.nBits = 0x207fffff;
    block.vtx = {MakeTransactionRef(cb)};
    const auto job{dna::RXCapacityJobId(block, 3)};
    const auto target{dna::RXCapacityRegtestTarget()};
    BOOST_REQUIRE(job && target);
    dna::RXCapacityVerifier verifier{block.hashPrevBlock};
    BOOST_REQUIRE(verifier.Ready());
    uint64_t nonce{0};
    while (nonce < 4096 && !verifier.Verify(*job, nonce, *target)) ++nonce;
    BOOST_REQUIRE(nonce < 4096);
    cb.vout.emplace_back(0, dna::BuildRXCapacityTicketScript({nonce, 3, block.nTime}));
    block.vtx[0] = MakeTransactionRef(cb);
    block.hashMerkleRoot = BlockMerkleRoot(block);
    BOOST_CHECK(dna::RXCapacityJobId(block, 3) == job);
    BOOST_CHECK(!dna::CheckRXCapacityBlock(block));
    BOOST_CHECK(dna::CheckRXCapacityBlock(block, true));
    for (uint32_t delta{0}; delta < 16; ++delta) {
        auto change{block};
        change.nTime += delta;
        change.nVersion ^= dna::CAPACITY_V2_VERSION_MASK;
        BOOST_CHECK(dna::RXCapacityJobId(change, 3) == job);
    }
    auto change{block};
    change.nTime += 15;
    BOOST_CHECK(dna::CheckRXCapacityBlock(change, true));
    change.nTime = block.nTime + 16;
    BOOST_CHECK(!dna::RXCapacityJobId(change, 3));
    change.nTime = block.nTime - 1;
    BOOST_CHECK(!dna::RXCapacityJobId(change, 3));
    cb.vout.back().scriptPubKey = dna::BuildRXCapacityTicketScript({nonce, 3, block.nTime - 1});
    change = block;
    change.vtx[0] = MakeTransactionRef(cb);
    BOOST_CHECK(dna::RXCapacityJobId(change, 3) != job);
    cb.vout.back().scriptPubKey = dna::BuildRXCapacityTicketScript({nonce, 3, 0xfffffff8});
    change.vtx[0] = MakeTransactionRef(cb);
    change.nTime = 0xffffffff;
    BOOST_CHECK(dna::RXCapacityJobId(change, 3));
    change.nTime = 0; // No wrapping the authorized window.
    BOOST_CHECK(!dna::RXCapacityJobId(change, 3));
}

BOOST_AUTO_TEST_CASE(light_randomx_checks_real_proof_and_bindings)
{
    const uint256 anchor{55};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE_MESSAGE(verifier.Ready(), "RandomX light VM requires about 256 MiB of RAM");

    dna::RXHeader first;
    first.sha_anchor = anchor;
    first.seed_id = dna::RXPrototypeSeed(anchor);
    first.time = 1795000000;
    first.target_be.fill(0xff);
    first.nonce = 1;

    dna::RXTarget digest{};
    BOOST_REQUIRE(verifier.Calculate(first, digest));
    BOOST_CHECK(std::any_of(digest.begin(), digest.end(), [](uint8_t x) { return x != 0; }));
    BOOST_CHECK(verifier.Verify(first, first.target_be));

    auto child = first;
    child.sequence = 1;
    child.prev_rx = dna::RXBlockId(first);
    BOOST_CHECK(verifier.Verify(child, child.target_be, &first));
    BOOST_CHECK(!verifier.Verify(child, child.target_be));

    dna::RXTarget next_digest{};
    BOOST_REQUIRE(verifier.Calculate(child, next_digest));
    BOOST_CHECK(next_digest != digest); // Parent, sequence and nonce are bound.

    const dna::RXTarget zero{};
    BOOST_CHECK(!verifier.Verify(child, zero, &first));
    child.seed_id = uint256{99};
    BOOST_CHECK(!verifier.Calculate(child, next_digest));
    BOOST_CHECK(!verifier.Verify(child, child.target_be, &first));
    child.seed_id = dna::RXPrototypeSeed(anchor);
    child.sha_anchor = uint256{56};
    BOOST_CHECK(!verifier.Verify(child, child.target_be, &first));
}

BOOST_AUTO_TEST_CASE(randomx_threshold_accepts_and_rejects_real_hashes)
{
    const uint256 anchor{88};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    dna::RXHeader candidate;
    candidate.sha_anchor = anchor;
    candidate.seed_id = dna::RXPrototypeSeed(anchor);
    candidate.time = 1795000000;
    // Half-range target: expected average two trials per successful proof.
    // Target stays unchanged during mining, since it is hashed in RXProofInput.
    candidate.target_be.fill(0xff);
    candidate.target_be.front() = 0x7f;

    bool found_valid{false};
    bool found_invalid{false};
    for (uint64_t nonce = 0; nonce < 32 && !(found_valid && found_invalid); ++nonce) {
        candidate.nonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(candidate, digest));
        const bool should_accept = digest <= candidate.target_be;
        BOOST_CHECK_EQUAL(verifier.Verify(candidate, candidate.target_be), should_accept);
        if (should_accept) {
            found_valid = true;
        } else {
            found_invalid = true;
        }
    }
    BOOST_CHECK(found_valid);
    BOOST_CHECK(found_invalid);
}

BOOST_AUTO_TEST_CASE(prefix_commitment_rejects_invalid_randomx_proofs)
{
    const uint256 anchor{120};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    dna::RXHeader first;
    first.sha_anchor = anchor;
    first.seed_id = dna::RXPrototypeSeed(anchor);
    first.time = 1795000000;
    first.target_be.fill(0xff);

    auto second = first;
    second.sequence = 1;
    second.prev_rx = dna::RXBlockId(first);
    std::array<dna::RXHeader, 2> prefix{first, second};
    const auto commitment = verifier.VerifyPrefix(prefix, first.target_be);
    BOOST_REQUIRE(commitment.has_value());
    BOOST_CHECK_EQUAL(commitment->count, 2U);

    // The header-only builder cannot establish proof validity on its own.
    prefix[1].target_be.fill(0);
    BOOST_CHECK(dna::BuildRXPrefixCommitment(anchor, prefix).has_value());
    BOOST_CHECK(!verifier.VerifyPrefix(prefix, first.target_be).has_value());
    prefix[1] = second;
    prefix[1].prev_rx = uint256{121};
    BOOST_CHECK(!verifier.VerifyPrefix(prefix, first.target_be).has_value());
}

BOOST_AUTO_TEST_CASE(real_randomx_prefix_requires_exact_bodies_and_no_sha_conflicts)
{
    const uint256 anchor{121};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    CMutableTransaction tx;
    tx.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{12}), 0});
    tx.vout.emplace_back(1000, CScript{});
    const CTransactionRef rx_tx = MakeTransactionRef(std::move(tx));

    std::array<std::vector<CTransactionRef>, 1> bodies{{{rx_tx}}};
    dna::RXHeader header;
    header.sha_anchor = anchor;
    header.seed_id = dna::RXPrototypeSeed(anchor);
    header.tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[0]);
    header.time = 1795000000;
    header.target_be.fill(0xff);
    std::array<dna::RXHeader, 1> headers{header};

    const std::vector<CTransactionRef> no_sha_transactions{};
    const auto valid = verifier.VerifyPrefixWithBodies(headers, bodies, no_sha_transactions,
                                                       header.target_be);
    BOOST_REQUIRE(valid);
    BOOST_CHECK_EQUAL(valid->count, 1U);

    // A SHA transaction cannot claim a prevout already used in RX.
    CMutableTransaction duplicate_spend;
    duplicate_spend.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{12}), 0});
    duplicate_spend.vout.emplace_back(500, CScript{});
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin.front().scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{});
    const std::vector<CTransactionRef> conflicting_sha{
        MakeTransactionRef(std::move(coinbase)), MakeTransactionRef(std::move(duplicate_spend))};
    BOOST_CHECK(!verifier.VerifyPrefixWithBodies(headers, bodies, conflicting_sha,
                                                 header.target_be));

    // A body mismatch must fail even when the RandomX header proof is valid.
    std::array<std::vector<CTransactionRef>, 1> missing_body{{{}}};
    BOOST_CHECK(!verifier.VerifyPrefixWithBodies(headers, missing_body, no_sha_transactions,
                                                 header.target_be));
    auto invalid_header = headers;
    invalid_header[0].target_be.fill(0);
    BOOST_CHECK(!verifier.VerifyPrefixWithBodies(invalid_header, bodies, no_sha_transactions,
                                                 header.target_be));
}

BOOST_AUTO_TEST_CASE(per_header_targets_require_exact_schedule_and_real_proofs)
{
    const uint256 anchor{122};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    dna::RXHeader first;
    first.sha_anchor = anchor;
    first.seed_id = dna::RXPrototypeSeed(anchor);
    first.time = 1795000000;
    first.target_be.fill(0xff);

    dna::RXHeader second = first;
    second.sequence = 1;
    second.time += 30;
    second.target_be.front() = 0x7f; // Synthetic next target; policy remains OPEN.
    second.prev_rx = dna::RXBlockId(first);

    bool found{false};
    for (uint64_t nonce = 0; nonce < 64; ++nonce) {
        second.nonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(second, digest));
        if (digest <= second.target_be) {
            found = true;
            break;
        }
    }
    BOOST_REQUIRE(found);

    const std::array<dna::RXHeader, 2> prefix{first, second};
    const std::array<dna::RXTarget, 2> schedule{first.target_be, second.target_be};
    BOOST_CHECK(verifier.VerifyPrefixWithTargets(prefix, schedule).has_value());
    BOOST_CHECK(!verifier.VerifyPrefix(prefix, first.target_be).has_value());

    auto wrong_schedule = schedule;
    wrong_schedule[1] = first.target_be;
    BOOST_CHECK(!verifier.VerifyPrefixWithTargets(prefix, wrong_schedule).has_value());
    BOOST_CHECK(!verifier.VerifyPrefixWithTargets(prefix,
        std::span<const dna::RXTarget>{schedule.data(), 1}).has_value());
    const dna::RXTarget zero{};
    wrong_schedule[1] = zero;
    BOOST_CHECK(!verifier.VerifyPrefixWithTargets(prefix, wrong_schedule).has_value());

    std::array<std::vector<CTransactionRef>, 2> empty_bodies{};
    const std::vector<CTransactionRef> empty_sha{};
    BOOST_CHECK(verifier.VerifyPrefixWithBodiesAndTargets(prefix, empty_bodies,
        empty_sha, schedule).has_value());
    BOOST_CHECK(!verifier.VerifyPrefixWithBodiesAndTargets(prefix, empty_bodies,
        empty_sha, wrong_schedule).has_value());
    BOOST_CHECK(!verifier.VerifyPrefixWithBodiesAndTargets(prefix,
        std::span<const std::vector<CTransactionRef>>{empty_bodies.data(), 1},
        empty_sha, schedule).has_value());
}

BOOST_AUTO_TEST_CASE(window_candidate_schedule_can_be_verified_with_actual_randomx)
{
    const uint256 anchor{123};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    const dna::RXWindowRetargetConfig config{30, 2, 4};
    dna::RXTarget initial{};
    initial.fill(0xff);
    initial[0] = 0x7f; // Half-range target for deterministic fast test mining.
    dna::RXTarget cap{};
    cap.fill(0xff);
    const std::array<uint32_t, 4> times{1795000000, 1795000030, 1795000090, 1795000120};
    const std::array<uint32_t, 3> history{times[0], times[1], times[2]};
    const auto retarget = dna::CalculateRXWindowTargetPrototype(initial, cap, history, config);
    BOOST_REQUIRE(retarget);
    BOOST_CHECK(*retarget > initial);

    std::array<dna::RXHeader, 4> prefix{};
    for (size_t i = 0; i < prefix.size(); ++i) {
        auto& h = prefix[i];
        h.sha_anchor = anchor;
        h.seed_id = dna::RXPrototypeSeed(anchor);
        h.sequence = i;
        h.time = times[i];
        h.target_be = i == 3 ? *retarget : initial;
        if (i) h.prev_rx = dna::RXBlockId(prefix[i - 1]);

        bool found{false};
        for (uint64_t nonce = 0; nonce < 64; ++nonce) {
            h.nonce = nonce;
            dna::RXTarget digest{};
            BOOST_REQUIRE(verifier.Calculate(h, digest));
            if (digest <= h.target_be) {
                found = true;
                break;
            }
        }
        BOOST_REQUIRE(found);
    }

    const auto schedule = dna::BuildRXWindowTargetSchedulePrototype(prefix, initial, cap, config);
    BOOST_REQUIRE(schedule);
    BOOST_CHECK_EQUAL(schedule->size(), prefix.size());
    BOOST_CHECK((*schedule)[3] == *retarget);
    BOOST_CHECK(verifier.VerifyPrefixWithTargets(prefix, *schedule).has_value());

    // Advertising the initial target after retarget fails even if it was an
    // authentic PoW header under a different target.
    auto tampered = prefix;
    tampered[3].target_be = initial;
    BOOST_CHECK(!dna::BuildRXWindowTargetSchedulePrototype(tampered, initial, cap, config));
    BOOST_CHECK(!verifier.VerifyPrefixWithTargets(tampered, *schedule).has_value());

    // Compose target derivation, actual RandomX PoW and body prechecks in one
    // isolated gate. An explicit RX count budget is enforced before hashing.
    const std::array<std::vector<CTransactionRef>, 4> empty_bodies{};
    const std::vector<CTransactionRef> no_sha{};
    BOOST_CHECK(verifier.VerifyWindowPrefixWithBodiesPrototype(prefix, empty_bodies,
        no_sha, initial, cap, config, /*max_rx_headers=*/4).has_value());
    BOOST_CHECK(!verifier.VerifyWindowPrefixWithBodiesPrototype(prefix, empty_bodies,
        no_sha, initial, cap, config, /*max_rx_headers=*/3).has_value());
    BOOST_CHECK(!verifier.VerifyWindowPrefixWithBodiesPrototype(tampered, empty_bodies,
        no_sha, initial, cap, config, /*max_rx_headers=*/4).has_value());
    BOOST_CHECK(!verifier.VerifyWindowPrefixWithBodiesPrototype(prefix,
        std::span<const std::vector<CTransactionRef>>{empty_bodies.data(), 3},
        no_sha, initial, cap, config, /*max_rx_headers=*/4).has_value());
}

BOOST_AUTO_TEST_CASE(real_rx_proof_fees_and_contextual_utxo_transition_are_composable)
{
    const uint256 anchor{124};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    CCoinsView base;
    CCoinsViewCache parent{&base};
    parent.SetBestBlock(anchor);
    const COutPoint input{Txid::FromUint256(uint256{125}), 0};
    parent.AddCoin(input, Coin{CTxOut{3000, CScript{} << OP_TRUE}, 1, false}, false);

    CMutableTransaction spending;
    spending.vin.emplace_back(input);
    spending.vout.emplace_back(1000, CScript{}); // RX fee = 2000 sats.
    const auto rx_tx = MakeTransactionRef(std::move(spending));
    const std::array<std::vector<CTransactionRef>, 1> bodies{{{rx_tx}}};

    CMutableTransaction issuance;
    issuance.vin.resize(1);
    issuance.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    issuance.vout.emplace_back(50 * COIN + 2000, CScript{});
    const std::vector<CTransactionRef> sha{MakeTransactionRef(std::move(issuance))};

    dna::RXHeader header;
    header.sha_anchor = anchor;
    header.seed_id = dna::RXPrototypeSeed(anchor);
    header.time = 1795000000;
    header.tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[0]);
    header.target_be.fill(0xff);
    header.target_be.front() = 0x7f;
    bool found{false};
    for (uint64_t nonce = 0; nonce < 64; ++nonce) {
        header.nonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(header, digest));
        if (digest <= header.target_be) {
            found = true;
            break;
        }
    }
    BOOST_REQUIRE(found);
    const std::array<dna::RXHeader, 1> headers{header};
    dna::RXTarget limit{};
    limit.fill(0xff);
    const dna::RXWindowRetargetConfig config{30, 2, 4};

    const auto prefix = verifier.VerifyWindowPrefixWithBodiesPrototype(headers,
        bodies, sha, header.target_be, limit, config, /*max_rx_headers=*/1);
    BOOST_REQUIRE(prefix);
    BOOST_CHECK_EQUAL(prefix->count, 1U);

    // Build synthetic, contiguous SHA ancestry for the independent UTXO
    // contextual prototype. This does not constitute a valid SHA PoW chain.
    constexpr int height{201};
    std::vector<std::unique_ptr<CBlockIndex>> history;
    for (int i = 0; i < height; ++i) {
        auto idx = std::make_unique<CBlockIndex>(CBlockHeader{});
        idx->nHeight = i;
        idx->nTime = 1795000000 + static_cast<uint32_t>(i) * 600;
        if (!history.empty()) idx->pprev = history.back().get();
        history.push_back(std::move(idx));
    }
    history.back()->phashBlock = &anchor;
    CBlockIndex candidate{CBlockHeader{}};
    candidate.nHeight = height;
    candidate.pprev = history.back().get();
    const dna::RXContextualValidation context{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        LOCKTIME_VERIFY_SEQUENCE, /*max_rx_blocks=*/1, /*max_combined_tx_weight=*/10000,
        /*sha_segwit_active=*/false};
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    const auto transition = dna::BuildRXUTXOTransitionPrototype(anchor, headers,
        bodies, sha, parent, height, consensus, context);
    BOOST_REQUIRE(transition);
    BOOST_CHECK(transition->accounting.prefix.tip == prefix->tip);
    BOOST_CHECK_EQUAL(transition->accounting.rx_fees, 2000);
    BOOST_CHECK_EQUAL(transition->accounting.sha_fees, 0);
    BOOST_CHECK_EQUAL(transition->accounting.coinbase_claim, 50 * COIN + 2000);
    BOOST_CHECK_EQUAL(transition->changes.size(), 3U); // spent, RX, coinbase.
    BOOST_CHECK(parent.HaveCoin(input));
    BOOST_CHECK(!parent.HaveCoin(COutPoint{rx_tx->GetHash(), 0}));
    BOOST_CHECK(!parent.HaveCoin(COutPoint{sha[0]->GetHash(), 0}));

    auto wrong_body = bodies;
    wrong_body[0].clear();
    BOOST_CHECK(!verifier.VerifyWindowPrefixWithBodiesPrototype(headers, wrong_body,
        sha, header.target_be, limit, config, /*max_rx_headers=*/1));

    CMutableTransaction excessive;
    excessive.vin.resize(1);
    excessive.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    excessive.vout.emplace_back(50 * COIN + 2001, CScript{});
    const std::vector<CTransactionRef> overclaim{MakeTransactionRef(std::move(excessive))};
    BOOST_CHECK(verifier.VerifyWindowPrefixWithBodiesPrototype(headers, bodies,
        overclaim, header.target_be, limit, config, /*max_rx_headers=*/1));
    BOOST_CHECK(!dna::BuildRXUTXOTransitionPrototype(anchor, headers, bodies,
        overclaim, parent, height, consensus, context));
    BOOST_CHECK(parent.HaveCoin(input));
}

BOOST_AUTO_TEST_CASE(sha_randomx_and_utxo_pass_one_read_only_checkpoint_gate)
{
    const uint256 anchor{220};
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());
    const auto consensus = CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();
    constexpr uint32_t sha_bits{0x207fffff}; // Deliberately easy regtest, NOT SHA D1.

    CCoinsView base;
    CCoinsViewCache parent_coins{&base};
    parent_coins.SetBestBlock(anchor);
    const COutPoint input{Txid::FromUint256(uint256{221}), 0};
    parent_coins.AddCoin(input, Coin{CTxOut{3000, CScript{} << OP_TRUE}, 0, false}, false);

    CMutableTransaction spending;
    spending.vin.emplace_back(input);
    spending.vout.emplace_back(1000, CScript{}); // RX fee 2000 sats.
    const auto rx_tx = MakeTransactionRef(std::move(spending));
    const std::array<std::vector<CTransactionRef>, 1> bodies{{{rx_tx}}};

    dna::RXHeader header;
    header.sha_anchor = anchor;
    header.seed_id = dna::RXPrototypeSeed(anchor);
    header.time = 1795000000;
    header.tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[0]);
    header.target_be.fill(0xff);
    header.target_be.front() = 0x7f;
    bool rx_mined{false};
    for (uint64_t nonce = 0; nonce < 128; ++nonce) {
        header.nonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(header, digest));
        if (digest <= header.target_be) {
            rx_mined = true;
            break;
        }
    }
    BOOST_REQUIRE(rx_mined);
    const std::array<dna::RXHeader, 1> headers{header};
    const std::array<dna::RXTarget, 1> targets{header.target_be};
    const auto prefix = dna::BuildRXPrefixCommitment(anchor, headers);
    BOOST_REQUIRE(prefix);

    auto build_sha = [&](CAmount claimed_reward, bool corrupt_marker = false,
                         bool invalid_coinbase_script = false, bool wrong_bip34_height = false) {
        CMutableTransaction cb;
        cb.vin.resize(1);
        cb.vin[0].scriptSig = invalid_coinbase_script ? CScript{} << OP_1 :
            wrong_bip34_height ? CScript{} << OP_2 << OP_2 : CScript{} << OP_1 << OP_2;
        cb.vout.emplace_back(claimed_reward, CScript{} << OP_TRUE);
        CScript marker = dna::BuildSHACheckpointScriptPrototype(*prefix);
        if (corrupt_marker) marker[11] ^= 1;
        cb.vout.emplace_back(0, marker);
        CBlock block;
        block.nVersion = 4;
        block.hashPrevBlock = anchor;
        block.nTime = 1795000600;
        block.nBits = sha_bits;
        block.vtx.push_back(MakeTransactionRef(std::move(cb)));
        block.hashMerkleRoot = BlockMerkleRoot(block);
        bool mined{false};
        for (uint32_t nonce = 0; nonce < 10000; ++nonce) {
            block.nNonce = nonce;
            if (CheckProofOfWork(block.GetHash(), block.nBits, consensus)) {
                mined = true;
                break;
            }
        }
        BOOST_REQUIRE(mined);
        return block;
    };

    const CBlock block = build_sha(50 * COIN + 2000);
    CBlockIndex genesis{CBlockHeader{}};
    genesis.nHeight = 0;
    genesis.nBits = sha_bits;
    genesis.phashBlock = &anchor;
    CBlockIndex candidate{block.GetBlockHeader()};
    candidate.nHeight = 1;
    candidate.pprev = &genesis;
    const dna::RXContextualValidation context{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        LOCKTIME_VERIFY_SEQUENCE, /*max_rx_blocks=*/1, /*max_combined_tx_weight=*/10000,
        /*sha_segwit_active=*/false, /*validation_time=*/block.nTime};

    auto check = [&](const CBlock& b, const dna::RXContextualValidation& c) {
        return dna::VerifyDNASettlementCandidatePrototype(b, headers, bodies, targets,
            sha_bits, verifier, parent_coins, consensus, c);
    };
    const auto valid = check(block, context);
    BOOST_REQUIRE(valid);
    BOOST_CHECK_EQUAL(valid->accounting.rx_fees, 2000);
    BOOST_CHECK_EQUAL(valid->accounting.sha_fees, 0);
    BOOST_CHECK_EQUAL(valid->accounting.coinbase_claim, 50 * COIN + 2000);
    BOOST_CHECK_EQUAL(valid->changes.size(), 3U);
    BOOST_CHECK(parent_coins.HaveCoin(input));
    BOOST_CHECK(!parent_coins.HaveCoin(COutPoint{rx_tx->GetHash(), 0}));

    const dna::RXContextualValidation unknown_activation{candidate,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000};
    BOOST_CHECK(!check(block, unknown_activation));
    const dna::RXContextualValidation active_segwit{candidate,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, true, block.nTime};
    BOOST_CHECK(check(block, active_segwit)); // No witness is valid post-activation.
    const dna::RXContextualValidation no_clock{candidate,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, true};
    BOOST_CHECK(!check(block, no_clock));

    BOOST_CHECK(!dna::VerifyDNASettlementCandidatePrototype(block, headers, bodies,
        targets, /*wrong expected SHA nBits=*/0x1d00ffff, verifier, parent_coins, consensus, context));
    genesis.nBits = 0; // Invalid SHA-parent target must fail before trusting caller's bits.
    BOOST_CHECK(!check(block, context));
    genesis.nBits = sha_bits;
    genesis.nTime = block.nTime; // Candidate timestamp must exceed SHA parent MTP.
    BOOST_CHECK(!check(block, context));
    genesis.nTime = 0;
    auto wrong_targets = targets;
    wrong_targets[0][0] = 0x3f;
    BOOST_CHECK(!dna::VerifyDNASettlementCandidatePrototype(block, headers, bodies,
        wrong_targets, sha_bits, verifier, parent_coins, consensus, context));
    const std::array<std::vector<CTransactionRef>, 1> missing_bodies{};
    BOOST_CHECK(!dna::VerifyDNASettlementCandidatePrototype(block, headers, missing_bodies,
        targets, sha_bits, verifier, parent_coins, consensus, context));
    BOOST_CHECK(!dna::VerifyDNASettlementCandidatePrototype(block, headers, bodies,
        std::span<const dna::RXTarget>{}, sha_bits, verifier, parent_coins, consensus, context));

    const CBlock wrong_marker = build_sha(50 * COIN + 2000, /*corrupt_marker=*/true);
    CBlockIndex marker_index{wrong_marker.GetBlockHeader()};
    marker_index.nHeight = 1;
    marker_index.pprev = &genesis;
    const dna::RXContextualValidation marker_context{marker_index,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, false, block.nTime};
    BOOST_CHECK(!check(wrong_marker, marker_context));

    const CBlock overpaid = build_sha(50 * COIN + 2001);
    CBlockIndex overpaid_index{overpaid.GetBlockHeader()};
    overpaid_index.nHeight = 1;
    overpaid_index.pprev = &genesis;
    const dna::RXContextualValidation overpaid_context{overpaid_index,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, false, block.nTime};
    BOOST_CHECK(!check(overpaid, overpaid_context));

    // A correctly mined SHA header and DNA marker cannot bypass Bitcoin's
    // original context-free block / coinbase-script validation.
    const CBlock malformed = build_sha(50 * COIN + 2000, false, true);
    CBlockIndex malformed_index{malformed.GetBlockHeader()};
    malformed_index.nHeight = 1;
    malformed_index.pprev = &genesis;
    const dna::RXContextualValidation malformed_context{malformed_index,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, false, block.nTime};
    BOOST_CHECK(!check(malformed, malformed_context));

    const CBlock wrong_height = build_sha(50 * COIN + 2000, false, false, true);
    CBlockIndex height_index{wrong_height.GetBlockHeader()};
    height_index.nHeight = 1;
    height_index.pprev = &genesis;
    const dna::RXContextualValidation height_context{height_index,
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE, 1, 10000, false, block.nTime};
    BOOST_CHECK(!check(wrong_height, height_context)); // Valid PoW but invalid BIP34.

    // A coinbase witness does not change its txid or SHA block hash, so the
    // gate also needs the actual weight check beyond CheckBlock's base size.
    CBlock heavy_witness = block;
    CMutableTransaction heavy_coinbase{*heavy_witness.vtx[0]};
    heavy_coinbase.vin[0].scriptWitness.stack.emplace_back(MAX_BLOCK_WEIGHT, 0);
    heavy_witness.vtx[0] = MakeTransactionRef(std::move(heavy_coinbase));
    BOOST_CHECK(heavy_witness.GetHash() == block.GetHash());
    BOOST_CHECK(GetBlockWeight(heavy_witness) > MAX_BLOCK_WEIGHT);
    BOOST_CHECK(!check(heavy_witness, context));

    // SHA candidate header and explicit resource budgets must also match.
    BOOST_CHECK(!check(overpaid, context));
    const dna::RXContextualValidation no_cap{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        LOCKTIME_VERIFY_SEQUENCE, std::nullopt, 10000, false, block.nTime};
    BOOST_CHECK(!check(block, no_cap));
    const dna::RXContextualValidation too_small{candidate, MANDATORY_SCRIPT_VERIFY_FLAGS,
        LOCKTIME_VERIFY_SEQUENCE, 0, 10000, false, block.nTime};
    BOOST_CHECK(!check(block, too_small));
    BOOST_CHECK(parent_coins.HaveCoin(input));
    BOOST_CHECK(!parent_coins.HaveCoin(COutPoint{block.vtx[0]->GetHash(), 0}));
}

BOOST_AUTO_TEST_CASE(audited_sha_genesis_history_binds_real_rx_proof_and_utxo_gate)
{
    const auto params = CreateChainParams(*m_node.args, ChainType::REGTEST);
    const auto& consensus = params->GetConsensus();
    const CBlockHeader genesis = params->GenesisBlock().GetBlockHeader();
    const uint256 anchor = genesis.GetHash();
    dna::RXLightVerifier verifier{anchor};
    BOOST_REQUIRE(verifier.Ready());

    CCoinsView base;
    CCoinsViewCache coins{&base};
    coins.SetBestBlock(anchor);
    const COutPoint input{Txid::FromUint256(uint256{uint8_t{91}}), 0};
    coins.AddCoin(input, Coin{CTxOut{3000, CScript{} << OP_TRUE}, 0, false}, false);

    CMutableTransaction spend;
    spend.vin.emplace_back(input);
    spend.vout.emplace_back(1000, CScript{}); // 2000 sats of RX fees.
    const auto rx_tx = MakeTransactionRef(std::move(spend));
    const std::array<std::vector<CTransactionRef>, 1> bodies{{{rx_tx}}};

    dna::RXHeader rx;
    rx.sha_anchor = anchor;
    rx.seed_id = dna::RXPrototypeSeed(anchor);
    rx.time = genesis.nTime + 30;
    rx.tx_merkle_root = *dna::ComputeRXBodyRoot(bodies[0]);
    rx.target_be.fill(0xff);
    rx.target_be[0] = 0x7f;
    bool mined_rx{false};
    for (uint64_t nonce = 0; nonce < 128; ++nonce) {
        rx.nonce = nonce;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(rx, digest));
        if (digest <= rx.target_be) {
            mined_rx = true;
            break;
        }
    }
    BOOST_REQUIRE(mined_rx);
    const std::array<dna::RXHeader, 1> rx_headers{rx};
    const auto prefix = dna::BuildRXPrefixCommitment(anchor, rx_headers);
    BOOST_REQUIRE(prefix);

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN + 2000, CScript{} << OP_TRUE);
    coinbase.vout.emplace_back(0, dna::BuildSHACheckpointScriptPrototype(*prefix));
    CBlock sha_block;
    sha_block.nVersion = 4;
    sha_block.hashPrevBlock = anchor;
    sha_block.nTime = genesis.nTime + 600;
    sha_block.nBits = genesis.nBits; // Regtest easy SHA, never Bitcoin D1.
    sha_block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    sha_block.hashMerkleRoot = BlockMerkleRoot(sha_block);
    bool mined_sha{false};
    for (uint32_t nonce = 0; nonce < 100000; ++nonce) {
        sha_block.nNonce = nonce;
        if (CheckProofOfWork(sha_block.GetHash(), sha_block.nBits, consensus)) {
            mined_sha = true;
            break;
        }
    }
    BOOST_REQUIRE(mined_sha);

    const std::array<CBlockHeader, 2> sha_headers{genesis, sha_block.GetBlockHeader()};
    const dna::SHAAuditedSettlementPolicyPrototype policy{
        MANDATORY_SCRIPT_VERIFY_FLAGS, LOCKTIME_VERIFY_SEQUENCE,
        /*max_sha_headers=*/2, /*max_rx_blocks=*/1,
        /*max_combined_tx_weight=*/10000, /*sha_segwit_active=*/false,
        /*validation_time_seconds=*/sha_block.nTime,
        /*rx_timestamp_policy=*/dna::RXTimestampCandidateConfig{},
        /*rx_window_target_policy=*/dna::RXWindowTargetPolicyPrototype{
            rx.target_be, rx.target_be, dna::RXWindowRetargetConfig{}}};
    const auto check = [&](const auto& history, const auto& rules) {
        return dna::VerifyDNASettlementWithAuditedSHAHeadersPrototype(sha_block, history,
            rx_headers, bodies, verifier, coins, consensus, rules);
    };
    const auto valid = check(sha_headers, policy);
    BOOST_REQUIRE(valid);
    BOOST_CHECK_EQUAL(valid->accounting.rx_fees, 2000);
    BOOST_CHECK_EQUAL(valid->accounting.coinbase_claim, 50 * COIN + 2000);
    BOOST_CHECK_EQUAL(valid->changes.size(), 3U);
    BOOST_CHECK(coins.HaveCoin(input));
    BOOST_CHECK(!coins.HaveCoin(COutPoint{rx_tx->GetHash(), 0}));

    BOOST_CHECK(!check(std::span<const CBlockHeader>{&sha_headers[1], 1}, policy));
    BOOST_CHECK(!check(std::span<const CBlockHeader>{sha_headers.data(), 1}, policy));
    auto changed = sha_headers;
    changed[0].nTime += 1; // Different genesis, even if forged candidate metadata looks right.
    BOOST_CHECK(!check(changed, policy));
    changed = sha_headers;
    changed[1].hashPrevBlock = uint256{uint8_t{92}};
    BOOST_CHECK(!check(changed, policy));
    changed = sha_headers;
    changed[1].nBits ^= 1;
    BOOST_CHECK(!check(changed, policy));

    auto limited = policy;
    limited.max_sha_headers = 1;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.sha_segwit_active = std::nullopt;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.validation_time_seconds = static_cast<int64_t>(sha_block.nTime) - MAX_FUTURE_BLOCK_TIME - 1;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.max_rx_blocks = 0;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_timestamp_policy = std::nullopt;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_timestamp_policy->median_window = 0;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_window_target_policy = std::nullopt;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_window_target_policy->window.window_blocks = 1;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_window_target_policy->initial_target[0] = 0x3f;
    BOOST_CHECK(!check(sha_headers, limited));
    limited = policy;
    limited.rx_window_target_policy->pow_limit[0] = 0x3f;
    BOOST_CHECK(!check(sha_headers, limited));

    // A valid RX proof with an already-mined SHA checkpoint is not enough:
    // RX timestamps must pass the chosen policy against audited SHA MTP.
    auto changed_rx_headers = rx_headers;
    changed_rx_headers[0].time = genesis.nTime; // Not after SHA parent MTP.
    BOOST_CHECK(!dna::VerifyDNASettlementWithAuditedSHAHeadersPrototype(
        sha_block, sha_headers, changed_rx_headers, bodies,
        verifier, coins, consensus, policy));
    changed_rx_headers = rx_headers;
    changed_rx_headers[0].time = sha_block.nTime + 7201; // Beyond RX future cap.
    BOOST_CHECK(!dna::VerifyDNASettlementWithAuditedSHAHeadersPrototype(
        sha_block, sha_headers, changed_rx_headers, bodies,
        verifier, coins, consensus, policy));
    BOOST_CHECK(coins.HaveCoin(input));
}

BOOST_AUTO_TEST_CASE(single_sha_chain_randomx_prevalidation_commits_exact_order)
{
    const uint256 parent{75};
    dna::RXTxPrevalidationVerifier verifier{parent};
    BOOST_REQUIRE(verifier.Ready());

    CMutableTransaction transaction;
    transaction.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{76}), 0});
    transaction.vout.emplace_back(1000, CScript{} << OP_TRUE);
    const auto tx{MakeTransactionRef(std::move(transaction))};
    const std::vector<CTransactionRef> body{tx};
    const auto root{dna::RXPrevalidatedTransactionRoot(body)};
    BOOST_REQUIRE(root);

    dna::RXTxPrevalidationProof proof;
    proof.sha_parent = parent;
    proof.transaction_root = *root;
    proof.target_be.fill(0xff);
    proof.target_be[0] = 0x7f;
    bool found{false};
    for (uint64_t n = 0; n < 128; ++n) {
        proof.nonce = n;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(proof, digest));
        if (dna::CheckRXDigestTarget(digest, proof.target_be, proof.target_be)) {
            found = true;
            break;
        }
    }
    BOOST_REQUIRE(found);
    BOOST_CHECK(verifier.Verify(proof, body, proof.target_be));
    BOOST_CHECK(dna::RXPrevalidationProofMatchesCandidate(proof, parent, body, proof.target_be));
    BOOST_CHECK(!dna::RXPrevalidationProofMatchesCandidate(proof, uint256{79}, body, proof.target_be));
    auto other_target{proof.target_be};
    other_target[0] ^= 1;
    BOOST_CHECK(!dna::RXPrevalidationProofMatchesCandidate(proof, parent, body, other_target));

    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    coinbase.vout.emplace_back(0, dna::BuildRXTxPrevalidationScript(proof));
    CBlock sha;
    sha.hashPrevBlock = parent;
    sha.vtx = {MakeTransactionRef(std::move(coinbase)), tx};
    sha.hashMerkleRoot = BlockMerkleRoot(sha);

    BOOST_CHECK(dna::CheckRXTxPrevalidationCommitment(sha, proof));
    const auto recovered{dna::ReadRXTxPrevalidationProof(sha)};
    BOOST_REQUIRE(recovered);
    BOOST_CHECK_EQUAL(recovered->nonce, proof.nonce);
    BOOST_CHECK(recovered->transaction_root == proof.transaction_root);
    BOOST_CHECK(verifier.Verify(*recovered, body, proof.target_be));

    auto wrong_parent{proof};
    wrong_parent.sha_parent = uint256{77};
    BOOST_CHECK(!verifier.Verify(wrong_parent, body, wrong_parent.target_be));
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(sha, wrong_parent));
    auto wrong_root{proof};
    wrong_root.transaction_root = uint256{78};
    BOOST_CHECK(!verifier.Verify(wrong_root, body, wrong_root.target_be));
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(sha, wrong_root));

    auto changed{sha};
    changed.hashMerkleRoot = uint256{79};
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(changed, proof));
    changed = sha;
    CMutableTransaction duplicate{*changed.vtx[0]};
    duplicate.vout.emplace_back(0, dna::BuildRXTxPrevalidationScript(proof));
    changed.vtx[0] = MakeTransactionRef(std::move(duplicate));
    changed.hashMerkleRoot = BlockMerkleRoot(changed);
    BOOST_CHECK(!dna::ReadRXTxPrevalidationProof(changed));
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(changed, proof));

    changed = sha;
    CMutableTransaction invalid_coinbase{*changed.vtx[0]};
    CScript bad_script{dna::BuildRXTxPrevalidationScript(proof)};
    bad_script << OP_TRUE; // Contains marker but no longer canonical.
    invalid_coinbase.vout.back().scriptPubKey = bad_script;
    changed.vtx[0] = MakeTransactionRef(std::move(invalid_coinbase));
    changed.hashMerkleRoot = BlockMerkleRoot(changed);
    BOOST_CHECK(!dna::ReadRXTxPrevalidationProof(changed));

    // Another transaction or changed order cannot reuse this RX evidence.
    std::vector<CTransactionRef> changed_body{tx, tx};
    BOOST_CHECK(!dna::RXPrevalidatedTransactionRoot(changed_body));
    BOOST_CHECK(!verifier.Verify(proof, changed_body, proof.target_be));
    BOOST_CHECK(!dna::RXPrevalidationProofMatchesCandidate(proof, parent, changed_body, proof.target_be));
}

BOOST_AUTO_TEST_CASE(single_sha_chain_rx_v2_job_binding_and_prototype_reward_split)
{
    const uint256 parent{211};
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].scriptSig = CScript{} << OP_1 << OP_2;
    coinbase.vout.emplace_back(50 * COIN, CScript{} << OP_TRUE);
    CBlock block;
    block.nVersion = 4;
    block.nBits = 0x207fffff;
    block.hashPrevBlock = parent;
    block.vtx = {MakeTransactionRef(std::move(coinbase))};

    BOOST_CHECK(!dna::SplitRXMiningCoinbasePrototype(block, CScript{} << OP_RETURN, 1000));
    BOOST_CHECK(!dna::SplitRXMiningCoinbasePrototype(block, CScript{} << OP_2, 0));
    BOOST_CHECK(!dna::SplitRXMiningCoinbasePrototype(block, CScript{} << OP_2, 10000));
    BOOST_REQUIRE(dna::SplitRXMiningCoinbasePrototype(block, CScript{} << OP_2, 1000));
    BOOST_CHECK_EQUAL(block.vtx[0]->vout[0].nValue, 45 * COIN);
    BOOST_CHECK_EQUAL(block.vtx[0]->vout[1].nValue, 5 * COIN);
    BOOST_CHECK_EQUAL(block.vtx[0]->GetValueOut(), 50 * COIN);
    const auto initial_job{dna::RXPrevalidationMiningJobId(block)};
    BOOST_REQUIRE(initial_job);

    dna::RXTxPrevalidationProof proof;
    proof.version = 2;
    proof.sha_parent = parent;
    proof.transaction_root = *dna::RXPrevalidatedTransactionRoot({});
    proof.job_id = *initial_job;
    proof.target_be.fill(0xff);
    proof.target_be[0] = 0x7f;
    BOOST_CHECK(!dna::RXPrevalidationProofMatchesCandidate(proof, parent, {}, proof.target_be));
    BOOST_CHECK(dna::RXPrevalidationProofMatchesCandidate(proof, parent, {}, proof.target_be, initial_job));

    dna::RXTxPrevalidationVerifier verifier{parent};
    BOOST_REQUIRE(verifier.Ready());
    bool found{false};
    for (uint64_t n = 0; n < 128; ++n) {
        proof.nonce = n;
        dna::RXTarget digest{};
        BOOST_REQUIRE(verifier.Calculate(proof, digest));
        if (dna::CheckRXDigestTarget(digest, proof.target_be, proof.target_be)) {
            found = true;
            break;
        }
    }
    BOOST_REQUIRE(found);
    BOOST_CHECK(verifier.Verify(proof, {}, proof.target_be));

    CMutableTransaction with_marker{*block.vtx[0]};
    with_marker.vout.emplace_back(0, dna::BuildRXTxPrevalidationScript(proof));
    block.vtx[0] = MakeTransactionRef(std::move(with_marker));
    block.hashMerkleRoot = BlockMerkleRoot(block);
    BOOST_CHECK(dna::RXPrevalidationMiningJobId(block) == initial_job);
    BOOST_CHECK(dna::CheckRXTxPrevalidationCommitment(block, proof));
    auto recovered{dna::ReadRXTxPrevalidationProof(block)};
    BOOST_REQUIRE(recovered);
    BOOST_CHECK_EQUAL(recovered->version, 2U);
    BOOST_CHECK(recovered->job_id == *initial_job);
    BOOST_CHECK(verifier.Verify(*recovered, {}, proof.target_be));

    // A changed payout recipient or value invalidates the mined V2 job,
    // even if the total 50 BTCN2 reward and RX proof are otherwise unchanged.
    auto tampered{block};
    CMutableTransaction changed{*tampered.vtx[0]};
    --changed.vout[0].nValue;
    ++changed.vout[1].nValue;
    tampered.vtx[0] = MakeTransactionRef(std::move(changed));
    tampered.hashMerkleRoot = BlockMerkleRoot(tampered);
    BOOST_CHECK_EQUAL(tampered.vtx[0]->GetValueOut(), 50 * COIN);
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(tampered, proof));
    tampered = block;
    changed = CMutableTransaction{*tampered.vtx[0]};
    changed.vout[1].scriptPubKey = CScript{} << OP_3;
    tampered.vtx[0] = MakeTransactionRef(std::move(changed));
    tampered.hashMerkleRoot = BlockMerkleRoot(tampered);
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(tampered, proof));
    tampered = block;
    tampered.nBits ^= 1;
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(tampered, proof));
    tampered = block;
    tampered.nVersion ^= 1;
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(tampered, proof));
    tampered = block;
    tampered.nNonce += 1; // SHA worker is free to search nonce/time.
    tampered.nTime += 1;
    BOOST_CHECK(dna::CheckRXTxPrevalidationCommitment(tampered, proof));

    auto wrong_job{proof};
    wrong_job.job_id = uint256{9};
    BOOST_CHECK(!dna::CheckRXTxPrevalidationCommitment(block, wrong_job));
    BOOST_CHECK(!verifier.Verify(wrong_job, {}, wrong_job.target_be) ||
                !dna::CheckRXTxPrevalidationCommitment(block, wrong_job));
    tampered = block;
    changed = CMutableTransaction{*tampered.vtx[0]};
    changed.vout.emplace_back(0, dna::BuildRXTxPrevalidationScript(proof));
    tampered.vtx[0] = MakeTransactionRef(std::move(changed));
    tampered.hashMerkleRoot = BlockMerkleRoot(tampered);
    BOOST_CHECK(!dna::ReadRXTxPrevalidationProof(tampered));
}

BOOST_AUTO_TEST_SUITE_END()
