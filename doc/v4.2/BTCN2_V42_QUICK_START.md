# BTCN2 V4.2.0 quick start

## Windows mainnet

1. Download the official [V4.2.0 release](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.2.0).
2. Download `RELEASE_SHA256SUMS.txt` and verify the files with PowerShell:

```powershell
Get-FileHash .\BTCN2-Qt-V4.2.0.exe -Algorithm SHA256
Get-FileHash .\BTCN2-Stratum-V3.exe -Algorithm SHA256
```

3. Extract the Windows package into a new directory.
4. Keep a backup of your wallet before upgrading.
5. Start `Start-Qt-Mainnet.cmd`.
6. Wait for block synchronization and review the independent RandomX audit status.
7. If using an ASIC, start `Start-Stratum-V3.cmd` and follow the [ASIC guide](BTCN2_V42_ASIC_MINING_GUIDE.md).

## Qt wallet and full node

The launcher starts `btcnative2-qt.exe` on mainnet with RPC bound to localhost at port `19431`. The existing Windows data-directory name `%LOCALAPPDATA%\\BTCNative2-V4.1` is retained for continuity. V4.2 does not create a new blockchain or move the existing wallet automatically.

Do not copy another node's wallet, `.cookie`, peer database, logs, configuration, or Tor identity. Allow Qt to close cleanly before replacing binaries or restarting.

## First checks

Use the Qt status area or the RPC console. The following fields are relevant:

```text
getblockchaininfo
getpeerinfo
getwalletinfo
```

Compare `blocks` and `headers`. Treat `randomx_background_height` and `randomx_background_remaining` separately from ordinary block synchronization. A matching block/header height does not prove that the independent RandomX audit is complete.

## Regtest

Use a separate data directory for isolated development:

```text
-regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1
```

Regtest coins and laboratory ticket formats are not mainnet coins and do not validate the mainnet fork.
