# BTC Native2 V4.1 Phase 2 Core Discovery Report

Date: 2026-11-29

This report covers the isolated Core implementation only. Qt and Mining Studio discovery interfaces, real Internet tests, testnet, soak testing and release preparation remain pending.

## Implemented

- Strict Bootstrap Invite V1 codec with Base64URL transport.
- Runtime network and genesis binding.
- Endpoint count and payload-size limits.
- Expiry, duplicate, malformed-field and endpoint validation.
- Public IPv4, IPv6 and hostname resolution.
- Explicit approval for private and loopback endpoints.
- Multicast rejection.
- `getnetworkdiscoveryinfo`, `createbootstrapinvite` and `importbootstrapinvite` RPCs.
- Core-owned persistence through normal `addnode` settings.
- Routable resolved address insertion through existing AddrMan.
- Immediate and restart-safe manual connection attempts.
- Empty-bootstrap startup in the Windows public launcher.
- Removal of tracked personal bootstrap defaults and mandatory developer-server configuration.
- Discovery-state distinction between a fresh `DISCOVERING` node, a known network with no live peers (`DEGRADED`), and an administratively `OFFLINE` node.
- Strict LAN Announcement V1 codec bound to network and genesis, with a 512-byte limit and validated P2P port/nonce.
- Optional IPv4 LAN multicast runtime with TTL 1, per-interface RFC1918 membership/announcements, source-network filtering, five-minute endpoint deduplication, AddrMan insertion and normal outbound connection selection.
- Host/Probe inbound-audit script that requires both TCP reachability and a BTCN2 P2P handshake without exposing RPC. RPC target selection is explicit with `-RpcConnect` and RPC failures identify the method that failed.

No new P2P wire message, peer database, trust role or consensus rule was added.

## Evidence

The following Windows RelWithDebInfo targets built successfully in the separate V4.1 build tree:

| Binary | SHA-256 |
| --- | --- |
| `btcnative2d.exe` | `BD304147A0CC97E5762C964A71D8A22971B561E418346A81D9D39E598507F73B` |
| `bitcoin-cli.exe` | `0D6C92C682B16A2CA03813FC3F28C32F28BE369F65B71DAF742253BB8335A1E8` |
| `btcnative2-qt.exe` | `D1A76F6A506BFFB7C6C1F109E5AFC14F602C60A92E7696D53EB0C32C403A9C9F` |

Unit suites passed:

- `bootstrap_invite_tests`
- `net_peer_connection_tests`
- `addrman_tests`
- `net_tests`
- `pcp_tests`
- `pow_tests`
- `dna_tests`
- `dna_randomx_tests`
- `lan_discovery_tests`

The LAN abuse checks passed for oversized, malformed, wrong-version, wrong-nonce and unknown-field announcements. The runtime now bounds its duplicate/seen-peer cache to 256 entries and expires entries after five minutes, preventing unbounded memory growth from repeated LAN announcements.

`Test-V41-Inbound-Audit.ps1` passed its isolated Host-mode self-test. Real inbound Internet evidence still requires the external Probe run documented in `BTCN2_V41_INBOUND_AUDIT.md`.

The functional test `rpc_bootstrap_invite.py` passed with two isolated regtest nodes. It proved:

1. private endpoints are rejected without explicit approval;
2. a valid invite imports and connects;
3. the endpoint is persisted;
4. the importing node reconnects after restart without reimporting the invite.

The four-node `feature_bootstrap_topology.py` test also passed. It proved:

1. A can start with no bootstrap source;
2. B joins A and C joins through B;
3. B and C remain connected after A goes offline;
4. D joins through C without A;
5. B, C, and D restore their persisted topology after restart;
6. a corrupt `peers.dat` is rejected without deleting it or resetting chain/settings;
7. after the operator moves the corrupt cache aside, D starts and reconnects;
8. B reconnects automatically when A later returns.
9. the A-B-C-D topology recovers after B temporarily partitions A from C and D.

The existing `p2p_addr_relay.py` suite passed, including `getaddr`, address relay, outbound/inbound policy and rate limiting. The upstream `feature_addrman.py` fixture could not be used directly because it expects a cached 199-block Bitcoin chain while this BTCN2 build opened at height 0; the BTCN2-specific corrupt-cache scenario above was used instead.

The external Windows Probe reached the configured public test endpoint over TCP and completed a V2 P2P connection. The Probe reported one outbound `/N2:v4/` peer, synced headers and blocks at height 23805, and no in-flight blocks. The Host audit reported `BOOTSTRAP_READY` with an inbound IPv4 peer. RPC remained bound to localhost. The operator address is intentionally omitted from release documentation.

The physical two-node Windows LAN test also passed. The host used P2P port 30582 and the peer used 30592, with both nodes configured for multicast group `239.255.42.99` and UDP port 30583. Direct TCP connectivity was verified, then the peer was disconnected and reconnected after restart without `-connect` or `addnode`. The peer reported the host's LAN endpoint (address omitted), proving automatic LAN discovery and restart recovery on a real Wi-Fi/Ethernet LAN.

PowerShell syntax validation passed for the changed Windows launcher and packaging scripts. A tracked-source scan found none of the listed personal IPv4, IPv6, hostname, tailnet ID, machine name or personal build path references.

## Consensus fingerprint

All Phase 0 frozen hashes remain identical, including:

- `src/kernel/chainparams.cpp`
- `src/consensus/params.h`
- `src/pow.cpp`
- `src/validation.cpp`
- `src/primitives/block.h`
- `src/primitives/transaction.h`
- `src/dna/rx_history.cpp`

Therefore for the Phase 2 diff:

```text
GENESIS_CHANGED = NO
CONSENSUS_CHANGED = NO
MAINNET_RESET = NO
HARDFORK_REQUIRED = NO
```

These results do not replace later V4/V4.1 runtime compatibility, testnet or mainnet-chainstate tests.

## Remaining Phase 2 work

- Qt and Mining Studio discovery interfaces.

The inbound Host/Probe evidence and the two-node physical LAN connectivity/restart test are complete. Full release, testnet, soak and UI integration evidence remains pending.
