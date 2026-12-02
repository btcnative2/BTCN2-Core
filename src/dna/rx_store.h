// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_STORE_H
#define BITCOIN_DNA_RX_STORE_H

#include <dna/rx_journal.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace dna {

/** Deliberate crash boundaries for isolated persistence tests. */
enum class RXStoreFault {
    NONE,
    AFTER_JOURNALS,
    AFTER_MANIFEST_SYNC,
    AFTER_MANIFEST_PUBLISH,
};

struct RXStoreState {
    uint64_t generation{0};
    uint256 base_sha;
    uint256 sha_tip;
    std::vector<RXUTXOJournal> active;
    CAmount rx_fees_total{0};
    CAmount sha_fees_total{0};
    CAmount coinbase_claim_total{0};
};

/** Recover an immutable SHA/RX checkpoint path from a single versioned manifest.
 * scratch must be a disposable coins cache over a trusted, unchanged base SHA
 * snapshot. On an invalid manifest, missing journal or inconsistent UTXO delta,
 * scratch is unchanged and nullopt is returned. No mainnet chainstate access.
 * A missing manifest represents generation zero; a corrupt one NEVER does.
 */
std::optional<RXStoreState> ReadRXStorePrototype(
    const fs::path& directory, CCoinsViewCache& scratch, const uint256& base_sha);

/** Single-writer, optimistic-generation publication of an entire active path.
 * Each new SHA settlement contains its deterministic RX prefix accounting.
 * desired is the complete path from base_sha and may replace an old suffix
 * (undo/reorg); historical journals are kept for recovery. Validates the
 * proposed path against a disposable trusted base before writing anything.
 * Failpoints mimic interruption: AFTER_MANIFEST_PUBLISH may return false even
 * though the new generation is live; callers must re-read the manifest.
 * This provides a single manifest publication point for the isolated store;
 * it is NOT atomic with Bitcoin's blocks/index/chainstate/wallet databases.
 * Caller must authenticate fork-choice and serialize writers externally.
 */
bool CommitRXStorePrototype(
    const fs::path& directory, CCoinsViewCache& trusted_base,
    const uint256& base_sha, std::span<const RXUTXOJournal> desired,
    uint64_t expected_generation, RXStoreFault fault = RXStoreFault::NONE);

} // namespace dna

#endif // BITCOIN_DNA_RX_STORE_H
