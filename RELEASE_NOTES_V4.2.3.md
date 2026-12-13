# BTCN2 Core 4.2.3

BTC Native2 — Rebooting the Spirit of Bitcoin 2009.

The Windows Qt release target embeds BTCN2 Web 0.9.6 Build 007. Qt reads the version and build from the embedded runtime. When the node is offline or uses a proxy or an explicit network restriction, the Web button opens the local runtime without contacting GitHub.

Close Qt normally, verify the downloaded archive against the publisher's release checksums, extract to a new program directory, and start Qt with the existing network data directory. Retain the previous program directory for recovery. Older public Qt packages without the publisher key need this one-time manual upgrade. Subsequent compatible signed Web revisions can be installed by the Web button. Mining Studio follows the node’s explicit foreground RandomX verification status. A required background audit must complete before mining. An active mining session can be reopened; stop mining before switching its backend.

The daemon, wallet, CLI, standalone Stratum and peer network work without a Web runtime. See [Linux build](BUILD-LINUX.md) and [Stratum](STRATUM-LINUX.md). Live mining rates are node reports. Historical network hashrate is estimated from chain work and block times.
