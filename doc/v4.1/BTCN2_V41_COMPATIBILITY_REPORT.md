# BTCN2 V4.1 Compatibility Report

Date: 2026-11-29

Status: **PASS — mainnet identity/wallet compatibility and populated DNA test-network history were verified.**

All test nodes used isolated data directories under `BTCN2-V4.1-data/phase7-20261129`. The active V4 data, active V4.1 bootstrap node, user wallets and mainnet state were not modified. No mainnet block was mined and no mainnet transaction was created.

## Frozen consensus comparison

The following V4 files from baseline commit `fecd2a6d88a46ed31662f569212828dab55f26c4` are byte-for-byte identical to V4.1:

| File | SHA-256 |
| --- | --- |
| `src/kernel/chainparams.cpp` | `97F58661BA72FD076EFE94F5B5E04E9432001BF48D52B06A040229EA70C44FD4` |
| `src/consensus/params.h` | `4D9677388B39833E2E8A95783CD77A17B1F85DB4FF021F079E7D9E760584F8F4` |
| `src/pow.cpp` | `7C3FD1E0F4280064CAB97FE90F3CEF3F7BD233CB8EF19965212870F2130AFB0B` |
| `src/validation.cpp` | `93F899B7F21D84AC42612FF1B34C0B34952A0C65C61CDB5A380DD56E9592BA73` |
| `src/primitives/block.h` | `F74900D23E1794A533B5EEBE6956855D8006EA5366B98E06292D5FD28C7A8DA1` |
| `src/primitives/transaction.h` | `A64AC1B85D7BE26CF46204B5172DB4CBC67DA15E199F1537B656C3D89EB2BEB7` |
| `src/dna/rx_history.cpp` | `F11E566755C026068C37E698601454BB54447A606A6EB7E8F1E71C247FEFA275` |

Mainnet runtime identity matched in both binaries:

```text
chain   = main
genesis = 0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb
subver  = /N2:v4/
```

## Runtime evidence

| Test | Result | Evidence |
| --- | --- | --- |
| V4 connects to V4.1 | PASS | A clean V4 node connected through Tor to the V4.1 DNA private-network node and synchronized from height 0 to 23,838. |
| V4.1 connects to V4 | PASS | A clean V4.1 node used only the local V4 endpoint, synchronized to height 23,838 and matched best block `000001df7086f91bdd1094d2e461c02e35b1e25e4d3f4ae3dcb8c52396d0a04c`. |
| Historical DNA/RandomX validation | PASS | Both fresh syncs independently validated the complete 23,838-block chain and left IBD false. No validation or ticket error was logged. |
| Chainstate V4→V4.1 | PASS | V4.1 opened the V4 data directory at height 23,838 with the same tip; `verifychain 3 6` returned true. |
| Chainstate V4.1→V4 | PASS | V4 opened the V4.1 data directory at height 23,838 with the same tip; `verifychain 3 6` returned true. |
| Mainnet P2P handshake | PASS | Isolated V4 and V4.1 mainnet nodes completed handshake with identical genesis and `/N2:v4/` user agent. |
| Existing V4 wallet in V4.1 | PASS | V4 created a SQLite descriptor wallet and address `btn21q545j57zjeesj5dy4r00uhtxqkxvxvep3mnf9vt`; V4.1 opened it unchanged and reported `ismine=true`, `solvable=true`. |
| Transaction propagation | PASS | On isolated regtest, V4 transaction `029b829f1024d03a28f3893b4d17b66b081677ce1816848fe4e352a2361f8019` appeared in the V4.1 mempool and was received with one confirmation. |
| SHA-256d block propagation | PASS | V4 mined isolated regtest blocks; V4.1 reached the same height and best-block hash. |
| Reorganization | PASS | During a partition V4 reached height 106 and V4.1 reached height 107 on different tips. After reconnection both selected V4.1 tip `648a4500bf70f2124dba8c42ebfd23505785cb56e11f2725899997c135efea98` with identical chainwork. |
| Restart | PASS | Both nodes restarted at height 107 with the same tip and IBD false. |
| Mainnet genesis chainstate | PASS | V4.1 opened the isolated V4 mainnet chainstate and wallet; `verifychain 3 1` returned true. |

The attempted redundant `verifychain 4 0` re-scan was stopped because it repeated the full validation already performed during both clean syncs and consumed sustained RandomX CPU. Its interrupted return value is not used as evidence; the fresh height-zero syncs and bounded post-open checks above are the recorded gates.

## Compatibility conclusions

```text
GENESIS_CHANGED        = NO
CONSENSUS_CHANGED      = NO
MAINNET_RESET          = NO
HARDFORK_REQUIRED      = NO
V4_PROTOCOL_COMPATIBLE = YES
V4_WALLET_COMPATIBLE   = YES
```

Mainnet currently contains genesis only, so the populated DNA test network was used for historical V4/V4.1 block, RandomX, chainstate, relay and reorganization coverage. The following mainnet-specific cases do not yet exist and are recorded as future coverage rather than Phase 7 failures:

- loading and validating post-genesis mainnet blocks;
- mainnet RandomX ticket history and mainnet reorganization behavior;
- mainnet transaction propagation with a safe test UTXO;
- restart from a non-trivial existing mainnet chainstate.

If mainnet later gains post-genesis history, these checks must be repeated against a verified read-only snapshot. They must not be replaced by mining a separate mainnet chain.
