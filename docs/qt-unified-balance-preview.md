# BTCN2 Qt unified balance preview

This branch starts from the published v4.2.2 Core commit `644c8ef249cd2a85ceafadb2051ed26121806e17`. It changes wallet UI and coin selection only. It does not change consensus, genesis, chain data, wallet format, Web source, Community source, or mining rules.

## Behavior

- Overview `Balance` = trusted + locally accepted untrusted pending; `Immature` remains separate; `Total` = Balance + Immature. The wallet's existing balance accounting excludes spent, conflicted and non-mempool outputs.
- Qt Send includes eligible zero-confirmation inputs through `CCoinControl::m_include_unsafe_inputs` and `m_min_depth = 0`. Core's existing coin-selection stages prefer confirmed inputs, then confirmed plus eligible pending inputs. Existing signature, fee and mempool checks remain.
- Qt's available amount queries the wallet when coin control is supplied, so Send All uses eligible UTXOs rather than assuming the displayed Balance is entirely spendable.
- A confirmation warning appears only when an input has depth zero and its parent transaction does not debit this wallet.
- Coin Control lists confirmed and unconfirmed candidates, labels locked outputs, and excludes immature and conflicted outputs. Replacement outputs with wallet RBF tags remain excluded from unsafe selection.
- The Qt base display unit is now `N2`; its 1/100,000,000 unit is labeled `sat`. Numeric scaling is unchanged.

## Regtest results

Four wallets A/B/C/D were used for the chain test; additional isolated wallets covered later cases. The Qt application and RPC calls used the same freshly built Core binaries and the same isolated regtest datadir.

| Test | Result | Evidence |
| --- | --- | --- |
| 01 pending receive | Pass | B showed 300 N2 in Qt Balance, transaction remained 0 confirmations; RPC `untrusted_pending = 300`. |
| 02 Qt forwarding | Partial | Qt prepared B→C 200 N2 with 0-conf parent and showed the requested warning. Final Qt confirmation was cancelled; the same wallet's RPC path broadcast B→C and the mempool accepted it. |
| 03 four-wallet chain | Pass | A→B→C→D produced three dependent mempool transactions; D's transaction had `ancestorcount = 3`. All three confirmed after one block. |
| 04 mixed inputs | Pass | E had 500 confirmed + 300 pending and sent 700; decoded transaction spent both parent outputs. |
| 05 confirmed preference | Pass | F had confirmed and pending outputs; a 50 N2 send selected only a confirmed input. |
| 06 immature reward | Pass | G's 50.01 N2 coinbase including fees remained Immature; spending it was rejected. |
| 07 RBF and conflict | Pass | Conflicting replacement evicted the 0-conf parent and child; I and J pending balances returned to zero. |
| 08 reorg | Pass | D's 1 N2 moved from Pending to Confirmed, back to Pending on invalidation, then to Confirmed on reconsideration; total stayed constant. |
| 09 restart | Pass | Restart with persisted mempool retained F's 100 pending. Restart with `-persistmempool=0 -walletbroadcast=0` left a 0-conf receive in history but removed it from Balance. |
| 10 Send All and fees | Partial | Qt prepared Send All from 1,149.99999859 N2 and displayed a 0.00000313 N2 fee; final Qt confirmation was cancelled. RPC dry runs produced 0.00000141 and 0.00001410 N2 fees at 1 and 10 sat/vB; overspend was rejected. Large input sets and mempool limits were not exercised. |
| 11 existing features | Partial | Backup/restore matched wallet balance; watch-only pending receive was visible but could not be spent; encrypted wallet stayed locked after unload/load; Community SQLite RPC reported `persistent=true` and `storage_ready=true`. Qt built with Web V0.9.3 embedded. Community P2P, Web runtime, Adaptive Hybrid Mining, ASIC, Bitaxe and LAN Worker were not run as regression tests. |

Windows build targets `btcnative2-qt.exe`, `btcnative2d.exe` and `bitcoin-cli.exe` succeeded. The preview binary retains the base 4.2.2 version metadata and is identified by its separate preview package. This is not a mainnet release. The untested Qt final-send action and remaining test 10/11 items must pass before an official release.
