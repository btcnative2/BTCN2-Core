# BTCN2 V4.2.0 upgrade guide

V4.2.0 is a consensus upgrade of the existing BTCN2 mainnet. It keeps the existing genesis block and history. The mainnet activation height is **18,924**.

## Before upgrading

- Back up the wallet using the wallet's normal backup function or the `backupwallet` RPC.
- Record the current release, network, data directory, and wallet names.
- Close Qt and wait for the process to exit cleanly.
- Keep the old installation available until the new node has loaded and synchronized.

Never publish a wallet file, seed phrase, private key, password, RPC cookie, or Tor identity file in a support request.

## From V4.1 Qt or Mining Studio

The V4.2 package may load the existing `%LOCALAPPDATA%\\BTCNative2-V4.1` data directory. The directory name is historical and does not mean that V4.2 is a V4.1 consensus node. Do not overwrite or delete the directory during the upgrade. If testing with a fresh directory, select a new path and keep it separate from the live wallet.

After launch:

1. Confirm that the network is mainnet.
2. Confirm that the expected wallet is loaded.
3. Check `getblockchaininfo` and `getpeerinfo`.
4. Wait for block synchronization and the background RandomX audit.
5. Confirm the next ticket version and activation height reported by `getblockchaininfo`.

At or after height 18,924, V3-compatible software is required. Older V4.1 nodes may reject V3 blocks.

## Rollback

Do not use an older node to continue the chain after V3 activation. If you need to inspect historical data, use a copy of the data directory and do not mine or broadcast from it.

## What this upgrade does not change

The upgrade does not reset genesis, change the emission schedule, add an emergency difficulty reduction, or guarantee recovery of a stalled chain. It does not guarantee ASIC compatibility, equal mining opportunities, profitability, or protection from large farms or profit-switching pools.
