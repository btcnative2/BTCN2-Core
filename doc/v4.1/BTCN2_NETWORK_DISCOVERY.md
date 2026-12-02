# BTCN2 Network Discovery

## Scope

BTCN2 V4.1 adds decentralized peer discovery without changing consensus, block validation, wallet formats, mining, or the existing P2P wire protocol.

The Core node is the single source of network truth. Qt Wallet and Mining Studio consume Core interfaces or RPCs; they do not maintain independent peer databases.

## Architecture

The implementation is divided into three small layers:

1. **Bootstrap Invite codec**: strict parsing, validation and Base64URL encoding of neutral endpoint invitations.
2. **Core discovery service**: imports endpoints into normal connection and AddrMan flows, derives status, and exposes RPC/interface methods.
3. **Clients**: Qt and Mining Studio display Core state and call Core operations.

Existing `AddrMan`, `peers.dat`, address relay and connection management remain authoritative. No new P2P message is required.

## Discovery inputs

In priority order, a node uses:

1. persisted `peers.dat` entries;
2. user-configured `addnode`, `seednode` or imported invite endpoints;
3. the optional BTCN2 community Onion bootstrap fallback for the DNA private test network;
4. optional LAN discovery;
5. addresses learned through `addr` and `addrv2` exchange.

A node starting from zero knowledge cannot discover an Internet network without at least one valid initial method. For the DNA private test network, V4.1 supplies one community Onion endpoint when Tor is configured and neither `-addnode` nor `-connect` was supplied. Disable this behavior with `-btcn2autobootstrap=0`. Mainnet does not yet have a built-in community endpoint.

The fallback endpoint is discovery-only. It receives no consensus trust, validation bypass, connection priority, reward, or checkpoint authority. Once connected, normal peer exchange and `peers.dat` persistence allow the node to learn and retain other peers. Bootstrap Invite remains available for recovery and explicit operator-controlled entry.

## Runtime states

- `OFFLINE`: networking disabled or node not running.
- `DISCOVERING`: networking active but no usable connection exists.
- `OUTBOUND_ONLY`: outbound operation works but no inbound capability is configured.
- `INBOUND_UNVERIFIED`: listening is enabled but external reachability has not been observed.
- `REACHABLE`: a real inbound connection has reached the listener recently.
- `BOOTSTRAP_READY`: reachable, compatible, listening, and able to exchange peer addresses.
- `DEGRADED`: previously usable discovery state has become stale or repeatedly fails.

`BOOTSTRAP_READY` grants no consensus privilege. A detected public address alone is not proof of reachability.

## Core API implemented in Phase 2

The narrow RPC surface is:

- `getnetworkdiscoveryinfo`
- `createbootstrapinvite`
- `importbootstrapinvite`

The import path validates the complete payload, network, genesis, expiry, endpoint class and limits before changing state. It persists user-approved endpoints in Core's normal `addnode` setting, adds routable resolved addresses to AddrMan, and starts normal manual connections. It never executes commands and never changes validation policy.

`getnetworkdiscoveryinfo` currently reports state already owned by Core: chain/network identity, listener, local addresses, connected peers and known address count. Port-mapping detail, historical health and last-event timestamps remain later increments.

## Endpoint handling

- Numeric public IPv4 and IPv6 endpoints may be added to AddrMan through the validated Core service.
- Hostnames are permitted only as explicitly configured manual bootstrap endpoints; resolved addresses enter normal peer handling.
- Loopback, unspecified, multicast, link-local and private endpoints are rejected by default for public invites.
- Private endpoints require an explicit local-use confirmation.
- Duplicate endpoints are normalized and removed.
- RPC is never exposed or included in an invite.

## Reachability and NAT

V4.1 reuses `-listen`, `-discover`, `-externalip` and optional `-natpmp`. It does not disable a firewall or expose RPC. Nodes behind CGNAT remain valid outbound nodes and miners but are not advertised as reachable bootstrap nodes without evidence.

When Core creates a Tor v3 service, its private key is stored in the selected network data directory as `onion_v3_private_key`. Reusing the same data directory preserves the Onion address across restarts. That private key is never placed in source, an invite, or a release package.

## LAN discovery

LAN discovery is an opt-in Core runtime feature. With `-landiscovery=1`, Core uses IPv4 multicast (default group `239.255.42.99`, TTL 1) on a UDP port separate from P2P. It advertises only protocol version, network identity, genesis hash, P2P port and a random nonce. It validates the sender address and network/genesis before adding the endpoint to AddrMan and letting normal outbound selection connect. It does not scan the Internet or carry wallet/RPC data and remains disabled by default.

The group and UDP port can be changed with `-landiscoverygroup` and `-landiscoveryport`. The runtime joins and announces on each local RFC1918 IPv4 interface, which avoids selecting the wrong adapter on hosts with multiple Ethernet, Wi-Fi or virtual interfaces. LAN discovery is IPv4-only in this increment; public IPv4/IPv6 discovery continues to use Bootstrap Invite and P2P address relay.

## Implementation sequence

1. Fix or isolate the reproducible baseline peer-connection test crash without changing behavior.
2. Add invite value types, codec and unit tests.
3. Add Core discovery service and read-only status RPC.
4. Add validated import and invite creation RPCs.
5. Exercise imported endpoints through existing AddrMan/address-exchange paths.
6. Remove mandatory personal bootstrap dependencies from tracked launchers and packages.
7. Add Qt client integration.
8. Add Mining Studio RPC integration.
9. Add optional LAN discovery only after the invite path is stable.

## File-level implementation plan

The names below are planned boundaries and may be adjusted during implementation only when the existing ownership model requires it.

| Area | Planned work |
| --- | --- |
| `src/node/bootstrap_invite.{h,cpp}` | Pure V1 value types, strict JSON/Base64URL codec, endpoint normalization and policy validation. No networking side effects. |
| `src/rpc/net.cpp` | Core-owned status derivation, endpoint import and invite creation; delegates peer storage and connections to existing Core components. Historical health/event tracking remains a later increment. |
| `src/node/interfaces.{h,cpp}` | Narrow client-facing methods so Qt does not duplicate discovery logic. |
| `src/rpc/net.cpp` | Registers the three discovery RPCs and maps errors without exposing credentials or internal paths. |
| `src/net.cpp`, `src/net.h` | Reuse existing one-shot/manual connection and local-address facilities; change only if a narrow public method is required. |
| `src/net_processing.cpp` | No new messages planned; verify existing `getaddr`/`addrv2` behavior and add tests only where needed. |
| `src/addrman.*`, `src/addrdb.cpp` | No redesign; preserve `peers.dat` format unless a demonstrated compatibility-safe change is essential. |
| `src/qt/` | Add a Network Discovery dialog/panel backed by the shared Core interface, existing peer model and `QRImageWidget`. |
| `contrib/dna/miner-ui-v4-controller.ps1` | Replace mandatory peer-file assumptions with discovery RPC calls; preserve optional user-supplied manual peers and mesh. |
| Mining Studio one-file project | Add the Network panel and invite operations; keep Core as the only peer-state owner. |
| `src/test/` and `test/functional/` | Add codec, policy, state-machine, persistence and A/B/C/D topology coverage. |

Files under consensus, primitives, PoW, DNA validation, wallet key storage and chain parameters are out of scope. A CI check will compare their hashes with the Phase 0 fingerprint.

## Current client migration

Mining Studio currently reads bootstrap text files, stores a separate network JSON file and issues `addnode` calls. V4.1 will retain user-configured manual endpoints but remove any requirement for a bundled personal peer. Network status will come from Core RPC. Mesh and Tailscale remain optional explicit user configurations and are never selected automatically.

Qt already has peer tables, network information and QR support. The V4.1 dialog will compose those facilities rather than introduce another node process or data directory. If Qt and Mining Studio target the same Core, they attach to that process and must not compete for its lock or RPC/P2P ports.

## Explicit non-goals

- No DHT.
- No required Tailscale, mesh, website or developer service.
- No new trust role.
- No validation bypass or checkpoint change.
- No automatic blockchain reset.
- No automatic firewall-wide rule.
- No new peer database alongside AddrMan.
