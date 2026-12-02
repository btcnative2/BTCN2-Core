// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_JOURNAL_H
#define BITCOIN_DNA_RX_JOURNAL_H

#include <dna/rx_utxo.h>
#include <util/fs.h>

#include <optional>

namespace dna {

/** Research-only, single-checkpoint disk journal. No chainstate integration.
 * Its digest detects accidental corruption, but does not authenticate SHA/RX
 * consensus or protect a journal from an attacker who can rewrite the file.
 */
struct RXUTXOJournal {
    uint256 sha_parent;
    uint256 sha_settlement;
    RXUTXOTransition transition;
};

/** Stable content digest of the canonical on-disk journal payload. */
std::optional<uint256> RXUTXOJournalDigestPrototype(const RXUTXOJournal& record);

/** Atomically stage a bounded journal in path + ".tmp", commit and rename.
 * The caller must choose a private, unused path in an isolated test directory.
 * Existing journals or leftover temporary files are never overwritten.
 * No cross-file, chainstate or wallet atomicity is claimed.
 */
bool WriteRXUTXOJournalPrototype(const fs::path& path, const RXUTXOTransition& transition,
                                  const uint256& sha_parent, const uint256& sha_settlement);

/** Read a complete, checksum-valid, versioned record with explicit SHA anchors.
 * A valid checksum alone never proves that the recorded block is canonical.
 */
std::optional<RXUTXOJournal> ReadRXUTXOJournalPrototype(
    const fs::path& path, const uint256& expected_sha_parent,
    const uint256& expected_sha_settlement);

/** Recover into a disposable cache from a validated SHA-parent snapshot.
 * If the delta is already present, verify it by undo-preflight on a child
 * cache, leaving scratch unchanged. A stale or inconsistent cache is rejected.
 * Never call with the node's live chainstate.
 */
bool RecoverRXUTXOJournalInCachePrototype(
    CCoinsViewCache& scratch, const fs::path& path,
    const uint256& expected_sha_parent, const uint256& expected_sha_settlement);

} // namespace dna

#endif // BITCOIN_DNA_RX_JOURNAL_H
