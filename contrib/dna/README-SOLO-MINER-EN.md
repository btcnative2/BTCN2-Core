# BTC Native2 Solo Miner V3 — English Edition (Windows x64)

BTC Native2 Solo Miner V3 is a CPU solo mining application for Windows 10/11 x64. This package runs a **private experimental regtest** node. Regtest coins have no mainnet value.

## Getting started

1. Extract `BTCN2-Solo-Miner-V3-EN-Windows-x64.zip` to a writable folder.
2. Double-click `BTCN2-Solo-Miner.exe` to open **BTC Native2 Mining Studio**. The `.cmd` launcher is also included as a fallback.
3. Select **Start Node**. The application creates or loads the `SHA-Miner` wallet in the English Edition's isolated data folder.
4. By default, coinbase goes to the `SHA-Miner` wallet. For an external BTCN2 wallet on the same private regtest network, enter its address in **Coinbase Reward Address** and select **Save address**. Select **Use default wallet** to restore `SHA-Miner`. Change the address only while mining is stopped.
5. Select **Start Mining**. Choose **Continuous**, **1 block**, or **10 blocks** in the **Limit** selector.
6. Watch the SHA-256d H/s, RandomX checks/s, SHA block height, mining log, balances, and latest RandomX proof digest.
7. Select **Stop Mining** and wait for the worker to finish before selecting **Stop Node**. Closing the window leaves any node and miner you started running.

The reward address persists in `miner-ui-settings.json` within this edition's data folder. The controller validates it using private-regtest `validateaddress` before saving and before mining. Keep the receiving wallet's private keys under your control. The on-screen balance belongs only to the local `SHA-Miner` wallet, so rewards paid to an external address will not appear there. Bitcoin mainnet and testnet addresses cannot be used for this BTCN2 private regtest.

The application requires Windows PowerShell 5.1, .NET WPF, and Microsoft Visual C++ Redistributable x64. The `.exe` launches the WPF dashboard through Windows PowerShell using the accompanying scripts and `bin` folder. The execution policy is scoped to the launched process.

If the window fails to start, the launcher reports the error and writes `%TEMP%\BTCN2-Solo-Miner-V3-startup-error.log`. Press `Win + R`, paste that path, and press Enter to read the log. The Windows scripts are packaged with UTF-8 BOM for PowerShell 5.1 compatibility.

## V3 experimental consensus

- Each successful block requires both **SHA-256d and RandomX proofs** to satisfy their respective targets on the **same 80-byte header and nonce**. One CPU worker coordinates both algorithms.
- There is **one SHA blockchain and one shared UTXO set**. RandomX provides the second proof and creates no additional blockchain, issuance block, or coinbase.
- The initial SHA block subsidy is **50 BTCN2**, plus any applicable fees. The full coinbase goes to the configured reward address, which defaults to the `SHA-Miner` wallet.
- Coinbase outputs mature after **100 SHA blocks**. Halving occurs every **210,000 SHA blocks** and SHA difficulty retargets every **2,016 SHA blocks**.
- V3 private regtest uses an **easy test SHA target** and a **fixed RandomX proof target**. These do not represent Bitcoin mainnet difficulty 1. The RandomX rules require further independent review before public deployment.
- **RandomX checks/s** reports the rate at which SHA candidates are checked using RandomX. It does not represent an independent RandomX mining hashrate.
- Solo mining uses the `dnasameattemptmine` RPC. ASIC devices, Stratum, and public mainnet mining are not currently supported by this V3 package.

## Isolated English Edition data

- Local RPC at `127.0.0.1:30271`; configured P2P port `30272`. Public network listening and discovery are disabled by the application.
- Wallets, blocks, settings, and mining statistics live in `%LOCALAPPDATA%\BTCNative2\solo-miner-v3-en`.
- The local V3 edition uses RPC `30271`, P2P `30272`, and `%LOCALAPPDATA%\BTCNative2\solo-miner-v3-en` so it remains isolated from other networks.
- V2 data under `%LOCALAPPDATA%\BTCNative2\solo-miner-v2` is unaffected.
- The V3 mining worker writes `miner-ui-v3-worker.log`, `miner-ui-v3-worker-errors.log`, `miner-ui-v3-state.json`, and `miner-ui-v3-blocks.csv` in the English Edition data directory.

## Slow RPC recovery

The V3 worker allows up to 900 seconds per mining RPC and automatically retries RPC timeouts or coordinator-busy responses, backing off up to 30 seconds between retries. If a mining RPC response was lost while the node accepted the block, the worker checks the coinbase destination against its configured payout address and records `V3 block recovered` in the worker log. The JSON state includes `recovered_blocks`. The SHA/RandomX attempt counts for a recovered block cannot be reconstructed from a lost RPC response.

**Stop Mining** requests a cooperative stop. An in-progress mining RPC must finish or time out before the worker can stop. Six consecutive non-transient RPC failures still stop the worker to avoid repeatedly mining with a broken configuration.

## Wallet backup

Stop mining and shut down the English Edition node before copying wallet files or making an offline backup. Back up `%LOCALAPPDATA%\BTCNative2\solo-miner-v3-en` to a secure location and protect any wallet recovery material and private keys. Keep copies of your wallet data and passphrases separately from the application ZIP.

## Package files

`bin/btcnative2d.exe` is the BTC Native2 V3 wallet-enabled node with RandomX proof validation. `bin/bitcoin-cli.exe` is the local RPC client. `miner-ui.ps1`, `miner-ui-controller.ps1`, and `miner-ui-v3-worker.ps1` implement the dashboard, node controls, and CPU mining loop. `miner-edition.json` configures the independent English Edition ports and storage name.

This is a development build for local testing. See `COPYING` for license details.
