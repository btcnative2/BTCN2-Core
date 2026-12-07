# BTCN2 Core documentation

BTCN2 (BTC Native2) is a Bitcoin Core-derived blockchain with SHA-256d block mining and RandomX capacity tickets. This directory contains BTCN2 setup, networking, mining, wallet, build, and development documentation.

Start with the [project README](../README.md). Download BTCN2 binaries from the [project releases](https://github.com/btcnative2/BTCN2-Core/releases); Bitcoin Core downloads do not run the BTCN2 chain. The repository and prerelease assets are public and available for review and testing.

## Windows setup

The [Windows maintenance prerelease](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.1.0-explorer-fix-20261205) contains:

| Asset | Purpose |
| --- | --- |
| BTCN2-Qt-V4.1.exe | Standalone Qt wallet/full node with static Qt and embedded Tor |
| BTCN2-V4.1-Windows-x64.zip | Qt, daemon, CLI, Tor runtime, and documentation |
| BTCN2-Mining-Studio-V4.1.exe | Mining Studio one-file launcher with an extracted node/miner runtime |
| BTCN2-Mining-Studio-V4.1-portable.zip | Complete Studio package with editable scripts |
| BTCN2-V4.1-Stratum-Bridge.zip | Separate Stratum bridge package |
| BTCN2-V4.1-BackgroundMiner.zip | Separate windowless node/CPU miner; see its included guide |
| RELEASE_SHA256SUMS.txt | SHA256 checksums for the assets in that release |

Download the checksum manifest from the same release and compare each asset's hash before running it:

    Get-FileHash .\BTCN2-Qt-V4.1.exe -Algorithm SHA256
    Get-FileHash .\BTCN2-Mining-Studio-V4.1.exe -Algorithm SHA256

These Windows binaries are unsigned. The checkpoint build is experimental; consult its [behavior and verification record](v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md) to understand the provisional validation enabled by default in the updated Qt.

### Qt wallet and full node

The standalone download is named BTCN2-Qt-V4.1.exe; the client inside the Core archive is named btcnative2-qt.exe. Opening Qt without a network flag selects BTCN2 mainnet. On a new installation, select the data directory and allow the node to connect to a reachable BTCN2 peer.

Bundled Tor starts automatically by default in the current Qt package. Onion connectivity requires a working Internet connection, an accurate system clock, and an initial peer/bootstrap path. Keep the wallet, chain data, RPC cookie, and Tor identity private. Allow shutdown to complete before replacing executables or reusing the data directory.

Qt's default Windows datadir is `%LOCALAPPDATA%\BTCNative2-V4.1`. The maintenance update corrects a remembered V4 default without moving or deleting the old files. If a bootstrap host changes datadir, retain its own `onion_v3_private_key` to preserve its onion address. See the [maintenance notes](v4.1/BTCN2_V41_MAINTENANCE_20261202.md).

The Core package also contains btcnative2d.exe and bitcoin-cli.exe. The latter is a retained executable name for the BTCN2 RPC client. Use -help for available arguments, and connect the CLI to the same data directory, chain, and RPC port as the node.

### Mining Studio

Mining Studio starts a BTCN2 node and CPU mining worker. RandomX finds a capacity ticket, and SHA-256d searches the header space authorized by that ticket. RandomX does not create a separate block reward.

When another process occupies Studio's Tor ports, the maintenance build selects an available loopback pair and saves it under the node's datadir. It retains ownership checks and leaves the other process running. Close the old Studio window and open the updated executable after upgrading.

- [Block synchronization and independent RandomX audit progress](v4.1/BTCN2_SYNC_PROGRESS.md)
- [Mining Studio setup, networking, and mining controls](../contrib/dna/README-CAPACITY-V4.md)
- [Mining Studio DNA regtest: configuration and launch commands](v4.1/BTCN2_MINING_STUDIO_REGTEST.md)
- [Linux mining without the Windows Studio](v4.1/BTCN2_LINUX_MINING_GUIDE.md)

Use separate data directories for Studio and Qt. Wait for synchronization and review audit progress before mining on an existing chain. In Studio, stop mining, wait for the current round to finish, and stop the node before upgrading its runtime. Closing the Studio window alone may leave mining and the node running.

## Network profiles and regtest

BTCN2 mainnet uses P2P port **19432** and RPC port **19431** by default. Studio launchers may explicitly select other local ports. The isolated DNA private regtest profile requires all three Core/Qt flags:

    -regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1

Create a separate directory before launching a regtest Qt node. Example for an extracted Core package, in PowerShell:

    $Qt = 'C:\BTCN2\btcnative2-qt.exe'
    $Data = 'C:\BTCN2\data\qt-regtest'
    New-Item -ItemType Directory -Force -Path $Data | Out-Null
    Start-Process -FilePath $Qt -ArgumentList @(
        "-datadir=$Data",
        '-regtest=1', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
        '-server=1', '-autotor=1'
    )

Adjust the executable path to the file you downloaded. DNA profile chain data is stored in the dna-private-testnet subdirectory. Regtest coins are test coins and do not transfer to mainnet.

For Studio, select "chain": "regtest" in its data directory's miner-ui-v4-network.json and use the [Studio regtest guide](v4.1/BTCN2_MINING_STUDIO_REGTEST.md). Its launcher does not accept the Core -regtest flag directly.

## Peer discovery, Bootstrap Invite, and Tor

A fresh node needs a reachable initial connection: a configured BTCN2 peer, Bootstrap Invite, an available bootstrap fallback, or LAN discovery. Connected nodes can learn addresses through peer exchange and persist them in peers.dat. Tor provides onion connectivity; it does not discover the BTCN2 network from nothing.

- [Network discovery](v4.1/BTCN2_NETWORK_DISCOVERY.md)
- [Bootstrap Invite format and usage](v4.1/BTCN2_BOOTSTRAP_INVITE_V1.md)
- [First-node and bootstrap guide](v4.1/BTCN2_FIRST_NODE_GUIDE.md)
- [Peer exchange and persistent address handling](v4.1/BTCN2_PEER_EXCHANGE.md)
- [Core Tor configuration reference](tor.md)

In Qt, open the node window's **Network** tab to create or import an invite. Invites identify the network and genesis; they do not grant consensus privileges. The corresponding RPCs are createbootstrapinvite, importbootstrapinvite, and getnetworkdiscoveryinfo. Use help followed by the command name in the RPC console for exact parameters.

Keep RPC on localhost or another explicitly secured interface. No router P2P port forwarding is required for onion-only connections. An onion address remains stable only while its underlying identity files are preserved.

## Synchronization and RandomX verification

The getblockchaininfo RPC reports blocks, headers, bestblockhash, and background audit progress. The getpeerinfo RPC lists active connections. Headers contain Merkle commitments, not the transactions themselves; transaction and UTXO processing still requires block bodies.

The optional -dnadynamiccapacitycheckpoint=1 mode uses the first completed best-header chain in a startup session as a provisional RandomX checkpoint. Blocks through that boundary can skip foreground RandomX validation while a background worker checks their tickets. Blocks above the session boundary receive full RandomX verification. Restarting can choose a new session checkpoint.

New Qt builds enable this mode by default; explicit `-dnadynamiccapacitycheckpoint=0` or configuration settings take precedence. The daemon and Mining Studio keep their existing defaults. A header checkpoint does not prove historical tickets valid. The randomx_header_checkpoint_height field reports the provisional boundary; randomx_background_height reports the independently audited active-chain height. Do not interpret initialblockdownload=false or matching block/header heights as completion of the RandomX audit.

See [checkpoint configuration, monitoring, and verification limitations](v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md).

## Whitepaper

- [BTCN2 Whitepaper V1.0 (PDF)](v4.1/BTCN2-Whitepaper-V1.0.pdf)

Use the source and checkpoint guide to determine the behavior of current development binaries; the whitepaper is a versioned design document.

## Build and development

The [Linux mining guide](v4.1/BTCN2_LINUX_MINING_GUIDE.md) describes building the daemon, CLI, and optional Qt client. Mining Studio is a Windows WPF application. Windows build guidance is also available in the [project README](../README.md).

The inherited technical references below remain useful for dependencies and implementation details. Some retain Bitcoin Core names and upstream examples; adapt executable paths, addresses, networks, and ports to BTCN2. They do not describe a runtime dependency on the Bitcoin network or guarantee a tested BTCN2 package for every listed platform.

- [Dependencies](dependencies.md)
- [Developer notes](developer-notes.md)
- [JSON-RPC interface](JSON-RPC-interface.md)
- [REST interface](REST-interface.md)
- [Configuration file reference (bitcoin.conf)](bitcoin-conf.md)
- [Managing wallets](managing-wallets.md)
- [PSBT support](psbt.md)
- [Internal design documents](design/)
- [Testing documentation](../test/README.md)
- [Contributing to BTCN2](../CONTRIBUTING.md)

## Verification status and support

Historical reports record the binaries and scenarios tested at that time. They do not automatically certify later checkpoint changes:

- [Current checkpoint verification record](v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md)
- [V4/V4.1 compatibility report](v4.1/BTCN2_V41_COMPATIBILITY_REPORT.md)
- [Regtest test plan](v4.1/BTCN2_V41_TEST_PLAN.md)
- [Phase 5 regtest report](v4.1/BTCN2_V41_PHASE5_REGTEST.md)
- [Phase 6 networking report](v4.1/BTCN2_V41_PHASE6_TESTNET.md)
- [Release checklist](v4.1/BTCN2_V41_RELEASE_CHECKLIST.md)

Report BTCN2-specific bugs in [this repository's Issues](https://github.com/btcnative2/BTCN2-Core/issues). Include the version, network profile, launch arguments with credentials removed, block/header heights, and relevant log excerpts. Do not post wallet keys, seed phrases, RPC credentials, or Tor identity files.

## License and attribution

BTCN2 Core is distributed under the [MIT license](../COPYING). Bitcoin Core, Satoshi Nakamoto, and third-party copyright notices remain applicable. See also [asset attribution](assets-attribution.md).

## 5 December 2026 maintenance update

- [Release privacy baseline](v4.1/BTCN2_RELEASE_PRIVACY.md)
- [Explorer maintenance notes](v4.1/BTCN2_EXPLORER_UPDATE_20261205.md)
- [Experimental Stratum submit/job cancellation fix](v4.1/BTCN2_STRATUM_SUBMIT_FIX_20261205.md)
- [Previous sync/Tor release notes](v4.1/BTCN2_V41_UPDATE_20261205.md)
- [Windows Unicode paths](v4.1/BTCN2_WINDOWS_UNICODE.md)
- [Dynamic checkpoints and background validation](v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md)

- [Experimental per-miner solo Stratum](v4.1/BTCN2_SOLO_STRATUM.md)
