// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bitcoin-build-config.h> // IWYU pragma: keep

#include <chain.h>
#include <chainparams.h>
#include <chainparamsbase.h>
#include <common/system.h>
#include <consensus/amount.h>
#include <consensus/consensus.h>
#include <consensus/merkle.h>
#include <consensus/params.h>
#include <consensus/validation.h>
#include <core_io.h>
#include <deploymentinfo.h>
#include <deploymentstatus.h>
#include <interfaces/mining.h>
#include <key_io.h>
#include <net.h>
#include <node/context.h>
#include <node/miner.h>
#include <node/warnings.h>
#include <policy/ephemeral_policy.h>
#include <pow.h>
#include <rpc/blockchain.h>
#include <rpc/mining.h>
#include <rpc/server.h>
#include <rpc/server_util.h>
#include <rpc/util.h>
#include <script/descriptor.h>
#include <script/script.h>
#include <script/signingprovider.h>
#include <txmempool.h>
#include <univalue.h>
#include <util/signalinterrupt.h>
#include <util/strencodings.h>
#include <util/string.h>
#include <util/time.h>
#include <util/translation.h>
#include <validation.h>
#include <validationinterface.h>

#ifdef ENABLE_DNA_RANDOMX
#include <dna/rx_body.h>
#include <dna/rx_randomx.h>
#include <dna/rx_prevalidation.h>
#include <dna/rx_same_attempt.h>
#include <dna/rx_capacity_ticket.h>
#include <dna/rx_utxo.h>
#include <dna/sha_checkpoint.h>
#include <common/args.h>
#include <policy/policy.h>
#include <util/fs.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#ifdef ENABLE_DNA_RANDOMX
#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#endif
#include <limits>
#include <memory>
#include <thread>
#include <vector>

using interfaces::BlockRef;
using interfaces::BlockTemplate;
using interfaces::Mining;
using node::BlockAssembler;
using node::GetMinimumTime;
using node::NodeContext;
using node::RegenerateCommitments;
using node::UpdateTime;
using util::ToString;

namespace {
// These counters cover the SHA256d nonce checks made through the built-in
// generate/generatetoaddress mining RPCs. They reset when bitcoind restarts.
struct Native2CpuMiningMetrics {
    std::atomic<uint64_t> total_hashes{0};
    std::atomic<uint64_t> blocks_submitted{0};
    std::atomic<uint64_t> hashing_nanoseconds{0};
    const std::chrono::steady_clock::time_point started{std::chrono::steady_clock::now()};
};

Native2CpuMiningMetrics g_native2_cpu_mining;
} // namespace

static RPCHelpMan getcpuminingstats()
{
    return RPCHelpMan{
        "getcpuminingstats",
        "Returns local CPU SHA256d mining counters from the built-in generation RPCs. "
        "Counters reset on node restart; this does not include external ASICs or miners.\n",
        {},
        RPCResult{RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::NUM, "total_hashes", "Number of block-header hashes actually tested by this node"},
                {RPCResult::Type::NUM, "blocks_submitted", "Blocks successfully passed to ProcessNewBlock"},
                {RPCResult::Type::NUM, "hashing_seconds", "Total wall-clock seconds spent in the nonce-search loops"},
                {RPCResult::Type::NUM, "node_elapsed_seconds", "Elapsed wall-clock seconds since this node started its counters"},
                {RPCResult::Type::NUM, "active_hashrate_hps", "Average hashes/second while nonce-search loops were active"},
            }},
        RPCExamples{HelpExampleCli("getcpuminingstats", "")},
        [&](const RPCHelpMan&, const JSONRPCRequest&) -> UniValue {
            const uint64_t hashes = g_native2_cpu_mining.total_hashes.load(std::memory_order_relaxed);
            const uint64_t blocks = g_native2_cpu_mining.blocks_submitted.load(std::memory_order_relaxed);
            const double hashing_seconds = g_native2_cpu_mining.hashing_nanoseconds.load(std::memory_order_relaxed) / 1'000'000'000.0;
            const double elapsed_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_native2_cpu_mining.started).count();
            UniValue result(UniValue::VOBJ);
            result.pushKV("total_hashes", hashes);
            result.pushKV("blocks_submitted", blocks);
            result.pushKV("hashing_seconds", hashing_seconds);
            result.pushKV("node_elapsed_seconds", elapsed_seconds);
            result.pushKV("active_hashrate_hps", hashing_seconds > 0 ? hashes / hashing_seconds : 0.0);
            return result;
        },
    };
}

/**
 * Return average network hashes per second based on the last 'lookup' blocks,
 * or from the last difficulty change if 'lookup' is -1.
 * If 'height' is -1, compute the estimate from current chain tip.
 * If 'height' is a valid block height, compute the estimate at the time when a given block was found.
 */
static UniValue GetNetworkHashPS(int lookup, int height, const CChain& active_chain) {
    if (lookup < -1 || lookup == 0) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid nblocks. Must be a positive number or -1.");
    }

    if (height < -1 || height > active_chain.Height()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Block does not exist at specified height");
    }

    const CBlockIndex* pb = active_chain.Tip();

    if (height >= 0) {
        pb = active_chain[height];
    }

    if (pb == nullptr || !pb->nHeight)
        return 0;

    // If lookup is -1, then use blocks since last difficulty change.
    if (lookup == -1)
        lookup = pb->nHeight % Params().GetConsensus().DifficultyAdjustmentInterval() + 1;

    // If lookup is larger than chain, then set it to chain length.
    if (lookup > pb->nHeight)
        lookup = pb->nHeight;

    const CBlockIndex* pb0 = pb;
    int64_t minTime = pb0->GetBlockTime();
    int64_t maxTime = minTime;
    for (int i = 0; i < lookup; i++) {
        pb0 = pb0->pprev;
        int64_t time = pb0->GetBlockTime();
        minTime = std::min(time, minTime);
        maxTime = std::max(time, maxTime);
    }

    // In case there's a situation where minTime == maxTime, we don't want a divide by zero exception.
    if (minTime == maxTime)
        return 0;

    arith_uint256 workDiff = pb->nChainWork - pb0->nChainWork;
    int64_t timeDiff = maxTime - minTime;

    return workDiff.getdouble() / timeDiff;
}

static RPCHelpMan getnetworkhashps()
{
    return RPCHelpMan{
        "getnetworkhashps",
        "Returns the estimated network hashes per second based on the last n blocks.\n"
                "Pass in [blocks] to override # of blocks, -1 specifies since last difficulty change.\n"
                "Pass in [height] to estimate the network speed at the time when a certain block was found.\n",
                {
                    {"nblocks", RPCArg::Type::NUM, RPCArg::Default{120}, "The number of previous blocks to calculate estimate from, or -1 for blocks since last difficulty change."},
                    {"height", RPCArg::Type::NUM, RPCArg::Default{-1}, "To estimate at the time of the given height."},
                },
                RPCResult{
                    RPCResult::Type::NUM, "", "Hashes per second estimated"},
                RPCExamples{
                    HelpExampleCli("getnetworkhashps", "")
            + HelpExampleRpc("getnetworkhashps", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    ChainstateManager& chainman = EnsureAnyChainman(request.context);
    LOCK(cs_main);
    return GetNetworkHashPS(self.Arg<int>("nblocks"), self.Arg<int>("height"), chainman.ActiveChain());
},
    };
}

static bool GenerateBlock(ChainstateManager& chainman, CBlock&& block, uint64_t& max_tries, std::shared_ptr<const CBlock>& block_out, bool process_new_block, unsigned int mining_threads = 1)
{
    block_out.reset();
    block.hashMerkleRoot = BlockMerkleRoot(block);

    const auto hashing_start = std::chrono::steady_clock::now();
    bool mined{false};
    bool single_exhausted{false};
    bool single_nonce_limit{false};
    if (mining_threads == 1) {
        // Preserve the original Bitcoin Core RPC behavior for existing callers.
        const auto nonce_meets_target = [&]() {
            const bool valid = CheckProofOfWork(block.GetHash(), block.nBits, chainman.GetConsensus());
            g_native2_cpu_mining.total_hashes.fetch_add(1, std::memory_order_relaxed);
            return valid;
        };
        while (max_tries > 0 && block.nNonce < std::numeric_limits<uint32_t>::max() && !nonce_meets_target() && !chainman.m_interrupt) {
            ++block.nNonce;
            --max_tries;
        }
        single_exhausted = max_tries == 0 || chainman.m_interrupt;
        single_nonce_limit = block.nNonce == std::numeric_limits<uint32_t>::max();
        mined = !single_exhausted && !single_nonce_limit;
    } else {
        // Workers share one immutable block template and search disjoint nonce
        // ranges. Only the winning nonce is submitted, avoiding stale competing
        // blocks from simultaneous generatetoaddress RPC requests.
        constexpr uint64_t CHUNK_SIZE{256};
        const uint64_t first_nonce{block.nNonce};
        const uint64_t nonce_capacity{uint64_t{std::numeric_limits<uint32_t>::max()} - first_nonce + 1};
        const uint64_t budget{std::min(max_tries, nonce_capacity)};
        const CBlockHeader prototype{block.GetBlockHeader()};
        std::atomic<uint64_t> next_offset{0};
        std::atomic<uint64_t> tested{0};
        std::atomic<bool> found{false};
        std::atomic<uint32_t> winning_nonce{0};

        const auto worker = [&]() {
            CBlockHeader candidate{prototype};
            uint64_t local_tested{0};
            while (!found.load(std::memory_order_relaxed) && !chainman.m_interrupt) {
                const uint64_t start{next_offset.fetch_add(CHUNK_SIZE, std::memory_order_relaxed)};
                if (start >= budget) break;
                const uint64_t end{std::min(start + CHUNK_SIZE, budget)};
                for (uint64_t offset = start; offset < end; ++offset) {
                    if (found.load(std::memory_order_relaxed) || chainman.m_interrupt) break;
                    candidate.nNonce = static_cast<uint32_t>(first_nonce + offset);
                    const bool valid = CheckProofOfWork(candidate.GetHash(), candidate.nBits, chainman.GetConsensus());
                    ++local_tested;
                    if (valid) {
                        bool expected{false};
                        if (found.compare_exchange_strong(expected, true, std::memory_order_relaxed)) {
                            winning_nonce.store(candidate.nNonce, std::memory_order_relaxed);
                        }
                        break;
                    }
                }
            }
            tested.fetch_add(local_tested, std::memory_order_relaxed);
        };

        std::vector<std::thread> threads;
        threads.reserve(mining_threads - 1);
        for (unsigned int i = 1; i < mining_threads; ++i) threads.emplace_back(worker);
        worker();
        for (auto& thread : threads) thread.join();
        const uint64_t hashes{tested.load(std::memory_order_relaxed)};
        g_native2_cpu_mining.total_hashes.fetch_add(hashes, std::memory_order_relaxed);
        max_tries -= std::min(max_tries, hashes);
        mined = found.load(std::memory_order_relaxed) && !chainman.m_interrupt;
        if (mined) block.nNonce = winning_nonce.load(std::memory_order_relaxed);
    }
    const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - hashing_start).count();
    g_native2_cpu_mining.hashing_nanoseconds.fetch_add(static_cast<uint64_t>(elapsed_ns), std::memory_order_relaxed);
    if (single_exhausted) return false;
    if (single_nonce_limit) return true;
    if (!mined) return false;

    block_out = std::make_shared<const CBlock>(std::move(block));

    if (!process_new_block) return true;

    if (!chainman.ProcessNewBlock(block_out, /*force_processing=*/true, /*min_pow_checked=*/true, nullptr)) {
        throw JSONRPCError(RPC_INTERNAL_ERROR, "ProcessNewBlock, block not accepted");
    }

    g_native2_cpu_mining.blocks_submitted.fetch_add(1, std::memory_order_relaxed);

    return true;
}

static UniValue generateBlocks(ChainstateManager& chainman, Mining& miner, const CScript& coinbase_output_script, int nGenerate, uint64_t nMaxTries, unsigned int mining_threads = 1)
{
    UniValue blockHashes(UniValue::VARR);
    while (nGenerate > 0 && !chainman.m_interrupt) {
        std::unique_ptr<BlockTemplate> block_template(miner.createNewBlock({ .coinbase_output_script = coinbase_output_script }));
        CHECK_NONFATAL(block_template);

        std::shared_ptr<const CBlock> block_out;
        if (!GenerateBlock(chainman, block_template->getBlock(), nMaxTries, block_out, /*process_new_block=*/true, mining_threads)) {
            break;
        }

        if (block_out) {
            --nGenerate;
            blockHashes.push_back(block_out->GetHash().GetHex());
        }
    }
    return blockHashes;
}

static bool getScriptFromDescriptor(const std::string& descriptor, CScript& script, std::string& error)
{
    FlatSigningProvider key_provider;
    const auto descs = Parse(descriptor, key_provider, error, /* require_checksum = */ false);
    if (descs.empty()) return false;
    if (descs.size() > 1) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Multipath descriptor not accepted");
    }
    const auto& desc = descs.at(0);
    if (desc->IsRange()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Ranged descriptor not accepted. Maybe pass through deriveaddresses first?");
    }

    FlatSigningProvider provider;
    std::vector<CScript> scripts;
    if (!desc->Expand(0, key_provider, scripts, provider)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Cannot derive script without private keys");
    }

    // Combo descriptors can have 2 or 4 scripts, so we can't just check scripts.size() == 1
    CHECK_NONFATAL(scripts.size() > 0 && scripts.size() <= 4);

    if (scripts.size() == 1) {
        script = scripts.at(0);
    } else if (scripts.size() == 4) {
        // For uncompressed keys, take the 3rd script, since it is p2wpkh
        script = scripts.at(2);
    } else {
        // Else take the 2nd script, since it is p2pkh
        script = scripts.at(1);
    }

    return true;
}

static RPCHelpMan generatetodescriptor()
{
    return RPCHelpMan{
        "generatetodescriptor",
        "Mine to a specified descriptor and return the block hashes.",
        {
            {"num_blocks", RPCArg::Type::NUM, RPCArg::Optional::NO, "How many blocks are generated."},
            {"descriptor", RPCArg::Type::STR, RPCArg::Optional::NO, "The descriptor to send the newly generated bitcoin to."},
            {"maxtries", RPCArg::Type::NUM, RPCArg::Default{DEFAULT_MAX_TRIES}, "How many iterations to try."},
        },
        RPCResult{
            RPCResult::Type::ARR, "", "hashes of blocks generated",
            {
                {RPCResult::Type::STR_HEX, "", "blockhash"},
            }
        },
        RPCExamples{
            "\nGenerate 11 blocks to mydesc\n" + HelpExampleCli("generatetodescriptor", "11 \"mydesc\"")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    const auto num_blocks{self.Arg<int>("num_blocks")};
    const auto max_tries{self.Arg<uint64_t>("maxtries")};

    CScript coinbase_output_script;
    std::string error;
    if (!getScriptFromDescriptor(self.Arg<std::string>("descriptor"), coinbase_output_script, error)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, error);
    }

    NodeContext& node = EnsureAnyNodeContext(request.context);
    Mining& miner = EnsureMining(node);
    ChainstateManager& chainman = EnsureChainman(node);

    return generateBlocks(chainman, miner, coinbase_output_script, num_blocks, max_tries);
},
    };
}

static RPCHelpMan generate()
{
    return RPCHelpMan{"generate", "has been replaced by the -generate cli option. Refer to -help for more information.", {}, {}, RPCExamples{""}, [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
        throw JSONRPCError(RPC_METHOD_NOT_FOUND, self.ToString());
    }};
}

static RPCHelpMan generatetoaddress()
{
    return RPCHelpMan{"generatetoaddress",
        "Mine to a specified address and return the block hashes.",
         {
             {"nblocks", RPCArg::Type::NUM, RPCArg::Optional::NO, "How many blocks are generated."},
             {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The address to send the newly generated bitcoin to."},
             {"maxtries", RPCArg::Type::NUM, RPCArg::Default{DEFAULT_MAX_TRIES}, "How many iterations to try."},
             {"threads", RPCArg::Type::NUM, RPCArg::Default{1}, "Optional CPU nonce-search threads (1-8). Default retains original single-thread behavior."},
         },
         RPCResult{
             RPCResult::Type::ARR, "", "hashes of blocks generated",
             {
                 {RPCResult::Type::STR_HEX, "", "blockhash"},
             }},
         RPCExamples{
            "\nGenerate 11 blocks to myaddress\n"
            + HelpExampleCli("generatetoaddress", "11 \"myaddress\"")
            + "If you are using the " CLIENT_NAME " wallet, you can get a new address to send the newly generated bitcoin to with:\n"
            + HelpExampleCli("getnewaddress", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    const int num_blocks{request.params[0].getInt<int>()};
    const uint64_t max_tries{request.params[2].isNull() ? DEFAULT_MAX_TRIES : request.params[2].getInt<int>()};
    const int threads{request.params.size() < 4 || request.params[3].isNull() ? 1 : request.params[3].getInt<int>()};
    if (threads < 1 || threads > 8) throw JSONRPCError(RPC_INVALID_PARAMETER, "threads must be between 1 and 8");

    CTxDestination destination = DecodeDestination(request.params[1].get_str());
    if (!IsValidDestination(destination)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Error: Invalid address");
    }

    NodeContext& node = EnsureAnyNodeContext(request.context);
    Mining& miner = EnsureMining(node);
    ChainstateManager& chainman = EnsureChainman(node);

    CScript coinbase_output_script = GetScriptForDestination(destination);

    return generateBlocks(chainman, miner, coinbase_output_script, num_blocks, max_tries, static_cast<unsigned int>(threads));
},
    };
}

static RPCHelpMan generateblock()
{
    return RPCHelpMan{"generateblock",
        "Mine a set of ordered transactions to a specified address or descriptor and return the block hash.",
        {
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "The address or descriptor to send the newly generated bitcoin to."},
            {"transactions", RPCArg::Type::ARR, RPCArg::Optional::NO, "An array of hex strings which are either txids or raw transactions.\n"
                "Txids must reference transactions currently in the mempool.\n"
                "All transactions must be valid and in valid order, otherwise the block will be rejected.",
                {
                    {"rawtx/txid", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, ""},
                },
            },
            {"submit", RPCArg::Type::BOOL, RPCArg::Default{true}, "Whether to submit the block before the RPC call returns or to return it as hex."},
        },
        RPCResult{
            RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::STR_HEX, "hash", "hash of generated block"},
                {RPCResult::Type::STR_HEX, "hex", /*optional=*/true, "hex of generated block, only present when submit=false"},
            }
        },
        RPCExamples{
            "\nGenerate a block to myaddress, with txs rawtx and mempool_txid\n"
            + HelpExampleCli("generateblock", R"("myaddress" '["rawtx", "mempool_txid"]')")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    const auto address_or_descriptor = request.params[0].get_str();
    CScript coinbase_output_script;
    std::string error;

    if (!getScriptFromDescriptor(address_or_descriptor, coinbase_output_script, error)) {
        const auto destination = DecodeDestination(address_or_descriptor);
        if (!IsValidDestination(destination)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Error: Invalid address or descriptor");
        }

        coinbase_output_script = GetScriptForDestination(destination);
    }

    NodeContext& node = EnsureAnyNodeContext(request.context);
    Mining& miner = EnsureMining(node);
    const CTxMemPool& mempool = EnsureMemPool(node);

    std::vector<CTransactionRef> txs;
    const auto raw_txs_or_txids = request.params[1].get_array();
    for (size_t i = 0; i < raw_txs_or_txids.size(); i++) {
        const auto& str{raw_txs_or_txids[i].get_str()};

        CMutableTransaction mtx;
        if (auto txid{Txid::FromHex(str)}) {
            const auto tx{mempool.get(*txid)};
            if (!tx) {
                throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, strprintf("Transaction %s not in mempool.", str));
            }

            txs.emplace_back(tx);

        } else if (DecodeHexTx(mtx, str)) {
            txs.push_back(MakeTransactionRef(std::move(mtx)));

        } else {
            throw JSONRPCError(RPC_DESERIALIZATION_ERROR, strprintf("Transaction decode failed for %s. Make sure the tx has at least one input.", str));
        }
    }

    const bool process_new_block{request.params[2].isNull() ? true : request.params[2].get_bool()};
    CBlock block;

    ChainstateManager& chainman = EnsureChainman(node);
    {
        LOCK(chainman.GetMutex());
        {
            std::unique_ptr<BlockTemplate> block_template{miner.createNewBlock({.use_mempool = false, .coinbase_output_script = coinbase_output_script})};
            CHECK_NONFATAL(block_template);

            block = block_template->getBlock();
        }

        CHECK_NONFATAL(block.vtx.size() == 1);

        // Add transactions
        block.vtx.insert(block.vtx.end(), txs.begin(), txs.end());
        RegenerateCommitments(block, chainman);

        if (BlockValidationState state{TestBlockValidity(chainman.ActiveChainstate(), block, /*check_pow=*/false, /*check_merkle_root=*/false)}; !state.IsValid()) {
            throw JSONRPCError(RPC_VERIFY_ERROR, strprintf("TestBlockValidity failed: %s", state.ToString()));
        }
    }

    std::shared_ptr<const CBlock> block_out;
    uint64_t max_tries{DEFAULT_MAX_TRIES};

    if (!GenerateBlock(chainman, std::move(block), max_tries, block_out, process_new_block) || !block_out) {
        throw JSONRPCError(RPC_MISC_ERROR, "Failed to make block.");
    }

    UniValue obj(UniValue::VOBJ);
    obj.pushKV("hash", block_out->GetHash().GetHex());
    if (!process_new_block) {
        DataStream block_ser;
        block_ser << TX_WITH_WITNESS(*block_out);
        obj.pushKV("hex", HexStr(block_ser));
    }
    return obj;
},
    };
}

static RPCHelpMan getmininginfo()
{
    return RPCHelpMan{
        "getmininginfo",
        "Returns a json object containing mining-related information.",
                {},
                RPCResult{
                    RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::NUM, "blocks", "The current block"},
                        {RPCResult::Type::NUM, "currentblockweight", /*optional=*/true, "The block weight (including reserved weight for block header, txs count and coinbase tx) of the last assembled block (only present if a block was ever assembled)"},
                        {RPCResult::Type::NUM, "currentblocktx", /*optional=*/true, "The number of block transactions (excluding coinbase) of the last assembled block (only present if a block was ever assembled)"},
                        {RPCResult::Type::STR_HEX, "bits", "The current nBits, compact representation of the block difficulty target"},
                        {RPCResult::Type::NUM, "difficulty", "The current difficulty"},
                        {RPCResult::Type::STR_HEX, "target", "The current target"},
                        {RPCResult::Type::NUM, "networkhashps", "The network hashes per second"},
                        {RPCResult::Type::NUM, "pooledtx", "The size of the mempool"},
                        {RPCResult::Type::STR_AMOUNT, "blockmintxfee", "Minimum feerate of packages selected for block inclusion in " + CURRENCY_UNIT + "/kvB"},
                        {RPCResult::Type::STR, "chain", "current network name (" LIST_CHAIN_NAMES ")"},
                        {RPCResult::Type::STR_HEX, "signet_challenge", /*optional=*/true, "The block challenge (aka. block script), in hexadecimal (only present if the current network is a signet)"},
                        {RPCResult::Type::OBJ, "next", "The next block",
                        {
                            {RPCResult::Type::NUM, "height", "The next height"},
                            {RPCResult::Type::STR_HEX, "bits", "The next target nBits"},
                            {RPCResult::Type::NUM, "difficulty", "The next difficulty"},
                            {RPCResult::Type::STR_HEX, "target", "The next target"}
                        }},
                        (IsDeprecatedRPCEnabled("warnings") ?
                            RPCResult{RPCResult::Type::STR, "warnings", "any network and blockchain warnings (DEPRECATED)"} :
                            RPCResult{RPCResult::Type::ARR, "warnings", "any network and blockchain warnings (run with `-deprecatedrpc=warnings` to return the latest warning as a single string)",
                            {
                                {RPCResult::Type::STR, "", "warning"},
                            }
                            }
                        ),
                    }},
                RPCExamples{
                    HelpExampleCli("getmininginfo", "")
            + HelpExampleRpc("getmininginfo", "")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    NodeContext& node = EnsureAnyNodeContext(request.context);
    const CTxMemPool& mempool = EnsureMemPool(node);
    ChainstateManager& chainman = EnsureChainman(node);
    LOCK(cs_main);
    const CChain& active_chain = chainman.ActiveChain();
    CBlockIndex& tip{*CHECK_NONFATAL(active_chain.Tip())};

    UniValue obj(UniValue::VOBJ);
    obj.pushKV("blocks",           active_chain.Height());
    if (BlockAssembler::m_last_block_weight) obj.pushKV("currentblockweight", *BlockAssembler::m_last_block_weight);
    if (BlockAssembler::m_last_block_num_txs) obj.pushKV("currentblocktx", *BlockAssembler::m_last_block_num_txs);
    obj.pushKV("bits", strprintf("%08x", tip.nBits));
    obj.pushKV("difficulty", GetDifficulty(tip));
    obj.pushKV("target", GetTarget(tip, chainman.GetConsensus().powLimit).GetHex());
    obj.pushKV("networkhashps",    getnetworkhashps().HandleRequest(request));
    obj.pushKV("pooledtx",         (uint64_t)mempool.size());
    BlockAssembler::Options assembler_options;
    ApplyArgsManOptions(*node.args, assembler_options);
    obj.pushKV("blockmintxfee", ValueFromAmount(assembler_options.blockMinFeeRate.GetFeePerK()));
    obj.pushKV("chain", chainman.GetParams().GetChainTypeString());

    UniValue next(UniValue::VOBJ);
    CBlockIndex next_index;
    NextEmptyBlockIndex(tip, chainman.GetConsensus(), next_index);

    next.pushKV("height", next_index.nHeight);
    next.pushKV("bits", strprintf("%08x", next_index.nBits));
    next.pushKV("difficulty", GetDifficulty(next_index));
    next.pushKV("target", GetTarget(next_index, chainman.GetConsensus().powLimit).GetHex());
    obj.pushKV("next", next);

    if (chainman.GetParams().GetChainType() == ChainType::SIGNET) {
        const std::vector<uint8_t>& signet_challenge =
            chainman.GetConsensus().signet_challenge;
        obj.pushKV("signet_challenge", HexStr(signet_challenge));
    }
    obj.pushKV("warnings", node::GetWarningsForRpc(*CHECK_NONFATAL(node.warnings), IsDeprecatedRPCEnabled("warnings")));
    return obj;
},
    };
}


// NOTE: Unlike wallet RPC (which use BTC values), mining RPCs follow GBT (BIP 22) in using satoshi amounts
static RPCHelpMan prioritisetransaction()
{
    return RPCHelpMan{"prioritisetransaction",
                "Accepts the transaction into mined blocks at a higher (or lower) priority\n",
                {
                    {"txid", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "The transaction id."},
                    {"dummy", RPCArg::Type::NUM, RPCArg::Optional::OMITTED, "API-Compatibility for previous API. Must be zero or null.\n"
            "                  DEPRECATED. For forward compatibility use named arguments and omit this parameter."},
                    {"fee_delta", RPCArg::Type::NUM, RPCArg::Optional::NO, "The fee value (in satoshis) to add (or subtract, if negative).\n"
            "                  Note, that this value is not a fee rate. It is a value to modify absolute fee of the TX.\n"
            "                  The fee is not actually paid, only the algorithm for selecting transactions into a block\n"
            "                  considers the transaction as it would have paid a higher (or lower) fee."},
                },
                RPCResult{
                    RPCResult::Type::BOOL, "", "Returns true"},
                RPCExamples{
                    HelpExampleCli("prioritisetransaction", "\"txid\" 0.0 10000")
            + HelpExampleRpc("prioritisetransaction", "\"txid\", 0.0, 10000")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    LOCK(cs_main);

    auto txid{Txid::FromUint256(ParseHashV(request.params[0], "txid"))};
    const auto dummy{self.MaybeArg<double>("dummy")};
    CAmount nAmount = request.params[2].getInt<int64_t>();

    if (dummy && *dummy != 0) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Priority is no longer supported, dummy argument to prioritisetransaction must be 0.");
    }

    CTxMemPool& mempool = EnsureAnyMemPool(request.context);

    // Non-0 fee dust transactions are not allowed for entry, and modification not allowed afterwards
    const auto& tx = mempool.get(txid);
    if (mempool.m_opts.require_standard && tx && !GetDust(*tx, mempool.m_opts.dust_relay_feerate).empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Priority is not supported for transactions with dust outputs.");
    }

    mempool.PrioritiseTransaction(txid, nAmount);
    return true;
},
    };
}

static RPCHelpMan getprioritisedtransactions()
{
    return RPCHelpMan{"getprioritisedtransactions",
        "Returns a map of all user-created (see prioritisetransaction) fee deltas by txid, and whether the tx is present in mempool.",
        {},
        RPCResult{
            RPCResult::Type::OBJ_DYN, "", "prioritisation keyed by txid",
            {
                {RPCResult::Type::OBJ, "<transactionid>", "", {
                    {RPCResult::Type::NUM, "fee_delta", "transaction fee delta in satoshis"},
                    {RPCResult::Type::BOOL, "in_mempool", "whether this transaction is currently in mempool"},
                    {RPCResult::Type::NUM, "modified_fee", /*optional=*/true, "modified fee in satoshis. Only returned if in_mempool=true"},
                }}
            },
        },
        RPCExamples{
            HelpExampleCli("getprioritisedtransactions", "")
            + HelpExampleRpc("getprioritisedtransactions", "")
        },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
        {
            NodeContext& node = EnsureAnyNodeContext(request.context);
            CTxMemPool& mempool = EnsureMemPool(node);
            UniValue rpc_result{UniValue::VOBJ};
            for (const auto& delta_info : mempool.GetPrioritisedTransactions()) {
                UniValue result_inner{UniValue::VOBJ};
                result_inner.pushKV("fee_delta", delta_info.delta);
                result_inner.pushKV("in_mempool", delta_info.in_mempool);
                if (delta_info.in_mempool) {
                    result_inner.pushKV("modified_fee", *delta_info.modified_fee);
                }
                rpc_result.pushKV(delta_info.txid.GetHex(), std::move(result_inner));
            }
            return rpc_result;
        },
    };
}


// NOTE: Assumes a conclusive result; if result is inconclusive, it must be handled by caller
static UniValue BIP22ValidationResult(const BlockValidationState& state)
{
    if (state.IsValid())
        return UniValue::VNULL;

    if (state.IsError())
        throw JSONRPCError(RPC_VERIFY_ERROR, state.ToString());
    if (state.IsInvalid())
    {
        std::string strRejectReason = state.GetRejectReason();
        if (strRejectReason.empty())
            return "rejected";
        return strRejectReason;
    }
    // Should be impossible
    return "valid?";
}

// Prefix rule name with ! if not optional, see BIP9
static std::string gbt_rule_value(const std::string& name, bool gbt_optional_rule)
{
    std::string s{name};
    if (!gbt_optional_rule) {
        s.insert(s.begin(), '!');
    }
    return s;
}

static RPCHelpMan getblocktemplate()
{
    return RPCHelpMan{
        "getblocktemplate",
        "If the request parameters include a 'mode' key, that is used to explicitly select between the default 'template' request or a 'proposal'.\n"
        "It returns data needed to construct a block to work on.\n"
        "For full specification, see BIPs 22, 23, 9, and 145:\n"
        "    https://github.com/bitcoin/bips/blob/master/bip-0022.mediawiki\n"
        "    https://github.com/bitcoin/bips/blob/master/bip-0023.mediawiki\n"
        "    https://github.com/bitcoin/bips/blob/master/bip-0009.mediawiki#getblocktemplate_changes\n"
        "    https://github.com/bitcoin/bips/blob/master/bip-0145.mediawiki\n",
        {
            {"template_request", RPCArg::Type::OBJ, RPCArg::Optional::NO, "Format of the template",
            {
                {"mode", RPCArg::Type::STR, /* treat as named arg */ RPCArg::Optional::OMITTED, "This must be set to \"template\", \"proposal\" (see BIP 23), or omitted"},
                {"capabilities", RPCArg::Type::ARR, /* treat as named arg */ RPCArg::Optional::OMITTED, "A list of strings",
                {
                    {"str", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "client side supported feature, 'longpoll', 'coinbasevalue', 'proposal', 'serverlist', 'workid'"},
                }},
                {"rules", RPCArg::Type::ARR, RPCArg::Optional::NO, "A list of strings",
                {
                    {"segwit", RPCArg::Type::STR, RPCArg::Optional::NO, "(literal) indicates client side segwit support"},
                    {"str", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "other client side supported softfork deployment"},
                }},
                {"longpollid", RPCArg::Type::STR, RPCArg::Optional::OMITTED, "delay processing request until the result would vary significantly from the \"longpollid\" of a prior template"},
                {"data", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "proposed block data to check, encoded in hexadecimal; valid only for mode=\"proposal\""},
            },
            },
        },
        {
            RPCResult{"If the proposal was accepted with mode=='proposal'", RPCResult::Type::NONE, "", ""},
            RPCResult{"If the proposal was not accepted with mode=='proposal'", RPCResult::Type::STR, "", "According to BIP22"},
            RPCResult{"Otherwise", RPCResult::Type::OBJ, "", "",
            {
                {RPCResult::Type::NUM, "version", "The preferred block version"},
                {RPCResult::Type::ARR, "rules", "specific block rules that are to be enforced",
                {
                    {RPCResult::Type::STR, "", "name of a rule the client must understand to some extent; see BIP 9 for format"},
                }},
                {RPCResult::Type::OBJ_DYN, "vbavailable", "set of pending, supported versionbit (BIP 9) softfork deployments",
                {
                    {RPCResult::Type::NUM, "rulename", "identifies the bit number as indicating acceptance and readiness for the named softfork rule"},
                }},
                {RPCResult::Type::ARR, "capabilities", "",
                {
                    {RPCResult::Type::STR, "value", "A supported feature, for example 'proposal'"},
                }},
                {RPCResult::Type::NUM, "vbrequired", "bit mask of versionbits the server requires set in submissions"},
                {RPCResult::Type::STR, "previousblockhash", "The hash of current highest block"},
                {RPCResult::Type::ARR, "transactions", "contents of non-coinbase transactions that should be included in the next block",
                {
                    {RPCResult::Type::OBJ, "", "",
                    {
                        {RPCResult::Type::STR_HEX, "data", "transaction data encoded in hexadecimal (byte-for-byte)"},
                        {RPCResult::Type::STR_HEX, "txid", "transaction hash excluding witness data, shown in byte-reversed hex"},
                        {RPCResult::Type::STR_HEX, "hash", "transaction hash including witness data, shown in byte-reversed hex"},
                        {RPCResult::Type::ARR, "depends", "array of numbers",
                        {
                            {RPCResult::Type::NUM, "", "transactions before this one (by 1-based index in 'transactions' list) that must be present in the final block if this one is"},
                        }},
                        {RPCResult::Type::NUM, "fee", "difference in value between transaction inputs and outputs (in satoshis); for coinbase transactions, this is a negative Number of the total collected block fees (ie, not including the block subsidy); if key is not present, fee is unknown and clients MUST NOT assume there isn't one"},
                        {RPCResult::Type::NUM, "sigops", "total SigOps cost, as counted for purposes of block limits; if key is not present, sigop cost is unknown and clients MUST NOT assume it is zero"},
                        {RPCResult::Type::NUM, "weight", "total transaction weight, as counted for purposes of block limits"},
                    }},
                }},
                {RPCResult::Type::OBJ_DYN, "coinbaseaux", "data that should be included in the coinbase's scriptSig content",
                {
                    {RPCResult::Type::STR_HEX, "key", "values must be in the coinbase (keys may be ignored)"},
                }},
                {RPCResult::Type::NUM, "coinbasevalue", "maximum allowable input to coinbase transaction, including the generation award and transaction fees (in satoshis)"},
                {RPCResult::Type::STR, "longpollid", "an id to include with a request to longpoll on an update to this template"},
                {RPCResult::Type::STR, "target", "The hash target"},
                {RPCResult::Type::NUM_TIME, "mintime", "The minimum timestamp appropriate for the next block time, expressed in " + UNIX_EPOCH_TIME + ". Adjusted for the proposed BIP94 timewarp rule."},
                {RPCResult::Type::ARR, "mutable", "list of ways the block template may be changed",
                {
                    {RPCResult::Type::STR, "value", "A way the block template may be changed, e.g. 'time', 'transactions', 'prevblock'"},
                }},
                {RPCResult::Type::STR_HEX, "noncerange", "A range of valid nonces"},
                {RPCResult::Type::NUM, "sigoplimit", "limit of sigops in blocks"},
                {RPCResult::Type::NUM, "sizelimit", "limit of block size"},
                {RPCResult::Type::NUM, "weightlimit", /*optional=*/true, "limit of block weight"},
                {RPCResult::Type::NUM_TIME, "curtime", "current timestamp in " + UNIX_EPOCH_TIME + ". Adjusted for the proposed BIP94 timewarp rule."},
                {RPCResult::Type::STR, "bits", "compressed target of next block"},
                {RPCResult::Type::NUM, "height", "The height of the next block"},
                {RPCResult::Type::STR_HEX, "signet_challenge", /*optional=*/true, "Only on signet"},
                {RPCResult::Type::STR_HEX, "default_witness_commitment", /*optional=*/true, "a valid witness commitment for the unmodified block template"},
            }},
        },
        RPCExamples{
                    HelpExampleCli("getblocktemplate", "'{\"rules\": [\"segwit\"]}'")
            + HelpExampleRpc("getblocktemplate", "{\"rules\": [\"segwit\"]}")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    NodeContext& node = EnsureAnyNodeContext(request.context);
    ChainstateManager& chainman = EnsureChainman(node);
    Mining& miner = EnsureMining(node);

    std::string strMode = "template";
    UniValue lpval = NullUniValue;
    std::set<std::string> setClientRules;
    if (!request.params[0].isNull())
    {
        const UniValue& oparam = request.params[0].get_obj();
        const UniValue& modeval = oparam.find_value("mode");
        if (modeval.isStr())
            strMode = modeval.get_str();
        else if (modeval.isNull())
        {
            /* Do nothing */
        }
        else
            throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid mode");
        lpval = oparam.find_value("longpollid");

        if (strMode == "proposal")
        {
            const UniValue& dataval = oparam.find_value("data");
            if (!dataval.isStr())
                throw JSONRPCError(RPC_TYPE_ERROR, "Missing data String key for proposal");

            CBlock block;
            if (!DecodeHexBlk(block, dataval.get_str()))
                throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Block decode failed");

            uint256 hash = block.GetHash();
            LOCK(cs_main);
            const CBlockIndex* pindex = chainman.m_blockman.LookupBlockIndex(hash);
            if (pindex) {
                if (pindex->IsValid(BLOCK_VALID_SCRIPTS))
                    return "duplicate";
                if (pindex->nStatus & BLOCK_FAILED_MASK)
                    return "duplicate-invalid";
                return "duplicate-inconclusive";
            }

            return BIP22ValidationResult(TestBlockValidity(chainman.ActiveChainstate(), block, /*check_pow=*/false, /*check_merkle_root=*/true));
        }

        const UniValue& aClientRules = oparam.find_value("rules");
        if (aClientRules.isArray()) {
            for (unsigned int i = 0; i < aClientRules.size(); ++i) {
                const UniValue& v = aClientRules[i];
                setClientRules.insert(v.get_str());
            }
        }
    }

    if (strMode != "template")
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid mode");

    if (!miner.isTestChain()) {
        const CConnman& connman = EnsureConnman(node);
        if (connman.GetNodeCount(ConnectionDirection::Both) == 0) {
            throw JSONRPCError(RPC_CLIENT_NOT_CONNECTED, CLIENT_NAME " is not connected!");
        }

        if (miner.isInitialBlockDownload()) {
            throw JSONRPCError(RPC_CLIENT_IN_INITIAL_DOWNLOAD, CLIENT_NAME " is in initial sync and waiting for blocks...");
        }
    }

    static unsigned int nTransactionsUpdatedLast;
    const CTxMemPool& mempool = EnsureMemPool(node);

    WAIT_LOCK(cs_main, cs_main_lock);
    uint256 tip{CHECK_NONFATAL(miner.getTip()).value().hash};

    // Long Polling (BIP22)
    if (!lpval.isNull()) {
        /**
         * Wait to respond until either the best block changes, OR there are more
         * transactions.
         *
         * The check for new transactions first happens after 1 minute and
         * subsequently every 10 seconds. BIP22 does not require this particular interval.
         * On mainnet the mempool changes frequently enough that in practice this RPC
         * returns after 60 seconds, or sooner if the best block changes.
         *
         * getblocktemplate is unlikely to be called by bitcoin-cli, so
         * -rpcclienttimeout is not a concern. BIP22 recommends a long request timeout.
         *
         * The longpollid is assumed to be a tip hash if it has the right format.
         */
        uint256 hashWatchedChain;
        unsigned int nTransactionsUpdatedLastLP;

        if (lpval.isStr())
        {
            // Format: <hashBestChain><nTransactionsUpdatedLast>
            const std::string& lpstr = lpval.get_str();

            // Assume the longpollid is a block hash. If it's not then we return
            // early below.
            hashWatchedChain = ParseHashV(lpstr.substr(0, 64), "longpollid");
            nTransactionsUpdatedLastLP = LocaleIndependentAtoi<int64_t>(lpstr.substr(64));
        }
        else
        {
            // NOTE: Spec does not specify behaviour for non-string longpollid, but this makes testing easier
            hashWatchedChain = tip;
            nTransactionsUpdatedLastLP = nTransactionsUpdatedLast;
        }

        // Release lock while waiting
        {
            REVERSE_LOCK(cs_main_lock, cs_main);
            MillisecondsDouble checktxtime{std::chrono::minutes(1)};
            while (IsRPCRunning()) {
                // If hashWatchedChain is not a real block hash, this will
                // return immediately.
                std::optional<BlockRef> maybe_tip{miner.waitTipChanged(hashWatchedChain, checktxtime)};
                // Node is shutting down
                if (!maybe_tip) break;
                tip = maybe_tip->hash;
                if (tip != hashWatchedChain) break;

                // Check transactions for update without holding the mempool
                // lock to avoid deadlocks.
                if (mempool.GetTransactionsUpdated() != nTransactionsUpdatedLastLP) {
                    break;
                }
                checktxtime = std::chrono::seconds(10);
            }
        }
        tip = CHECK_NONFATAL(miner.getTip()).value().hash;

        if (!IsRPCRunning())
            throw JSONRPCError(RPC_CLIENT_NOT_CONNECTED, "Shutting down");
        // TODO: Maybe recheck connections/IBD and (if something wrong) send an expires-immediately template to stop miners?
    }

    const Consensus::Params& consensusParams = chainman.GetParams().GetConsensus();

    // GBT must be called with 'signet' set in the rules for signet chains
    if (consensusParams.signet_blocks && setClientRules.count("signet") != 1) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "getblocktemplate must be called with the signet rule set (call with {\"rules\": [\"segwit\", \"signet\"]})");
    }

    // GBT must be called with 'segwit' set in the rules
    if (setClientRules.count("segwit") != 1) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "getblocktemplate must be called with the segwit rule set (call with {\"rules\": [\"segwit\"]})");
    }

    // Update block
    static CBlockIndex* pindexPrev;
    static int64_t time_start;
    static std::unique_ptr<BlockTemplate> block_template;
    if (!pindexPrev || pindexPrev->GetBlockHash() != tip ||
        (mempool.GetTransactionsUpdated() != nTransactionsUpdatedLast && GetTime() - time_start > 5))
    {
        // Clear pindexPrev so future calls make a new block, despite any failures from here on
        pindexPrev = nullptr;

        // Store the pindexBest used before createNewBlock, to avoid races
        nTransactionsUpdatedLast = mempool.GetTransactionsUpdated();
        CBlockIndex* pindexPrevNew = chainman.m_blockman.LookupBlockIndex(tip);
        time_start = GetTime();

        // Create new block
        block_template = miner.createNewBlock();
        CHECK_NONFATAL(block_template);


        // Need to update only after we know createNewBlock succeeded
        pindexPrev = pindexPrevNew;
    }
    CHECK_NONFATAL(pindexPrev);
    CBlock block{block_template->getBlock()};

    // Update nTime
    UpdateTime(&block, consensusParams, pindexPrev);
    block.nNonce = 0;

    // NOTE: If at some point we support pre-segwit miners post-segwit-activation, this needs to take segwit support into consideration
    const bool fPreSegWit = !DeploymentActiveAfter(pindexPrev, chainman, Consensus::DEPLOYMENT_SEGWIT);

    UniValue aCaps(UniValue::VARR); aCaps.push_back("proposal");

    UniValue transactions(UniValue::VARR);
    std::map<Txid, int64_t> setTxIndex;
    std::vector<CAmount> tx_fees{block_template->getTxFees()};
    std::vector<CAmount> tx_sigops{block_template->getTxSigops()};

    int i = 0;
    for (const auto& it : block.vtx) {
        const CTransaction& tx = *it;
        Txid txHash = tx.GetHash();
        setTxIndex[txHash] = i++;

        if (tx.IsCoinBase())
            continue;

        UniValue entry(UniValue::VOBJ);

        entry.pushKV("data", EncodeHexTx(tx));
        entry.pushKV("txid", txHash.GetHex());
        entry.pushKV("hash", tx.GetWitnessHash().GetHex());

        UniValue deps(UniValue::VARR);
        for (const CTxIn &in : tx.vin)
        {
            if (setTxIndex.count(in.prevout.hash))
                deps.push_back(setTxIndex[in.prevout.hash]);
        }
        entry.pushKV("depends", std::move(deps));

        int index_in_template = i - 2;
        entry.pushKV("fee", tx_fees.at(index_in_template));
        int64_t nTxSigOps{tx_sigops.at(index_in_template)};
        if (fPreSegWit) {
            CHECK_NONFATAL(nTxSigOps % WITNESS_SCALE_FACTOR == 0);
            nTxSigOps /= WITNESS_SCALE_FACTOR;
        }
        entry.pushKV("sigops", nTxSigOps);
        entry.pushKV("weight", GetTransactionWeight(tx));

        transactions.push_back(std::move(entry));
    }

    UniValue aux(UniValue::VOBJ);

    arith_uint256 hashTarget = arith_uint256().SetCompact(block.nBits);

    UniValue aMutable(UniValue::VARR);
    aMutable.push_back("time");
    aMutable.push_back("transactions");
    aMutable.push_back("prevblock");

    UniValue result(UniValue::VOBJ);
    result.pushKV("capabilities", std::move(aCaps));

    UniValue aRules(UniValue::VARR);
    aRules.push_back("csv");
    if (!fPreSegWit) aRules.push_back("!segwit");
    if (consensusParams.signet_blocks) {
        // indicate to miner that they must understand signet rules
        // when attempting to mine with this template
        aRules.push_back("!signet");
    }

    UniValue vbavailable(UniValue::VOBJ);
    const auto gbtstatus = chainman.m_versionbitscache.GBTStatus(*pindexPrev, consensusParams);

    for (const auto& [name, info] : gbtstatus.signalling) {
        vbavailable.pushKV(gbt_rule_value(name, info.gbt_optional_rule), info.bit);
        if (!info.gbt_optional_rule && !setClientRules.count(name)) {
            // If the client doesn't support this, don't indicate it in the [default] version
            block.nVersion &= ~info.mask;
        }
    }

    for (const auto& [name, info] : gbtstatus.locked_in) {
        block.nVersion |= info.mask;
        vbavailable.pushKV(gbt_rule_value(name, info.gbt_optional_rule), info.bit);
        if (!info.gbt_optional_rule && !setClientRules.count(name)) {
            // If the client doesn't support this, don't indicate it in the [default] version
            block.nVersion &= ~info.mask;
        }
    }

    for (const auto& [name, info] : gbtstatus.active) {
        aRules.push_back(gbt_rule_value(name, info.gbt_optional_rule));
        if (!info.gbt_optional_rule && !setClientRules.count(name)) {
            // Not supported by the client; make sure it's safe to proceed
            throw JSONRPCError(RPC_INVALID_PARAMETER, strprintf("Support for '%s' rule requires explicit client support", name));
        }
    }

    result.pushKV("version", block.nVersion);
    result.pushKV("rules", std::move(aRules));
    result.pushKV("vbavailable", std::move(vbavailable));
    result.pushKV("vbrequired", int(0));

    result.pushKV("previousblockhash", block.hashPrevBlock.GetHex());
    result.pushKV("transactions", std::move(transactions));
    result.pushKV("coinbaseaux", std::move(aux));
    result.pushKV("coinbasevalue", (int64_t)block.vtx[0]->vout[0].nValue);
    result.pushKV("longpollid", tip.GetHex() + ToString(nTransactionsUpdatedLast));
    result.pushKV("target", hashTarget.GetHex());
    result.pushKV("mintime", GetMinimumTime(pindexPrev, consensusParams.DifficultyAdjustmentInterval()));
    result.pushKV("mutable", std::move(aMutable));
    result.pushKV("noncerange", "00000000ffffffff");
    int64_t nSigOpLimit = MAX_BLOCK_SIGOPS_COST;
    int64_t nSizeLimit = MAX_BLOCK_SERIALIZED_SIZE;
    if (fPreSegWit) {
        CHECK_NONFATAL(nSigOpLimit % WITNESS_SCALE_FACTOR == 0);
        nSigOpLimit /= WITNESS_SCALE_FACTOR;
        CHECK_NONFATAL(nSizeLimit % WITNESS_SCALE_FACTOR == 0);
        nSizeLimit /= WITNESS_SCALE_FACTOR;
    }
    result.pushKV("sigoplimit", nSigOpLimit);
    result.pushKV("sizelimit", nSizeLimit);
    if (!fPreSegWit) {
        result.pushKV("weightlimit", (int64_t)MAX_BLOCK_WEIGHT);
    }
    result.pushKV("curtime", block.GetBlockTime());
    result.pushKV("bits", strprintf("%08x", block.nBits));
    result.pushKV("height", (int64_t)(pindexPrev->nHeight+1));

    if (consensusParams.signet_blocks) {
        result.pushKV("signet_challenge", HexStr(consensusParams.signet_challenge));
    }

    if (!block_template->getCoinbaseCommitment().empty()) {
        result.pushKV("default_witness_commitment", HexStr(block_template->getCoinbaseCommitment()));
    }

    return result;
},
    };
}

class submitblock_StateCatcher final : public CValidationInterface
{
public:
    uint256 hash;
    bool found{false};
    BlockValidationState state;

    explicit submitblock_StateCatcher(const uint256 &hashIn) : hash(hashIn), state() {}

protected:
    void BlockChecked(const std::shared_ptr<const CBlock>& block, const BlockValidationState& stateIn) override
    {
        if (block->GetHash() != hash) return;
        found = true;
        state = stateIn;
    }
};

static RPCHelpMan submitblock()
{
    // We allow 2 arguments for compliance with BIP22. Argument 2 is ignored.
    return RPCHelpMan{
        "submitblock",
        "Attempts to submit new block to network.\n"
        "See https://en.bitcoin.it/wiki/BIP_0022 for full specification.\n",
        {
            {"hexdata", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "the hex-encoded block data to submit"},
            {"dummy", RPCArg::Type::STR, RPCArg::DefaultHint{"ignored"}, "dummy value, for compatibility with BIP22. This value is ignored."},
        },
        {
            RPCResult{"If the block was accepted", RPCResult::Type::NONE, "", ""},
            RPCResult{"Otherwise", RPCResult::Type::STR, "", "According to BIP22"},
        },
        RPCExamples{
                    HelpExampleCli("submitblock", "\"mydata\"")
            + HelpExampleRpc("submitblock", "\"mydata\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    std::shared_ptr<CBlock> blockptr = std::make_shared<CBlock>();
    CBlock& block = *blockptr;
    if (!DecodeHexBlk(block, request.params[0].get_str())) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Block decode failed");
    }

    ChainstateManager& chainman = EnsureAnyChainman(request.context);
    {
        LOCK(cs_main);
        const CBlockIndex* pindex = chainman.m_blockman.LookupBlockIndex(block.hashPrevBlock);
        if (pindex) {
            chainman.UpdateUncommittedBlockStructures(block, pindex);
        }
    }

    bool new_block;
    auto sc = std::make_shared<submitblock_StateCatcher>(block.GetHash());
    CHECK_NONFATAL(chainman.m_options.signals)->RegisterSharedValidationInterface(sc);
    bool accepted = chainman.ProcessNewBlock(blockptr, /*force_processing=*/true, /*min_pow_checked=*/true, /*new_block=*/&new_block);
    CHECK_NONFATAL(chainman.m_options.signals)->UnregisterSharedValidationInterface(sc);
    if (!new_block && accepted) {
        return "duplicate";
    }
    if (!sc->found) {
        return "inconclusive";
    }
    return BIP22ValidationResult(sc->state);
},
    };
}

static RPCHelpMan submitheader()
{
    return RPCHelpMan{
        "submitheader",
        "Decode the given hexdata as a header and submit it as a candidate chain tip if valid."
                "\nThrows when the header is invalid.\n",
                {
                    {"hexdata", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "the hex-encoded block header data"},
                },
                RPCResult{
                    RPCResult::Type::NONE, "", "None"},
                RPCExamples{
                    HelpExampleCli("submitheader", "\"aabbcc\"") +
                    HelpExampleRpc("submitheader", "\"aabbcc\"")
                },
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue
{
    CBlockHeader h;
    if (!DecodeHexBlockHeader(h, request.params[0].get_str())) {
        throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Block header decode failed");
    }
    ChainstateManager& chainman = EnsureAnyChainman(request.context);
    {
        LOCK(cs_main);
        if (!chainman.m_blockman.LookupBlockIndex(h.hashPrevBlock)) {
            throw JSONRPCError(RPC_VERIFY_ERROR, "Must submit previous header (" + h.hashPrevBlock.GetHex() + ") first");
        }
    }

    BlockValidationState state;
    chainman.ProcessNewBlockHeaders({{h}}, /*min_pow_checked=*/true, state);
    if (state.IsValid()) return UniValue::VNULL;
    if (state.IsError()) {
        throw JSONRPCError(RPC_VERIFY_ERROR, state.ToString());
    }
    throw JSONRPCError(RPC_VERIFY_ERROR, state.GetRejectReason());
},
    };
}

#ifdef ENABLE_DNA_RANDOMX
namespace {

// Only an experimental regtest record. It is deliberately NOT a consensus
// block index, a substitute for CoinsDB, or a SHA settlement checkpoint.
std::mutex g_dna_regtest_mining_mutex;

// A separate CPU worker may prepare evidence while the SHA worker builds and
// mines a block. Only an immutable proof and its measurements are cached: the
// SHA worker always reassembles and revalidates its own candidate. This cache
// is deliberately ephemeral; it confers no transaction finality or subsidy.
struct DNAReadyPrevalidation {
    dna::RXTxPrevalidationProof proof;
    dna::RXTarget digest{};
    uint64_t attempts{0};
    double hashing_seconds{0};
};
std::mutex g_dna_rx_preparation_mutex;
std::atomic<bool> g_dna_rx_cancel_preparation{false};
std::mutex g_dna_rx_ready_mutex;
std::optional<DNAReadyPrevalidation> g_dna_rx_ready;

// One candidate is limited to 4,000,000 transaction weight units. An RX
// record stores its transaction bytes as hex plus a fixed-size header, so
// bound disk reads before allocating an attacker-controlled line buffer.
constexpr uintmax_t MAX_DNA_REGTEST_PROOF_FILE_BYTES{8'000'512};

fs::path DNARegtestProofDirectory()
{
    return gArgs.GetDataDirNet() / "dna-rx-regtest-proofs";
}

bool SaveDNARegtestProof(const dna::RXHeader& header,
                         const std::vector<std::string>& raw_transactions)
{
    const fs::path directory{DNARegtestProofDirectory()};
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) return false;
    const fs::path destination{directory / fs::u8path(dna::RXBlockId(header).GetHex() + ".rx")};
    if (std::filesystem::exists(destination, ec) || ec) return false;
    const fs::path temporary{directory / fs::u8path(dna::RXBlockId(header).GetHex() + ".tmp")};
    {
        std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
        if (!out) return false;
        out << HexStr(dna::EncodeRXHeader(header)) << '\n';
        for (const std::string& raw : raw_transactions) out << raw << '\n';
        out.flush();
        if (!out.good()) return false;
    }
    std::filesystem::rename(temporary, destination, ec);
    return !ec;
}

static RPCHelpMan dnamineregtest()
{
    return RPCHelpMan{
        "dnamineregtest",
        "EXPERIMENTAL regtest-only: mine SHA256d blocks and provisional RandomX proof blocks "
        "concurrently inside this node. RX has ZERO subsidy and never writes to live CoinsDB. "
        "Saved RX proofs are unconfirmed and are NOT SHA checkpoints. Requires ENABLE_DNA_RANDOMX.\n",
        {
            {"sha_blocks", RPCArg::Type::NUM, RPCArg::Optional::NO, "Number of actual SHA blocks (0-5)"},
            {"rx_blocks", RPCArg::Type::NUM, RPCArg::Optional::NO, "Number of prototype RX blocks (0-5)"},
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "SHA coinbase address or descriptor"},
            {"rx_transactions", RPCArg::Type::ARR, RPCArg::Optional::OMITTED,
                "Raw signed transactions for first RX block, from settled SHA UTXOs only. Not submitted.",
                {{"rawtransaction", RPCArg::Type::STR_HEX, RPCArg::Optional::OMITTED, "Hex transaction"}}},
            {"rx_reference_hps", RPCArg::Type::NUM, RPCArg::Default{1}, "RX experimental difficulty-one reference H/s"},
            {"rx_max_hashes", RPCArg::Type::NUM, RPCArg::Default{1000}, "Maximum RX attempts per block"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "Mining results and explicitly provisional RX evidence", std::vector<RPCResult>{}},
        RPCExamples{HelpExampleCli("dnamineregtest", "1 1 \"raw(51)\"")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "DNA parallel mining is only available on regtest");
            }
            std::unique_lock coordinator_lock{g_dna_regtest_mining_mutex, std::try_to_lock};
            if (!coordinator_lock.owns_lock()) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "A DNA regtest mining invocation is already active");
            }
            const int sha_count{request.params[0].getInt<int>()};
            const int rx_count{request.params[1].getInt<int>()};
            if (sha_count < 0 || sha_count > 5 || rx_count < 0 || rx_count > 5 ||
                (sha_count == 0 && rx_count == 0)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "sha_blocks and rx_blocks must be 0-5, with at least one positive");
            }
            const uint64_t rx_hps{request.params.size() > 4 && !request.params[4].isNull()
                ? request.params[4].getInt<uint64_t>() : 1};
            const uint64_t max_hashes{request.params.size() > 5 && !request.params[5].isNull()
                ? request.params[5].getInt<uint64_t>() : 1000};
            if (max_hashes == 0 || max_hashes > 100000 || !dna::RXDifficultyOneTarget(rx_hps)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid RX H/s or hash budget (maximum 100000)");
            }
            CScript script;
            std::string error;
            const std::string output{request.params[2].get_str()};
            if (!getScriptFromDescriptor(output, script, error)) {
                const auto address{DecodeDestination(output)};
                if (!IsValidDestination(address)) throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA output");
                script = GetScriptForDestination(address);
            }
            std::vector<CTransactionRef> rx_body;
            std::vector<std::string> rx_raw;
            if (request.params.size() > 3 && !request.params[3].isNull()) {
                for (const auto& item : request.params[3].get_array().getValues()) {
                    if (rx_body.size() == 20) throw JSONRPCError(RPC_INVALID_PARAMETER, "Maximum 20 RX transactions");
                    const std::string raw{item.get_str()};
                    CMutableTransaction mutable_tx;
                    if (!DecodeHexTx(mutable_tx, raw)) throw JSONRPCError(RPC_DESERIALIZATION_ERROR, "Invalid RX transaction hex");
                    rx_body.push_back(MakeTransactionRef(std::move(mutable_tx)));
                    rx_raw.push_back(raw);
                }
            }
            if (!rx_body.empty() && rx_count != 1) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "RX transaction body presently requires exactly one RX block");
            }

            Mining& miner{EnsureMining(node)};
            uint256 sha_anchor;
            int anchor_height{0};
            CAmount rx_fees{0};
            // Same verified SHA-parent coins as the node, read under cs_main.
            // Contextual checks run on an unflushed child cache, never live
            // state. The experimental script/locktime flags are explicit;
            // they do not define future DNA activation policy.
            {
                LOCK(cs_main);
                CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip) throw JSONRPCError(RPC_INTERNAL_ERROR, "Missing SHA tip");
                sha_anchor = tip->GetBlockHash();
                anchor_height = tip->nHeight;
                if (!rx_body.empty()) {
                    auto candidate{miner.createNewBlock({.use_mempool = false, .coinbase_output_script = script})};
                    CHECK_NONFATAL(candidate);
                    dna::RXHeader check_header;
                    check_header.sha_anchor = sha_anchor;
                    check_header.seed_id = dna::RXPrototypeSeed(sha_anchor);
                    check_header.target_be = *dna::RXDifficultyOneTarget(rx_hps);
                    const auto body_root{dna::ComputeRXBodyRoot(rx_body)};
                    if (!body_root) throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid RX transaction body");
                    check_header.tx_merkle_root = *body_root;
                    const std::vector<dna::RXHeader> headers{check_header};
                    const std::vector<std::vector<CTransactionRef>> bodies{rx_body};
                    CBlockIndex settlement_index{candidate->getBlock()};
                    settlement_index.pprev = tip;
                    settlement_index.nHeight = tip->nHeight + 1;
                    const dna::RXContextualValidation validation{
                        settlement_index, MANDATORY_SCRIPT_VERIFY_FLAGS,
                        LOCKTIME_VERIFY_SEQUENCE, /*max_rx_blocks=*/1,
                        /*max_combined_tx_weight=*/4000000};
                    const auto accounting = dna::CheckRXUTXOContextualPrototype(
                        sha_anchor, headers, bodies, candidate->getBlock().vtx,
                        chainman.ActiveChainstate().CoinsTip(), tip->nHeight + 1,
                        chainman.GetConsensus(), validation);
                    if (!accounting) {
                        throw JSONRPCError(RPC_VERIFY_REJECTED,
                            "RX transaction body failed SHA-parent UTXO/script/locktime precheck");
                    }
                    rx_fees = accounting->rx_fees;
                }
            }

            UniValue sha_hashes(UniValue::VARR);
            std::exception_ptr sha_exception;
            std::thread sha_worker;
            if (sha_count != 0) {
                sha_worker = std::thread{[&] {
                    try {
                        sha_hashes = generateBlocks(chainman, miner, script, sha_count, DEFAULT_MAX_TRIES);
                    } catch (...) {
                        sha_exception = std::current_exception();
                    }
                }};
            }

            UniValue rx_proofs(UniValue::VARR);
            std::string rx_error;
            uint64_t rx_hashes{0};
            try {
                if (rx_count > 0) {
                    dna::RXLightVerifier verifier{sha_anchor};
                    if (!verifier.Ready()) throw std::runtime_error("RandomX cache/VM unavailable");
                    const dna::RXTarget target{*dna::RXDifficultyOneTarget(rx_hps)};
                    dna::RXHeader previous;
                    for (int sequence = 0; sequence < rx_count; ++sequence) {
                        dna::RXHeader candidate;
                        candidate.sha_anchor = sha_anchor;
                        candidate.seed_id = dna::RXPrototypeSeed(sha_anchor);
                        candidate.target_be = target;
                        candidate.sequence = static_cast<uint64_t>(sequence);
                        candidate.prev_rx = sequence ? dna::RXBlockId(previous) : uint256{};
                        candidate.tx_merkle_root = sequence == 0 && !rx_body.empty()
                            ? *dna::ComputeRXBodyRoot(rx_body) : uint256{};
                        candidate.time = static_cast<uint32_t>(GetTime() + sequence);
                        bool mined{false};
                        dna::RXTarget digest{};
                        for (uint64_t attempt = 0; attempt < max_hashes && !chainman.m_interrupt; ++attempt) {
                            candidate.nonce = attempt;
                            if (!verifier.Calculate(candidate, digest)) throw std::runtime_error("RandomX hashing failed");
                            ++rx_hashes;
                            if (dna::CheckRXDigestTarget(digest, target, target)) {
                                mined = verifier.Verify(candidate, target, sequence ? &previous : nullptr);
                                if (!mined) throw std::runtime_error("RandomX independent verification failed");
                                break;
                            }
                        }
                        if (!mined) {
                            rx_error = "RX hash budget exhausted (or node interrupted)";
                            break;
                        }
                        if (!SaveDNARegtestProof(candidate, sequence == 0 ? rx_raw : std::vector<std::string>{})) {
                            throw std::runtime_error("Could not persist regtest RX proof");
                        }
                        UniValue proof(UniValue::VOBJ);
                        proof.pushKV("id", dna::RXBlockId(candidate).GetHex());
                        proof.pushKV("sha_anchor", sha_anchor.GetHex());
                        proof.pushKV("sequence", sequence);
                        proof.pushKV("transactions", static_cast<int64_t>(sequence == 0 ? rx_body.size() : size_t{0}));
                        proof.pushKV("subsidy_sats", 0);
                        proof.pushKV("status", "provisional");
                        rx_proofs.push_back(std::move(proof));
                        previous = candidate;
                    }
                }
            } catch (const std::exception& e) {
                rx_error = e.what();
            }
            if (sha_worker.joinable()) sha_worker.join();
            if (sha_exception) {
                try { std::rethrow_exception(sha_exception); }
                catch (const std::exception& e) { throw JSONRPCError(RPC_INTERNAL_ERROR, strprintf("SHA worker failed: %s; RX records may already exist", e.what())); }
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("sha_hashes", std::move(sha_hashes));
            result.pushKV("rx_proofs", std::move(rx_proofs));
            result.pushKV("sha_start_height", anchor_height);
            result.pushKV("sha_anchor", sha_anchor.GetHex());
            result.pushKV("rx_attempted_hashes", static_cast<int64_t>(rx_hashes));
            result.pushKV("rx_utxo_amounts_prechecked", !rx_body.empty());
            result.pushKV("rx_utxo_contextually_prechecked", !rx_body.empty());
            result.pushKV("rx_transaction_fees_sats", rx_fees);
            result.pushKV("rx_subsidy_sats", 0);
            result.pushKV("rx_credited_to_chainstate", false);
            result.pushKV("rx_persistence", "immutable experimental proof files (no SHA atomic checkpoint)");
            result.pushKV("rx_error", rx_error);
            return result;
        },
    };
}

static RPCHelpMan dnaregtestproofs()
{
    return RPCHelpMan{
        "dnaregtestproofs",
        "Reopen and verify experimental RX proof/body files after node restart. These are NOT settled BTCN2 blocks.\n",
        {},
        RPCResult{RPCResult::Type::OBJ, "", "Stored regtest proof verification", std::vector<RPCResult>{}},
        RPCExamples{HelpExampleCli("dnaregtestproofs", "")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman{EnsureAnyChainman(request.context)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "Regtest only");
            }
            std::lock_guard lock{g_dna_regtest_mining_mutex};
            struct RecoveredProof {
                std::string id;
                std::optional<dna::RXHeader> header;
                bool valid{false};
                bool anchor_active{false};
                int64_t transactions{0};
                std::vector<COutPoint> spent_inputs;
                bool competing_spend{false};
            };
            std::vector<RecoveredProof> recovered;
            const fs::path directory{DNARegtestProofDirectory()};
            std::error_code ec;
            if (std::filesystem::exists(directory, ec)) {
                if (ec) throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot inspect RX records directory");
                for (const auto& file : fs::directory_iterator(directory)) {
                    if (!file.is_regular_file() || file.path().extension() != ".rx") continue;
                    if (recovered.size() >= 200) throw JSONRPCError(RPC_INTERNAL_ERROR, "More than 200 RX proof files");
                    const auto bytes_on_disk{std::filesystem::file_size(file.path(), ec)};
                    if (ec || bytes_on_disk > MAX_DNA_REGTEST_PROOF_FILE_BYTES) {
                        // Keep corrupt/oversize records visible, but never
                        // read their content into an unbounded std::string.
                        recovered.push_back({file.path().stem().string()});
                        ec.clear();
                        continue;
                    }
                    std::ifstream in{file.path(), std::ios::binary};
                    std::string line;
                    bool valid{bool(std::getline(in, line)) && line.size() == dna::RX_HEADER_V1_SIZE * 2};
                    std::optional<dna::RXHeader> header;
                    if (valid) {
                        const auto bytes{TryParseHex(line)};
                        if (bytes) header = dna::DecodeRXHeader(
                            std::span<const uint8_t>{reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size()});
                        valid = header.has_value();
                    }
                    std::vector<CTransactionRef> txs;
                    while (valid && std::getline(in, line)) {
                        if (txs.size() == 20 || line.size() > 4000000) { valid = false; break; }
                        CMutableTransaction tx;
                        if (!DecodeHexTx(tx, line)) { valid = false; break; }
                        txs.push_back(MakeTransactionRef(std::move(tx)));
                    }
                    if (valid) {
                        const auto root{dna::ComputeRXBodyRoot(txs)};
                        valid = root && *root == header->tx_merkle_root &&
                                file.path().stem().string() == dna::RXBlockId(*header).GetHex();
                    }
                    bool anchor_active{false};
                    if (valid) {
                        LOCK(cs_main);
                        const CBlockIndex* index{chainman.m_blockman.LookupBlockIndex(header->sha_anchor)};
                        anchor_active = index && chainman.ActiveChain().Contains(index);
                    }
                    if (valid && anchor_active) {
                        dna::RXLightVerifier verifier{header->sha_anchor};
                        dna::RXTarget digest{};
                        valid = verifier.Calculate(*header, digest) &&
                                dna::CheckRXDigestTarget(digest, header->target_be, header->target_be) &&
                                header->seed_id == dna::RXPrototypeSeed(header->sha_anchor) &&
                                (header->sequence != 0 || header->prev_rx.IsNull());
                    }
                    RecoveredProof record{file.path().stem().string(), std::move(header),
                                          valid, anchor_active, static_cast<int64_t>(txs.size())};
                    if (record.valid) {
                        for (const auto& tx : txs) {
                            for (const auto& input : tx->vin) record.spent_inputs.push_back(input.prevout);
                        }
                    }
                    recovered.push_back(std::move(record));
                }
            } else if (ec) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot inspect RX records directory");
            }
            // Validate the complete local parent chain in sequence order. A
            // standalone valid RandomX hash is insufficient to recover an RX
            // prefix if its claimed predecessor is missing or was invalidated.
            std::sort(recovered.begin(), recovered.end(), [](const auto& a, const auto& b) {
                if (a.header && b.header && a.header->sequence != b.header->sequence) {
                    return a.header->sequence < b.header->sequence;
                }
                if (a.header.has_value() != b.header.has_value()) return a.header.has_value();
                return a.id < b.id;
            });
            for (auto& record : recovered) {
                if (record.valid && record.header && record.header->sequence > 0) {
                    const auto& child{*record.header};
                    const bool linked{std::any_of(recovered.begin(), recovered.end(), [&](const auto& parent) {
                        return parent.valid && parent.header &&
                               parent.header->sequence == child.sequence - 1 &&
                               dna::RXBlockId(*parent.header) == child.prev_rx &&
                               parent.header->sha_anchor == child.sha_anchor &&
                               parent.header->seed_id == child.seed_id &&
                               parent.header->target_be == child.target_be &&
                               parent.header->time <= child.time;
                    })};
                    record.valid = linked;
                }
            }
            // Report competing provisional RX branches at one SHA anchor.
            // Both proofs may have valid PoW; no fork-choice/UTXO settlement
            // exists to choose a winner. Never count these inputs as spent in
            // Bitcoin's canonical CoinsDB.
            std::map<std::pair<uint256, COutPoint>, size_t> seen_inputs;
            for (size_t index = 0; index < recovered.size(); ++index) {
                auto& record{recovered[index]};
                if (!record.valid || !record.anchor_active || !record.header) continue;
                for (const auto& input : record.spent_inputs) {
                    const auto [it, inserted] = seen_inputs.try_emplace(
                        std::make_pair(record.header->sha_anchor, input), index);
                    if (!inserted && it->second != index) {
                        record.competing_spend = true;
                        recovered[it->second].competing_spend = true;
                    }
                }
            }
            UniValue rows(UniValue::VARR);
            int64_t competing_records{0};
            for (auto& record : recovered) {
                if (record.competing_spend) ++competing_records;
                UniValue row(UniValue::VOBJ);
                row.pushKV("id", record.id);
                row.pushKV("valid_proof_and_body", record.valid);
                row.pushKV("sha_anchor_active", record.anchor_active);
                row.pushKV("transactions", record.transactions);
                row.pushKV("sequence", record.header ? static_cast<int64_t>(record.header->sequence) : int64_t{-1});
                row.pushKV("sha_anchor", record.header ? record.header->sha_anchor.GetHex() : "");
                row.pushKV("prev_rx", record.header ? record.header->prev_rx.GetHex() : "");
                row.pushKV("competing_rx_spend_detected", record.competing_spend);
                row.pushKV("rx_subsidy_sats", 0);
                row.pushKV("status", "provisional");
                rows.push_back(std::move(row));
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("records", std::move(rows));
            result.pushKV("competing_rx_records", competing_records);
            result.pushKV("rx_credited_to_chainstate", false);
            result.pushKV("note", "Proof and body recovery only; competing RX inputs are flagged, never settled; no canonical RX UTXO settlement or atomic SHA/RX restart");
            return result;
        },
    };
}

// Optional mining-coordinator-selected regtest payout for a separate RX worker.
// There is no consensus-approved SHA/RX split ratio: V2 commits exactly to
// the payout proposed by the miner, and Bitcoin Core still caps total coinbase.
static CAmount ApplyDNAExperimentalRXShare(const JSONRPCRequest& request, CBlock& candidate,
                                           size_t output_index, size_t bps_index)
{
    const std::string rx_output{request.params[output_index].isNull() ? "" :
                                request.params[output_index].get_str()};
    const int bps{request.params[bps_index].isNull() ? 0 :
                  request.params[bps_index].getInt<int>()};
    if (rx_output.empty() && bps == 0) return 0;
    if (!gArgs.GetBoolArg("-dnarequirerxjobbinding", false) ||
        rx_output.empty() || bps < 1 || bps >= 10000) {
        throw JSONRPCError(RPC_INVALID_PARAMETER,
            "RX payout requires -dnarequirerxjobbinding=1, a payee and rx_share_bps=1..9999");
    }
    CScript script;
    std::string error;
    if (!getScriptFromDescriptor(rx_output, script, error)) {
        const auto destination{DecodeDestination(rx_output)};
        if (!IsValidDestination(destination)) {
            throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid RX payout output");
        }
        script = GetScriptForDestination(destination);
    }
    if (!dna::SplitRXMiningCoinbasePrototype(candidate, script, static_cast<uint16_t>(bps))) {
        throw JSONRPCError(RPC_INVALID_PARAMETER, "Cannot split SHA coinbase for RX payee");
    }
    return candidate.vtx[0]->vout.back().nValue;
}

// This RPC is intended to be called continuously from a separate CPU process.
// Its cache is safe to reuse only if the exact SHA parent, transaction order
// and target still match when a SHA miner constructs its own candidate.
static RPCHelpMan dnarxprepare()
{
    return RPCHelpMan{
        "dnarxprepare",
        "EXPERIMENTAL regtest-only: prepare one RandomX proof for the SHA "
        "parent and ordered mempool transaction candidate. Cache verified "
        "evidence in this node for dnashaattestmine. This creates no block "
        "and makes no provisional transaction final.\n",
        {
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "SHA coinbase address or descriptor, same as the SHA worker"},
            {"rx_reference_hps", RPCArg::Type::NUM, RPCArg::Default{1}, "Experimental RX H/s difficulty scale"},
            {"rx_max_hashes", RPCArg::Type::NUM, RPCArg::Default{2000}, "Maximum RandomX nonce attempts (1-100000)"},
            {"rx_output", RPCArg::Type::STR, RPCArg::Default{""}, "Optional regtest V2 RandomX payout address or descriptor"},
            {"rx_share_bps", RPCArg::Type::NUM, RPCArg::Default{0}, "Coordinator-chosen RX reward share in basis points (0 or 1..9999)"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "Prepared and independently verified RandomX evidence", {
            {RPCResult::Type::BOOL, "prepared", "A verified RandomX proof is available"},
            {RPCResult::Type::BOOL, "reused", "A matching proof was already cached"},
            {RPCResult::Type::STR_HEX, "sha_parent", "SHA parent hash"},
            {RPCResult::Type::STR_HEX, "transaction_root", "Ordered transaction commitment"},
            {RPCResult::Type::NUM, "proof_version", "RandomX proof format"},
            {RPCResult::Type::STR_HEX, "mining_job_id", /*optional=*/true, "SHA mining job binding in V2"},
            {RPCResult::Type::NUM, "rx_payout_sats", "RandomX payout in satoshis"},
            {RPCResult::Type::NUM, "transactions_prevalidated", "Validated non-coinbase transactions"},
            {RPCResult::Type::NUM, "rx_nonce", "Successful RandomX nonce"},
            {RPCResult::Type::STR_HEX, "rx_target_be", /*optional=*/true, "RandomX target for a new proof"},
            {RPCResult::Type::STR_HEX, "rx_digest_be", /*optional=*/true, "RandomX digest for a new proof"},
            {RPCResult::Type::NUM, "rx_hash_attempts", "RandomX attempts used by this request"},
            {RPCResult::Type::NUM, "rx_hashing_seconds", /*optional=*/true, "Time spent hashing a new proof"},
            {RPCResult::Type::NUM, "rx_hashrate_hps", /*optional=*/true, "RandomX hashes per second for a new proof"},
        }},
        RPCExamples{HelpExampleCli("dnarxprepare", "\"raw(51)\" 1 2000")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "RandomX preparation is regtest only");
            }
            std::unique_lock preparation_lock{g_dna_rx_preparation_mutex, std::try_to_lock};
            if (!preparation_lock.owns_lock()) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "RandomX preparation already running");
            }
            g_dna_rx_cancel_preparation.store(false, std::memory_order_relaxed);
            const uint64_t rx_hps{request.params[1].isNull() ? 1 : request.params[1].getInt<uint64_t>()};
            const uint64_t max_hashes{request.params[2].isNull() ? 2000 : request.params[2].getInt<uint64_t>()};
            if (gArgs.GetBoolArg("-dnarequirerxproof", false) && rx_hps != 1) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Enforced regtest RX target requires rx_reference_hps=1");
            }
            const auto target{dna::RXDifficultyOneTarget(rx_hps)};
            if (!target || max_hashes < 1 || max_hashes > 100000) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid RandomX target or hash budget");
            }
            CScript payout;
            std::string error;
            const std::string output{request.params[0].get_str()};
            if (!getScriptFromDescriptor(output, payout, error)) {
                const auto destination{DecodeDestination(output)};
                if (!IsValidDestination(destination)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA coinbase output");
                }
                payout = GetScriptForDestination(destination);
            }
            Mining& miner{EnsureMining(node)};
            auto block_template{miner.createNewBlock({.use_mempool = true,
                .defer_template_validation = gArgs.GetBoolArg("-dnarequirerxproof", false),
                .coinbase_output_script = payout})};
            CHECK_NONFATAL(block_template);
            CBlock candidate{block_template->getBlock()};
            if (candidate.vtx.empty() || !candidate.vtx[0] || !candidate.vtx[0]->IsCoinBase()) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Invalid SHA block candidate");
            }
            const CAmount rx_payout_sats{ApplyDNAExperimentalRXShare(request, candidate, 3, 4)};
            const std::span<const CTransactionRef> body{candidate.vtx.data() + 1, candidate.vtx.size() - 1};
            const auto root{dna::RXPrevalidatedTransactionRoot(body)};
            if (!root) throw JSONRPCError(RPC_VERIFY_REJECTED, "Conflicting SHA candidate transactions");
            dna::RXTxPrevalidationProof proof;
            proof.version = gArgs.GetBoolArg("-dnarequirerxjobbinding", false) ? 2 : 1;
            proof.sha_parent = candidate.hashPrevBlock;
            proof.transaction_root = *root;
            proof.target_be = *target;
            if (proof.version == 2) {
                const auto job{dna::RXPrevalidationMiningJobId(candidate)};
                if (!job) throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid SHA payout mining job");
                proof.job_id = *job;
            }
            {
                std::lock_guard cache_lock{g_dna_rx_ready_mutex};
                if (g_dna_rx_ready && dna::RXPrevalidationProofMatchesCandidate(
                    g_dna_rx_ready->proof, candidate.hashPrevBlock, body, *target,
                    proof.version == 2 ? std::optional<uint256>{proof.job_id} : std::nullopt)) {
                    UniValue reused(UniValue::VOBJ);
                    reused.pushKV("prepared", true);
                    reused.pushKV("reused", true);
                    reused.pushKV("sha_parent", proof.sha_parent.GetHex());
                    reused.pushKV("transaction_root", proof.transaction_root.GetHex());
                    reused.pushKV("proof_version", proof.version);
                    if (proof.version == 2) reused.pushKV("mining_job_id", proof.job_id.GetHex());
                    reused.pushKV("rx_payout_sats", rx_payout_sats);
                    reused.pushKV("transactions_prevalidated", static_cast<int64_t>(body.size()));
                    reused.pushKV("rx_nonce", g_dna_rx_ready->proof.nonce);
                    reused.pushKV("rx_hash_attempts", 0);
                    return reused;
                }
            }
            dna::RXTxPrevalidationVerifier verifier{proof.sha_parent};
            if (!verifier.Ready()) throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot allocate RandomX verifier");
            dna::RXTarget digest{};
            uint64_t attempts{0};
            bool found{false};
            const auto start{std::chrono::steady_clock::now()};
            for (; attempts < max_hashes && !chainman.m_interrupt &&
                   !g_dna_rx_cancel_preparation.load(std::memory_order_relaxed); ++attempts) {
                proof.nonce = attempts;
                if (!verifier.Calculate(proof, digest)) break;
                if (dna::CheckRXDigestTarget(digest, proof.target_be, *target)) {
                    ++attempts;
                    found = true;
                    break;
                }
            }
            const double seconds{std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()};
            if (g_dna_rx_cancel_preparation.load(std::memory_order_relaxed)) {
                throw JSONRPCError(RPC_MISC_ERROR, "RandomX preparation cancelled by worker");
            }
            if (!found || !verifier.Verify(proof, body, *target)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "Could not find and verify a RandomX prevalidation proof");
            }
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip || tip->GetBlockHash() != proof.sha_parent) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed during RandomX preparation");
                }
            }
            {
                std::lock_guard cache_lock{g_dna_rx_ready_mutex};
                g_dna_rx_ready = DNAReadyPrevalidation{proof, digest, attempts, seconds};
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("prepared", true);
            result.pushKV("reused", false);
            result.pushKV("sha_parent", proof.sha_parent.GetHex());
            result.pushKV("transaction_root", proof.transaction_root.GetHex());
            result.pushKV("proof_version", proof.version);
            if (proof.version == 2) result.pushKV("mining_job_id", proof.job_id.GetHex());
            result.pushKV("rx_payout_sats", rx_payout_sats);
            result.pushKV("transactions_prevalidated", static_cast<int64_t>(body.size()));
            result.pushKV("rx_nonce", proof.nonce);
            result.pushKV("rx_target_be", HexStr(*target));
            result.pushKV("rx_digest_be", HexStr(digest));
            result.pushKV("rx_hash_attempts", attempts);
            result.pushKV("rx_hashing_seconds", seconds);
            result.pushKV("rx_hashrate_hps", seconds > 0 ? attempts / seconds : 0.);
            return result;
        },
    };
}

// A separate RPC thread can interrupt a long CPU search without stopping
// the SHA full node. Only the optional regtest preparation is affected.
static RPCHelpMan dnarxcancelprepare()
{
    return RPCHelpMan{
        "dnarxcancelprepare",
        "EXPERIMENTAL regtest-only: interrupt an in-progress dnarxprepare "
        "nonce search while leaving the SHA node running.\n",
        {},
        RPCResult{RPCResult::Type::OBJ, "", "Cancellation status", {
            {RPCResult::Type::BOOL, "cancel_requested", "A preparation RPC was active when cancellation was requested"},
        }},
        RPCExamples{HelpExampleCli("dnarxcancelprepare", "")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman{EnsureAnyChainman(request.context)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "RandomX preparation cancellation is regtest only");
            }
            std::unique_lock preparation_lock{g_dna_rx_preparation_mutex, std::try_to_lock};
            const bool active{!preparation_lock.owns_lock()};
            if (active) g_dna_rx_cancel_preparation.store(true, std::memory_order_relaxed);
            UniValue result(UniValue::VOBJ);
            result.pushKV("cancel_requested", active);
            return result;
        },
    };
}

static RPCHelpMan dnarxproofstatus()
{
    return RPCHelpMan{
        "dnarxproofstatus",
        "Inspect ephemeral prepared RandomX evidence. ready_for_tip only checks "
        "the SHA parent; the SHA mining RPC also checks the exact transaction root.\n",
        {},
        RPCResult{RPCResult::Type::OBJ, "", "Prepared RandomX proof status", {
            {RPCResult::Type::BOOL, "has_prepared_proof", "Whether a verified proof is cached"},
            {RPCResult::Type::BOOL, "ready_for_tip", "Cached proof references the current SHA tip"},
            {RPCResult::Type::STR_HEX, "current_sha_tip", "Current SHA block hash"},
            {RPCResult::Type::STR_HEX, "proof_sha_parent", /*optional=*/true, "SHA parent referenced by proof"},
            {RPCResult::Type::STR_HEX, "proof_transaction_root", /*optional=*/true, "Transaction commitment in proof"},
            {RPCResult::Type::NUM, "proof_version", /*optional=*/true, "Prepared proof version"},
            {RPCResult::Type::STR_HEX, "mining_job_id", /*optional=*/true, "V2 mining job binding"},
            {RPCResult::Type::NUM, "rx_hash_attempts", /*optional=*/true, "RandomX attempts used to prepare proof"},
            {RPCResult::Type::NUM, "rx_hashing_seconds", /*optional=*/true, "Time spent hashing RandomX proof"},
        }},
        RPCExamples{HelpExampleCli("dnarxproofstatus", "")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            ChainstateManager& chainman{EnsureAnyChainman(request.context)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "Regtest only");
            }
            std::optional<DNAReadyPrevalidation> ready;
            {
                std::lock_guard cache_lock{g_dna_rx_ready_mutex};
                ready = g_dna_rx_ready;
            }
            uint256 tip_hash;
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip) throw JSONRPCError(RPC_INTERNAL_ERROR, "SHA chain has no tip");
                tip_hash = tip->GetBlockHash();
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("has_prepared_proof", bool{ready});
            result.pushKV("ready_for_tip", ready && ready->proof.sha_parent == tip_hash);
            result.pushKV("current_sha_tip", tip_hash.GetHex());
            if (ready) {
                result.pushKV("proof_sha_parent", ready->proof.sha_parent.GetHex());
                result.pushKV("proof_transaction_root", ready->proof.transaction_root.GetHex());
                result.pushKV("proof_version", ready->proof.version);
                if (ready->proof.version == 2) result.pushKV("mining_job_id", ready->proof.job_id.GetHex());
                result.pushKV("rx_hash_attempts", ready->attempts);
                result.pushKV("rx_hashing_seconds", ready->hashing_seconds);
            }
            return result;
        },
    };
}

// Single-chain experiment: RandomX attests to the ordered SHA transaction
// list before SHA mining starts. All transactions are selected and validated
// by Bitcoin Core's normal mempool/block-assembly and block-connect paths.
// The optional -dnarequirerxproof regtest rule enforces RX evidence on block
// connection. No RandomX attestation exists on mainnet.
static RPCHelpMan dnashaattestmine()
{
    return RPCHelpMan{
        "dnashaattestmine",
        "EXPERIMENTAL regtest-only: assemble one SHA block from the mempool, "
        "prevalidate its ordered transactions with RandomX, commit proof to "
        "coinbase, then mine and submit ONE SHA256d block. RandomX creates no "
        "block, subsidy or additional UTXO state. -dnarequirerxproof=1 "
        "enforces proof on opted-in regtest nodes. Empty mempool is allowed.\n",
        {
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "SHA coinbase address or descriptor"},
            {"rx_reference_hps", RPCArg::Type::NUM, RPCArg::Default{1}, "Experimental RandomX difficulty-one reference hashes per second"},
            {"rx_max_hashes", RPCArg::Type::NUM, RPCArg::Default{2000}, "Maximum RandomX nonce attempts (1-100000)"},
            {"sha_max_tries", RPCArg::Type::NUM, RPCArg::Default{1000000}, "Maximum SHA nonce attempts (1-100000000)"},
            {"require_prepared", RPCArg::Type::BOOL, RPCArg::Default{false}, "Require a matching proof prepared by a separate RX worker"},
            {"rx_output", RPCArg::Type::STR, RPCArg::Default{""}, "Optional regtest V2 RandomX payout address or descriptor"},
            {"rx_share_bps", RPCArg::Type::NUM, RPCArg::Default{0}, "Coordinator-chosen RX share in basis points (0 or 1..9999)"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "One submitted SHA block and embedded RandomX prevalidation evidence", {
            {RPCResult::Type::STR_HEX, "blockhash", "Submitted SHA block hash"},
            {RPCResult::Type::NUM, "height", "SHA chain height"},
            {RPCResult::Type::NUM, "sha_nonce", "SHA block nonce"},
            {RPCResult::Type::NUM, "sha_hash_attempts", "SHA nonce attempts"},
            {RPCResult::Type::NUM, "sha_subsidy_sats", "SHA block subsidy in satoshis"},
            {RPCResult::Type::NUM, "sha_coinbase_sats", "SHA coinbase output total in satoshis"},
            {RPCResult::Type::NUM, "sha_miner_payout_sats", "SHA miner payout in satoshis"},
            {RPCResult::Type::NUM, "rx_miner_payout_sats", "RandomX miner payout in satoshis"},
            {RPCResult::Type::NUM, "transactions_prevalidated", "Validated non-coinbase transactions"},
            {RPCResult::Type::STR_HEX, "rx_sha_parent", "SHA parent committed by RandomX"},
            {RPCResult::Type::STR_HEX, "rx_transaction_root", "RandomX transaction commitment"},
            {RPCResult::Type::NUM, "rx_proof_version", "RandomX proof format"},
            {RPCResult::Type::STR_HEX, "rx_mining_job_id", /*optional=*/true, "SHA mining job binding in V2"},
            {RPCResult::Type::STR_HEX, "rx_target_be", "RandomX target"},
            {RPCResult::Type::NUM, "rx_nonce", "Successful RandomX nonce"},
            {RPCResult::Type::STR_HEX, "rx_digest_be", "RandomX digest"},
            {RPCResult::Type::NUM, "rx_hash_attempts", "Inline RandomX attempts"},
            {RPCResult::Type::NUM, "rx_prepared_hash_attempts", "Pre-prepared RandomX attempts"},
            {RPCResult::Type::STR, "rx_proof_source", "Prepared or inline RandomX proof"},
            {RPCResult::Type::NUM, "rx_active_hashrate_hps", "Active RandomX hashes per second"},
            {RPCResult::Type::BOOL, "rx_proof_committed_in_sha", "Proof is committed into SHA coinbase"},
            {RPCResult::Type::NUM, "randomx_blocks_created", "Independent RandomX block count"},
            {RPCResult::Type::NUM, "randomx_subsidy_sats", "Independent RandomX subsidy in satoshis"},
            {RPCResult::Type::BOOL, "consensus_requires_rx_proof", "RandomX proof is enforced by this regtest node"},
        }},
        RPCExamples{HelpExampleCli("dnashaattestmine", "\"raw(51)\" 1 2000 1000000")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "RandomX/SHA attestation mining is regtest only");
            }
            std::unique_lock coordinator_lock{g_dna_regtest_mining_mutex, std::try_to_lock};
            if (!coordinator_lock.owns_lock()) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "DNA regtest mining coordinator is busy");
            }
            const uint64_t rx_hps{request.params[1].isNull() ? 1 : request.params[1].getInt<uint64_t>()};
            const uint64_t rx_max_hashes{request.params[2].isNull() ? 2000 : request.params[2].getInt<uint64_t>()};
            uint64_t sha_max_tries{request.params[3].isNull() ? 1000000 : request.params[3].getInt<uint64_t>()};
            const bool require_prepared{!request.params[4].isNull() && request.params[4].get_bool()};
            const bool require_rx{gArgs.GetBoolArg("-dnarequirerxproof", false)};
            if (require_rx && rx_hps != 1) {
                throw JSONRPCError(RPC_INVALID_PARAMETER,
                                   "Enforced regtest RandomX target requires rx_reference_hps=1");
            }
            const auto target{dna::RXDifficultyOneTarget(rx_hps)};
            if (!target || rx_max_hashes < 1 || rx_max_hashes > 100000 ||
                sha_max_tries < 1 || sha_max_tries > 100000000) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid experimental RandomX target or SHA/RandomX hash budget");
            }

            CScript payout;
            std::string error;
            const std::string output{request.params[0].get_str()};
            if (!getScriptFromDescriptor(output, payout, error)) {
                const auto destination{DecodeDestination(output)};
                if (!IsValidDestination(destination)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA coinbase address or descriptor");
                }
                payout = GetScriptForDestination(destination);
            }

            Mining& miner{EnsureMining(node)};
            // The template cannot pass the opt-in RX rule until its ordered
            // transactions have been frozen and RandomX proof attached.
            // Complete candidate validation is run below before SHA mining.
            auto block_template{miner.createNewBlock({.use_mempool = true,
                .defer_template_validation = require_rx,
                .coinbase_output_script = payout})};
            CHECK_NONFATAL(block_template);
            CBlock block{block_template->getBlock()};
            if (block.vtx.empty() || !block.vtx[0] || !block.vtx[0]->IsCoinBase()) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Invalid SHA block template");
            }
            const CAmount rx_payout_sats{ApplyDNAExperimentalRXShare(request, block, 5, 6)};
            int candidate_height{0};
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip || tip->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed during block template creation");
                }
                candidate_height = tip->nHeight + 1;
            }

            // All transaction bytes and order are frozen before the RandomX
            // proof is found. The SHA coinbase is changed only afterwards.
            const std::span<const CTransactionRef> body{block.vtx.data() + 1, block.vtx.size() - 1};
            const auto root{dna::RXPrevalidatedTransactionRoot(body)};
            if (!root) throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA template contains invalid/conflicting transactions");
            dna::RXTxPrevalidationProof proof;
            proof.version = gArgs.GetBoolArg("-dnarequirerxjobbinding", false) ? 2 : 1;
            proof.sha_parent = block.hashPrevBlock;
            proof.transaction_root = *root;
            proof.target_be = *target;
            if (proof.version == 2) {
                const auto job{dna::RXPrevalidationMiningJobId(block)};
                if (!job) throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid SHA payout mining job");
                proof.job_id = *job;
            }

            std::optional<DNAReadyPrevalidation> prepared;
            {
                std::lock_guard cache_lock{g_dna_rx_ready_mutex};
                if (g_dna_rx_ready && dna::RXPrevalidationProofMatchesCandidate(
                    g_dna_rx_ready->proof, block.hashPrevBlock, body, *target,
                    proof.version == 2 ? std::optional<uint256>{proof.job_id} : std::nullopt)) {
                    prepared = g_dna_rx_ready;
                }
            }
            if (require_prepared && !prepared) {
                throw JSONRPCError(RPC_VERIFY_REJECTED,
                    "No prepared RandomX proof matches the current SHA parent and transaction candidate");
            }

            dna::RXTxPrevalidationVerifier verifier{block.hashPrevBlock};
            if (!verifier.Ready()) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot allocate RandomX light verifier");
            }
            dna::RXTarget digest{};
            bool rx_found{false};
            uint64_t rx_attempts{0};
            const auto rx_start{std::chrono::steady_clock::now()};
            if (prepared) {
                proof = prepared->proof;
                digest = prepared->digest;
                rx_found = true;
            } else {
                for (; rx_attempts < rx_max_hashes && !chainman.m_interrupt; ++rx_attempts) {
                    proof.nonce = rx_attempts;
                    if (!verifier.Calculate(proof, digest)) break;
                    if (dna::CheckRXDigestTarget(digest, proof.target_be, *target)) {
                        ++rx_attempts;
                        rx_found = true;
                        break;
                    }
                }
            }
            const double rx_seconds{prepared ? prepared->hashing_seconds : std::chrono::duration<double>(
                std::chrono::steady_clock::now() - rx_start).count()};
            if (!rx_found) throw JSONRPCError(RPC_VERIFY_REJECTED, "RandomX nonce budget exhausted; SHA mining not started");
            if (!verifier.Verify(proof, body, *target)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RandomX prevalidation proof failed");
            }

            CMutableTransaction coinbase{*block.vtx[0]};
            coinbase.vout.emplace_back(0, dna::BuildRXTxPrevalidationScript(proof));
            block.vtx[0] = MakeTransactionRef(std::move(coinbase));
            block.hashMerkleRoot = BlockMerkleRoot(block);
            if (!dna::CheckRXTxPrevalidationCommitment(block, proof) ||
                !dna::CheckSHAWitnessCommitmentPrototype(block, /*segwit_active=*/true)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA transaction/RandomX coinbase commitment invalid");
            }
            {
                LOCK(cs_main);
                if (!chainman.ActiveChain().Tip() ||
                    chainman.ActiveChain().Tip()->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed before SHA mining");
                }
                if (require_rx) {
                    const auto state{TestBlockValidity(chainman.ActiveChainstate(), block,
                        /*check_pow=*/false, /*check_merkle_root=*/true)};
                    if (!state.IsValid()) {
                        throw JSONRPCError(RPC_VERIFY_REJECTED,
                                           strprintf("Attested SHA candidate invalid: %s", state.ToString()));
                    }
                }
            }
            std::shared_ptr<const CBlock> mined;
            const uint64_t sha_before{g_native2_cpu_mining.total_hashes.load(std::memory_order_relaxed)};
            if (!GenerateBlock(chainman, std::move(block), sha_max_tries, mined,
                               /*process_new_block=*/true) || !mined) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA nonce budget exhausted");
            }
            if (!dna::CheckRXTxPrevalidationCommitment(*mined, proof)) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "RandomX proof no longer matches mined SHA block");
            }

            UniValue result(UniValue::VOBJ);
            result.pushKV("blockhash", mined->GetHash().GetHex());
            result.pushKV("height", candidate_height);
            result.pushKV("sha_nonce", mined->nNonce);
            result.pushKV("sha_hash_attempts", g_native2_cpu_mining.total_hashes.load(std::memory_order_relaxed) - sha_before);
            result.pushKV("sha_subsidy_sats", GetBlockSubsidy(candidate_height, chainman.GetConsensus()));
            result.pushKV("sha_coinbase_sats", mined->vtx[0]->GetValueOut());
            result.pushKV("sha_miner_payout_sats", mined->vtx[0]->vout[0].nValue);
            result.pushKV("rx_miner_payout_sats", rx_payout_sats);
            result.pushKV("transactions_prevalidated", static_cast<int64_t>(body.size()));
            result.pushKV("rx_sha_parent", proof.sha_parent.GetHex());
            result.pushKV("rx_transaction_root", proof.transaction_root.GetHex());
            result.pushKV("rx_proof_version", proof.version);
            if (proof.version == 2) result.pushKV("rx_mining_job_id", proof.job_id.GetHex());
            result.pushKV("rx_target_be", HexStr(proof.target_be));
            result.pushKV("rx_nonce", proof.nonce);
            result.pushKV("rx_digest_be", HexStr(digest));
            result.pushKV("rx_hash_attempts", rx_attempts);
            result.pushKV("rx_prepared_hash_attempts", prepared ? prepared->attempts : uint64_t{0});
            result.pushKV("rx_proof_source", prepared ? "prepared" : "inline");
            const uint64_t total_rx_hashes{prepared ? prepared->attempts : rx_attempts};
            result.pushKV("rx_active_hashrate_hps", rx_seconds > 0 ? total_rx_hashes / rx_seconds : 0.);
            result.pushKV("rx_proof_committed_in_sha", true);
            result.pushKV("randomx_blocks_created", 0);
            result.pushKV("randomx_subsidy_sats", 0);
            result.pushKV("consensus_requires_rx_proof", require_rx);
            return result;
        },
    };
}

// V3 finds one SHA header/nonce whose SHA256d AND RandomX digests both pass.
// The RX digest is reproducible by all nodes from the header. No detached RX
// proof, premine, side block, or separate UTXO transition is involved.
static RPCHelpMan dnasameattemptmine()
{
    return RPCHelpMan{
        "dnasameattemptmine",
        "EXPERIMENTAL: mine one regtest SHA issuance block that satisfies SHA256d "
        "and RandomX on the identical 80-byte header/nonce. Requires "
        "-dnarequiresameattempt=1 on a fresh regtest network.\n",
        {
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "SHA coinbase address or descriptor"},
            {"max_tries", RPCArg::Type::NUM, RPCArg::Default{100000}, "Maximum SHA header nonces tested (1-10000000)"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "Accepted SHA block with same-header dual proof", {
            {RPCResult::Type::STR_HEX, "blockhash", "Submitted SHA block hash"},
            {RPCResult::Type::NUM, "height", "SHA issuance chain height"},
            {RPCResult::Type::NUM, "nonce", "Single nonce used by both PoW checks"},
            {RPCResult::Type::NUM, "sha_attempts", "SHA256d header attempts"},
            {RPCResult::Type::NUM, "sha_candidates", "SHA hits checked by RandomX"},
            {RPCResult::Type::STR_HEX, "rx_digest_be", "Actual RandomX digest on this SHA header"},
            {RPCResult::Type::STR_HEX, "rx_target_be", "Experimental fixed regtest RandomX target"},
            {RPCResult::Type::NUM, "sha_subsidy_sats", "Regular SHA subsidy (before fees)"},
            {RPCResult::Type::NUM, "coinbase_sats", "Coinbase reward including fees"},
            {RPCResult::Type::NUM, "randomx_blocks_created", "Zero: one SHA chain"},
        }},
        RPCExamples{HelpExampleCli("dnasameattemptmine", "\"raw(51)\" 100000")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST ||
                !gArgs.GetBoolArg("-dnarequiresameattempt", false)) {
                throw JSONRPCError(RPC_INVALID_REQUEST,
                    "dnasameattemptmine requires -regtest -dnarequiresameattempt=1");
            }
            std::unique_lock coordinator_lock{g_dna_regtest_mining_mutex, std::try_to_lock};
            if (!coordinator_lock.owns_lock()) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "DNA regtest mining coordinator is busy");
            }
            const uint64_t budget{request.params[1].isNull() ? 100000 : request.params[1].getInt<uint64_t>()};
            if (budget == 0 || budget > 10000000) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "max_tries must be 1..10000000");
            }

            CScript payout;
            std::string error;
            const std::string output{request.params[0].get_str()};
            if (!getScriptFromDescriptor(output, payout, error)) {
                const auto destination{DecodeDestination(output)};
                if (!IsValidDestination(destination)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA coinbase address or descriptor");
                }
                payout = GetScriptForDestination(destination);
            }

            Mining& miner{EnsureMining(node)};
            auto block_template{miner.createNewBlock({.use_mempool = true,
                .defer_template_validation = true, .coinbase_output_script = payout})};
            CHECK_NONFATAL(block_template);
            CBlock block{block_template->getBlock()};
            block.hashMerkleRoot = BlockMerkleRoot(block);
            int height{0};
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip || tip->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed during block assembly");
                }
                height = tip->nHeight + 1;
            }

            const auto target{dna::RXSameAttemptRegtestTarget()};
            dna::RXSameAttemptVerifier verifier{block.hashPrevBlock};
            if (!target || !verifier.Ready()) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot initialize V3 RandomX verifier");
            }

            uint64_t attempts{0};
            uint64_t sha_candidates{0};
            bool found{false};
            dna::RXTarget digest{};
            CBlockHeader header{block.GetBlockHeader()};
            const uint64_t first_nonce{header.nNonce};
            const uint64_t nonce_count{std::min(budget,
                uint64_t{std::numeric_limits<uint32_t>::max()} - first_nonce + 1)};
            const auto started{std::chrono::steady_clock::now()};
            for (uint64_t offset = 0; offset < nonce_count && !chainman.m_interrupt; ++offset) {
                header.nNonce = static_cast<uint32_t>(first_nonce + offset);
                ++attempts;
                if (!CheckProofOfWork(header.GetHash(), header.nBits, chainman.GetConsensus())) continue;
                ++sha_candidates;
                if (!verifier.Calculate(header, digest)) break;
                if (dna::CheckRXDigestTarget(digest, *target, *target)) {
                    found = true;
                    block.nNonce = header.nNonce;
                    break;
                }
            }
            const auto elapsed{std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count()};
            g_native2_cpu_mining.total_hashes.fetch_add(attempts, std::memory_order_relaxed);
            g_native2_cpu_mining.hashing_nanoseconds.fetch_add(
                static_cast<uint64_t>(elapsed), std::memory_order_relaxed);
            if (!found) {
                throw JSONRPCError(RPC_VERIFY_REJECTED,
                    strprintf("Dual-PoW nonce budget exhausted: %u SHA tries, %u RandomX checks",
                              attempts, sha_candidates));
            }
            {
                LOCK(cs_main);
                if (!chainman.ActiveChain().Tip() ||
                    chainman.ActiveChain().Tip()->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed before dual-PoW submission");
                }
                const auto state{TestBlockValidity(chainman.ActiveChainstate(), block,
                    /*check_pow=*/true, /*check_merkle_root=*/true)};
                if (!state.IsValid()) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED,
                                       strprintf("Dual-PoW block invalid: %s", state.ToString()));
                }
            }
            auto accepted{std::make_shared<const CBlock>(std::move(block))};
            if (!chainman.ProcessNewBlock(accepted, /*force_processing=*/true,
                                          /*min_pow_checked=*/true, nullptr)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "Dual-PoW block rejected by ProcessNewBlock");
            }
            {
                LOCK(cs_main);
                if (!chainman.ActiveChain().Tip() ||
                    chainman.ActiveChain().Tip()->GetBlockHash() != accepted->GetHash()) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "Dual-PoW block did not become active tip");
                }
            }
            g_native2_cpu_mining.blocks_submitted.fetch_add(1, std::memory_order_relaxed);
            UniValue result(UniValue::VOBJ);
            result.pushKV("blockhash", accepted->GetHash().GetHex());
            result.pushKV("height", height);
            result.pushKV("nonce", accepted->nNonce);
            result.pushKV("sha_attempts", attempts);
            result.pushKV("sha_candidates", sha_candidates);
            result.pushKV("rx_digest_be", HexStr(digest));
            result.pushKV("rx_target_be", HexStr(*target));
            result.pushKV("sha_subsidy_sats", GetBlockSubsidy(height, chainman.GetConsensus()));
            result.pushKV("coinbase_sats", accepted->vtx[0]->GetValueOut());
            result.pushKV("randomx_blocks_created", 0);
            return result;
        },
    };
}

// V4 mining coordinator. A completed RandomX ticket grants a
// finite set of SHA header trials for precisely one immutable block template.
// The same ticket cannot authorize rolling version, extranonce, transactions,
// payouts or the nTime bucket; the SHA nonce and 16 timestamps are free.
static RPCHelpMan dnacapacitymine()
{
    return RPCHelpMan{
        "dnacapacitymine",
        "BTCN2 V4 mining: solve a RandomX capacity ticket, then "
        "SHA256d within its bounded header space. An exhausted trial budget returns "
        "status=budget_exhausted so a worker can continue with fresh ticket nonces. "
        "Available on networks whose consensus rules require capacity tickets.\n",
        {
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "SHA coinbase address or descriptor"},
            {"max_rx_tries", RPCArg::Type::NUM, RPCArg::Default{1000}, "RandomX ticket nonces to test (1..100000)"},
            {"max_sha_tries", RPCArg::Type::NUM, RPCArg::Default{1000000}, "Total SHA header trials (1..10000000)"},
            {"start_rx_nonce", RPCArg::Type::NUM, RPCArg::Default{0}, "First RandomX ticket nonce in this search window (0..INT64_MAX)"},
            {"work_only", RPCArg::Type::BOOL, RPCArg::Default{false}, "Return a ticketed block candidate for an external SHA miner"},
            {"rx_threads", RPCArg::Type::NUM, RPCArg::Default{1}, "Mining-only RandomX threads (1..32; parallel work_only batches max 32 tries)"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "Accepted SHA block with verified capacity ticket", {
            {RPCResult::Type::STR, "status", "block_mined or budget_exhausted"},
            {RPCResult::Type::STR_HEX, "blockhash", /*optional=*/true, "Accepted block hash when mined"},
            {RPCResult::Type::NUM, "height", "Candidate SHA chain height"},
            {RPCResult::Type::NUM, "nonce", /*optional=*/true, "SHA nonce when mined"},
            {RPCResult::Type::NUM, "sha_attempts", "Actually tested SHA headers"},
            {RPCResult::Type::NUM, "rx_attempts", "Actually tested RandomX ticket candidates"},
            {RPCResult::Type::NUM, "rx_tickets_found", "Successful tickets generated"},
            {RPCResult::Type::NUM, "ticket_nonce", /*optional=*/true, "RandomX ticket nonce when a ticket is found"},
            {RPCResult::Type::NUM, "sha_capacity_per_ticket", "Maximum distinct SHA headers granted by one ticket"},
            {RPCResult::Type::NUM, "ticket_version", /*optional=*/true, "Ticket format; 2/3 are laboratory regtest only"},
            {RPCResult::Type::NUM, "sha_subsidy_sats", /*optional=*/true, "SHA issuance subsidy before fees when mined"},
            {RPCResult::Type::NUM, "next_rx_nonce", "First untried RX nonce for the next RPC call"},
            {RPCResult::Type::STR_HEX, "block_hex", /*optional=*/true, "Serialized ticketed block candidate when work_only=true"},
            {RPCResult::Type::STR_HEX, "coinbase_hex", /*optional=*/true, "Coinbase without witness for the Stratum merkle calculation"},
            {RPCResult::Type::ARR, "txids", /*optional=*/true, "Transaction IDs in block order", {{RPCResult::Type::STR_HEX, "txid", "Transaction ID"}}},
            {RPCResult::Type::STR_HEX, "work_job_id", /*optional=*/true, "RandomX job commitment"},
            {RPCResult::Type::NUM, "randomx_blocks_created", "Always zero"},
        }},
        RPCExamples{HelpExampleCli("dnacapacitymine", "\"raw(51)\" 1000 1000000")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (!chainman.GetConsensus().enforce_dna_capacity_ticket) {
                throw JSONRPCError(RPC_INVALID_REQUEST,
                    "dnacapacitymine requires V4 capacity-ticket consensus");
            }
            std::unique_lock coordinator_lock{g_dna_regtest_mining_mutex, std::try_to_lock};
            if (!coordinator_lock.owns_lock()) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "DNA regtest mining coordinator is busy");
            }
            const uint64_t rx_budget{request.params[1].isNull() ? 1000 : request.params[1].getInt<uint64_t>()};
            const uint64_t sha_budget{request.params[2].isNull() ? 1000000 : request.params[2].getInt<uint64_t>()};
            const int64_t rx_start{request.params[3].isNull() ? 0 : request.params[3].getInt<int64_t>()};
            const bool work_only{request.params[4].isNull() ? false : request.params[4].get_bool()};
            const int rx_threads{request.params[5].isNull() ? 1 : request.params[5].getInt<int>()};
            if (rx_threads < 1 || rx_threads > 32 || (rx_threads > 1 && (!work_only || rx_budget > 32))) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Parallel RX requires work_only and 1..32 tries/threads");
            }
            if (rx_budget == 0 || rx_budget > 100000 || sha_budget == 0 || sha_budget > 10000000) {
                throw JSONRPCError(RPC_INVALID_PARAMETER,
                                   "max_rx_tries must be 1..100000 and max_sha_tries must be 1..10000000");
            }
            if (rx_start < 0 || static_cast<uint64_t>(rx_start) >
                                    static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) - rx_budget) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "start_rx_nonce plus max_rx_tries exceeds INT64_MAX");
            }
            CScript payout;
            std::string error;
            const std::string output{request.params[0].get_str()};
            if (!getScriptFromDescriptor(output, payout, error)) {
                const auto destination{DecodeDestination(output)};
                if (!IsValidDestination(destination)) {
                    throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA coinbase address or descriptor");
                }
                payout = GetScriptForDestination(destination);
            }

            Mining& miner{EnsureMining(node)};
            auto block_template{miner.createNewBlock({.use_mempool = true,
                .defer_template_validation = true, .coinbase_output_script = payout})};
            CHECK_NONFATAL(block_template);
            CBlock block{block_template->getBlock()};
            int height{0};
            {
                LOCK(cs_main);
                const CBlockIndex* tip{chainman.ActiveChain().Tip()};
                if (!tip || tip->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed during block assembly");
                }
                height = tip->nHeight + 1;
            }
            const uint8_t ticket_version{static_cast<uint8_t>((chainman.GetConsensus().allow_dna_capacity_v2_lab || chainman.GetConsensus().CapacityV3Active(height)) ? 3 : 1)};
            const UniValue sha_capacity{UniValue::VNUM, ticket_version == 1 ?
                std::to_string(dna::CAPACITY_SHA_HEADERS_PER_TICKET) : std::string{"295147905179352825856"}};
            if (ticket_version == 3) {
                if (!work_only) throw JSONRPCError(RPC_INVALID_PARAMETER, "ASIC ticket V3 requires work_only=true");
                CMutableTransaction coinbase{*block.vtx[0]};
                coinbase.vin[0].scriptSig << std::vector<unsigned char>(10, 0);
                block.vtx[0] = MakeTransactionRef(std::move(coinbase));
            }
            const auto job{dna::RXCapacityJobId(block, ticket_version)};
            const auto target{dna::RXCapacityRegtestTarget()};
            dna::RXCapacityVerifier verifier{block.hashPrevBlock};
            if (!job || !target || !verifier.Ready()) {
                throw JSONRPCError(RPC_INTERNAL_ERROR, "Cannot initialize V4 RandomX capacity job");
            }
            const uint32_t time_start{block.nTime};
            const uint32_t time_base{time_start & ~(dna::CAPACITY_TIME_SLOTS - 1)};
            const auto started{std::chrono::steady_clock::now()};
            uint64_t rx_attempts{0};
            uint64_t sha_attempts{0};
            uint64_t tickets_found{0};
            uint64_t winning_ticket{0};
            dna::RXTarget digest{};
            bool found{false};

            std::optional<uint64_t> parallel_ticket;
            if (rx_threads > 1 && !chainman.m_interrupt) {
                parallel_ticket = verifier.SearchMiningBatch(*job, static_cast<uint64_t>(rx_start), rx_budget, static_cast<unsigned>(rx_threads), *target);
                rx_attempts = rx_budget;
            }
            for (uint64_t rx_nonce{rx_threads > 1 ? parallel_ticket.value_or(static_cast<uint64_t>(rx_start) + rx_budget) : static_cast<uint64_t>(rx_start)};
                 rx_nonce < static_cast<uint64_t>(rx_start) + rx_budget &&
                 sha_attempts < sha_budget && !chainman.m_interrupt; ++rx_nonce) {
                if (rx_threads == 1) {
                    ++rx_attempts;
                    if (!verifier.Calculate(*job, rx_nonce, digest)) break;
                    if (!dna::CheckRXDigestTarget(digest, *target, *target)) continue;
                }
                ++tickets_found;

                CMutableTransaction coinbase{*block.vtx[0]};
                coinbase.vout.emplace_back(0, dna::BuildRXCapacityTicketScript({rx_nonce, ticket_version, time_start}));
                block.vtx[0] = MakeTransactionRef(std::move(coinbase));
                block.hashMerkleRoot = BlockMerkleRoot(block);
                if (dna::RXCapacityJobId(block, ticket_version) != job) {
                    throw JSONRPCError(RPC_INTERNAL_ERROR, "V4 ticket changed the template commitment");
                }

                if (work_only) {
                    {
                        LOCK(cs_main);
                        if (!chainman.ActiveChain().Tip() ||
                            chainman.ActiveChain().Tip()->GetBlockHash() != block.hashPrevBlock) {
                            throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed before V4 work export");
                        }
                    }
                    DataStream block_ser;
                    block_ser << TX_WITH_WITNESS(block);
                    DataStream coinbase_ser;
                    coinbase_ser << TX_NO_WITNESS(*block.vtx[0]);
                    UniValue txids(UniValue::VARR);
                    for (const auto& tx : block.vtx) txids.push_back(tx->GetHash().GetHex());
                    UniValue result(UniValue::VOBJ);
                    result.pushKV("status", "work_ready");
                    result.pushKV("height", height);
                    result.pushKV("rx_attempts", rx_attempts);
                    result.pushKV("rx_tickets_found", tickets_found);
                    result.pushKV("sha_attempts", uint64_t{0});
                    result.pushKV("sha_capacity_per_ticket", sha_capacity);
                    result.pushKV("ticket_version", ticket_version);
                    result.pushKV("next_rx_nonce", static_cast<uint64_t>(rx_start) + rx_attempts);
                    result.pushKV("ticket_nonce", rx_nonce);
                    result.pushKV("work_job_id", job->GetHex());
                    result.pushKV("block_hex", HexStr(block_ser));
                    result.pushKV("coinbase_hex", HexStr(coinbase_ser));
                    result.pushKV("txids", std::move(txids));
                    result.pushKV("randomx_blocks_created", uint64_t{0});
                    return result;
                }

                CBlockHeader header{block.GetBlockHeader()};
                for (uint32_t slot{time_start - time_base}; slot < dna::CAPACITY_TIME_SLOTS &&
                            sha_attempts < sha_budget && !chainman.m_interrupt && !found; ++slot) {
                    header.nTime = time_base + slot;
                    for (uint64_t nonce{0}; nonce <= std::numeric_limits<uint32_t>::max() &&
                                sha_attempts < sha_budget && !chainman.m_interrupt; ++nonce) {
                        header.nNonce = static_cast<uint32_t>(nonce);
                        ++sha_attempts;
                        if (CheckProofOfWork(header.GetHash(), header.nBits, chainman.GetConsensus())) {
                            found = true;
                            block.nTime = header.nTime;
                            block.nNonce = header.nNonce;
                            winning_ticket = rx_nonce;
                            break;
                        }
                    }
                }
                if (found) break;

                // The next ticket changes the SHA merkle root and grants a
                // fresh, independently paid-for finite nonce/time domain.
                CMutableTransaction without_ticket{*block.vtx[0]};
                without_ticket.vout.pop_back();
                block.vtx[0] = MakeTransactionRef(std::move(without_ticket));
            }
            const auto elapsed{std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count()};
            g_native2_cpu_mining.total_hashes.fetch_add(sha_attempts, std::memory_order_relaxed);
            g_native2_cpu_mining.hashing_nanoseconds.fetch_add(
                static_cast<uint64_t>(elapsed), std::memory_order_relaxed);
            if (!found) {
                UniValue result(UniValue::VOBJ);
                result.pushKV("status", "budget_exhausted");
                result.pushKV("height", height);
                result.pushKV("sha_attempts", sha_attempts);
                result.pushKV("rx_attempts", rx_attempts);
                result.pushKV("rx_tickets_found", tickets_found);
                result.pushKV("next_rx_nonce", static_cast<uint64_t>(rx_start) + rx_attempts);
                result.pushKV("sha_capacity_per_ticket", sha_capacity);
                result.pushKV("ticket_version", ticket_version);
                result.pushKV("randomx_blocks_created", 0);
                return result;
            }
            {
                LOCK(cs_main);
                if (!chainman.ActiveChain().Tip() ||
                    chainman.ActiveChain().Tip()->GetBlockHash() != block.hashPrevBlock) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA tip changed before V4 submission");
                }
                const auto state{TestBlockValidity(chainman.ActiveChainstate(), block,
                    /*check_pow=*/true, /*check_merkle_root=*/true)};
                if (!state.IsValid()) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED,
                                       strprintf("V4 capacity block invalid: %s", state.ToString()));
                }
            }
            auto accepted{std::make_shared<const CBlock>(std::move(block))};
            if (!chainman.ProcessNewBlock(accepted, /*force_processing=*/true,
                                          /*min_pow_checked=*/true, nullptr)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "V4 capacity block rejected by ProcessNewBlock");
            }
            {
                LOCK(cs_main);
                if (!chainman.ActiveChain().Tip() ||
                    chainman.ActiveChain().Tip()->GetBlockHash() != accepted->GetHash()) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "V4 capacity block did not become active tip");
                }
            }
            g_native2_cpu_mining.blocks_submitted.fetch_add(1, std::memory_order_relaxed);
            UniValue result(UniValue::VOBJ);
            result.pushKV("status", "block_mined");
            result.pushKV("blockhash", accepted->GetHash().GetHex());
            result.pushKV("height", height);
            result.pushKV("nonce", accepted->nNonce);
            result.pushKV("sha_attempts", sha_attempts);
            result.pushKV("rx_attempts", rx_attempts);
            result.pushKV("rx_tickets_found", tickets_found);
            result.pushKV("ticket_nonce", winning_ticket);
            result.pushKV("next_rx_nonce", static_cast<uint64_t>(rx_start) + rx_attempts);
            result.pushKV("rx_digest_be", HexStr(digest));
            result.pushKV("rx_target_be", HexStr(*target));
            result.pushKV("sha_capacity_per_ticket", sha_capacity);
            result.pushKV("ticket_version", ticket_version);
            result.pushKV("sha_subsidy_sats", GetBlockSubsidy(height, chainman.GetConsensus()));
            result.pushKV("coinbase_sats", accepted->vtx[0]->GetValueOut());
            result.pushKV("randomx_blocks_created", 0);
            return result;
        },
    };
}

static RPCHelpMan dnasettlementpreview()
{
    return RPCHelpMan{
        "dnasettlementpreview",
        "EXPERIMENTAL regtest-only: verify one explicitly selected sequence-zero RX proof "
        "against the CURRENT SHA tip and preview the resulting SHA/RX UTXO delta. "
        "The candidate SHA block is unmined and its coinbase commits to the selected RX prefix. "
        "No CoinsDB/journal writes, consensus "
        "checkpoint, fee payout or fork choice occurs. Competing proofs can each be "
        "previewed independently; neither is selected for settlement.\n",
        {
            {"rx_id", RPCArg::Type::STR_HEX, RPCArg::Optional::NO, "64-character RX proof ID in the isolated regtest data directory"},
            {"output", RPCArg::Type::STR, RPCArg::Optional::NO, "Unmined SHA candidate coinbase address or descriptor"},
            {"rx_reference_hps", RPCArg::Type::NUM, RPCArg::Default{1}, "Expected experimental RX difficulty-one reference H/s"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "Read-only settlement preview", std::vector<RPCResult>{}},
        RPCExamples{HelpExampleCli("dnasettlementpreview", "\"RX_PROOF_ID\" \"raw(51)\"")},
        [&](const RPCHelpMan&, const JSONRPCRequest& request) -> UniValue {
            NodeContext& node{EnsureAnyNodeContext(request.context)};
            ChainstateManager& chainman{EnsureChainman(node)};
            if (chainman.GetParams().GetChainType() != ChainType::REGTEST) {
                throw JSONRPCError(RPC_INVALID_REQUEST, "DNA settlement preview is regtest only");
            }
            std::lock_guard lock{g_dna_regtest_mining_mutex};
            const std::string id{request.params[0].get_str()};
            if (id.size() != 64 || !IsHex(id)) {
                throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid RX proof ID");
            }
            const uint64_t reference_hps{request.params.size() > 2 && !request.params[2].isNull()
                ? request.params[2].getInt<uint64_t>() : 1};
            const auto target{dna::RXDifficultyOneTarget(reference_hps)};
            if (!target) throw JSONRPCError(RPC_INVALID_PARAMETER, "Invalid RX reference H/s");

            CScript script;
            std::string error;
            const std::string output{request.params[1].get_str()};
            if (!getScriptFromDescriptor(output, script, error)) {
                const auto address{DecodeDestination(output)};
                if (!IsValidDestination(address)) throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid SHA output");
                script = GetScriptForDestination(address);
            }

            // Read only the requested immutable record; enforce the same disk
            // size and transaction count bounds as the proof inventory RPC.
            const fs::path file{DNARegtestProofDirectory() / fs::u8path(id + ".rx")};
            std::error_code ec;
            if (!std::filesystem::is_regular_file(file, ec) || ec ||
                std::filesystem::file_size(file, ec) > MAX_DNA_REGTEST_PROOF_FILE_BYTES || ec) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX record missing or oversized");
            }
            std::ifstream in{file, std::ios::binary};
            std::string line;
            if (!std::getline(in, line) || line.size() != dna::RX_HEADER_V1_SIZE * 2) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid RX header record");
            }
            const auto encoded{TryParseHex(line)};
            const auto header{encoded ? dna::DecodeRXHeader(
                std::span<const uint8_t>{reinterpret_cast<const uint8_t*>(encoded->data()), encoded->size()})
                : std::nullopt};
            if (!header || dna::RXBlockId(*header).GetHex() != id ||
                header->sequence != 0 || !header->prev_rx.IsNull()) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX header ID/sequence mismatch (only sequence zero supported)");
            }
            std::vector<CTransactionRef> body;
            while (std::getline(in, line)) {
                if (body.size() == 20 || line.size() > 4'000'000) {
                    throw JSONRPCError(RPC_VERIFY_REJECTED, "RX body exceeds regtest limits");
                }
                CMutableTransaction tx;
                if (!DecodeHexTx(tx, line)) throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid RX transaction record");
                body.push_back(MakeTransactionRef(std::move(tx)));
            }
            if (in.bad()) throw JSONRPCError(RPC_VERIFY_REJECTED, "Failed to read RX record");
            if (!dna::CheckRXBodyCommitment(*header, body)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX body commitment mismatch");
            }

            const std::vector<dna::RXHeader> headers{*header};
            const std::vector<std::vector<CTransactionRef>> bodies{body};
            Mining& miner{EnsureMining(node)};
            LOCK(cs_main);
            CBlockIndex* tip{chainman.ActiveChain().Tip()};
            if (!tip || header->sha_anchor != tip->GetBlockHash()) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX anchor is not the current SHA tip");
            }
            auto candidate{miner.createNewBlock({.use_mempool = false, .coinbase_output_script = script})};
            CHECK_NONFATAL(candidate);
            // Modify only a local copy of the template. The original block
            // template is never submitted to ProcessNewBlock.
            CBlock sha_candidate{candidate->getBlock()};
            const auto prefix{dna::BuildRXPrefixCommitment(header->sha_anchor, headers)};
            if (!prefix || sha_candidate.vtx.empty() || !sha_candidate.vtx[0] ||
                !sha_candidate.vtx[0]->IsCoinBase()) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "Invalid RX prefix or SHA candidate coinbase");
            }
            const CScript checkpoint_script{dna::BuildSHACheckpointScriptPrototype(*prefix)};
            CMutableTransaction checkpoint_coinbase{*sha_candidate.vtx[0]};
            checkpoint_coinbase.vout.emplace_back(0, checkpoint_script);
            sha_candidate.vtx[0] = MakeTransactionRef(std::move(checkpoint_coinbase));
            sha_candidate.hashMerkleRoot = BlockMerkleRoot(sha_candidate);
            if (!dna::CheckSHACheckpointMerklePrototype(sha_candidate, *prefix) ||
                !dna::CheckSHAWitnessCommitmentPrototype(sha_candidate, /*segwit_active=*/true)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "SHA coinbase checkpoint or witness commitment mismatch");
            }
            dna::RXLightVerifier verifier{header->sha_anchor};
            if (!verifier.VerifyPrefixWithBodies(headers, bodies, sha_candidate.vtx, *target)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX proof, target, or body verification failed");
            }
            CBlockIndex candidate_index{sha_candidate};
            candidate_index.pprev = tip;
            candidate_index.nHeight = tip->nHeight + 1;
            const dna::RXContextualValidation validation{
                candidate_index, MANDATORY_SCRIPT_VERIFY_FLAGS,
                LOCKTIME_VERIFY_SEQUENCE, /*max_rx_blocks=*/1,
                /*max_combined_tx_weight=*/4'000'000};
            auto& sha_parent_coins{chainman.ActiveChainstate().CoinsTip()};
            const auto transition{dna::BuildRXUTXOTransitionPrototype(
                header->sha_anchor, headers, bodies, sha_candidate.vtx,
                sha_parent_coins, candidate_index.nHeight,
                chainman.GetConsensus(), validation)};
            if (!transition) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "RX/SHA candidate failed contextual UTXO settlement preview");
            }

            // Exercise forward/undo on a disposable child of the live SHA
            // snapshot. Never Flush() it or change the actual SHA chainstate.
            CCoinsViewCache scratch{&sha_parent_coins};
            const uint256 proposed_sha_hash{sha_candidate.GetHash()};
            if (!dna::ReplayRXUTXOTransitionInCachePrototype(
                    scratch, *transition, header->sha_anchor, proposed_sha_hash, /*undo=*/false) ||
                !dna::ReplayRXUTXOTransitionInCachePrototype(
                    scratch, *transition, proposed_sha_hash, header->sha_anchor, /*undo=*/true)) {
                throw JSONRPCError(RPC_VERIFY_REJECTED, "Disposable UTXO forward/undo failed");
            }
            const auto& accounting{transition->accounting};
            UniValue result(UniValue::VOBJ);
            result.pushKV("rx_id", id);
            result.pushKV("sha_parent", header->sha_anchor.GetHex());
            result.pushKV("sha_candidate_unmined", proposed_sha_hash.GetHex());
            result.pushKV("sha_candidate_height", candidate_index.nHeight);
            result.pushKV("sha_checkpoint_script_hex", HexStr(checkpoint_script));
            result.pushKV("sha_checkpoint_rx_prefix_digest", dna::RXPrefixDigest(*prefix).GetHex());
            result.pushKV("sha_checkpoint_merkle_root", sha_candidate.hashMerkleRoot.GetHex());
            result.pushKV("sha_checkpoint_merkle_valid", true);
            result.pushKV("sha_checkpoint_witness_valid", true);
            result.pushKV("rx_transactions", static_cast<int64_t>(accounting.rx_transactions));
            result.pushKV("sha_transactions_excluding_coinbase", static_cast<int64_t>(accounting.sha_transactions));
            result.pushKV("rx_subsidy_sats", 0);
            result.pushKV("rx_fees_sats", accounting.rx_fees);
            result.pushKV("sha_fees_sats", accounting.sha_fees);
            result.pushKV("sha_coinbase_claim_sats", accounting.coinbase_claim);
            result.pushKV("utxo_delta_entries", static_cast<int64_t>(transition->changes.size()));
            result.pushKV("scratch_forward_undo_ok", true);
            result.pushKV("rx_credited_to_chainstate", false);
            result.pushKV("canonical_settlement", false);
            result.pushKV("selection", "explicit_single_proof_preview_only");
            return result;
        },
    };
}
} // namespace
#endif // ENABLE_DNA_RANDOMX

void RegisterMiningRPCCommands(CRPCTable& t)
{
    static const CRPCCommand commands[]{
        {"mining", &getnetworkhashps},
        {"mining", &getcpuminingstats},
#ifdef ENABLE_DNA_RANDOMX
        {"mining", &dnarxprepare},
        {"mining", &dnarxcancelprepare},
        {"mining", &dnarxproofstatus},
        {"mining", &dnashaattestmine},
        {"mining", &dnasameattemptmine},
        {"mining", &dnacapacitymine},
        {"mining", &dnamineregtest},
        {"mining", &dnaregtestproofs},
        {"mining", &dnasettlementpreview},
#endif
        {"mining", &getmininginfo},
        {"mining", &prioritisetransaction},
        {"mining", &getprioritisedtransactions},
        {"mining", &getblocktemplate},
        {"mining", &submitblock},
        {"mining", &submitheader},

        {"hidden", &generatetoaddress},
        {"hidden", &generatetodescriptor},
        {"hidden", &generateblock},
        {"hidden", &generate},
    };
    for (const auto& c : commands) {
        t.appendCommand(c.name, &c);
    }
}
