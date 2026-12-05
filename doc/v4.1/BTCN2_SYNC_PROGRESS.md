# Block synchronization and RandomX audit progress

`getblockchaininfo` reports two separate kinds of progress:

- `block_sync_progress`: active block height divided by the best known header height, in the range 0 to 1. It measures block count, not remaining processing time. Known headers are only the headers this node has learned; reaching them does not prove the network is current or reachable.
- `randomx_background_height`: the contiguous active-chain height independently checked by the background RandomX auditor.
- `randomx_background_remaining`: active block height minus the background-audited height. These blocks may already have been validated in the foreground; this counter specifically measures coverage by the independent audit.
- `randomx_background_required`: checkpoint mode is configured, so historical RandomX needs the independent audit. This flag does not guarantee that the audit thread is currently running. Missing/pruned block data or a failed verifier can prevent completion; inspect `debug.log` if it stops advancing.

`verificationprogress` remains available for existing clients. When the network has no transaction-rate estimate, it uses the known block/header height ratio instead of returning a misleading 100%. It excludes the independent RandomX audit. Other networks retain their transaction-based estimate.

Qt and Mining Studio display block synchronization separately from the RandomX audit. A node can reach all known headers while checkpoint history is still provisional. When checkpoint mode is disabled, the display identifies foreground validation rather than treating a background height of zero as proof that all blocks missed their RandomX checks.

For example, 4,287 blocks and 18,923 headers is about 22.65% by block count. Downloading all 18,923 blocks gives 100% block synchronization, but an audit height of 100 still leaves 18,823 blocks outside the independent background audit.

No remaining-time estimate is provided for the height-based progress display: block processing cost, RandomX memory/CPU use and peer transfer speed vary. These changes affect reporting only, not consensus, checkpoint selection, mining, genesis or wallet data.
