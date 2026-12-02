# BTCN2 V4.1 Test Plan

## Gates

Each phase must preserve the consensus fingerprint and pass the previous phase. Results require logs or machine-readable output; unsupported external scenarios remain blocked, not simulated.

## Unit tests

- Invite canonical encoding and decoding.
- Size, endpoint-count and timestamp limits.
- Duplicate-key and duplicate-endpoint rejection.
- IPv4, IPv6 and hostname parsing.
- Wrong network/genesis rejection.
- Private, loopback, link-local and multicast policy.
- Discovery state transitions.
- No secrets in exported payload.
- Existing AddrMan, net, PCP, PoW, DNA and RandomX suites.

The existing `net_peer_connection_tests` access violation must be resolved or explained before acceptance.

## Regtest functional topology

Use four isolated data directories and unique P2P/RPC ports.

1. A starts with no bootstrap source and creates an invite.
2. B imports A and synchronizes.
3. C imports B and learns A/other addresses through normal exchange.
4. Stop A; B and C continue.
5. D imports C and joins without A.
6. Restart all nodes; verify recovery from `peers.dat`.
7. Corrupt a copied `peers.dat`; verify safe recovery without chain reset.
8. Partition and reconnect; verify normal chain selection.
9. Relay transactions and blocks.
10. Exercise SHA-256d mining and RandomX tickets unchanged.
11. Send/receive with wallets and verify restart compatibility.

Additional negative tests cover malformed invites, wrong networks, wrong genesis, stale endpoints, flooding, connection exhaustion and private-endpoint injection.

## Testnet phase

Do not use upstream Bitcoin testnet/testnet4. Select a BTCN2-specific isolated network only after confirming its chain parameters and data directory. Run the A/B/C/D topology across real IPv4, IPv6, NAT, CGNAT, dynamic-IP and restricted-firewall networks.

The soak target is seven days. If machines or network types are unavailable, record a blocker.

## Mainnet compatibility phase

- V4 ↔ V4.1 connections.
- Existing chainstate load and restart.
- Existing wallet open, send and receive.
- Historical block and RandomX ticket validation.
- SHA-256d mining and propagation.
- Reorganization behavior.
- Transaction relay.
- Consensus file hash comparison and chain-parameter dump comparison.

No automatic mainnet rollout follows these tests.

## Security phase

Test Sybil/eclipse resistance assumptions, address flooding, malformed payloads, malicious bootstrap peers, partition recovery and denial of service. Run offline source/history/secret scans and inspect binary strings, archives and PE metadata.

## 2026-11-29 Tor integration evidence

- Qt `RelWithDebInfo` build passed for target `bitcoin-qt`.
- A fresh Qt regtest data directory started with bundled Tor settings, exposed only a v3 `.onion` endpoint, reported IPv4/IPv6 unreachable, and stopped cleanly through RPC.
- Mining Studio `StartNode`, `Status`, and `StopNode` passed against a fresh regtest data directory. Status reported `tor_bundled=true`, `tor_ready=true`, and an onion local endpoint.
- The Mining Studio OneFile payload was rebuilt with Tor 0.4.9.17 and `--verify-payload` returned exit code 0.
- Full cross-node onion synchronization had previously reached height 23805 with matching best-block hash and chainwork. This does not replace the Phase 5 four-node regtest gate or the Phase 6 Internet soak test.

## 2026-11-29 automatic Onion bootstrap evidence

- A brand-new DNA private regtest data directory was started with bundled Tor and without an invite, `-addnode`, `-connect`, or copied `peers.dat`.
- Core selected the community Onion endpoint, completed the P2P handshake, and synchronized from height 0 to height 23805 through normal block validation.
- After a clean restart, the node recovered and completed synchronization to height 23805; the peer reported matching synchronized headers and blocks.
- A final clean-data smoke test after the argument guard was added confirmed automatic connection and logged the BTCN2 community Onion bootstrap parameter interaction.
- The bootstrap host was restarted with the same data directory and retained the same v3 Onion address, confirming persistent Tor identity behavior.
- This evidence covers the automatic entry path on the DNA private test network. It does not prove multi-seed failover, mainnet bootstrap, clean-Windows packaging, or the seven-day Internet soak gate.

## 2026-11-29 Phase 5 execution

Targeted discovery, four-node recovery, address relay, SHA/RandomX reorg, wallet transfer/restart and the previously failing peer-connection test passed. Consensus fingerprints remained identical to Phase 0.

The repaired test assumptions were rerun without changing production consensus or policy. The final full `test_bitcoin` run passed 734/734 cases with 19,786,165 assertions, and `wallet_send.py` passed against BTCN2's existing 1,000,000-WU standard policy. Phase 5 is complete. See `BTCN2_V41_PHASE5_REGTEST.md` and the isolated logs in `BTCN2-V4.1-data/phase5-20261129`.

## 2026-11-29 Phase 6 execution

The A→B→C, A-offline, D-through-C and all-node restart scenarios passed over Tor v3 using the BTCN2 DNA private test network. Every join used Bootstrap Invite RPC, which inserted the endpoint into AddrMan and the persistent manual peer set. All four nodes finished at height 23,838 with the same best-block hash and recovered to `BOOTSTRAP_READY`.

The complete Phase 6 gate remains blocked because BTCN2 has no independent `ChainType::TESTNET`, and the required real IPv4/IPv6/NAT/CGNAT/dynamic-IP/firewall matrix and seven-day soak were not available. See `BTCN2_V41_PHASE6_TESTNET.md`.

## 2026-11-29 Phase 7 execution

The seven frozen consensus files remained byte-identical to V4. Clean V4 and V4.1 nodes synchronized the complete 23,838-block DNA private chain in both directions, opened each other's chainstate, propagated a transaction and SHA blocks, converged after a controlled fork, and restarted at the same tip. An isolated mainnet V4/V4.1 handshake used the unchanged genesis, and V4.1 opened a V4-created mainnet wallet without changing its address ownership.

Phase 7 passes using unchanged mainnet identity/wallet behavior plus the populated DNA test network for historical block, RandomX, relay, chainstate and reorganization coverage. Mainnet currently contains genesis only; post-genesis mainnet coverage must be added after such history exists. See `BTCN2_V41_COMPATIBILITY_REPORT.md`.

## 2026-11-30 Phase 8 execution

The offline audit covered the tracked/untracked/ignored tree, reachable Git history, reflogs and unreachable objects, binary strings, ZIP contents, selected PE metadata/signatures/checksums, image metadata, Bootstrap Invite, LAN discovery, Qt bundled Tor, and Mining Studio integration. The focused Bootstrap Invite and LAN serialization tests passed 4/4.

The initial audit found missing per-source LAN discovery rate limiting, unverified reuse of fixed Tor listener ports, personal Tailscale addresses in five tracked scripts, 45 runtime wallet/network files inside the worktree, personal data retained in old Git objects, local build paths embedded in binaries, V4.0 product metadata, and unsigned selected executables. Several preferred specialist audit tools and a clean-Windows environment were unavailable.

The LAN limiter, hostname persistence policy, Tailscale scripts, Tor listener ownership, and V4.1 metadata were corrected in source. A one-job rebuild succeeded after a four-job MSVC heap exhaustion, 5/5 focused Invite/LAN tests passed, PowerShell parsing passed, and rebuilt daemon/CLI/Qt files report 4.1.0. Two Qt-owned Tor lifecycle cycles passed and a hostile fixed-port listener was rejected.

The reachable and unreachable Git object databases were scanned without exposing match contents. No credential was found; one long binary `sk-` false positive was classified inside an unreachable framework DLL. The existing GitHub V4.0 release was audited read-only: its unsigned Qt asset embeds the private builder path and is not reusable. Phase 8 audit execution is complete with documented tool limitations. Phase 9 neutral-path clean build and binary/package audit are now required; repository-history isolation and a signing/checksum decision remain release blockers.

## 2026-11-30 Phase 9 execution

A new Release build completed 544/544 targets under the neutral root `C:\BTCN2V41`. Core, CLI, wallet, Qt Wallet, Mining Studio OneFile/portable, and Stratum Bridge release assets were generated without copying runtime wallet, peer, blockchain, log, cookie, PDB, or Git data.

The first dependency inspection caught missing application-local MSVC, libevent, and SQLite DLLs. The Mining Studio packaging script was corrected and every final BTCN2 executable then reported zero missing non-system imports. Core/Qt checksums passed 41/41; Mining Studio payload checksums passed 41/41; all release ZIP files contained zero forbidden entries. Known personal IPv4/IPv6/Tailscale/path scans returned zero matches, and Mining Studio payload verification returned exit code 0.

Fresh-data daemon, CLI, and Qt smoke tests used isolated data directories and preserved the expected DNA regtest genesis. The final packaged Mining Studio daemon/CLI smoke exited cleanly. See `BTCN2_V41_PHASE9_CLEAN_BUILD.md` for asset hashes and limitations. Public release remains blocked on Phase 10 repository preparation, a clean-Windows run, unsigned executable policy/signing, and explicit user approval.
