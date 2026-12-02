// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_randomx.h>

#include <util/translation.h>

#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string_view>

const TranslateFn G_TRANSLATION_FUN{nullptr};

namespace {

bool ParsePositive(std::string_view text, uint64_t& out)
{
    if (text.empty()) return false;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc{} && end == text.data() + text.size() && out > 0;
}

} // namespace

int main(int argc, char* argv[])
{
    uint64_t reference_hashrate{1};
    uint64_t max_hashes{1000};
    if (argc != 1 && argc != 3) {
        std::cerr << "Usage: dna-rx-prototype [reference_H_per_s max_hash_attempts]\n";
        return 2;
    }
    if (argc == 3 && (!ParsePositive(argv[1], reference_hashrate) ||
                      !ParsePositive(argv[2], max_hashes))) {
        std::cerr << "Both arguments must be positive integers.\n";
        return 2;
    }
    const auto target = dna::RXDifficultyOneTarget(reference_hashrate);
    if (!target) {
        std::cerr << "RX difficulty-one reference hashrate overflows.\n";
        return 2;
    }

    // Deterministic synthetic anchor; never connects to a wallet or network.
    const uint256 anchor{1};
    dna::RXLightVerifier verifier{anchor};
    if (!verifier.Ready()) {
        std::cerr << "Cannot allocate the RandomX verification VM/cache.\n";
        return 1;
    }

    dna::RXHeader candidate;
    candidate.sha_anchor = anchor;
    candidate.seed_id = dna::RXPrototypeSeed(anchor);
    candidate.tx_merkle_root = uint256{2}; // Synthetic transaction commitment.
    candidate.time = 1795000000;
    candidate.target_be = *target;

    std::cout << "BTCN2 experimental RandomX proof search (no coins, no chainstate)\n";
    const auto start = std::chrono::steady_clock::now();
    dna::RXTarget digest{};
    for (uint64_t count = 0; count < max_hashes; ++count) {
        candidate.nonce = count;
        if (!verifier.Calculate(candidate, digest)) {
            std::cerr << "RandomX proof calculation failed.\n";
            return 1;
        }
        if (dna::CheckRXDigestTarget(digest, candidate.target_be, *target)) {
            if (!verifier.Verify(candidate, *target)) {
                std::cerr << "Mined proof did not pass independent verification.\n";
                return 1;
            }
            const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            const double hps = elapsed > 0 ? (count + 1) / elapsed : 0;
            std::cout << "FOUND seq=0 nonce=" << count << " id=" << dna::RXBlockId(candidate).GetHex()
                      << " hashes=" << (count + 1) << " elapsed_s=" << elapsed
                      << " observed_H_per_s=" << hps << "\n";
            return 0;
        }
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "NO PROOF after " << max_hashes << " hashes, elapsed_s=" << elapsed << "\n";
    return 3;
}
