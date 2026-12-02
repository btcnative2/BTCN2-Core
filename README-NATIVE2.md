# BTC Native2 — experimental independent Bitcoin Core fork

Historical V4 development notes. For current V4.1 installation, releases, Tor, mining and test status, use the [project README](README.md) and [documentation index](doc/README.md).

Qt V4 tsnet + IPv6 distribution (21 November 2026): use `contrib/native2/windows/Package-V4-Network-Qt.ps1` and open the resulting `BTCN2-Wallet-V4.exe`. See `contrib/native2/windows/README-QT-NETWORK.md`. This replaces the installed-client requirement in the legacy Tailscale A/B launchers for the new distribution. It integrates the existing Qt core through a new launcher and a bundled tsnet helper; it does not change consensus or add native C++ tsnet widgets. The older A/B scripts remain historical test tools and are not shipped in the new package.

**Status: Windows x64 development build and local smoke test completed; not production-ready.**

BTC Native2 is an independent blockchain derived from **Bitcoin Core v30.4**, retaining Bitcoin's UTXO model, 10-minute block target, transaction/script validation, wallet implementation, 50-coin original block subsidy, and 210,000-block halvings. V4 requires a RandomX capacity ticket before bounded double-SHA256 mining work is valid. This version uses **Bitcoin's 2,016-block SHA difficulty retarget**, separately from the 210,000-block subsidy halvings. The upstream MIT license is retained in `COPYING`.

## Consensus (Native2 main chain)

| Parameter | BTC Native2 | Bitcoin |
| --- | --- | --- |
| Target block interval | 600 s | 600 s |
| Initial block subsidy | 50 coins | 50 BTC |
| Subsidy halving | 210,000 blocks | 210,000 blocks |
| Difficulty adjustment | **2,016 blocks** | 2,016 blocks |
| Expected adjustment span | 1,209,600 s (~2 weeks) | 1,209,600 s (~2 weeks) |
| Per-adjustment clamp | 1/4×–4× target | 1/4×–4× target |
| Proof of work | RandomX capacity ticket + bounded double SHA-256 | Double SHA-256 |
| Initial PoW limit | `0000ffff...` | `00000000ffff...` |
| Coinbase maturity | 100 blocks | 100 blocks |

The Native2 genesis target (`0x1e01ffff`) has difficulty `0.001953110098725118`, matching the V4 private test network tip captured at mainnet genesis finalization. This is an additional genesis consensus difference to permit initial mining on modest hardware. Other independent-chain requirements also differ: genesis, P2P network identity, ports, address formats, activation heights and checkpoints. The reward calculation is inherited from Bitcoin: integer-satoshi halvings eventually make the subsidy **zero** (rather than an infinitely divisible nonzero reward).

**Economic/availability risk:** The first difficulty retarget is at **height 2,016**, then 4,032, 6,048, etc. Sudden ASIC hashrate increases can still accelerate blocks until the next boundary, while sudden hashrate drops can stall the chain. Difficulty target adjustment is bounded to 1/4x–4x of the prior target. Halvings remain every 210,000 blocks. This design remains experimental and requires consensus review before public release.

## Independent network

- Mainnet genesis message: `BTC Native2 06/Nov/2026 independent fair-launch network`
- Genesis timestamp: `1793942580`; bits: `0x1e01ffff`; nonce: `9375355`
- Genesis hash: `0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb`
- Genesis merkle root: `7c18a4daa5b4af5bbce32b5c4b365a9f2b2a8896b5a5f219394bb5283cc92234`
- P2P message start: `c6 b2 42 16`; P2P port: `19432`; RPC port: `19431`. These isolate the new consensus version from the original Native2 network.
- Native2 Bech32 HRP: `btn2`; independent Base58, WIF and extended-key prefixes.
- No Bitcoin mainnet DNS seeds, fixed seeds, checkpoints, assumed-valid block or assumeUTXO snapshot. Until BTCN2 bootstrap nodes are published, pass a compatible mainnet peer with `-addnode=<host>:19432`.
- During initial synchronization, mainnet persists a dynamic best-header checkpoint in `settings.json` and skips historical RandomX recalculation through that boundary. SHA-256d, header linkage, Merkle, transaction and UTXO validation remain active; blocks above the boundary receive full RandomX validation.
- Default data directory: `%LOCALAPPDATA%\BTCNative2-V4` (Windows). Configuration filename: `bitcoin.conf`. Mainnet data lives at the root while the private V4 regtest remains in its `dna-private-testnet` subdirectory. **Never copy old blocks/chainstate into the mainnet directory.** Keep old wallets, chains and binaries untouched.

`regtest`, `testnet3`, `testnet4`, and `signet` retain upstream Bitcoin chain configurations for development; **only `-chain=main` is Native2**. Executable names and some GUI-independent help strings retain Bitcoin Core branding. Do not overwrite an existing Bitcoin Core installation.

## Build on Windows x64

Requires Visual Studio 2026 with C++ tools and the Visual Studio vcpkg installation. From the source directory:

```powershell
$env:VCPKG_ROOT = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\vcpkg'
$cmake = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
& $cmake -S . -B build-native2 -G 'Visual Studio 18 2026' -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" -DBUILD_GUI=OFF -DENABLE_WALLET=ON -DBUILD_TESTS=ON -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON '-DVCPKG_MANIFEST_FEATURES=tests;wallet'
& $cmake --build build-native2 --config Release --parallel 2 --target bitcoind bitcoin-cli bitcoin-wallet test_bitcoin
& .\build-native2\bin\Release\test_bitcoin.exe --run_test=pow_tests
```

Build was successful on the development Windows 11 machine. The binaries `btcnative2d.exe`, `bitcoin-cli.exe`, `bitcoin-wallet.exe`, and `test_bitcoin.exe` were created. Targeted C++ tests passed for difficulty/PoW (including synthetic first-boundary checks), Native2 key/address encoding, block-template validation, BIP32, BIP324 packet vectors, and key tests. A local isolated **main-chain** RPC smoke test verified the genesis, created a wallet/address, mined block 1 and shut down cleanly. **The complete C++ unit suite has unresolved failures**, notably legacy Bitcoin descriptor vectors, Windows filesystem/encoding cases, and a peer-connection crash. Python functional tests have **not** been run. These results do not constitute an independent security review or a public-network readiness check.

The Windows Qt wallet build, BTC Native2 V3 private testnet launcher and GUI checks are documented in [docs/dna-chain/15-qt-wallet.md](docs/dna-chain/15-qt-wallet.md).
The experimental V3 public P2P profile and bootstrap sequence are documented in [docs/dna-chain/16-v3-open-testnet.md](docs/dna-chain/16-v3-open-testnet.md).

## Offline local node

`contrib/native2/bitcoin.conf.example` configures a loopback-only node and disables inbound/outbound peer discovery for testing. Copy it to `%LOCALAPPDATA%\BTCNative2-2016\bitcoin.conf`. Run from the folder containing the compiled executables:

```powershell
.\btcnative2d.exe -chain=main -server=1 -listen=0 -dnsseed=0 -connect=0
# In a second PowerShell window:
.\bitcoin-cli.exe -chain=main getblockchaininfo
.\bitcoin-cli.exe -chain=main stop
```

To verify genesis calculation independently using Node.js 18+:

```powershell
node .\contrib\native2\genesis.js
```

## Continuous CPU solo mining (Windows development build)

The optional `Native2-CPU-Miner.cmd` launcher runs the bundled `Native2-CPU-Miner.ps1` script with a process-scoped PowerShell execution-policy override. It runs one real SHA-256d Proof-of-Work mining task at a time using Bitcoin Core's `generatetoaddress` RPC and records accepted block hashes. From the extracted Windows package directory (with the local node and wallet `miner` already running):

```powershell
.\Native2-CPU-Miner.cmd -Action Start -Address "YOUR_OWN_btn21_ADDRESS" -IntervalSeconds 15
.\Native2-CPU-Miner.cmd -Action Status
.\Native2-CPU-Miner.cmd -Action Stop
```

The interval is a pause **between** actual hashing attempts, and can be configured to `0` for maximum continuous CPU load. Logs and status are written beneath `%LOCALAPPDATA%\BTCNative2-2016\cpu-miner`. Stopping the worker leaves the node running. The default offline configuration produces blocks **only on this local, disconnected Native2 chain**. Its balances cannot be treated as a public-network currency. This miner is a development aid, not an efficient production mining application.

### Local CPU mining telemetry

The instrumentation in `src/rpc/mining.cpp` counts actual SHA256d header checks in the node's `GenerateBlock` nonce loop. Call `bitcoin-cli.exe -chain=main getcpuminingstats` for cumulative `total_hashes`, `blocks_submitted`, `hashing_seconds`, `node_elapsed_seconds` and `active_hashrate_hps`. Counters reset on `bitcoind` restart and do not include external miners. Counting an individual nonce check incurs an atomic counter update; the reported rate includes this small instrumentation overhead.

The PowerShell monitor reads those counters and Windows process CPU time at fixed intervals. Run `Native2-Monitor.cmd -IntervalSeconds 5 -Samples 12` next to the Windows binaries; omit `-Samples` to monitor until Ctrl+C. It displays observed H/s per wall second (including RPC overhead and breaks), bitcoind CPU percentage normalized across logical cores, system CPU load, actual height gain / block interval, current bits/difficulty, and projected distance/time to the next 2,016-block retarget. Raw samples are appended to `%LOCALAPPDATA%\BTCNative2-2016\cpu-miner\mining-metrics.csv`. Forecasts are extrapolations from the most recent sample, not promises of future performance. `getnetworkhashps` estimates *chain* hashrate from block timestamps and is not a measurement of the local miner. Old nodes lacking `getcpuminingstats` will show `N/A` for observed H/s until the new binary is started.

To monitor an alternate data directory/RPC instance, supply `-DataDir "C:\path\to\datadir" -RpcPort 19621`. Keep the running production/test node executable untouched while replacing files in a separate staging directory; start the updated node after a normal shutdown when you want the H/s RPC to become available on that node.

Do not use this development build to store value. Before any public launch, resolve all test failures, execute the Python functional suite, test consensus retargets at 2,015/2,016/2,017 and 4,031/4,032/4,033 including reorgs, evaluate chain liveness and mining economics, obtain an independent consensus review, and create reproducible versioned release builds. No public nodes, liquidity, exchange, bridge or premine have been deployed.
