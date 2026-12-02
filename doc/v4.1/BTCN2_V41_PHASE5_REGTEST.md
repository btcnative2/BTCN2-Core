# BTCN2 V4.1 Phase 5 Regtest Report

Date: 2026-11-29

Status: **PASS — all mandatory Phase 5 regtest gates completed.**

All runtime data and logs are isolated under `BTCN2-V4.1-data/phase5-20261129`. No V4 data directory, wallet, repository remote, or mainnet state was changed.

## Passed evidence

| Test | Result | Evidence |
| --- | --- | --- |
| Frozen consensus fingerprint | PASS | All seven Phase 0 SHA-256 fingerprints match exactly. |
| Targeted network/consensus unit group | PASS | 106 cases: Bootstrap Invite, LAN discovery, AddrMan, network, PCP, PoW, DNA, RandomX and RX history. |
| `net_peer_connection_tests` | PASS | The Phase 0 access violation did not reproduce. |
| Bootstrap Invite RPC | PASS | Private-endpoint policy, create/import, restart reconnect and discovery-state transitions. |
| Four-node topology | PASS | A→B→C, A offline, D joins through C, restart from persisted peers, corrupt `peers.dat` rejection and partition recovery. |
| P2P address relay | PASS | Oversize address handling, AddrMan insertion, relay policy, `getaddr` and rate limiting. |
| SHA/RandomX P2P resilience | PASS | Independent forks, 12 accepted SHA blocks with RandomX tickets, restart catch-up, stronger-chain reorg and identical UTXO commitment. |
| Wallet A→B→C | PASS | Three wallets, two confirmed transfers, restart/reload, balance persistence and `verifychain`; fast standard regtest funding was used. |

The P2P resilience report recorded height 6, best block `55478c3ab24e1d45b9879c6485b183efa323ae3f09072d002b0754bef33433d6`, and shared UTXO commitment `3fc71b7ad2325fe3a08504f72a2bffbad820557730b9c06ff8a7b124adf959ba`.

## Repaired test compatibility gaps

The initial complete `test_bitcoin` run exposed test assumptions inherited from Bitcoin Core rather than production consensus defects:

- upstream Bitcoin WIF, legacy-address and BIP341 address vectors that still expect Bitcoin prefixes instead of BTCN2 prefixes;
- a Windows symlink test that requires a privilege unavailable to the current process;
- standard transaction/package size-policy expectations fixed at 400,000 WU rather than BTCN2 V4's existing 1,000,000-WU policy;
- coin-selection weight expectations and a PSBT descriptor assertion.

The test harness now converts upstream address/key vectors to the active BTCN2 runtime prefixes, derives weight cases from `MAX_STANDARD_TX_WEIGHT`, and skips only the Windows symlink operation when the required host privilege is absent. No production policy or consensus value was changed.

The initial failures predated the V4.1 discovery diff. Their repaired test assumptions were then rerun through the complete unit and functional gates below, so they no longer block the Phase 5 PASS. Production consensus and policy remained unchanged.

## Final verification

| Gate | Result | Evidence |
| --- | --- | --- |
| Full `test_bitcoin` | PASS | 734 cases; 19,786,165 assertions passed; one expected Windows privilege warning. Log: `BTCN2-V4.1-data/phase5-20261129/test-bitcoin-final.log`. |
| `wallet_send.py` | PASS | Standard wallet scenarios and BTCN2 1,000,000-WU rejection paths passed. Log: `BTCN2-V4.1-data/phase5-20261129/wallet-send-final5.log`. |
| Consensus source | UNCHANGED BY FIX | The patch modifies test sources/harness only for these failures. Existing seven-file consensus fingerprints remain the Phase 0 baseline evidence. |

No consensus rule was changed to make any test pass.
