// Copyright (c) 2015-2022 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <chainparams.h>
#include <pow.h>
#include <test/util/random.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(dna_v4_capacity_ticket_network_activation)
{
    const auto main = CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto ordinary_regtest = CreateChainParams(*m_node.args, ChainType::REGTEST);

    ArgsManager v4_args;
    v4_args.ForceSetArg("-dnaprivatetestnet", "1");
    v4_args.ForceSetArg("-dnarequirecapacityticket", "1");
    const auto v4_regtest = CreateChainParams(v4_args, ChainType::REGTEST);

    v4_args.ForceSetArg("-dnaasiclab", "1");
    const auto lab = CreateChainParams(v4_args, ChainType::REGTEST);
    const auto main_with_lab_arg = CreateChainParams(v4_args, ChainType::MAIN);
    BOOST_CHECK(lab->GetConsensus().allow_dna_capacity_v2_lab);
    BOOST_CHECK(!main_with_lab_arg->GetConsensus().allow_dna_capacity_v2_lab);
    BOOST_CHECK(!main->GetConsensus().allow_dna_capacity_v2_lab);
    BOOST_CHECK(!v4_regtest->GetConsensus().allow_dna_capacity_v2_lab);
    BOOST_CHECK(main->GetConsensus().enforce_dna_capacity_ticket);
    BOOST_CHECK(!ordinary_regtest->GetConsensus().enforce_dna_capacity_ticket);
    BOOST_CHECK(v4_regtest->GetConsensus().enforce_dna_capacity_ticket);
}

BOOST_AUTO_TEST_CASE(dna_private_chain_isolation_and_sha_retarget)
{
    ArgsManager private_args;
    private_args.ForceSetArg("-dnaprivatetestnet", "1");
    const auto private_chain = CreateChainParams(private_args, ChainType::REGTEST);
    const auto ordinary = CreateChainParams(*m_node.args, ChainType::REGTEST);
    const auto& consensus = private_chain->GetConsensus();

    BOOST_CHECK_EQUAL(private_chain->GenesisBlock().GetHash().GetHex(),
                      "5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e");
    BOOST_CHECK(private_chain->GenesisBlock().GetHash() != ordinary->GenesisBlock().GetHash());
    BOOST_CHECK(private_chain->MessageStart() != ordinary->MessageStart());
    BOOST_CHECK(private_chain->GetDefaultPort() != ordinary->GetDefaultPort());
    BOOST_CHECK_EQUAL(consensus.nSubsidyHalvingInterval, 210000);
    BOOST_CHECK_EQUAL(consensus.nPowTargetSpacing, 600);
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan, 14 * 24 * 60 * 60);
    BOOST_CHECK_EQUAL(consensus.DifficultyAdjustmentInterval(), 2016);
    BOOST_CHECK(!consensus.fPowNoRetargeting);
    BOOST_CHECK(!consensus.fPowAllowMinDifficultyBlocks);
    BOOST_CHECK(CheckProofOfWork(private_chain->GenesisBlock().GetHash(),
                                private_chain->GenesisBlock().nBits, consensus));
    // The intentionally easy regtest nBits must not be reported as Bitcoin difficulty 1.
    BOOST_CHECK_EQUAL(private_chain->GenesisBlock().nBits, 0x207fffffU);

    std::vector<CBlockIndex> history(2016);
    for (int height = 0; height < 2016; ++height) {
        history[height].nHeight = height;
        history[height].pprev = height ? &history[height - 1] : nullptr;
        history[height].nBits = 0x207fffffU;
        history[height].nTime = 1794924000 + height * 100;
    }
    CBlockHeader candidate;
    candidate.nTime = history.back().nTime + 100;
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2014], &candidate, consensus), 0x207fffffU);
    const auto retarget = GetNextWorkRequired(&history[2015], &candidate, consensus);
    BOOST_CHECK(retarget != 0x207fffffU);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, 2016, 0x207fffffU, retarget));
}

BOOST_AUTO_TEST_CASE(dna_v4_private_sha_retarget_with_fast_and_slow_blocks)
{
    ArgsManager private_args;
    private_args.ForceSetArg("-dnaprivatetestnet", "1");
    const auto private_chain = CreateChainParams(private_args, ChainType::REGTEST);
    const auto& consensus = private_chain->GetConsensus();
    const uint32_t initial_bits = private_chain->GenesisBlock().nBits;
    const int64_t base_time = 1794924000;

    std::vector<CBlockIndex> history(2016);
    CBlockHeader candidate;
    uint32_t fast_bits = initial_bits;
    for (const int64_t spacing : {60, 300, 600, 1200, 2400, 6000}) {
        for (int height = 0; height < 2016; ++height) {
            history[height].nHeight = height;
            history[height].pprev = height ? &history[height - 1] : nullptr;
            history[height].nBits = initial_bits;
            history[height].nTime = base_time + height * spacing;
        }
        candidate.nTime = history.back().nTime + spacing;
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2014], &candidate, consensus), initial_bits);

        const uint32_t next_bits = GetNextWorkRequired(&history[2015], &candidate, consensus);
        BOOST_TEST_MESSAGE("V4 initial difficulty, spacing=" << spacing << "s, retarget bits="
                           << std::hex << next_bits << std::dec);
        BOOST_CHECK(PermittedDifficultyTransition(consensus, 2016, initial_bits, next_bits));
        if (spacing < 600) {
            BOOST_CHECK(next_bits < initial_bits);
            if (spacing == 60) fast_bits = next_bits;
        } else if (spacing >= 1200) {
            // The slow network is already at the easiest allowed difficulty.
            // Larger targets must clamp to powLimit without uint256 wraparound.
            BOOST_CHECK_EQUAL(next_bits, initial_bits);
        }
    }

    BOOST_CHECK(fast_bits < initial_bits);
    // After a fast epoch, a slow epoch can ease difficulty by at most 4x.
    for (const int64_t spacing : {600, 1200, 6000}) {
        for (int height = 0; height < 2016; ++height) {
            history[height].nHeight = 2016 + height;
            history[height].pprev = height ? &history[height - 1] : nullptr;
            history[height].nBits = fast_bits;
            history[height].nTime = base_time + height * spacing;
        }
        candidate.nTime = history.back().nTime + spacing;
        const uint32_t next_bits = GetNextWorkRequired(&history.back(), &candidate, consensus);
        BOOST_TEST_MESSAGE("V4 after fast epoch, spacing=" << spacing << "s, retarget bits="
                           << std::hex << next_bits << std::dec);
        BOOST_CHECK(PermittedDifficultyTransition(consensus, 4032, fast_bits, next_bits));
        if (spacing >= 1200) BOOST_CHECK(next_bits >= fast_bits);
        BOOST_CHECK(next_bits <= initial_bits);
    }
}

/* Test calculation of next difficulty target with no constraints applying */
BOOST_AUTO_TEST_CASE(get_next_work)
{
    // Bitcoin historical vectors still exercise the original two-week rule.
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.powLimit = uint256{"00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    int64_t nLastRetargetTime = 1261130161; // Block #30240
    CBlockIndex pindexLast;
    pindexLast.nHeight = 32255;
    pindexLast.nTime = 1262152739;  // Block #32255
    pindexLast.nBits = 0x1d00ffff;

    // Here (and below): expected_nbits is calculated in
    // CalculateNextWorkRequired(); redoing the calculation here would be just
    // reimplementing the same code that is written in pow.cpp. Rather than
    // copy that code, we just hardcode the expected result.
    unsigned int expected_nbits = 0x1d00d86aU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the upper bound for next work */
BOOST_AUTO_TEST_CASE(get_next_work_pow_limit)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.powLimit = uint256{"00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    int64_t nLastRetargetTime = 1231006505; // Block #0
    CBlockIndex pindexLast;
    pindexLast.nHeight = 2015;
    pindexLast.nTime = 1233061996;  // Block #2015
    pindexLast.nBits = 0x1d00ffff;
    unsigned int expected_nbits = 0x1d00ffffU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
}

/* Test the constraint on the lower bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_lower_limit_actual)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.powLimit = uint256{"00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    int64_t nLastRetargetTime = 1279008237; // Block #66528
    CBlockIndex pindexLast;
    pindexLast.nHeight = 68543;
    pindexLast.nTime = 1279297671;  // Block #68543
    pindexLast.nBits = 0x1c05a3f4;
    unsigned int expected_nbits = 0x1c0168fdU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
    // Test that reducing nbits further would not be a PermittedDifficultyTransition.
    unsigned int invalid_nbits = expected_nbits-1;
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, invalid_nbits));
}

/* Test the constraint on the upper bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_upper_limit_actual)
{
    auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    consensus.nPowTargetTimespan = 14 * 24 * 60 * 60;
    consensus.powLimit = uint256{"00000000ffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    int64_t nLastRetargetTime = 1263163443; // NOTE: Not an actual block time
    CBlockIndex pindexLast;
    pindexLast.nHeight = 46367;
    pindexLast.nTime = 1269211443;  // Block #46367
    pindexLast.nBits = 0x1c387f6f;
    unsigned int expected_nbits = 0x1d00e1fdU;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, consensus), expected_nbits);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, expected_nbits));
    // Test that increasing nbits further would not be a PermittedDifficultyTransition.
    unsigned int invalid_nbits = expected_nbits+1;
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, pindexLast.nHeight+1, pindexLast.nBits, invalid_nbits));
}

BOOST_AUTO_TEST_CASE(native2_2016_block_retarget)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = chainParams->GetConsensus();
    BOOST_CHECK_EQUAL(consensus.nSubsidyHalvingInterval, 210000);
    BOOST_CHECK_EQUAL(consensus.nPowTargetSpacing, 600);
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan, 14 * 24 * 60 * 60);
    BOOST_CHECK_EQUAL(consensus.DifficultyAdjustmentInterval(), 2016);
    BOOST_CHECK(CheckProofOfWork(chainParams->GenesisBlock().GetHash(), chainParams->GenesisBlock().nBits, consensus));

    // Retargets at multiples of 2016; the subsidy halving is independent.
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 2015, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(PermittedDifficultyTransition(consensus, 2016, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 2017, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(PermittedDifficultyTransition(consensus, 4032, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 209999, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 210000, 0x1e01ffff, 0x1e00ffff));
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 210001, 0x1e01ffff, 0x1e00ffff));

    CBlockIndex last;
    last.nHeight = 2015;
    last.nBits = 0x1e01ffff;
    last.nTime = 1793942580 + consensus.nPowTargetTimespan / 2;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 1793942580, consensus), 0x1e00ffffU);
    last.nTime = 1793942580 + consensus.nPowTargetTimespan / 4;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 1793942580, consensus), 0x1d7fffc0U);
    last.nTime = 1793942580 + consensus.nPowTargetTimespan / 4 - 1;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 1793942580, consensus), 0x1d7fffc0U);
    last.nTime = 1793942580 + consensus.nPowTargetTimespan;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 1793942580, consensus), 0x1e01ffffU);
    last.nTime = 1793942580 + 4 * consensus.nPowTargetTimespan + 1;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&last, 1793942580, consensus), 0x1e07fffcU);
    BOOST_CHECK(PermittedDifficultyTransition(consensus, 2016, 0x1e01ffff, 0x1d7fffc0));
    BOOST_CHECK(!PermittedDifficultyTransition(consensus, 2016, 0x1e01ffff, 0x1d7fffbf));

    // Exercise the actual ancestor lookup and retarget at the first boundary.
    std::vector<CBlockIndex> history(4032);
    for (int height = 0; height < 4032; ++height) {
        history[height].nHeight = height;
        history[height].pprev = height ? &history[height - 1] : nullptr;
        history[height].nBits = 0x1e01ffff;
        history[height].nTime = 1793942580 + height * consensus.nPowTargetSpacing;
    }
    CBlockHeader candidate;
    candidate.nTime = history.back().nTime + consensus.nPowTargetSpacing;
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2014], &candidate, consensus), 0x1e01ffffU);
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2015], &candidate, consensus), 0x1e01ffbdU);
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[2016], &candidate, consensus), 0x1e01ffffU);
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[4030], &candidate, consensus), 0x1e01ffffU);
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&history[4031], &candidate, consensus), 0x1e01ffbdU);
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits{~0x00800000U};
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p2 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p3 = &blocks[m_rng.randrange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, ChainType chain_type)
{
    const auto chainParams = CreateChainParams(args, chain_type);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // target timespan is an even multiple of spacing
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan % consensus.nPowTargetSpacing, 0);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg && pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    if (!consensus.fPowNoRetargeting) {
        // ScaleTarget can multiply by at most 4 without overflowing here.
        const arith_uint256 targ_max{UintToArith256(uint256{"3fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"})};
        BOOST_CHECK(UintToArith256(consensus.powLimit) < targ_max);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET4_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET4);
}

BOOST_AUTO_TEST_CASE(ChainParams_SIGNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::SIGNET);
}

BOOST_AUTO_TEST_SUITE_END()
