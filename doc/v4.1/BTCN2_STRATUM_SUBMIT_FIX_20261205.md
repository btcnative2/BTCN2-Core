# Stratum submit and job cancellation maintenance fix

5 December 2026 (UTC). Experimental DNA regtest only.

The bridge now handles bitcoin-cli submitblock output correctly: successful null
may be empty; rejection results such as duplicate or inconclusive may be bare
strings rather than quoted JSON. Non-null results stay rejected and are logged
with their actual reason. Other RPC results still require valid JSON.

Full block submissions are serialized. A waiting submit rechecks the current job
and parent before reaching the node. A locally qualifying block candidate pauses
the old job before slow node verification, so other workers need not waste that
verification interval. A candidate is still accepted only on a null submitblock
result; a pause itself does not mean a block was accepted. The bridge polls the node tip once per second, discards work generated
for an old parent, and retries the normal tip-change race without a three-second
error backoff. Stale submissions have error code 21, separate from malformed or
invalid/duplicate shares. Transport disconnects are handled without a traceback.

The laptop SHA client supports --workers 3 using separate SHA processes with
non-overlapping nonce partitions. It opts in via mining.configure to the private
btcn2-job-invalidation extension, then stops an invalidated job while waiting for
a fresh ticket. A new mining.notify still carries clean_jobs=true. The server
never fabricates a ticket or header merely to signal cancellation.

This cancellation extension is optional, not a claim that stock ASIC firmware
implements it. An ASIC without it may continue old work until a fresh valid job
arrives. Zero-length extranonce, immutable coinbase and bounded nTime restrictions
remain; S19j, Bitaxe and other ASIC compatibility must be tested on regtest first.
The original submit fix did not add mainnet support. Explicit experimental mainnet
support was added on 2026-12-06 as described below; consensus rules are unchanged.

## Checks

Run from the source checkout with Python 3:

    python contrib/dna/test_btcn2_v4_stratum_bridge.py -v
    python contrib/dna/test_btcn2_v4_stratum_sha_client.py

These cover CLI reply parsing, concurrent winning submits, old-parent work,
external tip changes, opt-in cancellation, stale error codes, malformed JSON,
invalid block rejection, authorization, worker nonce separation and host report
aggregation. Live regtest checks use an isolated/test node, not a production wallet.

For the host trial, use the reviewed laptop client and keep the worker password
in BTCN2_STRATUM_PASSWORD. Do not package a live datadir, RPC cookie, wallet,
connection.json, private logs or benchmark reports. The host-only benchmark.report
telemetry extension remains outside the release bridge; the SHA client always
saves its JSON report locally, and requires that extension to upload the report.
That report is client-reported telemetry, not proof of network hashrate.

Example (host with the telemetry extension):

    py -3.14 laptop-sha.py --host HOST_ADDRESS --port 3333 --workers 3 --seconds 120 --benchmark-bits 20

The active rate is a sum of per-worker active rates, not a guarantee of simultaneous
activity. The wall rate includes idle and startup time. Some stale races remain
possible during a tip change; they must be reported rather than hidden. No ASIC
hardware or external client benchmark is implied by host-local functional tests.

## Explicit experimental mainnet mode (2026-12-06)

The bridge defaults to regtest. Select `--network main` explicitly for mainnet,
and provide the matching node CLI, mainnet datadir, RPC port and payout address.
Startup checks the BTCN2 mainnet genesis, an active peer, a valid payout address,
completed block synchronization, completed required RandomX background audit and
an empty node warning list. Readiness is checked again while serving jobs.
The full node still validates submitted blocks normally.

Example host command (replace every placeholder):

    python contrib/dna/btcn2-v4-stratum-bridge.py --network main --cli MATCHING_CLI --datadir MAINNET_DATA_DIR --rpc-port RPC_PORT --address YOUR_MAINNET_ADDRESS --listen 0.0.0.0 --port 3333

Set `BTCN2_STRATUM_PASSWORD` on both host and client before starting. Keep node RPC
local; only the authenticated Stratum port needs to reach the SHA client. Rewards
are paid to the host-configured address; this bridge does not distribute pool payouts.

Example remote laptop SHA command:

    py -3.14 laptop-sha.py --host HOST_ADDRESS --port 3333 --workers 3 --seconds 86400

Omit `--benchmark-bits` for normal mining. Ctrl+C stops the client. Job reception
and hash attempts do not mean a block has been found. A proposal check also does
not prove SHA work: only a valid block accepted by the node advances the chain.

Mainnet startup guards and network-target submission handling have unit coverage.
A short host-local mainnet smoke test received jobs and hashed the network target;
it found no block. Regtest block acceptance tests do not establish stock ASIC
compatibility. Zero-length extranonce and immutable coinbase restrictions remain.
