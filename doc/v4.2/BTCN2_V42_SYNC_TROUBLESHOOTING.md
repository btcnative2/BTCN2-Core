# BTCN2 V4.2.0 synchronization troubleshooting

## Read the two progress paths separately

`getblockchaininfo` reports ordinary block/header synchronization and the independent RandomX audit. Check:

```text
getblockchaininfo
getpeerinfo
```

Relevant fields include `blocks`, `headers`, `bestblockhash`, `initialblockdownload`, `block_sync_progress`, `randomx_background_height`, `randomx_background_remaining`, `randomx_header_checkpoint_height`, and `randomx_background_required`.

Headers are not block bodies and are not proof that the historical RandomX tickets have been independently audited. A node can have matching block/header heights while the background audit remains pending.

## Stalled headers or blocks

Check peer count and peer heights with `getpeerinfo`. Confirm the system clock, network profile, and genesis/network identity. Keep at least one valid peer or bootstrap path. Tor provides transport; it does not discover BTCN2 from zero peers.

Do not delete blockchain data or run a reindex as the first response. First save the release version, the relevant `getblockchaininfo` and `getpeerinfo` output, and a redacted debug log. Close the node cleanly before changing configuration.

The bridge's `--allow-stalled-chain` option is narrowly implemented for the known, fully audited mainnet tip at height 18,923 and its exact hash. It does not bypass general synchronization, peer checks, warnings, or RandomX verification requirements. Do not use it to treat an arbitrary stale or partial chain as ready.

## Background audit

`randomx_background_height` is the contiguous active-chain height independently checked by the background verifier. `randomx_background_remaining` is the number of active-chain blocks not yet covered by that audit. The provisional header checkpoint is reported separately. Wait for the audit or investigate its errors before treating historical capacity tickets as independently verified.

## Safe restart

Stop mining first, close the bridge, close Qt, and wait for the process to exit. Restart the same release with the same data directory. Do not copy a wallet, cookie, peer database, or Tor identity from another node.
