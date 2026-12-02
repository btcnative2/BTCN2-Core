# BTCN2 V3 open-testnet solo miner

This package runs an isolated V3 open-testnet node and CPU miner. It does not share a data directory with V4 or mainnet.

Provide a verified bootstrap peer list when packaging, or explicitly create the first seed node. Open only the P2P port to the Internet; RPC must remain on localhost. Back up the wallet and data directory before upgrades.

Start the UI, wait for headers and blocks to synchronize, select a payout address, and then start mining. Closing the window does not necessarily stop the node or worker; use the Stop Mining and Stop Node controls for a graceful shutdown.
