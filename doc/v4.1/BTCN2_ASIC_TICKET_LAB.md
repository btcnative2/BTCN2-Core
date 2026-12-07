> Historical regtest development notes. Mainnet V3 activation is now configured separately at height 18,924; see ../v4.2/RELEASE_NOTES.md. The observations below do not validate mainnet behavior.

# ASIC capacity ticket laboratory (not activated on mainnet)

This branch tests Stratum V1 version rolling, extranonce and bounded time rolling
on an isolated private regtest chain. It is not a mainnet upgrade or a production
consensus proposal. Short S19/Braiins hardware observations appear below; Bitaxe
and sustained multi-device operation remain unverified.

## Consensus boundary and historical formats

Mainnet leaves `allow_dna_capacity_v2_lab` false. Node startup rejects
`-dnaasiclab=1` outside regtest, or without `-dnarequirecapacityticket=1`.
No mainnet activation height, signaling deployment or historical mainnet
exception is defined. Use a disposable data directory, never a mainnet directory.
Do not toggle this option on an existing chain: it changes that regtest's rules.

Formats 1 and 2 retain their original commitment and validation rules. Laboratory
nodes can validate that history while generating new format-3 candidates.

| Format | Timestamp authorization | Nominal SHA variants per ticket |
| --- | --- | ---: |
| 1 | Aligned 16-second bucket, fixed version/coinbase | 2^36 = 68,719,476,736 |
| 2 laboratory | Exact nTime, version16 + extranonce16 | 2^64 = 18,446,744,073,709,551,616 |
| 3 laboratory | Explicit 16-second window, version16 + extranonce16 | 2^68 = 295,147,905,179,352,825,856 |

All formats use the final zero-value `BTCN2RCT` coinbase output. Format 3 extends
the payload with a little-endian uint32 time anchor after the uint64 ticket nonce.
Its exact payload length is 21 bytes; formats 1/2 remain 17 bytes. The commitment
domain is `BTCN2/RX/CAPACITY/JOB/V3-LAB`. It hashes the anchor and permits
`anchor <= nTime < anchor + 16`, without wrapping uint32. The window starts at the
actual candidate timestamp, so a bucket boundary does not truncate it.

Formats 2/3 normalize only version bits in mask `1fffe000` and the last two data
bytes of a canonical final 10-byte scriptSig push. The other eight data bytes and
push opcode remain committed. Parent, nBits, other version bits, height/prefix,
full payout outputs, witness, transaction count and ordered transaction contents
stay bound to the ticket. Merkle consistency and malformed/duplicate marker
checks remain required. Format 3 additionally authorizes the bounded time range.

Full validation, ConnectBlock and background RandomX auditing select the same
format. Header synchronization cannot verify the ticket/coinbase. Checkpoint
history remains provisional until its independent audit finishes.

## Capacity and economics: not resolved for mainnet

The new format has **4,294,967,296 times** the original nominal search domain.
Neither 2^64 nor 2^68 fits in uint64_t; RPC reports the exact JSON integer without
uint64 overflow. Consumers must preserve integer precision.

The laboratory reuses the existing easy RandomX threshold for compatibility
checks. It is not economically equivalent to the existing mainnet rule. A ticket
can contain far more SHA work than needed for a low-difficulty block. Scaling RX
difficulty by the capacity ratio could make tickets impractically slow on CPUs.
The steady-state `min(H_SHA, C * R)` bound does not resolve unused capacity, tip
changes, success probabilities and latency. A mainnet proposal still requires a
reviewed CPU/ASIC model, ticket target and activation rules, security review and
sustained hardware testing. This prototype does not claim unchanged CPU economics.

## Bridge behavior

The bridge advertises eight-byte fixed extranonce1, two-byte extranonce2 and
BIP310 version rolling. Format-3 shares can roll nTime through the authorized
16-second window. Out-of-window time or bits outside the negotiated mask fail.
It rebuilds coinbase, merkle root and full block for independent node validation.

It keeps the current job until a replacement is needed instead of continuously
superseding valid jobs. It starts renewal four seconds before the window ends,
retries immediately after expected tip changes, and avoids generating work while
a block submission holds the chain lock. A work result already near expiry is
not published. There is one authorized device per server to avoid overlapping
work on a shared ticket.

Stale job errors use Stratum code 21, duplicates 22, low difficulty 23 and
unauthorized submissions 24. Stale shares are never counted as valid work.
Standard Stratum V1 has no universal pause notification: after a block is found,
a device may keep sending old shares while the next parent-bound ticket is
being generated. This unavoidable interval is still reported as stale. No fake
work or fabricated accepted shares are used to hide it.

Braiins requires pool share target >= network target. An ordinary difficulty-1
share target violates that condition on easy regtest and caused a firmware
assertion. Startup caps the advertised difficulty to provide a safely easier
share target. This is a laboratory protocol adjustment, not a consensus change.

## Running the isolated test

Build bitcoind (Windows output btcnative2d.exe), bitcoin-cli and test_bitcoin with
RandomX enabled. Use a new lab directory and separate local ports:

```text
bitcoind -regtest -dnaprivatetestnet=1 -dnarequirecapacityticket=1 -dnaasiclab=1 -dnadynamiccapacitycheckpoint=0 -datadir=<NEW_LAB_DIRECTORY> -rpcport=30791 -port=30792 -listen=0 -connect=0 -dnsseed=0 -fixedseeds=0 -landiscovery=0 -btcn2autobootstrap=0
python contrib/dna/btcn2-asic-lab.py --cli <MATCHING_CLI> --datadir <NEW_LAB_DIRECTORY> --address <REGTEST_ADDRESS> --rpc-port 30791 --port 3346
```

`getblockchaininfo` must report chain=regtest and asic_ticket_lab=true. The RPC
`dnacapacitymine <REGTEST_ADDRESS> 100 1 0 true` emits ticket_version=3 and the
2^68 capacity. The laboratory requires work_only=true.

For a LAN test, add `--listen <HOST_LAN_IP>` and set BTCN2_STRATUM_PASSWORD in that
process environment. Set the test ASIC pool to stratum+tcp://<HOST_LAN_IP>:3346,
any worker label, and that password. The payout is the bridge's regtest address,
not the worker label. Keep this test endpoint confined to the LAN. Regtest coins
are not BTCN2 mainnet rewards. These scripts do not alter production ports,
firmware or hardware power settings.

## Checks

```text
test_bitcoin --run_test=dna_randomx_tests/capacity_*
test_bitcoin --run_test=pow_tests
python -m unittest discover -s contrib/dna -p test_btcn2_asic_lab.py
python contrib/dna/asic-lab-integration.py --build <BUILD_BIN_DIRECTORY>
```

Checks cover historical formats, all sixteen authorized timestamps and window
limits, anchor changes, uint32 wrapping, version/extranonce commitments, mainnet
refusal, stock handshake simulation, real RandomX and block serialization,
legacy-node rejection and reorganization to a format-1 branch. The integration
miner rolls time by two seconds before submitting its actual SHA solution.

## Hardware observation (2026-12-06 UTC)

Before the time-window patch, an S19j Pro running Braiins 26.08.1-plus negotiated
the 16-bit mask and two-byte extranonce2, then produced at least six format-2
blocks accepted with full RandomX validation and dynamic checkpoints disabled.
The device also submitted nTime +1/+2 and old work while waiting for fresh tickets.
Those time rolls were correctly rejected by the old exact-time format, motivating
format 3 rather than silently changing format-2 historical validation.
Hardware extranonce2 stayed zero during that short observation; nonzero hardware
extranonce rolling remains unverified. Software tests alone do not establish
sustained hardware compatibility or production mining quality.

Protocol reference: [BIP310](https://github.com/bitcoin/bips/blob/master/bip-0310.mediawiki).

After the bounded-time patch, the same S19 produced six additional format-3 blocks
at heights 13 through 18. Five of those headers used anchor +1 second and one
used the anchor itself. All were accepted by full node validation; the previous
12 format-2 blocks also passed verifychain level 4 across the entire history.
The sampled bridge counters reported no invalid-time or node-rejected shares,
but thousands of stale submissions while waiting for new parent-bound RandomX
tickets. The patch fixes timestamp interoperability and classifies stale errors;
it does not eliminate that CPU ticket generation bottleneck or claim a production
rejection rate. Software integration separately verified a +2-second block.
