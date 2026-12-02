# BTCN2 V4.1 Phase 6 Test-Network Report

Date: 2026-11-29

Status: **PARTIAL PASS — the isolated Tor topology passed; the complete Phase 6 gate remains blocked.**

BTCN2 does not currently define an independent `ChainType::TESTNET`. The available `-testnet` and `-testnet4` parameters are upstream Bitcoin networks and were deliberately not used. Testing therefore used the existing BTCN2 DNA private network selected by:

```text
-regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1
```

Its runtime identity was verified before testing:

```text
network = BTCN2-regtest
genesis = 5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e
```

No mainnet data directory, wallet or consensus parameter was modified.

## Topology and isolation

Four full nodes used separate data directories and RPC/P2P ports. Communication used Tor v3 onion services. Nodes B, C and D disabled DNS seeds, LAN discovery, automatic bootstrap and public-IP discovery so that each initial join could be attributed to the imported invite.

| Node | Initial entry path | Isolated data directory |
| --- | --- | --- |
| A | Existing test-network origin | `BTCN2-V4.1-data/tor-sync-host-23805` |
| B | Bootstrap Invite from A | `BTCN2-V4.1-data/phase6-20261129/node-b` |
| C | Bootstrap Invite from B | `BTCN2-V4.1-data/phase6-20261129/node-c` |
| D | Bootstrap Invite from C after A was offline | `BTCN2-V4.1-data/phase6-20261129/node-d` |

## Passed evidence

| Scenario | Result | Observed evidence |
| --- | --- | --- |
| Invite A→B | PASS | Import resolved one onion endpoint, inserted one AddrMan entry and saved one persistent manual endpoint. B synchronized from an empty chain to A's tip. |
| Invite B→C | PASS | C imported B only, received all headers and synchronized to the same best block. |
| Peer Exchange | PASS | C expanded beyond its one imported endpoint; B and C learned additional onion peers through normal address exchange. |
| A offline | PASS | A was stopped cleanly. B and C remained synchronized at height 23,834 with identical best-block hash and 7–8 live connections. |
| D joins without A | PASS | D imported C's invite while A was offline and synchronized from height 0 to 23,835 with an identical best-block hash. |
| Persistent peer cache | PASS | B, C and D each wrote a non-empty `peers.dat`. After all three were stopped and restarted without an invite or `-addnode`, they automatically recovered connections. |
| Network expansion after restart | PASS | Within about one minute B had 4 connections, C had 6, and D had 6. D expanded from one known peer to four known peers. |
| Origin restoration | PASS | A was restarted with its original isolated data directory and configuration. |
| Final chain agreement | PASS | A/B/C/D all reported height/header 23,838, IBD false and best block `000001df7086f91bdd1094d2e461c02e35b1e25e4d3f4ae3dcb8c52396d0a04c`. |
| Final discovery state | PASS | All four nodes reported `BOOTSTRAP_READY`; A/B/C/D had 3/7/8/10 live connections respectively. |

The node `debug.log` files, `peers.dat` files and chainstate used for this run remain under the isolated data directories above.

## Unmet Phase 6 gates

The following requirements were not simulated and are not marked passed:

- a distinct BTCN2 testnet with its own non-mainnet chain parameters;
- independent machines on public IPv4, public IPv6, dual stack, NAT, CGNAT, dynamic-IP and restricted-firewall networks;
- seven continuous days of soak testing;
- externally observed uptime, churn and inbound reachability measurements;
- a clean Windows-machine package test.

The local Tor topology proves decentralized joining, peer exchange, origin-node loss and restart recovery for the current BTCN2 DNA private test network. It does not by itself prove the complete Internet network matrix or the seven-day soak target, so `TESTNET_PASSED` and `SOAK_TEST_PASSED` remain blocked.
