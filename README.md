> BTCN2 v4.2.0 configures the ticket V3 mainnet hard fork at block 18,924. Read [release notes and verification limits](doc/v4.2/RELEASE_NOTES.md) before upgrading.

# BTCN2 Core V4.1

BTCN2 (BTC Native2) V4.1 is a Bitcoin Core-derived full node and Qt wallet with unchanged BTCN2 mainnet consensus and decentralized peer discovery.

V4.1 adds Bootstrap Invite, peer exchange, persistent peer storage, LAN discovery, inbound reachability reporting, automatic port-mapping support, and optional bundled Tor networking. Every reachable node can become a potential bootstrap node; no developer-owned server or website is required for normal peer propagation.

Genesis, network identity, serialization, SHA-256d, RandomX ticket format, difficulty, block timing, rewards, supply, addresses, and wallet formats retain the V4 parameters. The checkpoint development update changes when historical RandomX tickets are verified: the experimental checkpoint mode can provisionally accept history before its background audit completes. Header synchronization is not proof that those tickets are valid.

## Windows maintenance prerelease (2026-12-05)

The [maintenance prerelease](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.1.0-explorer-fix-20261205) updates Qt's remembered V4 default directory to V4.1, changes mainnet address examples to `btn21`, and lets Mining Studio select and persist its own available Tor port pair. It does not adopt or stop an unrelated Tor process. The latest update separates block synchronization from the independent RandomX audit and fixes standalone Qt Tor-cache extraction while an older Tor executable is running. Unicode Tor support and Studio checkpoint defaults from the previous update are retained. The separate windowless miner remains available. The Qt Explorer now searches block heights/hashes, decoded TXIDs and local address UTXOs, retaining results until Overview is selected. See the [Explorer update notes](doc/v4.1/BTCN2_EXPLORER_UPDATE_20261205.md) for verification and upgrade details.

New Qt builds enable dynamic checkpoints by default, including a double-click launch. Mining Studio now also defaults to enabled when no choice is saved, while preserving a saved `false`. The standalone daemon and Background Miner retain their disabled defaults. Use `-dnadynamiccapacitycheckpoint=0` or the corresponding configuration setting to disable the Qt mode. See the [checkpoint guide and verification record](doc/v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md) before enabling provisional historical validation. Historical Phase 5-9 results below do not certify this experimental validation path.

## Current status

This repository and its prerelease assets are publicly available for review and testing. The Windows binaries are not Authenticode-signed. Verify SHA-256 checksums before running them.

The public/mainnet release is not yet marked ready: clean-Windows execution, extended external-network coverage, and the seven-day soak test remain pending. Mainnet is not reset and no new genesis is created.

## Whitepaper

Read the [BTCN2 Whitepaper V1.0](doc/v4.1/BTCN2-Whitepaper-V1.0.pdf) for the versioned project design. See the [checkpoint development guide](doc/v4.1/BTCN2_V41_DYNAMIC_CHECKPOINT.md) for the behavior and verification limitations of the current experimental binaries.

## Install on Windows

Download `BTCN2-V4.1-Windows-x64.zip` from the [maintenance release](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.1.0-explorer-fix-20261205), extract it to a new directory, and run `btcnative2-qt.exe`. The standalone `BTCN2-Qt-V4.1.exe` includes static Qt and embedded Tor. Do not copy another node's wallet, peer database, logs, configuration or private keys.

The Core archive includes the Qt wallet, daemon, CLI, Tor runtime, documentation and third-party notices. The native executables use static Qt and C/C++ runtimes. Runtime data is created outside the package. The Windows default data directory is `%LOCALAPPDATA%\BTCNative2-V4.1`; blocks use its `blocks` subdirectory unless configured otherwise. Explicit custom data directories remain supported.

Existing V4 data is not moved or deleted. An onion identity is stored in the node's `onion_v3_private_key` file. When moving your own bootstrap host to a different directory, back up both directories and preserve that host's key if its published address must remain unchanged. Never distribute this key to other nodes.

The Qt wallet starts on BTCN2 mainnet by default. For the isolated DNA private regtest network, use a separate data directory and start with:

```text
-regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1
```

Never point a test command at a live mainnet wallet or blockchain directory.

## Build and mine on Linux

Linux users can build the daemon, CLI, and optional Qt wallet directly from this repository. Mining uses the `dnacapacitymine` RPC; the Windows WPF Mining Studio is not required and does not run natively on Linux.

Follow the [BTCN2 V4.1 Linux mining guide](doc/v4.1/BTCN2_LINUX_MINING_GUIDE.md) for dependencies, compilation, Tor networking, wallet setup, synchronization checks, CPU mining, and clean shutdown.

## Decentralized discovery

The node uses Bitcoin Core's AddrMan and peer-exchange behavior as the normal peer source. Learned peers are persisted in the node data directory and restored after restart. A new node cannot discover the Internet from zero without at least one valid initial path: a Bootstrap Invite, an explicitly configured peer, a reachable bootstrap path, or LAN discovery on the same network.

Once connected, address relay and peer exchange allow the node to learn additional peers. The first node has no consensus privilege and is not a special authority. An isolated miner must not assume that its locally mined chain is the network chain.

- [Network discovery](doc/v4.1/BTCN2_NETWORK_DISCOVERY.md)
- [Peer exchange](doc/v4.1/BTCN2_PEER_EXCHANGE.md)
- [First-node guide](doc/v4.1/BTCN2_FIRST_NODE_GUIDE.md)
- [Bootstrap Invite V1](doc/v4.1/BTCN2_BOOTSTRAP_INVITE_V1.md)

## Bootstrap Invite

A Bootstrap Invite is a versioned, Base64URL-encoded list of peer endpoints for one BTCN2 network. It contains the network identifier, genesis hash, endpoints, and optional creation/expiry times. It never contains a wallet private key, seed phrase, RPC password, API token, or blockchain data.

In the Qt wallet, open the node window, select **Network**, use **Create Invite** on a node with a reachable endpoint, and copy the result. On a new node, paste it into the Bootstrap Invite field and choose **Import Invite**. Core validates the network and genesis before adding the endpoints to AddrMan and persistent manual connections.

RPC equivalents:

```bash
bitcoin-cli createbootstrapinvite '[]' 3600 false
bitcoin-cli importbootstrapinvite "btcn2-bootstrap-v1:..." false
bitcoin-cli getnetworkdiscoveryinfo
```

The endpoint list is taken from runtime configuration. An invite may reveal public IP addresses; share it only with intended participants. Private/LAN endpoints require explicit local-use permission and are not accepted as public discovery by default.

## Tor

The Qt package includes Tor and can start it automatically when `tor/tor.exe` is present. Bundled Tor uses local SOCKS/control ports and onion-only networking, allowing outbound connections without opening the P2P port on the router. The node's `.onion` address remains stable only while its Tor identity data is preserved.

Tor does not discover a network with no initial peer. The node still needs a valid Bootstrap Invite, configured peer, or available bootstrap path. Tor adds latency and does not replace consensus validation or peer-diversity checks.

To disable automatic Tor for a controlled test, use `-autotor=0`. Do not combine an existing proxy/Tor configuration with bundled Tor unless you intentionally manage process and port ownership.

## Mining Studio

`BTCN2-Mining-Studio-V4.1.exe` starts the full node and provides SHA-256d and RandomX capacity-ticket mining controls. The portable package is useful when inspecting or modifying the included scripts.

Download either Mining Studio asset from the [maintenance prerelease](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.1.0-explorer-fix-20261205). Start the node and wait for peer discovery and synchronization before mining. Mining while isolated can produce blocks on a partitioned chain.

To test the newer checkpoint build on the DNA private regtest chain, follow [Mining Studio regtest: setup, launch, synchronization, and mining](doc/v4.1/BTCN2_MINING_STUDIO_REGTEST.md). It uses a separate wallet/data directory and includes commands for the latest prerelease, Tor peers, and background RandomX monitoring.

The Stratum Bridge is distributed separately as `BTCN2-V4.1-Stratum-Bridge.zip`. Its optional GUI requires Python 3.10+ with tkinter; the bridge connects mining hardware to the BTCN2 node and does not change consensus.

## Background miner for Windows

`BTCN2-V4.1-BackgroundMiner.zip` runs a node and CPU miner without a window or tray icon. Its visible processes are `LedgerWorker.exe` and `ComputeWorker.exe`; metadata identifies BTCN2. It uses its own default datadir and does not register Windows startup. See the [startup, status and shutdown guide](contrib/dna/background-miner/README-BACKGROUND.md).

## Verify checksums

Download `RELEASE_SHA256SUMS.txt` from the same release and verify the files in PowerShell:

```powershell
Get-FileHash .\BTCN2-Qt-V4.1.exe -Algorithm SHA256
Get-FileHash .\BTCN2-V4.1-Windows-x64.zip -Algorithm SHA256
Get-FileHash .\BTCN2-Mining-Studio-V4.1.exe -Algorithm SHA256
Get-FileHash .\BTCN2-Mining-Studio-V4.1-portable.zip -Algorithm SHA256
Get-FileHash .\BTCN2-V4.1-Stratum-Bridge.zip -Algorithm SHA256
Get-FileHash .\BTCN2-V4.1-BackgroundMiner.zip -Algorithm SHA256
```

Do not run an asset whose digest does not match the release manifest.

## Test status

Verified in the V4.1 development cycle:

- Phase 2 decentralized discovery implementation completed with Bootstrap Invite, peer exchange, persistent cache, LAN discovery, and recovery paths.
- Phase 5 regtest passed targeted discovery, four-node recovery, address relay, wallet restart, SHA-256d and RandomX tests; the full `test_bitcoin` run passed 734/734 cases.
- Phase 6 Tor multi-node topology passed. The complete external IPv4/IPv6/NAT/CGNAT matrix and seven-day soak remain pending.
- Phase 7 V4/V4.1 compatibility and frozen consensus fingerprints passed; mainnet contained genesis only at that historical stage.
- Phase 8 source, history, archive, PE metadata, Tor, Invite, LAN, and privacy audits completed with documented limitations.
- Phase 9 Core, CLI, wallet, Qt Wallet, Mining Studio OneFile/portable, and Stratum assets passed dependency, checksum, archive, privacy-string, and fresh-data smoke checks.

Subsequent maintenance verification passed 57 focused DNA test cases with 3,019 assertions, checkpoint/restart and background RandomX checks, packaged Studio startup, Tor port-collision recovery and native Qt startup. Separate mainnet nodes matched the hash at height 8 and reported onion peer connections. These are targeted functional checks; they do not replace the pending extended network matrix or soak test. See the [maintenance verification scope](doc/v4.1/BTCN2_V41_MAINTENANCE_20261202.md).

Detailed evidence: [Phase 5](doc/v4.1/BTCN2_V41_PHASE5_REGTEST.md), [Phase 6](doc/v4.1/BTCN2_V41_PHASE6_TESTNET.md), [Phase 9 build](doc/v4.1/BTCN2_V41_PHASE9_CLEAN_BUILD.md), and the [release checklist](doc/v4.1/BTCN2_V41_RELEASE_CHECKLIST.md).

## Build from source

Install Visual Studio 2022 with C++ build tools, CMake 3.22 or later, and vcpkg. Set `VCPKG_ROOT` and use a separate build directory:

```powershell
cmake --preset vs2022-static -B build-v41
cmake --build build-v41 --config Release --target btcnative2d bitcoin-cli bitcoin-wallet btcnative2-qt
```

Do not reuse a V4 data directory for development tests; use dedicated data and build directories.

## Contributing and license

Report bugs and suggest changes in [Issues](https://github.com/btcnative2/BTCN2-Core/issues). In pull requests, include the version, network mode, data-directory policy, and verification steps. See [CONTRIBUTING.md](CONTRIBUTING.md) and the [testing documentation](test/README.md).

BTCN2 Core retains the [MIT license](COPYING) and copyright notices from [Bitcoin Core](https://github.com/bitcoin/bitcoin).
