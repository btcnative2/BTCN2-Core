// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_store.h>

#include <hash.h>
#include <random.h>
#include <streams.h>
#include <util/fs_helpers.h>

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#ifdef WIN32
#include <windows.h>
#endif

namespace dna {
namespace {

constexpr std::array<uint8_t, 8> STORE_MAGIC{'B', 'T', 'C', 'N', '2', 'S', 'T', 'R'};
constexpr uint32_t STORE_VERSION{1};
constexpr uint32_t STORE_MAX_RECORDS{4096};
constexpr size_t STORE_MAX_BYTES{1024 * 1024};
constexpr size_t DIGEST_SIZE{32};
constexpr char MANIFEST_NAME[]{"active.manifest"};

struct JournalRef {
    uint256 parent;
    uint256 settlement;
    uint256 digest;
};

struct Manifest {
    uint64_t generation{0};
    uint256 base;
    uint256 tip;
    std::vector<JournalRef> refs;
};

uint256 Digest(std::span<const std::byte> bytes)
{
    HashWriter writer;
    writer.write(bytes);
    return writer.GetHash();
}

fs::path JournalPath(const fs::path& directory, const JournalRef& ref)
{
    // Content addressing also keeps paths below legacy Windows MAX_PATH on
    // long Codex workspaces. Manifest and journal anchors are checked on read.
    return directory / fs::u8path("rx-" + ref.digest.GetHex() + ".dat");
}

bool CheckAndAccumulate(RXStoreState& state, const RXUTXOJournal& journal)
{
    const auto& a = journal.transition.accounting;
    if (!MoneyRange(a.rx_fees) || !MoneyRange(a.sha_fees) || !MoneyRange(a.coinbase_claim) ||
        a.rx_fees > MAX_MONEY - state.rx_fees_total ||
        a.sha_fees > MAX_MONEY - state.sha_fees_total ||
        a.coinbase_claim > MAX_MONEY - state.coinbase_claim_total) return false;
    state.rx_fees_total += a.rx_fees;
    state.sha_fees_total += a.sha_fees;
    state.coinbase_claim_total += a.coinbase_claim;
    return true;
}

bool CheckRefs(const Manifest& manifest)
{
    if (manifest.base.IsNull() || manifest.generation == 0 ||
        manifest.refs.size() > STORE_MAX_RECORDS) return false;
    uint256 expected{manifest.base};
    std::set<uint256> seen{manifest.base};
    for (const auto& ref : manifest.refs) {
        if (ref.parent != expected || ref.settlement.IsNull() || ref.digest.IsNull() ||
            !seen.insert(ref.settlement).second) return false;
        expected = ref.settlement;
    }
    return manifest.tip == expected;
}

std::optional<Manifest> DecodeManifest(std::span<const std::byte> bytes)
{
    if (bytes.size() < STORE_MAGIC.size() + sizeof(STORE_VERSION) + DIGEST_SIZE ||
        bytes.size() > STORE_MAX_BYTES) return std::nullopt;
    const size_t payload_bytes{bytes.size() - DIGEST_SIZE};
    const uint256 checksum{Digest(bytes.first(payload_bytes))};
    if (!std::equal(checksum.begin(), checksum.end(),
        reinterpret_cast<const uint8_t*>(bytes.data() + payload_bytes))) return std::nullopt;
    try {
        DataStream stream{bytes.first(payload_bytes)};
        std::array<uint8_t, 8> magic{};
        uint32_t version{0}, count{0};
        Manifest result;
        stream >> magic >> version >> result.generation >> result.base >> result.tip >> count;
        if (magic != STORE_MAGIC || version != STORE_VERSION || count > STORE_MAX_RECORDS ||
            static_cast<size_t>(count) > stream.size() / (3 * DIGEST_SIZE)) return std::nullopt;
        result.refs.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            JournalRef ref;
            stream >> ref.parent >> ref.settlement >> ref.digest;
            result.refs.push_back(std::move(ref));
        }
        if (!stream.empty() || !CheckRefs(result)) return std::nullopt;
        return result;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<Manifest> ReadManifest(const fs::path& path)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > STORE_MAX_BYTES || size < DIGEST_SIZE + STORE_MAGIC.size()) return std::nullopt;
    std::vector<std::byte> bytes(static_cast<size_t>(size));
    AutoFile file{fsbridge::fopen(path, "rb")};
    if (file.IsNull()) return std::nullopt;
    bool ok{true};
    try {
        file.read(std::span<std::byte>{bytes.data(), bytes.size()});
    } catch (const std::exception&) {
        ok = false;
    }
    if (file.fclose() != 0 || !ok) return std::nullopt;
    return DecodeManifest(bytes);
}

bool AtomicPublish(const fs::path& from, const fs::path& to)
{
#ifdef WIN32
    // std::filesystem::rename does not replace an existing destination on
    // Windows. MoveFileExW replaces it on the same volume with write-through.
    return MoveFileExW(from.c_str(), to.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return RenameOver(from, to);
#endif
}

bool WriteManifest(const fs::path& directory, const Manifest& manifest, RXStoreFault fault)
{
    if (!CheckRefs(manifest)) return false;
    DataStream stream;
    try {
        stream << STORE_MAGIC << STORE_VERSION << manifest.generation << manifest.base << manifest.tip;
        stream << static_cast<uint32_t>(manifest.refs.size());
        for (const auto& ref : manifest.refs) stream << ref.parent << ref.settlement << ref.digest;
        if (stream.size() > STORE_MAX_BYTES - DIGEST_SIZE) return false;
        stream << Digest(std::span<const std::byte>{stream.data(), stream.size()});
    } catch (const std::exception&) {
        return false;
    }

    const fs::path manifest_path{directory / MANIFEST_NAME};
    const fs::path temp{directory / fs::u8path("active.manifest." + GetRandHash().GetHex() + ".tmp")};
    AutoFile file{fsbridge::fopen(temp, "wb")};
    if (file.IsNull()) return false;
    bool ok{true};
    try {
        file.write(std::span<const std::byte>{stream.data(), stream.size()});
        ok = file.Commit();
    } catch (const std::exception&) {
        ok = false;
    }
    if (file.fclose() != 0) ok = false;
    if (!ok) {
        std::error_code ec;
        fs::remove(temp, ec);
        return false;
    }
    if (fault == RXStoreFault::AFTER_MANIFEST_SYNC) return false; // orphan temp ignored
    if (!AtomicPublish(temp, manifest_path)) return false;
    DirectoryCommit(directory);
    return fault != RXStoreFault::AFTER_MANIFEST_PUBLISH;
}

} // namespace

std::optional<RXStoreState> ReadRXStorePrototype(
    const fs::path& directory, CCoinsViewCache& scratch, const uint256& base_sha)
{
    if (base_sha.IsNull() || scratch.GetBestBlock() != base_sha) return std::nullopt;
    RXStoreState result;
    result.base_sha = base_sha;
    result.sha_tip = base_sha;

    const fs::path path{directory / MANIFEST_NAME};
    std::error_code ec;
    const bool exists{std::filesystem::exists(path, ec)};
    if (ec) return std::nullopt;
    if (!exists) return result;
    const auto manifest = ReadManifest(path);
    if (!manifest || manifest->base != base_sha) return std::nullopt;

    // First validate every persisted delta against a child view. No mutation
    // is made to the caller's disposable view until full recovery succeeds.
    CCoinsViewCache preflight{&scratch};
    uint256 tip{base_sha};
    for (const auto& ref : manifest->refs) {
        const auto record = ReadRXUTXOJournalPrototype(JournalPath(directory, ref), ref.parent, ref.settlement);
        if (!record || RXUTXOJournalDigestPrototype(*record) != ref.digest ||
            !ReplayRXUTXOTransitionInCachePrototype(preflight, record->transition,
                tip, ref.settlement, /*undo=*/false) ||
            !CheckAndAccumulate(result, *record)) return std::nullopt;
        tip = ref.settlement;
        result.active.push_back(*record);
    }
    if (tip != manifest->tip) return std::nullopt;
    for (const auto& record : result.active) {
        if (!ReplayRXUTXOTransitionInCachePrototype(scratch, record.transition,
                record.sha_parent, record.sha_settlement, /*undo=*/false)) return std::nullopt;
    }
    result.generation = manifest->generation;
    result.sha_tip = tip;
    return result;
}

bool CommitRXStorePrototype(
    const fs::path& directory, CCoinsViewCache& trusted_base,
    const uint256& base_sha, std::span<const RXUTXOJournal> desired,
    uint64_t expected_generation, RXStoreFault fault)
{
    if (base_sha.IsNull() || trusted_base.GetBestBlock() != base_sha ||
        desired.size() > STORE_MAX_RECORDS ||
        expected_generation == std::numeric_limits<uint64_t>::max()) return false;

    CCoinsViewCache current_scratch{&trusted_base};
    const auto current = ReadRXStorePrototype(directory, current_scratch, base_sha);
    if (!current || current->generation != expected_generation) return false;

    Manifest next;
    next.base = base_sha;
    next.tip = base_sha;
    next.generation = expected_generation + 1;
    std::set<uint256> seen{base_sha};
    CCoinsViewCache preflight{&trusted_base};
    RXStoreState accounting;
    for (const auto& journal : desired) {
        const auto digest = RXUTXOJournalDigestPrototype(journal);
        if (!digest || journal.sha_parent != next.tip ||
            journal.sha_settlement.IsNull() ||
            !seen.insert(journal.sha_settlement).second ||
            !ReplayRXUTXOTransitionInCachePrototype(preflight, journal.transition,
                journal.sha_parent, journal.sha_settlement, /*undo=*/false) ||
            !CheckAndAccumulate(accounting, journal)) return false;
        next.refs.push_back({journal.sha_parent, journal.sha_settlement, *digest});
        next.tip = journal.sha_settlement;
    }

    // Identical replay is a no-op: neither the generation nor fee totals
    // change. A changed branch must explicitly publish a new generation.
    if (current->active.size() == desired.size()) {
        bool identical{true};
        for (size_t i = 0; i < desired.size(); ++i) {
            const auto old_digest = RXUTXOJournalDigestPrototype(current->active[i]);
            if (!old_digest || *old_digest != next.refs[i].digest) {
                identical = false;
                break;
            }
        }
        if (identical) return true;
    }

    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) return false;
    for (size_t i = 0; i < desired.size(); ++i) {
        const auto& ref = next.refs[i];
        const fs::path path{JournalPath(directory, ref)};
        const bool exists{std::filesystem::exists(path, ec)};
        if (ec) return false;
        if (exists) {
            const auto stored = ReadRXUTXOJournalPrototype(path, ref.parent, ref.settlement);
            if (!stored || RXUTXOJournalDigestPrototype(*stored) != ref.digest) return false;
        } else if (!WriteRXUTXOJournalPrototype(path, desired[i].transition, ref.parent, ref.settlement)) {
            return false;
        }
    }
    if (fault == RXStoreFault::AFTER_JOURNALS) return false;
    return WriteManifest(directory, next, fault);
}

} // namespace dna
