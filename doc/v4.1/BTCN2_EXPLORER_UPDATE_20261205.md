# BTCN2 V4.1 Explorer maintenance update

Release: `v4.1.0-explorer-fix-20261205` (5 December 2026, UTC).

## Fixed

- Search correctly routes block heights and block hashes to decoded block data.
- TXIDs return decoded transaction data. For a confirmed TXID without `txindex`,
  enter its containing block height or hash in the optional second field.
  A block lookup itself includes its decoded transactions.
- BTCN2 addresses scan the local UTXO set. Results show the scan height/bestblock,
  individual unspent outputs and total amount. This is not an address-history index
  or a spendable wallet balance; immature coinbase outputs are included and mempool
  changes are excluded. A syncing or provisionally audited node has incomplete or
  provisional information.
- Search results stay visible until another search or Overview. The two-second
  overview refresh no longer overwrites results.
- Lookups run outside the GUI thread; concurrent searches are disabled. A scan can
  take time, and closing the Explorer waits for its lookup to finish. Other scans
  are not aborted. Busy scans, pruning, missing indexes and RPC errors are reported.
- Block synchronization and independent RandomX audit warnings remain visible.

## Use

Open BTCN2 Explorer from Qt. Enter a block height, block hash, TXID or BTCN2 address
and click Search. Leave the second field empty for block/address lookups. For an
unindexed confirmed TXID, enter the containing block in that field. Click Overview
to return to the live dashboard. All lookups use your local node; no remote
explorer service is contacted and no transaction is created or broadcast.

## Verification and compatibility

The focused C++ Explorer test covers routing, invalid input, RPC error handling,
pruned data, HTML escaping, background scans and persistent results/Overview.
`contrib/dna/check-explorer.py --bin <build-bin>` exercises the identical C++ lookup
backend with a real isolated regtest node: height/hash, decoded coinbase, TXID with
height/hash, missing txindex guidance, address UTXOs and invalid inputs.
Build `test_btcn2_explorer` alongside Qt before running this script.

This is an optional Explorer/UI update. Genesis, consensus, mining algorithms,
checkpoint selection, monetary rules and wallet formats are unchanged. It does
not resolve a stalled mainnet or supply mining power. No reset or reindex is
required for the upgrade. Enabling a transaction index remains a separate operator
choice; this patch does not enable it automatically.

Stop mining and stop the node cleanly before replacing executables. Keep your own
wallet, datadir and Tor identity. Verify this release's SHA-256 manifest.

Source and final nested payloads are checked under the [release privacy baseline](BTCN2_RELEASE_PRIVACY.md).
Whitepaper V1.0 and license notices are retained. Detailed audit evidence stays
outside the repository and release assets. Windows binaries are unsigned;
clean-machine coverage, external network/ASIC tests and extended soak testing
remain incomplete. Targeted tests do not establish production readiness.
