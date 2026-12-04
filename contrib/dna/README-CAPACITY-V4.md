# BTCN2 V4.1 Mainnet Mining Studio

This Windows package runs a BTCN2 V4.1 mainnet node and a CPU mining worker. RandomX creates a capacity ticket for an immutable mining job, and SHA-256d searches the bounded header space authorized by that ticket. Only an accepted SHA block creates a coinbase reward.

## Quick start

1. Extract the complete package.
2. Start `BTCN2-Mining-Studio-V4.exe`.
3. Start the node and wait for synchronization.
4. Keep the generated payout address or enter another compatible BTCN2 address.
5. Select a block limit and start mining.

The full node and bundled Tor start automatically when Mining Studio opens and may remain running after the window closes. Stop mining first, wait for the current RPC call to finish, and then stop the node. Mainnet data is stored in `%LOCALAPPDATA%\BTCNative2-V4.1-MiningStudio`; block files are stored in its `blocks` directory. Do not point Qt and Mining Studio at the same data directory.

For the DNA private regtest profile, see the [complete Mining Studio regtest guide](../../doc/v4.1/BTCN2_MINING_STUDIO_REGTEST.md). Simply double-clicking with no profile configuration opens mainnet. Choose a separate regtest data directory and create its network settings before launching.

## Networking

RPC listens on localhost only. The bundled Tor service is the default P2P transport, so no router port forwarding is required. Mining Studio uses dedicated local Tor ports and imports the BTCN2 mainnet Onion bootstrap peer automatically.

Saved peers and entries in `bootstrap-peers.txt` are retried when the node starts. Listening locally does not prove that the port is reachable from the Internet.

## Capacity checkpoints

Mining Studio enables experimental dynamic checkpoints by default when no choice has been saved. Historical RandomX verification is deferred to the background audit. To use an explicitly trusted hash instead, stop the Studio node and edit `miner-ui-v4-network.json` in its data directory. Example for the V4 regtest chain:

```json
{
  "chain": "regtest",
  "dynamic_capacity_checkpoint": false,
  "trusted_capacity_checkpoint": "0000019d9092d0ae179ba7bf25c0141c0f5db2f60823b8e361f5bdd50d7e138e",
  "peers": ["d7qtoe4ts7llzmw4ezaxrrukviwx43mqrg26xjjffnopqeppgycjyvad.onion:39444"]
}
```

Use a separate data directory for regtest, selected with `-DataDir` when launching the Studio script. For mainnet, set `"chain": "main"` and use a mainnet block hash independently checked on a trusted host. There is no mainnet checkpoint bundled with the package. Once the configured header is on the best-header chain, the node downloads historical blocks and skips only their RandomX ticket checks through that checkpoint. It still processes every block and verifies all other consensus rules. A hash from an untrusted peer must not be used as a checkpoint.

Once the active chain catches up to the best header, Core saves the connected tip as a local checkpoint. On subsequent starts with the same data directory, it restores that checkpoint if it is still on the active chain and descends from the configured checkpoint. The original launch hash can remain unchanged. Headers alone never advance the saved checkpoint; blocks after the previous checkpoint receive full RandomX validation. This local checkpoint is not automatically distributed to other machines.

Nodes starting with a trusted or restored capacity checkpoint also run independent background RandomX verification. `getblockchaininfo.randomx_background_height` reports the audited active-chain height. Downloaded history can be ahead of this height and remains assumed valid for RandomX until the audit catches up. Progress is saved every 100 blocks and on clean shutdown; reorgs rewind progress to the common ancestor. If a ticket is invalid, Core invalidates that block, activates an alternative valid chain when available, and requests shutdown. Missing/pruned block files leave the audit incomplete and are logged. Background verification consumes additional CPU and RandomX memory.

### Experimental best-header checkpoint each startup

Set `"dynamic_capacity_checkpoint": true` in `miner-ui-v4-network.json` (Core/Qt: `-dnadynamiccapacitycheckpoint=1`) to choose a provisional checkpoint from the first completed best-header chain each startup, without a configured block hash. Headers still require valid SHA work. RandomX is skipped for blocks on that branch through the session checkpoint and audited in the background. The session checkpoint stays fixed; new blocks above it receive full RandomX checks. Restarting selects a new header checkpoint. `randomx_header_checkpoint_height` reports this provisional boundary (-1 while waiting for headers).

An existing `"dynamic_capacity_checkpoint": false` is preserved and disables this mode. The standalone daemon and Background Miner still default to full foreground RandomX verification. A header checkpoint does not prove historical capacity tickets valid. Do not treat synchronization as completion of the RandomX audit. Dynamic anchors are saved with a distinct format and are ignored when restarting without this mode. Restart the node to apply the selected policy; merely reopening the UI can reuse an already running node.

## Mining behavior

- Each RPC round searches for at most one block.
- `budget_exhausted` is normal; the worker continues with a fresh RandomX ticket range.
- Coinbase rewards mature after 100 blocks.
- RandomX does not create a separate subsidy.
- Mining starts only after the mainnet node is ready; competing nodes can advance the tip while a round is running.

This software is experimental. Audit consensus, retarget behavior, pool/ASIC compatibility, wallet recovery, and multi-node reorganization behavior before production use.
