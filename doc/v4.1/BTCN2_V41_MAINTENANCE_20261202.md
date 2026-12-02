# BTCN2 V4.1 Windows maintenance update

This update fixes remembered data-directory selection, mainnet address examples and Mining Studio Tor port collisions. Genesis, consensus rules, serialization, mining rewards, SHA-256d, RandomX ticket validation and checkpoint/background-verification algorithms are unchanged.

## Changes

- Core already defaults to V4.1 storage. Qt now replaces a remembered V4 default selection with the V4.1 default. Explicit custom paths remain supported, and old runtime files are not moved or deleted.
- The shared mainnet address-entry example uses `btn21` instead of Bitcoin's `bc1`. It is used by Pay To, Sign Message, Verify Message, address editing and change-address controls. The example remains intentionally invalid and is not a payment destination.
- Mining Studio retains its Tor ownership checks. If the preferred pair is unavailable, it probes another loopback pair, verifies the spawned process and persists the chosen ports in `miner-ui-v4-tor-ports.json` under that node's datadir. A per-datadir mutex serializes startup. An unrelated Tor process is neither adopted nor stopped.
- Qt uses static Qt 6.8.2 and embedded Tor. Studio is available as a one-file executable and a portable ZIP. Packages contain license notices and SHA-256 manifests.

## Upgrade

Close the old application window and allow shutdown to finish before replacing its files. Studio's explicitly started node/miner can remain running when its window closes; check the status before changing node configuration.

The Windows Qt default is `%LOCALAPPDATA%\BTCNative2-V4.1`, with blocks in its `blocks` subdirectory. Studio defaults to `%LOCALAPPDATA%\BTCNative2-V4.1-MiningStudio`. Test networks require separate data directories.

Changing a datadir can create a new onion identity. To preserve your own bootstrap host's published address, back up the old and new directories and retain that host's `onion_v3_private_key` in the new directory while the node is stopped. Keep this key private; do not copy it to other nodes. Wallet and chain migration are separate operations and are not performed automatically by this update.

## Verification scope

- The rebuilt native binaries passed 57 focused DNA test cases and 3,019 assertions. Other suite cases were skipped in this maintenance verification.
- Fresh checkpoint selection, session boundary retention, restart selection, background RandomX progress and invalid-ticket detection passed targeted regtest checks.
- Qt startup, an onion endpoint, two-node block synchronization and a Studio worker mining a regtest block passed. Packaged Studio extraction and internal manifests were verified.
- The GUI directory picker showed V4.1 when the stored selection was the V4 default. Starting Qt without a datadir argument used and persisted V4.1.
- Tor collision tests covered occupied defaults, one busy port, independent datadirs, persisted/reused ports and rejection of another datadir's Tor. The pre-existing Tor process remained running. Packaged mainnet `StartNode` reported online and Tor ready.
- Separate mainnet nodes matched block 8 and reported onion peer connections. This confirms that observed mainnet synchronization case; it does not establish broad network availability or independent miner distribution.
- Shared address-placeholder wiring and compiled strings were verified. Direct visual verification of both Sign/Verify tabs was limited by the desktop-control environment.
- Asset checksums, ZIP integrity and runtime-secret exclusion were checked. Retained upstream translation examples and vendor metadata are not developer identity evidence.

Unsigned binaries remain staging/prerelease material. Extended external-network coverage and the seven-day soak test remain pending. Experimental dynamic checkpoints remain opt-in, and provisional history is not fully verified until the background audit catches up.

No wallets, node identity keys, RPC cookies, peer databases, runtime logs or private audit reports belong in a release asset.

The Windows Tor regression checks can be repeated against an extracted Studio portable package:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\contrib\dna\test-miner-ui-v4-tor-ports.ps1 -PackageDir "C:\BTCN2\Studio"
```

The test uses new scratch datadirs, retains their state for inspection and stops only the Tor instances it creates. It does not mine or modify an existing wallet.
