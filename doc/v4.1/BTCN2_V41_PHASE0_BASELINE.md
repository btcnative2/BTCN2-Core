# BTC Native2 V4.1 Phase 0 Baseline

Date: 2026-11-28

This report records the immutable starting point for BTCN2 V4.1 development. It is evidence, not a release claim.

## Source baseline

- Repository: `BTCN2-Core`
- Upstream remote: `https://github.com/bitcoin-native2/BTCN2-Core.git`
- Baseline commit: `fecd2a6d88a46ed31662f569212828dab55f26c4`
- Baseline branch: `main`
- Development branch: `development/v4.1-decentralized-discovery`
- Development worktree: `BTCN2-Core-V4.1-dev`
- Separate build tree: `BTCN2-Core-V4.1-build`
- Separate runtime data directory reserved for V4.1: `BTCN2-V4.1-data`

The original V4 worktree was not modified. The running V4 node and Mining Studio were not stopped or reconfigured.

## Recoverable backup

Backup directory: `BTCN2-V4-backup-20261128-fecd2a6`

| Artifact | SHA-256 | Result |
| --- | --- | --- |
| `BTCN2-Core-V4-all-refs.bundle` | `DDD923AAE7AD0B98A612BB8E669B10585E7565E52BA4997EAE5585C858F96E57` | `git bundle verify` passed; complete history |
| `BTCN2-Core-V4-fecd2a6-source.zip` | `D89BD0EFF6CAC4FD9651D39CACE19C12CF4AB5C555212D2AEB86B0F8A76E96D8` | Source archive created from baseline commit |
| `git-config.backup` | `59A75E0105C04CFF5AA7CCE7348E771173B084A355160A3DFCCBD5242845A93A` | Repository configuration backup |

A restore clone made from the bundle resolved to the exact baseline commit.

## Consensus fingerprint

These files are frozen for the network-discovery work. Any later change requires an explicit consensus review and is outside V4.1 discovery scope.

| File | SHA-256 |
| --- | --- |
| `src/kernel/chainparams.cpp` | `97F58661BA72FD076EFE94F5B5E04E9432001BF48D52B06A040229EA70C44FD4` |
| `src/consensus/params.h` | `4D9677388B39833E2E8A95783CD77A17B1F85DB4FF021F079E7D9E760584F8F4` |
| `src/pow.cpp` | `7C3FD1E0F4280064CAB97FE90F3CEF3F7BD233CB8EF19965212870F2130AFB0B` |
| `src/validation.cpp` | `93F899B7F21D84AC42612FF1B34C0B34952A0C65C61CDB5A380DD56E9592BA73` |
| `src/primitives/block.h` | `F74900D23E1794A533B5EEBE6956855D8006EA5366B98E06292D5FD28C7A8DA1` |
| `src/primitives/transaction.h` | `A64AC1B85D7BE26CF46204B5172DB4CBC67DA15E199F1537B656C3D89EB2BEB7` |
| `src/dna/rx_history.cpp` | `F11E566755C026068C37E698601454BB54447A606A6EB7E8F1E71C247FEFA275` |

Mainnet baseline values observed in `src/kernel/chainparams.cpp`:

- Genesis hash: `0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb`
- Genesis merkle root: `7c18a4daa5b4af5bbce32b5c4b365a9f2b2a8896b5a5f219394bb5283cc92234`
- Message start: `c6 b2 42 16`
- Default P2P port: `19432`
- Target spacing: 600 seconds
- Difficulty interval: 2016 blocks
- RandomX capacity ticket enforcement: enabled
- Mainnet DNS seeds: none
- Mainnet fixed seeds: none

## Existing implementation inventory

The current Core already provides the following and V4.1 must reuse them:

- `AddrMan` tried/new tables, diversity, collision handling, expiry, selection and serialization.
- `peers.dat` load, periodic persistence, clean-shutdown persistence and corruption handling.
- `anchors.dat` persistence.
- `version`, `verack`, `sendaddrv2`, `getaddr`, `addr`, `addrv2`, `ping` and `pong`.
- Address relay rate limits and peer address processing.
- Outbound connection selection, retry and backoff.
- Manual peers through `addnode`, `getaddednodeinfo` and `disconnectnode`.
- Network RPCs including `getpeerinfo`, `getnetworkinfo`, `getnodeaddresses` and `getaddrmaninfo`.
- Public endpoint inputs through `-externalip`, interface discovery through `-discover`, and listening through `-listen`.
- Optional PCP/NAT-PMP port mapping through `-natpmp`.
- Qt peer table, network console, QR rendering, and single-instance IPC.

Source ownership reviewed for Phase 1:

| Source area | Existing responsibility | V4.1 decision |
| --- | --- | --- |
| `src/net.cpp`, `src/net.h` | Sockets, listeners, local addresses, connection selection, one-shot/manual peers, anchors and address persistence scheduling | Reuse; expose only narrow hooks required by the Core discovery service |
| `src/net_processing.cpp`, `src/net_processing.h` | Handshake, address relay, `getaddr`, `addr/addrv2`, validation and rate limiting | Reuse unchanged at wire level |
| `src/addrman.cpp`, `src/addrman.h` | Peer quality, tried/new buckets, selection, diversity and serialization | Reuse as the only learned-peer store |
| `src/addrdb.cpp` | `peers.dat` and `anchors.dat` disk I/O | Preserve formats and crash-safe behavior |
| `src/init.cpp` | Network arguments, listener startup, AddrMan loading and node lifecycle | Register discovery options/service without altering chain startup |
| `src/chainparams.cpp`, `src/kernel/chainparams.cpp`, `src/chainparamsseeds.h` | Network selection, consensus/network identity and seed lists | Frozen; no discovery feature may change these values |
| `src/rpc/net.cpp` | Peer/network RPC surface | Add a minimal discovery RPC surface backed by Core |
| `src/qt/` | GUI lifecycle, peer table, RPC console, options, QR and single-instance handling | Add a client view only; never launch a competing node for the same data directory |
| `contrib/dna/` | Mining controller, private-network launch and bootstrap peer input | Migrate to Core discovery RPC and remove mandatory personal peer files |
| `contrib/native2/` | Windows Qt launch, mesh, packaging and network helpers | Remove personal defaults; retain optional user-configured transports |
| Mining Studio/OneFile | UI wrapper and packaged Core/controller payload | Consume the shared Core service; do not add another peer database |
| Mesh/Tailscale/Stratum | Optional transport/mining helpers | Keep opt-in and independent of mandatory discovery |

The dynamic checkpoint and RandomX validation paths in `src/validation.cpp` and `src/dna/` were identified as consensus-sensitive and are explicitly outside the discovery implementation.

Missing from the baseline:

- Versioned Bootstrap Invite format and parser.
- Core-owned discovery status model.
- Invite import/export RPC and UI.
- Verified bootstrap-readiness classification.
- Optional LAN discovery.
- A shared discovery interface used by Core, Qt and Mining Studio.

## Baseline build and tests

Clean static Windows Release configuration succeeded with Qt 6.8.2, wallet and tests enabled. The following targets built successfully in the separate build tree:

- `btcnative2d.exe`
- `bitcoin-cli.exe`
- `btcnative2-qt.exe`
- `test_bitcoin.exe`

Baseline unit-suite results:

| Suite | Result |
| --- | --- |
| `addrman_tests` | PASS |
| `net_tests` | PASS |
| `pcp_tests` | PASS |
| `pow_tests` | PASS |
| `dna_tests` | PASS |
| `dna_randomx_tests` | PASS |
| `net_peer_connection_tests` | FAIL, reproducible access violation at `net_peer_connection_tests.cpp:97` |

The peer-connection failure exists before V4.1 implementation and must be diagnosed before network-discovery changes can be accepted. It must not be hidden by changing or disabling the test.

## Personal bootstrap findings

Tracked source currently contains personal bootstrap data in the following areas:

- `contrib/dna/bootstrap-peers.txt`
- `contrib/native2/windows/btcn2-peers.txt`
- `contrib/native2/windows/ipv6-bootstrap-peers.txt`
- `contrib/native2/windows/btcn2-mesh-config.json`
- related Windows launch, test and packaging scripts

Removal is planned for Phase 2. No user data or active local configuration will be deleted.

## Test-network warning

The standard `testnet` and `testnet4` parameter classes still identify upstream Bitcoin test networks. BTCN2 private testing currently uses isolated regtest/private-network parameters. V4.1 tests must not connect to public Bitcoin testnet. A dedicated BTCN2 test network would require a separately approved chain-parameter design and is not silently introduced by this work.
