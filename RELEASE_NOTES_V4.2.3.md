# BTCN2 Core 4.2.3

BTC Native2 — Rebooting the Spirit of Bitcoin 2009.

The Windows Qt release target embeds BTCN2 Web 0.9.6 Build 007. Qt reads the version and build from the embedded runtime. When the node is offline or uses a proxy or an explicit network restriction, the Web button opens the local runtime without contacting GitHub.

Close Qt normally, verify the downloaded archive against the publisher's release checksums, extract to a new program directory, and start Qt with the existing network data directory. Retain the previous program directory for recovery. Older public Qt packages without the publisher key need this one-time manual upgrade. Subsequent compatible signed Web revisions can be installed by the Web button. Mining Studio follows the node’s explicit foreground RandomX verification status. A required background audit must complete before mining. An active mining session can be reopened; stop mining before switching its backend.

The daemon, wallet, CLI, standalone Stratum and peer network work without a Web runtime. See [Linux build](BUILD-LINUX.md) and [Stratum](STRATUM-LINUX.md). Live mining rates are node reports. Historical network hashrate is estimated from chain work and block times.

## Build provenance and validation

Windows Qt, daemon and CLI were built from Core commit `9a5b336c7902dd7e01c01e235e46f09142185350` in a separate clean checkout using MSVC 14.44 and Qt 6.8.2. Qt embeds Web 0.9.6 Build 007 from Web commit `9abc209128d575c5a61462f106e54f55b6bea023`. The public publisher key in the embedded runtime matches the existing Build 001 key.

The Windows functional suite passed 11 targeted tests covering Community, mandatory mining publication, live mining reports, hybrid mining, legacy peer compatibility, pending transaction relay and wallet balances. Qt opened its embedded Web runtime on isolated regtest. The unmodified Build 001 updater installed the signed Web Build 007 through an isolated HTTPS fixture. Signature failure, checksum failure, offline access and incompatible Core were rejected. A running Build 001 miner continued its simulated work until it was stopped before the new Web backend opened. Ubuntu 24.04 built daemon and CLI from the same Core source, and the Linux bridge completed a simulated Stratum protocol test with S19 and Bitaxe style clients.

Two-node Tor validation remains incomplete. The isolated test started Tor services but did not finish node RPC startup. A Linux Stratum shutdown test observed a rate-limited final idle heartbeat. The retry patch is committed and its unit test passes; the end-to-end test must be rerun. Physical ASIC and Bitaxe devices were unavailable. These results do not establish a production update from the public GitHub Release.

## Upgrade and recovery

Download the new archive and compare its SHA-256 digest with the accompanying checksum file. Extract it to a new directory, then start Qt using the existing data directory. The old program directory remains available if startup fails. Users of a public Qt build without the provisioned Web publisher key need this one-time manual Core upgrade. Stop an active Web mining session before switching Web backend versions. Chain, wallet, Community and Tor identity data stay in their existing data directory.
