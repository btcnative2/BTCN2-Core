# BTCN2 V4.2.0 wallet migration and recovery

## Backup first

Before upgrading, use the wallet backup function or:

```text
backupwallet "C:\\secure\\btcn2-wallet-backup.dat"
```

Store the backup offline and protect it with the same care as the wallet. Never post it publicly.

## Existing data directory

The Windows V4.2 launcher retains the existing directory name `%LOCALAPPDATA%\\BTCNative2-V4.1`. The name is historical. Do not delete or overwrite the directory. If you need a trial installation, choose a separate data directory and use a separate wallet copy.

## Loading and migration

Confirm the wallet name with:

```text
listwallets
getwalletinfo
```

If a legacy wallet requires migration, review the wallet's own backup first and use the supported `migratewallet` RPC only after confirming the destination and backup. Do not replace a wallet database manually.

## Balance states

The wallet may show confirmed, immature, and spendable balances differently. Coinbase rewards remain immature until the consensus maturity requirement is met. A wallet balance of zero during synchronization does not by itself prove that funds are lost.

If expected funds are missing, first let block synchronization complete, then allow wallet scanning to finish. Use `getwalletinfo` to inspect scanning progress. `rescanblockchain` is a targeted recovery tool after the wallet and chain are stable; it is not the first response to a node that is still downloading blocks.

## What not to share

Never request or publish private keys, seed phrases, wallet passwords, wallet files, RPC cookies, Tor identity files, or private endpoints in public reports. Redact addresses when privacy matters, while retaining enough height and transaction information for reproducibility.
