# BTC Native2 documentation

This index groups project guidance while preserving versioned paths used by releases and build tooling. Check the [latest release](https://github.com/btcnative2/BTCN2-Core/releases/latest) for its exact Core and Web versions.

## Core V4.2.3

- [V4.2.3 release notes, build provenance, validation and upgrade instructions](../RELEASE_NOTES_V4.2.3.md)
- [Download Core V4.2.3 for Windows](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.3)
- [Independent Stratum V3 bridge for Windows](https://github.com/btcnative2/BTCN2-Core/releases/download/v4.2.3/BTCN2-Stratum-V3.exe) · [SHA-256 checksum](https://github.com/btcnative2/BTCN2-Core/releases/download/v4.2.3/BTCN2-Stratum-V3-SHA256SUMS.txt)
- [Linux daemon and CLI build](../BUILD-LINUX.md) · [Linux Stratum V3 guide](../STRATUM-LINUX.md)

The Windows release includes Core Qt, daemon and CLI. The standalone Windows Stratum bridge is a separate asset. Linux users can build the daemon and CLI from source and run the bridge without Qt or Web. The bridge was tested with simulated S19 and Bitaxe clients; physical ASIC and Bitaxe hardware remain unverified. Stratum share acceptance alone does not confirm a block on mainnet.

## Getting Started

- [Windows quick start](v4.2/BTCN2_V42_QUICK_START.md)
- [Upgrade guide](v4.2/BTCN2_V42_UPGRADE_GUIDE.md)
- [Verification status](v4.2/BTCN2_V42_VERIFICATION_STATUS.md)
- [V0.9.6 Build 001 source provenance](v4.2/BUILD_PROVENANCE_V096_B001.md)

## Windows

- [Qt wallet and full node](v4.2/BTCN2_V42_QUICK_START.md)
- [Wallet migration and recovery](v4.2/BTCN2_V42_WALLET_MIGRATION.md)

## Linux

- [Build daemon and CLI](../BUILD-LINUX.md)
- [Run a headless node](../BUILD-LINUX.md#start-a-node)
- [Tor and node operation](v4.2/BTCN2_V42_LINUX_GUIDE.md)
- [Local RPC and Stratum V3](../STRATUM-LINUX.md)

Linux Core and the bridge work without Qt or Web. Ubuntu 24.04 and simulated Stratum clients were tested; Debian distributions and physical ASIC/Bitaxe devices need separate verification.

## Mining

- [ASIC and Bitaxe guide](v4.2/BTCN2_V42_ASIC_MINING_GUIDE.md)
- [Linux Stratum V3 bridge](../STRATUM-LINUX.md)
- [Capacity Ticket V3](v4.2/BTCN2_V42_CAPACITY_TICKET_V3.md)

## Architecture

- [Capacity Ticket V3](v4.2/BTCN2_V42_CAPACITY_TICKET_V3.md)
- [Historical whitepaper V1.0](v4.1/BTCN2-Whitepaper-V1.0.pdf)

The historical whitepaper describes an earlier ticket architecture and is not a complete V3 specification.

## Network & Tor

- [Network discovery](v4.1/BTCN2_NETWORK_DISCOVERY.md)
- [Tor operation](tor.md)
- [Synchronization and RandomX audit](v4.2/BTCN2_V42_SYNC_TROUBLESHOOTING.md)

## RPC

- [JSON-RPC interface](JSON-RPC-interface.md)
- [Local RPC and cookie authentication](../STRATUM-LINUX.md)

## Troubleshooting

- [Synchronization](v4.2/BTCN2_V42_SYNC_TROUBLESHOOTING.md)
- [Wallet migration](v4.2/BTCN2_V42_WALLET_MIGRATION.md)
- [Report an issue](https://github.com/btcnative2/BTCN2-Core/issues)

## Historical Documentation

- [V4.2.0 release notes](v4.2/RELEASE_NOTES.md)
- [V4.1 documents](v4.1/)
- [Earlier upstream release notes](release-notes/)

Versioned guides remain at their original paths so release links keep working. Review their version label before following commands. Never publish wallet seeds, private keys, RPC cookies, Tor identity files, or worker passwords in an issue.
