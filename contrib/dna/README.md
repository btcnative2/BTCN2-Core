# BTC Native2 DNA: standalone RandomX prototype

**Current single-chain SHA/RX experiment (17 Nov 2026):** see `docs/dna-chain/README.md`. The earlier dual-chain notes below are retained as archived prototype history. For a wallet-free end-to-end regtest check, build with `contrib/dna/build-windows-regtest.cmd`, then run `powershell.exe -NoProfile -ExecutionPolicy Bypass -File contrib/dna/test-single-chain-regtest.ps1`.

**V2 job-bound two-worker test (Windows, fresh isolated regtest):**

```powershell
cmd.exe /c .\contrib\dna\build-windows-regtest.cmd
cmd.exe /c .\contrib\dna\test-one-pc-v2-workers.cmd
```

This starts a separate RandomX proof worker and SHA miner on one PC, creates
one SHA block with a 45/5 BTCN2 coinbase split, checks that RandomX produces
zero blocks, cancels the independent CPU proof search while leaving the SHA
node responsive, verifies the SHA chain, and checks clean restart. Every run
gets a new `build-dna-lite/dna-one-pc-v2/run-*/` datadir and JSON report.
Only the SHA blockchain has UTXO state, block height and issuance. This is
experimental **regtest** V2 with `-dnarequirerxproof` and
`-dnarequirerxjobbinding`; do not activate V2 on an existing V1 datadir.
`dnarxcancelprepare` is a regtest-only RPC for promptly ending an in-flight
RandomX proof search without stopping the full node. Manual mining and
monitoring commands and the current architecture are summarized in `docs/dna-chain/README.md`.

**Mine on one Windows PC (dedicated experimental regtest data):** build once with
`contrib/dna/build-windows-regtest.cmd`, then run these commands from the repository root:

```powershell
cmd.exe /c .\contrib\dna\one-pc-miner.cmd -Action Run -Blocks 3
cmd.exe /c .\contrib\dna\one-pc-miner.cmd -Action Status
cmd.exe /c .\contrib\dna\one-pc-miner.cmd -Action Monitor -IntervalSeconds 5 -Samples 12
cmd.exe /c .\contrib\dna\one-pc-miner.cmd -Action Mine -Blocks 3
cmd.exe /c .\contrib\dna\one-pc-miner.cmd -Action Stop
```

Use `-Action Mine -Blocks 0` for continuous mining until Ctrl+C. Use
`-Action Monitor -IntervalSeconds 5 -Samples 0` in another terminal for a
continuous status stream. `Run` starts the node if needed, mines the requested
SHA blocks and keeps it running for inspection. `Stop` shuts it down cleanly.
Mining metrics are written to
`build-dna-lite/one-pc-sha-rx/one-pc-mining-metrics.csv` and blockchain files
remain in that same dedicated directory. The test uses the wallet-free payout
descriptor `raw(51)` (OP_TRUE) to inspect coinbase without changing any wallet;
**do not use this descriptor for real-valued coins**. Each SHA block requires a
RandomX prevalidation proof, embedded in the coinbase, and creates a 50 BTCN2
regtest subsidy with zero RandomX block/reward. Coinbase outputs require 100
additional SHA block heights to become spendable. Active SHA/RX H/s figures
refer to each algorithm's actual hashing loop; SHA attempts per *total* cycle
second are lower because RandomX work and RPC overhead are included. Regtest
difficulty (`bits=207fffff`) is far easier than mainnet Bitcoin difficulty 1.

**New opt-in RX enforcement (regtest only):** build using
`contrib/dna/build-windows-regtest.cmd`, then run
`powershell.exe -NoProfile -ExecutionPolicy Bypass -File contrib/dna/test-enforced-rx-regtest.ps1`.
This isolated two-node P2P test starts both nodes with `-dnarequirerxproof=1`,
checks that a SHA-only miner cannot submit an unattested block, mines SHA blocks
with CPU RandomX transaction evidence using `dnashaattestmine`, checks the
50 BTCN2 subsidy and zero RandomX subsidy, and verifies peer synchronization,
SHA invalidate/reconsider, restart and chainstate reindex. The ordinary
single-chain regtest test continues to exercise the default, unenforced mode.
Both modes share Bitcoin Core's one SHA chainstate, mempool and UTXO database.
Enforcement is local experimental consensus: mixing nodes with different flag
settings can cause a consensus split. It is not active on mainnet or public
networks. The experimental RX target is fixed and not calibrated for production.

The experimental DNA code is separate from BTC Native2 main-chain consensus.
`ENABLE_DNA_RANDOMX` defaults to `OFF`. The prototype does **not** create a
working dual-chain network, issue coins, modify node databases, or use a wallet.

On Windows with Visual Studio C++ tools, CMake, Ninja and vcpkg installed, run
from the source checkout:

```powershell
cmd.exe /c .\contrib\dna\build-windows-lite.cmd
```

The script configures a lean, wallet-disabled Bitcoin Core C++ test build,
pins upstream RandomX v1.2.1 to its exact Git commit (declared in
`src/CMakeLists.txt`) and builds two executables. It reuses a checked-out
`build-dna-check/RandomX` source tree if available; otherwise FetchContent
downloads the pinned commit. The script uses a distinct `build-dna-lite`
directory and doesn't start a node.

```powershell
.\build-dna-lite\bin\dna-rx-prototype.exe 1 1000
.\build-dna-lite\bin\test_bitcoin.exe --run_test=dna_tests/*
.\build-dna-lite\bin\test_bitcoin.exe --run_test=dna_utxo_tests/*
.\build-dna-lite\bin\test_bitcoin.exe --run_test=dna_randomx_tests/*
.\build-dna-lite\bin\test_bitcoin.exe --run_test=pow_tests/*
.\build-dna-lite\bin\test_bitcoin.exe --run_test=dna_tests,dna_utxo_tests,pow_tests,dna_randomx_tests --log_level=message --report_level=detailed
```

The miner's first argument is the **experimental RandomX difficulty-one
reference H/s**, not the number of CPU threads. The second is a cap on
hash attempts. It uses a synthetic SHA anchor and transaction root; any found
proof is for a demonstration header and has **no coin value**. It reports
observed RandomX H/s based on actual hashing work.

`src/dna/rx.h` and `rx.cpp` provide the 184-byte header codec, a proposed RX
target scale, SHA anchor binding and a header-only checkpoint commitment.
`rx_randomx.h` and `rx_randomx.cpp` perform real light-mode RandomX hashing,
single-proof checks and linked-prefix proof checks. The verifier needs a
RandomX cache and should be used from one thread per VM. Prefix verification
does **not** validate transaction bodies, UTXO state, timestamps, fees, or
finality. The 2016-block SHA retarget fixture retains Bitcoin's exact integer
results when historical Bitcoin arithmetic does not overflow. The feature
branch contains an overflow-safe quotient/remainder retarget implementation
for the Native2 SHA target. Mainnet genesis now starts at `0x1e01ffff`, matching
the finalized V4 private-testnet tip difficulty. Deploying later consensus
changes on a live chain requires a separate compatibility review.

`src/dna/rx_body.h` and `rx_body.cpp` provide an experimental witness-aware
ordered RX transaction Merkle root and context-free checks against duplicate
txids and repeated prevout spends, including between multiple RX bodies and
the candidate SHA transactions. The SHA transaction list, when supplied, must
begin with its only coinbase. `RXLightVerifier::VerifyPrefixWithBodies` combines
those body checks with real RandomX proof verification using one expected
target across this prototype prefix. It does **not** check input availability,
signature scripts, fee sums, coinbase reward/maturity, state transitions,
SHA PoW or checkpoint inclusion in the SHA header. Even a successful check
cannot authorize UTXO settlement or chain activation.

`src/dna/rx_utxo.h` and `rx_utxo.cpp` add an isolated amount-level settlement
*precheck*, backed by a temporary `CCoinsViewCache` child of a SHA-parent UTXO
snapshot. It checks RX and SHA input amounts, double spends, coinbase maturity
at the SHA settlement height, fee totals and the maximum allowed SHA coinbase
claim. RX spends must originate from already settled SHA-parent outputs;
neither RX nor SHA may spend a provisional RX output from the same candidate.
The child cache is never flushed into the parent. The stronger
`CheckRXUTXOContextualPrototype` additionally checks actual input signatures
and scripts (including witness if enabled through the caller's script flags),
absolute height/time locks against SHA parent MTP, and BIP68 sequence locks
against SHA ancestors. It rejects a mismatched SHA parent and can enforce
caller-supplied caps on RX microblock count and combined RX/SHA transaction
weight. These optional budgets have no default consensus values; block-header
overhead, sigops, proof verification and all other resource limits remain to
be specified. `BuildRXUTXOTransitionPrototype` runs that contextual check and
returns a deterministic list of touched outpoints with their SHA-parent
`before` and candidate `after` coins, including SHA coinbase outputs. It
elides SHA outputs created and spent in one candidate, and never flushes the
temporary view. Unit tests replay and reverse its net delta and compare two
competing RX prefixes against the same immutable parent. It is a journal
*candidate* in memory, not a persistent block undo or a reorg handler. The
amount-only API is retained for isolated comparisons.
None of these APIs is a consensus validator: full SHA/RX PoW, witness commitments,
consensus deployment flags, settlement, atomic persistence, undo/reorg and
restart recovery remain unimplemented. Run the current unit and functional test
suites before publishing a release.

The current security requirements and implementation boundaries are documented
in `docs/dna-chain/README.md`.

Experimental retarget research (D-07 remains OPEN):
`CalculateRXWindowTargetPrototype` in `src/dna/rx.cpp` implements a bounded,
integer-only trailing RX timestamp window (default 120 blocks at 30 seconds,
1/4x..4x clamp). It rejects missing, reversed or degenerate histories and
saturates before a 256-bit multiplication could overflow. This candidate has
**no MTP/future-time rule**, cross-SHA-anchor history rule, warmup policy or
reorg semantics, and can be gamed with manipulated miner timestamps. It is
not a production consensus retarget. `VerifyPrefixWithTargets` and
`VerifyPrefixWithBodiesAndTargets` test per-header expected targets calculated
by the caller; they verify actual RandomX proof and exact advertised targets,
but do not authenticate the caller's history or define consensus rules.
`BuildRXWindowTargetSchedulePrototype` constructs a candidate per-block target
schedule from one continuous RX prefix, checking parent links, monotonic
timestamps and miner-advertised targets. Its temporary warmup holds the first
N+1 headers at the initial target, then applies each N-interval window to
the next header. Real cross-anchor target history and timestamp security
rules have not been decided; never reset the window on each SHA settlement.

`RXLightVerifier::VerifyWindowPrefixWithBodiesPrototype` is a bounded
composition of that experimental per-header target schedule, real RandomX
proof checks, body-root verification, and context-free RX/SHA double-spend
prechecks. A unit fixture follows it with `BuildRXUTXOTransitionPrototype`
using synthetic SHA ancestry and an immutable SHA-parent UTXO snapshot. That
fixture verifies fee ownership, SHA coinbase claim, successful RAM-only net
delta and rejected coinbase overclaim. The proof verifier alone is not
authorization to settle the delta: SHA PoW, SHA-header commitment and
consensus history are **not** validated by this composite prototype.

`CheckRXTimestampCandidatePrototype` is a separate deterministic experiment
for RX median-time-past versus SHA-parent MTP and a caller-provided future
cutoff. Its policy permits limited backward timestamps; the window retarget
schedule above currently rejects them. Their incompatibility is deliberate
evidence that D-07 timestamp and retarget rules remain unresolved. Neither
helper changes node chainstate or network consensus.

`src/dna/sha_checkpoint.h/.cpp` adds a fixed experimental SHA coinbase
commitment: one zero-valued output with the 43-byte script `OP_RETURN` + a
41-byte push of ASCII `BTCN2DNA`, version 1, and the 32-byte RX-prefix
digest. It is bound by SHA's ordinary coinbase transaction and Merkle root,
preserving the 80-byte SHA header. The checker rejects missing, modified,
duplicate and noncanonical markers (including a reserved marker hidden in
a later `OP_RETURN` push), checks the real SHA256d proof, and compares nBits
with an **externally supplied** expected value. No SHA ancestry/retarget
schedule is derived by this helper.

`CheckSHAPowSchedulePrototype` independently compares that SHA candidate's
`nBits` against Bitcoin Core's `GetNextWorkRequired` using the supplied SHA
parent and its contiguous difficulty-window ancestors. It rejects insufficient
ancestry, an invalid parent compact target, an unexpected caller target, or a
SHA timestamp at/below parent median-time-past. The composite settlement gate
calls both helpers. It does **not** authenticate those in-memory ancestors,
their chainwork, or fork choice; the caller still must supply a trusted SHA tip.

`CheckSHAWitnessCommitmentPrototype` mirrors Bitcoin Core's contextual BIP141
witness-merkle commitment and highest-index selection rule. The composite gate
requires an explicit `sha_segwit_active` value sourced from SHA history; an
unknown activation status fails closed. Before activation, witness bytes are
forbidden; after activation, witness bytes require a valid commitment and
32-byte reserved value. The gate also enforces the full SHA block-weight cap
even if a huge coinbase witness leaves the SHA header and txid unchanged.
Activation scheduling and the rest of contextual SHA validation are pending.

`CheckSHAContextualPrototype` adds an explicitly bounded SHA contextual
precheck: coinbase BIP34 height prefix, version floors for BIP34/BIP66/BIP65,
SHA-parent median-time-past, Bitcoin's two-hour future-time bound, BIP94
retarget-boundary timewarp rule when enabled, and BIP113 transaction finality.
The composite gate rejects callers that omit
`RXContextualValidation::sha_validation_time_seconds` or SegWit activation.
The validation time is supplied in epoch seconds for deterministic tests.
These checks use the caller's SHA ancestry and buried deployment heights;
they do not authenticate deployment status, chainwork, BIP30 exceptions,
fork choice, or persisted state, and do not replace Bitcoin's full contextual
block acceptance.

Verified on Windows x64 (2026-11-17): `build-windows-lite.cmd` succeeded, then
`test_bitcoin --run_test=dna_tests,dna_utxo_tests,pow_tests,dna_randomx_tests
--log_level=error --report_level=short` passed all **62 selected cases and
3,657 assertions**. This includes a BIP94 boundary test and RAM-only branch
switching of two competing RX settlement deltas with preflight/rejection of
stale, duplicate, tampered, or wrong-SHA-parent entries. The branch-switch
experiment first validates all disconnect/connect steps in an unflushed child
cache. It neither authenticates chain history nor provides persistent/atomic
undo, crash recovery, or production reorganization. Other test suites and a
live DNA node were not exercised.

`AuditSHAHeadersFromTrustedGenesisPrototype` in `src/dna/sha_checkpoint.cpp`
now checks full SHA header history from `consensus.hashGenesisBlock` through a
candidate: actual SHA PoW, Bitcoin `GetNextWorkRequired` (including height
2016), parent links, MTP, buried version rules, BIP94, and accumulated
chainwork. This is header-only validation and requires a complete in-memory
history; prior SHA block bodies and UTXO lineage are not authenticated.

`VerifyDNASettlementWithAuditedSHAHeadersPrototype` reconstructs SHA indices
from those audited headers instead of taking a caller-created SHA index. It
then checks an explicitly supplied experimental RX timestamp policy against
the audited SHA parent MTP and supplied evaluation time before verifying the
SHA checkpoint, RandomX light proofs, RX bodies and in-memory UTXO delta.
RX target scale/window, cross-anchor history and activation flags remain
caller-selected or unauthenticated research inputs; this code
does not add a DNA consensus rule, enable node validation or persist state.

The SHA-history-audited gate now also requires an explicit experimental RX
window-target policy (initial target, pow limit and window parameters). It
derives the RX target for each header of the ONE SHA-anchored candidate prefix
using `BuildRXWindowTargetSchedulePrototype`, then checks advertised targets
and actual RandomX proofs. Missing or inconsistent policy fails closed; the
caller can no longer inject an arbitrary expected-target array into this
audited gate. The lower-level candidate gate still accepts externally
provided targets for isolated tests. The experiment does not verify RX target
history across SHA anchors, choose the network-wide initial RX difficulty,
or resolve D-06/D-07.

`VerifyRXCheckpointedHistoryPrototype` in `src/dna/rx_history.cpp` takes a
genesis-pinned and fully SHA-PoW-audited header history and a matching complete
SHA block / RX epoch for every subsequent SHA height, including empty epochs.
It checks coinbase RX checkpoints, context-free SHA/RX bodies, globally unique
txids and spent prevouts across all epochs, per-anchor RX timestamps, and
actual RandomX proofs against the RX target schedule continued across SHA
anchors. Explicit history budgets bound SHA headers, RX headers and RX tx
weight. It is deliberately standalone and does not validate historical UTXO
state, scripts, coinbase maturity, BIP9 activation, persistent journal, fork
choice, or full-node consensus. Test data mines SHA at easy *regtest* target;
Bitcoin SHA difficulty 1 is a different, much harder proof target.
The selected Windows suites (SHA, DNA/UTXO, RandomX and RX history) passed
**63/63 test cases and 3680/3680 assertions** on 2026-11-17, exit code 0.
After the historical UTXO replay tests were added, the same five selected
Windows suites passed **63/63 cases and 3692/3692 assertions** on 2026-11-17,
exit code 0. Python 3.10+ is unavailable in this build environment, so no
DNA functional/P2P test was run. Wallet and bitcoin-cli are disabled in the
isolated lite build.

`VerifyRXCheckpointedUTXOHistoryPrototype` in `src/dna/rx_history.h/.cpp`
extends the complete SHA/RX proof-history audit with a disposable UTXO replay
from an empty genesis coin set. It reconstructs SHA ancestry from audited
headers, then performs contextual SHA/witness checks and RX+SHA transaction,
script, locktime, coinbase-maturity and fee validation at each SHA height.
Results include per-checkpoint settlement accounting and aggregate SHA/RX fees.
The fixture rejects spending a height-1 coinbase at SHA height 100 but accepts
an RX spend settled at SHA height 101 (500 satoshis of RX fees); the Windows
`dna_rx_history_tests` run passed 1 case and 35 assertions. SHA proof targets
in these fixtures are *regtest-easy*; they are not Bitcoin difficulty 1.
SegWit activation, script/locktime flags and budgets are explicit per-epoch
research inputs, not authenticated BIP9 state. The scratch cache is never
flushed, and these APIs do not provide full ConnectBlock, atomic persistence,
fork choice, reorganization, node consensus, or peer-to-peer synchronization.

`src/dna/settlement.h/.cpp` adds an isolated read-only experimental
`VerifyDNASettlementCandidatePrototype` gate. It composes Bitcoin Core's
context-free `CheckBlock`, the SHA proof and checkpoint, actual RandomX
light proofs and per-header caller-supplied targets, RX bodies and conflicts,
contextual UTXO/script/locktime checks and a reversible net UTXO delta.
It requires explicit RX count and combined transaction-weight budgets and
validates that the SHA candidate index matches the supplied block/parent.
The positive fixture uses regtest-easy SHA bits `0x207fffff`, **not Bitcoin
difficulty 1**, and never writes parent UTXO state. It also tests invalid
SHA coinbase syntax, target mismatches, missing RX bodies, wrong markers,
reward overclaim and resource caps. The remaining contextual SHA validation,
authenticated ancestry/target history, activation schedule, fork choice, atomic
persistence, undo/reorg and peer synchronization remain unimplemented.

Research-only disk journal (`src/dna/rx_journal.h/.cpp`): serializes the SHA
parent/settlement anchors, RX prefix, fee accounting and before/after UTXO
delta to a bounded, versioned, SHA256d-checksummed file. Writes stage to
`path.tmp`, commit and rename; reads reject damaged or mismatched records.
Recovery applies only to a caller-owned disposable child `CCoinsViewCache`;
repeated recovery from the already-settled marker is checked via undo-preflight.
The `dna_utxo_tests` suite exercises restart-style replay and invalid files.
This is not authenticated consensus, an atomic chainstate+journal transaction,
or a crash-safe node reorganization. Use unique private temporary paths only.
On Windows x64 (2026-11-17), the lite build and selected five test suites passed:
65/65 cases, 3746/3746 assertions, exit code 0. Python functional tests were
not executed because Python 3.10+ was not detected.

## Full-node SHA/RandomX concurrent mining on isolated regtest (2026-11-17)

Build the wallet-disabled `btcnative2d.exe`, `bitcoin-cli.exe`, and `test_bitcoin.exe` with
`ENABLE_DNA_RANDOMX=ON`, then run the integration test from the checkout root:

```powershell
cmd.exe /c .\contrib\dna\build-windows-regtest.cmd
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\contrib\dna\run-regtest-parallel.ps1
cmd.exe /c .\contrib\dna\test-restart-store.cmd
```

Each regtest run uses its own timestamped data directory under
`build-dna-lite/dna-regtest-runs/`, with no P2P connectivity or wallet. Its
`dna-regtest-result.json` includes the SHA tip and UTXO before/after clean
node restart and the number of recovered RX proof records. Windows PowerShell
5.1 RPC arguments go through `bitcoin-cli -stdin` with redirected input to
preserve JSON quotes and avoid BOM encoding errors.

Observed initial successful run (PowerShell 7): 3 actual SHA blocks and 2
simultaneous real RandomX proof records; first SHA coinbase paid 50 BTCN2.
After 101 more SHA blocks, one matured 50 BTCN2 UTXO was used as an input in
an RX transaction **amount-only precheck** with a 100,000-satoshi fee. A third
RX proof with that transaction was saved. After clean node restart, SHA height
104, SHA tip, original coinbase UTXO and all three saved RX proof/body records
matched and independently verified. Report:
`build-dna-lite/dna-regtest-runs/run-20261117-130832-30432/dna-regtest-result.json`.

The RPC coordinator is `dnamineregtest` in `src/rpc/mining.cpp`. It starts
SHA block generation on one thread and runs a RandomX light VM concurrently.
`dnaregtestproofs` reopens the RX proof/body files. **This is an experimental
provisional RX proof index, NOT a second canonical chain.** RX transactions
remain unspent in the SHA CoinsDB; they have no consensus settlement or
atomic SHA/RX reorg/recovery. The journal/store's 14-process crash/restart
test is separate and operates on disposable test UTXO caches. Difficulty and
halving values are from the *easy regtest*, not a mainnet SHA difficulty-1 test.

An extended Windows PowerShell 5.1 run passed on 2026-11-17 with report
`build-dna-lite/dna-regtest-runs/run-20261117-132542-22716/dna-regtest-result.json`.
It applies mandatory script verification and SHA-context locktime/BIP68 checks
to the provisional RX spend in a disposable child cache, then withholds the
first RX proof across a clean node restart. The second RX proof (sequence 1)
is rejected as an orphan despite its valid standalone PoW; restoring the
parent and restarting recovers all three RX proof files. The SHA tip/UTXO
remain intact. This does not implement RX settlement or SHA/RX atomic undo.

The follow-up `run-regtest-parallel.ps1 -RpcPort 19547` also passed, recorded in
`build-dna-lite/dna-regtest-runs/run-20261117-133017-16996/dna-regtest-result.json`.
It rejects a non-final RX transaction and tests SHA `invalidateblock` /
`reconsiderblock` across a clean restart. The RX record anchored to the
invalidated SHA tip becomes inactive, then validates again when the SHA tip
is restored. No RX UTXO has been canonically spent in this test.

Regression: 69 selected C++ test cases and 3,826 assertions passed; isolated
14-process store/reorg test passed with three deliberate exit-77 crashes.

Further Windows PowerShell 5.1 regression (2026-11-17, port 19548) passed:
`build-dna-lite/dna-regtest-runs/run-20261117-134047-3396/dna-regtest-result.json`.
Recovery now rejects an oversized 9 MB `.rx` record before loading it and
ignores interrupted `.tmp` files. Two otherwise valid provisional RX proofs
claiming the same SHA coinbase outpoint at one SHA anchor are both flagged
as `competing_rx_spend_detected=true` after node restart; the real SHA UTXO
remains unspent. Both records retain valid proof status because no canonical
fork-choice or RX settlement has been enabled. Build exit 0, selected C++
tests 69/69 cases and 3,826 assertions, 14/14 restart-store processes.
This validates a bounded local proof index and observable RX conflicts only;
`rx_canonical_utxo_settlement=false` and `rx_sha_atomic_reorg=false`.

New regtest-only `dnasettlementpreview <rx_id> <output_descriptor>` verifies one
saved RX PoW/body against the active SHA tip, constructs an **unmined** SHA
candidate, and exercises deterministic RX/SHA UTXO forward/undo in a disposable
cache. It reports RX/SHA fees and UTXO delta size; it does not flush CoinsDB,
pay RX fees, pick a canonical RX winner, or mine the candidate. It rejects an
RX proof whose SHA anchor is no longer the active tip.

Validation (2026-11-17): `run-regtest-parallel.ps1 -RpcPort 19549` passed, with
results in `build-dna-lite/dna-regtest-runs/run-20261117-141525-29988/dna-regtest-result.json`.
The single-proof preview produced 3 net UTXO changes, survived clean node
restart, rejected an invalidated SHA anchor, recovered after `reconsiderblock`
and restart, and could independently preview a competing RX spend. The real
SHA UTXO stayed unspent. The MSVC Windows regtest build succeeded; 69 selected
C++ cases / 3,826 assertions and 14/14 fresh-process journal tests passed
(3 intentional abrupt exits). Canonical dual-chain settlement and SHA/RX
atomic node reorg remain unimplemented (`false` in the report).

Checkpoint preview follow-up (2026-11-17): `dnasettlementpreview` now inserts a
zero-value `BTCN2DNA` RX-prefix `OP_RETURN` into a **copy** of the SHA coinbase,
recomputes the SHA transaction Merkle root, and checks both checkpoint and
SegWit witness commitments. Its reported SHA header is still **unmined and
unsubmitted**, and the RX proof remains provisional. `run-regtest-parallel.ps1
-RpcPort 19550` passed with evidence at
`build-dna-lite/dna-regtest-runs/run-20261117-150819-3696/dna-regtest-result.json`:
the coinbase checkpoint survives a clean restart and SHA reorg restoration,
while competing RX prefixes produce different SHA Merkle roots. Regression:
69/69 selected C++ cases (3,826 assertions) and 14/14 journal restart processes
(three intentional abrupt exits). No canonical RX settlement, fee payout, or
atomic SHA/RX reorganization is enabled.
