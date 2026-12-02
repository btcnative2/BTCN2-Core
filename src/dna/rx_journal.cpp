// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#include <dna/rx_journal.h>

#include <hash.h>
#include <random.h>
#include <streams.h>
#include <util/fs_helpers.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <limits>
#include <span>
#include <system_error>
#include <vector>

namespace dna {
namespace {

constexpr std::array<uint8_t, 8> JOURNAL_MAGIC{'B', 'T', 'C', 'N', '2', 'D', 'N', 'A'};
constexpr uint32_t JOURNAL_VERSION{1};
constexpr size_t JOURNAL_MAX_BYTES{32 * 1024 * 1024};
constexpr uint32_t JOURNAL_MAX_CHANGES{100'000};
constexpr uint64_t JOURNAL_MAX_TRANSACTIONS{1'000'000};
constexpr size_t CHECKSUM_BYTES{32};

bool ValidCoin(const std::optional<Coin>& coin)
{
    return !coin || (!coin->IsSpent() && MoneyRange(coin->out.nValue) &&
                     !coin->out.scriptPubKey.IsUnspendable());
}

bool SameCoin(const Coin& a, const Coin& b)
{
    return a.out == b.out && a.nHeight == b.nHeight && a.IsCoinBase() == b.IsCoinBase();
}

bool ValidStructure(const RXUTXOJournal& record)
{
    if (record.sha_parent.IsNull() || record.sha_settlement.IsNull() ||
        record.sha_parent == record.sha_settlement ||
        record.transition.accounting.prefix.sha_parent != record.sha_parent ||
        record.transition.changes.empty() ||
        record.transition.changes.size() > JOURNAL_MAX_CHANGES) return false;

    const auto& accounting = record.transition.accounting;
    if (!MoneyRange(accounting.rx_fees) || !MoneyRange(accounting.sha_fees) ||
        !MoneyRange(accounting.coinbase_claim) ||
        accounting.rx_transactions > JOURNAL_MAX_TRANSACTIONS ||
        accounting.sha_transactions > JOURNAL_MAX_TRANSACTIONS) return false;

    for (size_t i = 0; i < record.transition.changes.size(); ++i) {
        const auto& change = record.transition.changes[i];
        if ((i && !(record.transition.changes[i - 1].outpoint < change.outpoint)) ||
            (!change.before && !change.after) ||
            !ValidCoin(change.before) || !ValidCoin(change.after) ||
            (change.before && change.after && SameCoin(*change.before, *change.after))) {
            return false;
        }
    }
    return true;
}

uint256 Checksum(std::span<const std::byte> bytes)
{
    HashWriter writer;
    writer.write(bytes);
    return writer.GetHash();
}

void Encode(DataStream& stream, const RXUTXOJournal& record)
{
    const auto& a = record.transition.accounting;
    const auto& p = a.prefix;
    stream << JOURNAL_MAGIC << JOURNAL_VERSION << record.sha_parent << record.sha_settlement;
    stream << p.sha_parent << p.first_sequence << p.count << p.tip << p.merkle_root;
    stream << a.rx_fees << a.sha_fees << a.coinbase_claim;
    stream << static_cast<uint64_t>(a.rx_transactions) << static_cast<uint64_t>(a.sha_transactions);
    stream << static_cast<uint32_t>(record.transition.changes.size());
    for (const auto& change : record.transition.changes) {
        stream << change.outpoint;
        const uint8_t flags{static_cast<uint8_t>((change.before ? 1 : 0) | (change.after ? 2 : 0))};
        stream << flags;
        if (change.before) stream << *change.before;
        if (change.after) stream << *change.after;
    }
}

std::optional<RXUTXOJournal> Decode(std::span<const std::byte> payload)
{
    try {
        DataStream stream{payload};
        std::array<uint8_t, 8> magic{};
        uint32_t version{0};
        stream >> magic >> version;
        if (magic != JOURNAL_MAGIC || version != JOURNAL_VERSION) return std::nullopt;

        RXUTXOJournal record;
        auto& a = record.transition.accounting;
        auto& p = a.prefix;
        stream >> record.sha_parent >> record.sha_settlement;
        stream >> p.sha_parent >> p.first_sequence >> p.count >> p.tip >> p.merkle_root;
        stream >> a.rx_fees >> a.sha_fees >> a.coinbase_claim;

        uint64_t rx_txs{0}, sha_txs{0};
        uint32_t change_count{0};
        stream >> rx_txs >> sha_txs >> change_count;
        if (rx_txs > JOURNAL_MAX_TRANSACTIONS || sha_txs > JOURNAL_MAX_TRANSACTIONS ||
            change_count == 0 || change_count > JOURNAL_MAX_CHANGES) return std::nullopt;
        a.rx_transactions = static_cast<size_t>(rx_txs);
        a.sha_transactions = static_cast<size_t>(sha_txs);

        // Even an internally consistent checksum does not permit unbounded
        // allocations from an untrusted journal header.
        if (static_cast<size_t>(change_count) > stream.size() / 38) return std::nullopt;
        record.transition.changes.reserve(change_count);
        for (uint32_t i = 0; i < change_count; ++i) {
            RXUTXOChange change;
            uint8_t flags{0};
            stream >> change.outpoint >> flags;
            if (flags == 0 || flags > 3) return std::nullopt;
            if (flags & 1) {
                Coin coin;
                stream >> coin;
                change.before = std::move(coin);
            }
            if (flags & 2) {
                Coin coin;
                stream >> coin;
                change.after = std::move(coin);
            }
            record.transition.changes.push_back(std::move(change));
        }
        if (!stream.empty() || !ValidStructure(record)) return std::nullopt;
        return record;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace

std::optional<uint256> RXUTXOJournalDigestPrototype(const RXUTXOJournal& record)
{
    if (!ValidStructure(record)) return std::nullopt;
    try {
        DataStream stream;
        Encode(stream, record);
        if (stream.size() > JOURNAL_MAX_BYTES - CHECKSUM_BYTES) return std::nullopt;
        return Checksum(std::span<const std::byte>{stream.data(), stream.size()});
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool WriteRXUTXOJournalPrototype(const fs::path& path, const RXUTXOTransition& transition,
                                  const uint256& sha_parent, const uint256& sha_settlement)
{
    const RXUTXOJournal record{sha_parent, sha_settlement, transition};
    if (!ValidStructure(record)) return false;

    DataStream serialized;
    try {
        Encode(serialized, record);
        if (serialized.size() > JOURNAL_MAX_BYTES - CHECKSUM_BYTES) return false;
        serialized << Checksum(std::span<const std::byte>{serialized.data(), serialized.size()});
    } catch (const std::exception&) {
        return false;
    }

    // A killed writer may leave a staging file behind. Use a fresh name per
    // attempt, so an orphan cannot permanently prevent the same checkpoint
    // from being published during recovery. The active journal is still
    // content-addressed and never intentionally overwritten.
    fs::path temp{path.parent_path()};
    temp /= fs::u8path("stg-" + GetRandHash().GetHex() + ".tmp");
    std::error_code ec;
    if (std::filesystem::exists(path, ec) || ec || std::filesystem::exists(temp, ec) || ec) return false;

    AutoFile file{fsbridge::fopen(temp, "wb")};
    if (file.IsNull()) return false;
    bool ok{false};
    try {
        file.write(std::span<const std::byte>{serialized.data(), serialized.size()});
        ok = file.Commit();
    } catch (const std::exception&) {
        ok = false;
    }
    if (file.fclose() != 0) ok = false;
    if (ok) ok = RenameOver(temp, path);
    if (!ok) fs::remove(temp, ec);
    if (ok) DirectoryCommit(path.parent_path());
    return ok;
}

std::optional<RXUTXOJournal> ReadRXUTXOJournalPrototype(
    const fs::path& path, const uint256& expected_sha_parent,
    const uint256& expected_sha_settlement)
{
    if (expected_sha_parent.IsNull() || expected_sha_settlement.IsNull() ||
        expected_sha_parent == expected_sha_settlement) return std::nullopt;
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size < CHECKSUM_BYTES + JOURNAL_MAGIC.size() + sizeof(JOURNAL_VERSION) ||
        size > JOURNAL_MAX_BYTES) return std::nullopt;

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

    const size_t payload_size{bytes.size() - CHECKSUM_BYTES};
    const uint256 hash{Checksum(std::span<const std::byte>{bytes.data(), payload_size})};
    if (!std::equal(hash.begin(), hash.end(),
                    reinterpret_cast<const uint8_t*>(bytes.data() + payload_size))) return std::nullopt;

    auto record = Decode(std::span<const std::byte>{bytes.data(), payload_size});
    if (!record || record->sha_parent != expected_sha_parent ||
        record->sha_settlement != expected_sha_settlement) return std::nullopt;
    return record;
}

bool RecoverRXUTXOJournalInCachePrototype(
    CCoinsViewCache& scratch, const fs::path& path,
    const uint256& expected_sha_parent, const uint256& expected_sha_settlement)
{
    const auto record = ReadRXUTXOJournalPrototype(path, expected_sha_parent, expected_sha_settlement);
    if (!record) return false;
    if (scratch.GetBestBlock() == expected_sha_parent) {
        return ReplayRXUTXOTransitionInCachePrototype(
            scratch, record->transition, expected_sha_parent, expected_sha_settlement, /*undo=*/false);
    }
    if (scratch.GetBestBlock() == expected_sha_settlement) {
        CCoinsViewCache preflight{&scratch};
        return ReplayRXUTXOTransitionInCachePrototype(
            preflight, record->transition, expected_sha_settlement, expected_sha_parent, /*undo=*/true);
    }
    return false;
}

} // namespace dna
