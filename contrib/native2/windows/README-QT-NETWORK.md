# BTCN2 V4 Qt network package

Build the package with `Package-V4-Network-Qt.ps1`, extract it completely, and run the generated launcher. The launcher starts the bundled Qt wallet with an isolated data directory and the configured V4 peers.

RPC is local-only. P2P connectivity may use a public address, forwarded TCP port, IPv6, or the optional mesh helper. Every node must use the same genesis block and consensus rules. Never reuse a private-regtest or V3 chainstate with mainnet.

Check the node window for synchronized headers, active blocks, peer count, and the current best block hash before sending funds or mining.
