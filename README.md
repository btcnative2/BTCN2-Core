# BTCN2 Core V4.2.0

**BTC Native2 — Proven algorithms. A different mining architecture.**

V4.2.0 continues the existing BTCN2 mainnet and activates the Capacity Ticket V3 consensus rules at block **18,924**. It does not create a new genesis block or reset the blockchain.

## Download and documentation

- [V4.2.0 release assets](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.0)
- [Release notes](doc/v4.2/RELEASE_NOTES.md)
- [Documentation index](doc/README.md)
- [V4.2.0 verification status](doc/v4.2/BTCN2_V42_VERIFICATION_STATUS.md)

Verify `RELEASE_SHA256SUMS.txt` before running an asset. The Windows executables are unsigned. Do not use a V4.1 node to follow the chain after the V3 activation height.

## Mainnet facts

- Existing genesis and chain history are retained.
- Existing emission schedule is retained.
- SHA-256d difficulty retargeting remains Bitcoin-style at 2,016 blocks and 10-minute target spacing.
- Ticket V1 is required before block 18,924.
- Ticket V3 is required at and after block 18,924.
- Ticket V2 remains restricted to isolated laboratory regtest.

V3 permits the configured version-rolling mask `0x1fffe000`, two trailing coinbase extranonce bytes, and an anchored 16-second timestamp window. Its nominal search capacity is `2^68` headers per ticket versus `2^36` for V1. Nominal capacity is a protocol bound, not a measurement of practical hashrate, ticket-generation speed, network latency, stale shares, or block probability.

## Windows

The distributed package provides a Qt wallet/full node, embedded Tor, and a standalone Stratum V3 bridge. It does not require a separate daemon, CLI, Mining Studio, or Python installation. Start with the launch scripts included in the package and follow the [Windows quick start](doc/v4.2/BTCN2_V42_QUICK_START.md).

## Positioning

Every valid block matters. Every real contribution counts. BTCN2 focuses on development, mining, verification, participation, and practical utility. It makes no profitability, exchange, price, pool, or decentralization guarantee.

## License

BTCN2 Core is released under the [MIT license](COPYING). See [contributing](CONTRIBUTING.md) and the [documentation index](doc/README.md).
