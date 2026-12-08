# BTCN2 documentation

BTCN2 (BTC Native2) is an independent, open-source Proof-of-Work blockchain derived from Bitcoin Core. It combines SHA-256d block mining with RandomX Capacity Tickets.

Project language: **BTC Native2 — BTCN2**. The current release is **V4.2.0 — A New Chapter, Not a New Genesis**. V4.2.0 continues the existing mainnet: it keeps the genesis block, blockchain history, emission schedule, and SHA-256d difficulty retarget schedule.

## Current release — V4.2.0

- [Release notes](v4.2/RELEASE_NOTES.md)
- [GitHub release assets](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.0)
- [Quick start](v4.2/BTCN2_V42_QUICK_START.md)
- [Upgrade guide](v4.2/BTCN2_V42_UPGRADE_GUIDE.md)
- [Verification status and limitations](v4.2/BTCN2_V42_VERIFICATION_STATUS.md)

The Windows release contains the Qt wallet/full node, embedded Tor, the standalone Stratum V3 bridge, launch scripts, checksums, and notices. The distributed package does not require a separate daemon, CLI, Mining Studio, or Python installation.

## Mainnet consensus upgrade

The mainnet fork activates at height **18,924**. Blocks before activation require ticket V1. Blocks at and after activation require ticket V3. Ticket V2 is restricted to an isolated laboratory regtest profile. Older nodes may reject V3 blocks and must be upgraded before following the fork.

- [Capacity Ticket V3 architecture](v4.2/BTCN2_V42_CAPACITY_TICKET_V3.md)
- [ASIC mining guide](v4.2/BTCN2_V42_ASIC_MINING_GUIDE.md)

V3 expands the nominal header search space. This is not a guarantee of decentralization, equal mining opportunity, profitability, or resistance to large farms or profit-switching pools.

## Quick start and operation

- [Windows quick start](v4.2/BTCN2_V42_QUICK_START.md)
- [Windows upgrade guide](v4.2/BTCN2_V42_UPGRADE_GUIDE.md)
- [Qt wallet and full node](v4.2/BTCN2_V42_QUICK_START.md#qt-wallet-and-full-node)
- [Standalone Stratum V3 Bridge](v4.2/BTCN2_V42_ASIC_MINING_GUIDE.md)
- [Synchronization troubleshooting](v4.2/BTCN2_V42_SYNC_TROUBLESHOOTING.md)
- [Wallet migration and recovery](v4.2/BTCN2_V42_WALLET_MIGRATION.md)

## Architecture

- [Capacity Ticket V3](v4.2/BTCN2_V42_CAPACITY_TICKET_V3.md)
- [Network discovery and Tor](v4.1/BTCN2_NETWORK_DISCOVERY.md)
- [Synchronization and background RandomX verification](v4.2/BTCN2_V42_SYNC_TROUBLESHOOTING.md)
- [Blockchain Explorer maintenance notes](v4.1/BTCN2_EXPLORER_UPDATE_20261205.md)

## Linux and development

- [Linux build and operation](v4.2/BTCN2_V42_LINUX_GUIDE.md)
- [Regtest and development testing](v4.1/BTCN2_V41_TEST_PLAN.md)
- [Testing documentation](../test/README.md)
- [Contributing](../CONTRIBUTING.md)

The isolated DNA capacity-ticket regtest profile is for development only. Regtest coins and laboratory ticket formats do not transfer to mainnet.

## Wallets and historical documentation

- [Wallet migration](v4.2/BTCN2_V42_WALLET_MIGRATION.md)
- [Whitepaper V1.0](v4.1/BTCN2-Whitepaper-V1.0.pdf)
- [V4.1 documentation index](v4.1/)

V4.1 is a previous consensus release. Its Mining Studio, dynamic checkpoint, bootstrap, explorer, Linux, and verification documents are retained as historical material. The V1 whitepaper describes the earlier Capacity Ticket architecture and does not fully describe V3. Mining Studio V4.1 is not advertised as compatible with mainnet after V3 activation.

## Verification status and limitations

Documentation distinguishes source inspection, compilation, historical V4.1 testing, isolated regtest testing, V4.2 activation testing, mainnet ASIC interoperability, and independent review. See [V4.2 verification status](v4.2/BTCN2_V42_VERIFICATION_STATUS.md). The activation-boundary, multi-node, reorg, reindex, clean-machine, and mainnet ASIC interoperability scenarios for V4.2 are not verified in the release record. Known bridge stale-share behavior remains documented.

## Troubleshooting and support

Report reproducible issues in the [GitHub issue tracker](https://github.com/btcnative2/BTCN2-Core/issues). Include the release, network profile, block/header heights, relevant RPC output, and redacted logs. Never publish private keys, seed phrases, wallet passwords, RPC cookies, Tor identity files, private endpoints, or worker passwords.

## License and attribution

BTCN2 Core is distributed under the [MIT license](../COPYING). Bitcoin Core and third-party attribution notices remain applicable.
