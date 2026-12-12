# BTCN2 Core V4.2.2 — Hybrid CPU mining

V4.2.2 adds an opt-in adaptive Hybrid CPU miner through BTCN2 Web V0.9.3. CPU Threads sets the total CPU mining worker budget; Algorithm Balance allocates it between RandomX ticket search and SHA-256d scanning. Auto Balance can adjust the allocation during a running Hybrid session. These controls do not configure ASIC, Bitaxe or LAN workers.

Core adds a bounded parallel RandomX search option to `dnacapacitymine` for Hybrid work. Candidate jobs are bound to the chain tip and discarded after tip changes or reorgs. The existing Community and wallet functions remain available. There are no changes to Genesis, consensus, block validation, Capacity Ticket V3 activation, SHA-256d target, wallet transaction rules or blockchain history. V4.2.0 peers remain compatible for blockchain and transaction relay.

The Windows archive contains Qt, CLI and daemon. Qt embeds Web V0.9.3 and bundled Tor. Clicking **BTCN2 Web** extracts the local runtime into the selected network data directory and checks GitHub for a newer complete stable Web release. The Web runtime is also available separately from the [Web V0.9.3 release](https://github.com/btcnative2/BTCN2-Web/releases/tag/v0.9.3). Existing datadirs and wallets are not replaced by the archive.

Verification: Windows Qt, CLI, daemon and Web built. The Web Python suite passed 107 tests with one skipped, and the JavaScript Hybrid UI tests passed. Regtest verified RandomX search with 1, 2 and 4 threads, live allocation changes while mining, accepted blocks, and rejection of stale work after a same-height reorg. Four-node Community persistence and Core V4.2.0 compatibility passed. The Qt Web button served the embedded V0.9.3 UI from an isolated regtest datadir. One test-host SHA benchmark measured 618,462 H/s with one worker and 1,129,584 H/s with two workers over 3 million hashes. These figures do not predict other CPUs or ASIC performance.

Physical S19, Bitaxe and LAN Worker testing was unavailable at release time. No mainnet block produced by this version or physical ASIC performance is claimed. Hybrid CPU and Community remain experimental features.
