# BTCN2 V4 consensus and architecture

BTCN2 V4 is a single UTXO blockchain derived from Bitcoin Core. A valid non-genesis block combines a RandomX capacity ticket with SHA-256d proof of work. The ticket commits to an immutable mining job and authorizes a bounded SHA header search space; it does not create a second chain or a separate reward.

## Validation order

1. Validate header linkage, timestamp, encoded target, and SHA-256d work.
2. Validate the block structure and Merkle commitment.
3. Validate the RandomX capacity ticket when it is above the configured bootstrap boundary.
4. Validate transactions, scripts, fees, coinbase value, and the UTXO transition.
5. Select the valid chain with the greatest accumulated chainwork.

During initial synchronization, V4 can persist a dynamic best-header checkpoint and skip historical RandomX recalculation through that boundary. SHA-256d, header linkage, Merkle, transaction, and UTXO checks remain active. This optimization trusts the bootstrap header chain for historical RandomX validity and therefore weakens independent verification under an eclipse attack.

## Mining and difficulty

RandomX ticket difficulty and the SHA-256d block target serve different purposes. A ticket authorizes work; a block is accepted only when the bounded SHA search also reaches the current block target. SHA difficulty retargets every 2,016 blocks with the configured target spacing and adjustment limits.

## Network isolation

Mainnet has its own genesis block, message start, address prefixes, P2P port, RPC port, and data directory. Private regtest and historical V3 data are incompatible. Nodes must never copy chainstate or block files between these networks.

## Security requirements

Before production launch, independently audit ticket binding, replay resistance, retarget behavior, reorganization handling, bootstrap trust, wallet recovery, P2P denial-of-service behavior, pool integration, and ASIC/CPU economics. A successful private-regtest test does not establish mainnet security.
