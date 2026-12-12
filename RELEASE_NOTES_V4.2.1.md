# BTCN2 Core V4.2.1

V4.2.1 adds a persistent, opt-in public Community relay and bundles BTCN2 Web V0.9.2 in the Windows Qt executable. The Web button extracts the local runtime into the selected network data directory and checks GitHub for a newer complete Web release. A newer installed local Web runtime is preserved.

Community messages and the Community signing identity are stored in `community/messages.sqlite` under the network data directory, separate from wallet data. Leaving Community keeps local history. Messages remain public and relay is best effort. Use `-communityautojoin=1` to join on startup; the default is off.

There are no changes to consensus, Genesis, block validation, wallet transaction rules, RandomX, Capacity Ticket V3, SHA-256d, Tor or mining. V4.2.0 peers remain compatible for blockchain and transaction relay; they do not participate in the new Community feature.

The Windows archive contains Qt, CLI and daemon. Run `btcnative2-qt.exe` directly. Existing data directories and wallets are not replaced. Source builds can set `BTCN2_EMBED_WEB_DIR` to a complete BTCN2 Web Windows runtime directory to embed the Web button payload.

Verification: Windows Qt, CLI and daemon built; Web 0.9.2 Python tests passed; four-node regtest, persistence and wallet lifecycle tests passed; V4.2.0 peer compatibility passed; the Qt Web button was exercised in an isolated regtest data directory. Community remains an experimental feature. No real ASIC or mainnet mining is claimed for this release.
