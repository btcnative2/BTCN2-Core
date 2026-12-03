# BTCN2 V4.1 background miner for Windows x64

This package runs BTCN2 mining without a window or tray icon. `ComputeWorker.exe`
hosts the existing PowerShell 5.1 worker in-process. `bin/LedgerWorker.exe` is a
byte-identical copy of the release daemon with a different filename. Product
metadata identifies BTCN2. Processes remain visible in Task Manager; there is no
service, scheduled task, Windows startup registration or process hiding.

Requires Windows PowerShell 5.1 and .NET Framework 4.8. Keep the whole directory.
For a downloaded ZIP, verify its checksum, then use Properties > Unblock on the
ZIP before extracting it. The host uses RemoteSigned only in its own runspace;
it does not change machine/user policy or override Group Policy. Downloaded
scripts still marked as Internet files can be rejected and the error is logged.
Tor runs as `tor.exe`; CLI operations can briefly appear as `bitcoin-cli.exe`.
The names do not anonymize the application's network traffic or filesystem data.

## Start on mainnet

Double-click `ComputeWorker.exe`. It starts a node and creates your own `miner`
wallet in `%LOCALAPPDATA%\BTCNative2-V4.1-BackgroundMiner`, using RPC 19631 and
P2P 19632. It starts mining only when the mainnet node has a peer, has exited IBD
and has equal local block/header heights. If still synchronizing, the node stays
running; check the log/status and run the executable again when ready.

There is no automatic restart or retry after startup failure. Errors are in
`background-controller.log`; worker output is in `background-worker.log`.
No window is shown for errors. Do not launch a second miner on the same datadir.
Back up your wallet. The node automatically creates a local reward address; no
third-party reward address is configured by this package.

## Control from PowerShell

From the extracted package directory:

```powershell
.\Manage-Background.ps1 -Action Status
.\Manage-Background.ps1 -Action StartNode
.\Manage-Background.ps1 -Action StartMining
.\Manage-Background.ps1 -Action Stop
```

`Stop` requests cooperative shutdown, waits for the current mining RPC to finish,
then stops the node through RPC. This can take several minutes. Tor remains
available for reuse, matching Mining Studio. Do not force-kill the node to stop
mining. Set `-RewardAddress YOUR_BTCN2_ADDRESS -Action SetRewardAddress` while the
node is online and mining is stopped to change payout. Check `Status` afterwards.

All commands accept `-DataDir`, `-RpcPort` and `-P2PPort`. Use the same values for
every command on that instance. For no-window launch with custom arguments:

```powershell
$D = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-BackgroundMiner'
Start-Process .\ComputeWorker.exe -WindowStyle Hidden -ArgumentList @(
    '-DataDir', ('"' + $D + '"'), '-RpcPort', '19631', '-P2PPort', '19632'
)
```

State and counts are in `miner-ui-v4-state.json`; block records are in
`miner-ui-v4-blocks.csv`. Verify reported hashes against the active chain.
Counts and hash rates update per RPC round, not per individual hash. This is
CPU mining, not an ASIC Stratum client. Unsigned experimental software.

## Regtest

Use a new directory and unused ports. Before startup, create
`miner-ui-v4-network.json` in that directory with `{"chain":"regtest"}`. Supply
that directory explicitly to all commands. The node uses the DNA private regtest
profile and stores its chain under `dna-private-testnet`. Regtest allows isolated
mining for tests. Add a source peer with `Manage-Background.ps1 -Action AddPeer
-Peer HOST.onion:39444` if you want to synchronize an existing test chain.

## Rebuild

Run `Build-BackgroundMiner.ps1 -PackageDir PATH_TO_PORTABLE_STUDIO -OutputDir NEW_PATH`.
The script compiles the windowless host with the Windows .NET Framework compiler,
copies current controller/worker source and generates a SHA-256 manifest.
Mining consensus and native node binaries are unchanged. Keep license notices.

## Targeted verification

The Windows x64 integration test passed node/worker startup without windows,
duplicate-start rejection, mining one DNA regtest block, nonce reservation across
restart, refusing node shutdown while mining, and cooperative shutdown. Paths
with spaces were tested. No live mainnet mining, clean-machine or soak test was
performed for this package.
