// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.

#ifndef BITCOIN_DNA_RX_CAPACITY_TICKET_H
#define BITCOIN_DNA_RX_CAPACITY_TICKET_H

#include <dna/rx.h>
#include <consensus/params.h>
#include <primitives/block.h>
#include <script/script.h>

#include <cstdint>
#include <optional>

struct randomx_cache;
struct randomx_vm;

namespace dna {

// Experimental regtest V4. One ticket authorizes exactly sixteen nTime values
// and all 2^32 header nonces for a single immutable transaction template.
// Different templates or parents require a new RandomX ticket.
constexpr uint32_t CAPACITY_TIME_SLOTS{16};
constexpr uint64_t CAPACITY_SHA_HEADERS_PER_TICKET{uint64_t{CAPACITY_TIME_SLOTS} << 32};
// Laboratory format only: 16 version bits, 16 extranonce bits, 32 nonce bits.
// 2^64 must not be represented in uint64_t. No mainnet activation is defined.
constexpr uint32_t CAPACITY_V2_VERSION_MASK{0x1fffe000};

struct RXCapacityTicket {
    uint64_t nonce{0};
    uint8_t version{1};
    uint32_t time_base{0}; // Format 3 laboratory only; inclusive 16-second window.
};

/** Coinbase marker must be the final, zero-value output. */
CScript BuildRXCapacityTicketScript(const RXCapacityTicket& ticket);
std::optional<RXCapacityTicket> ReadRXCapacityTicket(const CBlock& block);

/**
 * Candidate identifier without the last ticket output, including all coinbase
 * inputs, outputs, witness, ordered transactions, parent, version, nBits and
 * a 16-second nTime bucket. Excludes only the SHA nonce and ticket output.
 * For a candidate without a ticket, the entire coinbase is included.
 * Laboratory version 2 instead commits exact nTime and normalizes the fixed
 * version mask and two bytes in the final canonical ten-byte scriptSig push.
 */
std::optional<uint256> RXCapacityJobId(const CBlock& block, uint8_t version = 1);

/** One RandomX light VM per parent; miners may test many ticket nonces. */
class RXCapacityVerifier final {
public:
    explicit RXCapacityVerifier(const uint256& parent);
    ~RXCapacityVerifier();
    RXCapacityVerifier(const RXCapacityVerifier&) = delete;
    RXCapacityVerifier& operator=(const RXCapacityVerifier&) = delete;

    bool Ready() const { return m_vm != nullptr; }
    bool Calculate(const uint256& job_id, uint64_t ticket_nonce, RXTarget& digest_be);
    bool Verify(const uint256& job_id, uint64_t ticket_nonce, const RXTarget& target);
    // Mining only: scan a bounded contiguous window using independent VMs and a shared cache.
    std::optional<uint64_t> SearchMiningBatch(const uint256& job_id, uint64_t start, uint64_t count, unsigned threads, const RXTarget& target);

private:
    bool CalculateWithVM(randomx_vm* vm, const uint256& job_id, uint64_t ticket_nonce, RXTarget& digest_be);
    const uint256 m_parent;
    randomx_cache* m_cache{nullptr};
    randomx_vm* m_vm{nullptr};
};

std::optional<RXTarget> RXCapacityRegtestTarget();
// Contextual version policy is checked separately using the actual chain height.
bool CheckRXCapacityVersion(const CBlock& block, const Consensus::Params& params, int height);
bool CheckRXCapacityBlock(const CBlock& block, bool allow_v2 = false);

} // namespace dna

#endif // BITCOIN_DNA_RX_CAPACITY_TICKET_H
