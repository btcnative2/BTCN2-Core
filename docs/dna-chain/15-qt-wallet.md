# BTC Native2 Qt wallet (Windows development build)

The Qt wallet uses the Bitcoin Core v30.4 `src/wallet` and `src/qt` implementations already present in this source tree. Wallet database, descriptor wallet, encryption, backup, PSBT, coin control and send/receive logic remain in the upstream-derived code. BTC Native2 changes the chain parameters, GUI identity, displayed unit and payment URI; it does not introduce a new wallet file format.

## Build

From the repository root on Windows with Visual Studio C++ tools and vcpkg:

```cmd
contrib\native2\windows\Native2-Build-Qt-Wallet.cmd
```

The dedicated Debug build is `%LOCALAPPDATA%\BTCNative2\qt-build`. This short path avoids the Windows 260-character limit while vcpkg compiles Qt. It enables `ENABLE_DNA_RANDOMX`, `ENABLE_WALLET`, `BUILD_GUI` and Qt wallet tests. The GUI executable is `%LOCALAPPDATA%\BTCNative2\qt-build\bin\btcnative2-qt.exe`; the same build also produces `btcnative2d.exe`, `bitcoin-cli.exe`, `bitcoin-wallet.exe` and `test_bitcoin-qt.exe`. The script deploys matching Debug DLLs and Qt platform plugins. It does not replace binaries from `build-dna-lite`, `build-dna-private` or `build-dna-wallet`.

The build script uses the local `contrib/dna/vcpkg-ports/libiconv` overlay on Windows. Its only change to the vcpkg port skips installation of the `iconv.exe` command-line tool, whose staged MSVC link fails on this machine; it still installs the `libiconv` library and headers used by Qt.

## Run

For the independent BTC Native2 main chain, start `btcnative2-qt.exe` normally. Its default data directory is `%LOCALAPPDATA%\BTCNative2-2016`. The GUI application settings use the separate `BTCNative2` organization name.

For the isolated BTC Native2 V3 private testnet, run:

```cmd
contrib\native2\windows\Native2-Qt-V3.cmd
```

This launcher uses `%LOCALAPPDATA%\BTCNative2-V3-Qt-Wallet` and starts `-regtest -server=1 -dnaprivatetestnet=1 -dnarequiresameattempt=1`. The title shows `BTC Native2 V3 private testnet`. Its chainstate, wallet and GUI settings are separate from the older V2 wallet, main chain and standard regtest. The previous V2 launcher remains available as `contrib\native2\windows\Native2-Qt-V2.cmd` with its original data directory. Do not import a Bitcoin Core or another BTC Native2 network's wallet file into this directory.

The UI displays `BTCN2`, `mBTCN2`, `µBTCN2` and `N2` (1 N2 = 0.00000001 BTCN2); internal unit enum values remain unchanged to preserve wallet settings and amount calculations. Payment links use `btcnative2:`. The GUI rejects `bitcoin:` links, which belong to Bitcoin Core.

The GUI provides the inherited wallet functions. On the V3 private testnet, blocks are accepted only when SHA-256d and RandomX pass for the identical 80-byte header and nonce. RandomX creates no separate block or subsidy. The V3 miner is the `dnasameattemptmine` RPC, which can be called through the node console with a V3 wallet address, for example `dnasameattemptmine "tbtn2..." 100000`. The GUI does not start a miner. This proof rule is experimental regtest consensus, not mainnet consensus; the default main-chain wallet still uses SHA-256d.

## Checks

After building, run `%LOCALAPPDATA%\BTCNative2\qt-build\bin\test_bitcoin-qt.exe` to exercise Qt and wallet behavior. Set `BTCN2_QT_TEST_LOGDIR` to an existing directory to save a separate text log per test suite. The dedicated URI tests check the native payment scheme and reject Bitcoin Core's scheme. Use `contrib\dna\test-three-wallets.cmd` after the wallet-enabled node build to check three wallet addresses, coinbase maturity, A→B→C transfers, confirmation and restart on a fresh standard regtest datadir. Its `-FullProofFunding` option exercises the older V2 private proof path; the V3 consensus and two-node integration are covered by `contrib\dna\test-v3-same-attempt-regtest.ps1`.

On the development machine, the Qt suites passed (app, options, URI, nested RPC, wallet and address book). The three-wallet standard regtest run passed at height 103. A separate GUI smoke run loaded a descriptor wallet named `GUI-Smoke` on the BTC Native2 private testnet and generated a `tbtn2` address through `bitcoin-cli -rpcwallet`. This Debug build and the experimental V3 consensus still need production release review.

## Windows Release preview package

Run `contrib\native2\windows\Native2-Build-Qt-Release.cmd`, then `powershell -File contrib\native2\windows\Native2-Package-Qt-Release.ps1`. The output in `dist` is a portable ZIP containing the Release `btcnative2-qt.exe`, its Qt DLLs/plugins, command-line tools, VC++ redistributable, launcher, README and SHA-256 manifest. Keep the EXE beside its DLLs and plugin folders. `Native2-Start-V3-Testnet.cmd` launches the isolated V3 regtest; launching the EXE directly selects the current SHA-256d main chain. The package is unsigned and remains a development preview.
