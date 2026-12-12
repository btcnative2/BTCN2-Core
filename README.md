# BTCN2 Core V4.2.2 + Web V0.9.6 Preview

This preview adds signed mining reports, `getminingnetworksummary`, and matching live mining statistics in Qt's embedded Web. Managed Web mining and the official Linux Stratum bridge require successful local publication through the compatible Core RPC; this does not change consensus. Clicking **BTCN2 Web** extracts the bundled V0.9.6 runtime to the selected network data directory, checks GitHub for a newer **stable, complete Web runtime**, verifies its size and SHA-256, then opens the selected version. If the update is unavailable, Qt opens the bundled version. `-autowebupdate=0` disables this check. Qt/Core binaries do not update themselves, and prereleases are excluded from automatic Web updates. The stable V4.2.2 release remains available separately.

No consensus, Genesis, blockchain, wallet or mining rule changes are included in this preview.

## Stable V4.2.2 information

**BTC Native2 — Proven algorithms. A different mining architecture.**

V4.2.2 continues the existing BTCN2 mainnet, retains persistent, opt-in public Community messaging, and adds adaptive Hybrid CPU mining. The Windows Qt executable includes BTCN2 Web V0.9.3 and extracts it into the selected network data directory when you click **BTCN2 Web**. Hybrid divides CPU workers between RandomX ticket generation and SHA-256d scanning. It does not control ASIC, Bitaxe or LAN workers. This release does not change consensus, Genesis, blockchain history or mining rules. The V4.2.0 Capacity Ticket V3 activation remains at block **18,924**.

## Download and documentation

- [Linux build guide](BUILD-LINUX.md) for Ubuntu/Debian daemon and CLI
- [Linux Stratum V3 guide](STRATUM-LINUX.md) for independent ASIC/Bitaxe mining
- [V4.2.2 Windows release](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.2)
- [V4.2.2 release notes](RELEASE_NOTES_V4.2.2.md)
- [Web V0.9.3 source and standalone runtime](https://github.com/btcnative2/BTCN2-Web/releases/tag/v0.9.3)
- [V4.2.0 mining and consensus release](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.0)
- [Documentation index](doc/README.md)
- [V4.2.0 verification status](doc/v4.2/BTCN2_V42_VERIFICATION_STATUS.md)

Verify `CORE_RELEASE_SHA256SUMS.txt` before running a V4.2.2 asset. The Windows executables are unsigned. Do not use a V4.1 node to follow the chain after the V3 activation height.

## Mainnet facts

- Existing genesis and chain history are retained.
- Existing emission schedule is retained.
- SHA-256d difficulty retargeting remains Bitcoin-style at 2,016 blocks and 10-minute target spacing.
- Ticket V1 is required before block 18,924.
- Ticket V3 is required at and after block 18,924.
- Ticket V2 remains restricted to isolated laboratory regtest.

V3 permits the configured version-rolling mask `0x1fffe000`, two trailing coinbase extranonce bytes, and an anchored 16-second timestamp window. Its nominal search capacity is `2^68` headers per ticket versus `2^36` for V1. Nominal capacity is a protocol bound, not a measurement of practical hashrate, ticket-generation speed, network latency, stale shares, or block probability.

## Windows

The V4.2.2 package contains `btcnative2-qt.exe`, `bitcoin-cli.exe` and `btcnative2d.exe`. Qt includes bundled Tor and Web V0.9.3. Run Qt directly; the CLI and daemon are optional. The Stratum V3 bridge remains available in the [V4.2.0 package](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.0). For node and mining setup, see the [Windows quick start](doc/v4.2/BTCN2_V42_QUICK_START.md).

## Positioning

Every valid block matters. Every real contribution counts. BTCN2 focuses on development, mining, verification, participation, and practical utility. It makes no profitability, exchange, price, pool, or decentralization guarantee.

## License

BTCN2 Core is released under the [MIT license](COPYING). See [contributing](CONTRIBUTING.md) and the [documentation index](doc/README.md).
