# BTCN2 V4.1 Stratum Bridge

This experimental bridge connects Stratum V1 miners to a running BTCN2 V4.1 node. Use it only on the BTCN2 test network until ASIC compatibility has been validated.

Requirements:

- Python 3.10 or newer with `tkinter`.
- A running BTCN2 V4.1 node and its `bitcoin-cli.exe`.
- A BTCN2 test-network reward address.

Run `Start-BTCN2-V4-Stratum-GUI.cmd`, select the CLI and node data directory, then configure the RPC and Stratum ports. A password is required when listening beyond loopback. The password is passed through the process environment and is not stored in the settings file.

The current ticket rule keeps the coinbase immutable and advertises a zero-length extranonce. Standard ASIC firmware may require extranonce rolling and must be tested before production use.
