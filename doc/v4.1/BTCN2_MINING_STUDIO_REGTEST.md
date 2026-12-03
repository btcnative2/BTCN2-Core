# Mining Studio V4.1 — DNA private regtest guide

Use the [maintenance prerelease](https://github.com/btcnative2/BTCN2-Core/releases/tag/v4.1.0-update-20261203) for Mining Studio regtest support. These instructions run a separate regtest wallet and chain. Regtest coins are test coins; they do not transfer to mainnet.

## Download

Download `BTCN2-Mining-Studio-V4.1.exe` and `RELEASE_SHA256SUMS.txt` from the same prerelease. Save the executable as `C:\BTCN2V41\BTCN2-Mining-Studio-V4.1.exe`, or adjust `$Studio` below. Compare its SHA256 with the manifest:

```powershell
Get-FileHash 'C:\BTCN2V41\BTCN2-Mining-Studio-V4.1.exe' -Algorithm SHA256
```

The one-file executable extracts its runtime automatically. For editable scripts, use `BTCN2-Mining-Studio-V4.1-portable.zip` instead and extract the complete directory. The portable launcher inside the archive is named `BTCN2-Mining-Studio-V4.exe`.

## Prepare the peer and profile

An existing source node must run the same DNA private regtest profile (`-regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1`). On that node, run `getnetworkdiscoveryinfo` and obtain a reachable `.onion:port` from `local_endpoints`. Keep it running while the Studio node synchronizes. A Bitcoin testnet/mainnet peer cannot supply this chain.

On the Studio computer, stop any node using the selected data directory before changing settings. Open PowerShell and run this block. Enter the actual source node's onion endpoint when prompted. Leave it empty only when intentionally creating the first isolated node of a new regtest chain.

```powershell
$Studio = 'C:\BTCN2V41\BTCN2-Mining-Studio-V4.1.exe'
$Data = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio-Regtest'
$Config = Join-Path $Data 'miner-ui-v4-network.json'
$Peer = (Read-Host 'Source regtest peer, for example HOST.onion:39444').Trim()
$DynamicCheckpoint = $false

if (!(Test-Path -LiteralPath $Studio -PathType Leaf)) {
    throw "Mining Studio executable not found: $Studio"
}
New-Item -ItemType Directory -Force -Path $Data | Out-Null
if (Test-Path -LiteralPath $Config) {
    $Settings = Get-Content -LiteralPath $Config -Raw -Encoding UTF8 | ConvertFrom-Json
} else {
    $Settings = [pscustomobject]@{}
}
$Settings | Add-Member -NotePropertyName chain -NotePropertyValue 'regtest' -Force
$Settings | Add-Member -NotePropertyName dynamic_capacity_checkpoint -NotePropertyValue $DynamicCheckpoint -Force
if ($Peer) {
    $Settings | Add-Member -NotePropertyName peers -NotePropertyValue @($Peer) -Force
}
$Settings | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $Config -Encoding UTF8

Start-Process -FilePath $Studio -ArgumentList @(
    '-DataDir', ('"' + $Data + '"'),
    '-RpcPort', '39548',
    '-P2PPort', '39448'
)
```

The profile is selected by `"chain": "regtest"` in this data directory's JSON settings, not by a `-regtest` argument to the Studio launcher. The controller supplies the regtest flags to its daemon and mining worker. It stores chain blocks under `$Data\dna-private-testnet\blocks`, separately from mainnet.

The example uses RPC port 39548 and P2P port 39448, so a Qt source using 39444 can remain open on the same host. Choose unused ports if these are occupied. Keep Qt and Studio on different data directories even when they use the same chain.

## Synchronize and mine

1. Check that the Studio badge says **BTCN2 REGTEST**. The node and Tor normally start automatically; use **Start Node** if needed.
2. Wait for a peer connection and for the active block height to catch up to the source. A new data directory initially has height 0. `StartNode completed` confirms startup, not synchronization.
3. Keep the generated regtest wallet address, or select another valid address for this chain. Use **Start Mining** to launch the CPU worker.
4. Follow SHA/RandomX rates, tickets, rewards, and the last mined block in Studio. Rates update after each mining RPC round, rather than after every individual hash.
5. Use **Stop Mining**, wait for the current round to finish, then **Stop Node** for a clean shutdown. Closing the window alone may leave mining and the node running.

Do not assume the Start Mining button is a full-sync or completed-background-audit gate. Check progress before mining on an existing chain. When intentionally testing a new chain with no source peer, isolated mining creates its own history.

## Optional dynamic checkpoint mode

Set `$DynamicCheckpoint = $true` before running the setup block to enable the experimental mode. No fixed block hash is needed: the first completed best-header chain determines a provisional checkpoint for that startup. The session checkpoint stays fixed, and a later startup can select a newer tip. Historical blocks through it skip foreground RandomX checks and are checked independently in the background. New blocks above the session boundary receive full verification.

Headers do not prove historical RandomX validity. History is still provisional until the background audit catches up; this mode uses additional CPU and memory. Leave `$DynamicCheckpoint = $false` for the default behavior. More detail: [checkpoint behavior and validation record](BTCN2_V41_DYNAMIC_CHECKPOINT.md).

## Monitor the node and miner

For RPC inspection, extract `BTCN2-V4.1-Windows-x64.zip` from the same prerelease and set `$CLI` to its `bitcoin-cli.exe`. Use the exact `$Data` and RPC port supplied when opening Studio:

```powershell
$CLI = 'C:\BTCN2V41\Core\bitcoin-cli.exe' # Adjust to the extracted executable
$Data = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio-Regtest'
$Rpc = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$Data", '-rpcport=39548')
& $CLI @Rpc getblockchaininfo
& $CLI @Rpc getpeerinfo
& $CLI @Rpc -rpcwallet=miner getbalances
```

`chain` must be `regtest`. Compare `blocks` with `headers`; `initialblockdownload=false` alone does not prove the node is currently caught up. `randomx_header_checkpoint_height` is the provisional boundary (-1 when absent); `randomx_background_height` is the independently audited active-chain height.

Stream mining output in a separate PowerShell window:

```powershell
$Data = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio-Regtest'
Get-Content (Join-Path $Data 'miner-ui-v4-worker.log') -Tail 20 -Wait
```

The log appears after the mining worker starts. `V4 searching` means a round exhausted its budget without a block; `V4 BLOCK` records a mined block. The per-block CSV is `miner-ui-v4-blocks.csv` and worker state is `miner-ui-v4-state.json`. Verify a reported height/hash against the node's active chain; a reorg can remove a reward. Coinbase rewards remain immature until the chain's 100-block maturity requirement is satisfied. Ctrl+C stops following the log and does not stop mining.

## Reopen the same regtest installation

After the first setup, keep its JSON configuration, data directory, and wallet. Reopen with the same parameters:

```powershell
$Studio = 'C:\BTCN2V41\BTCN2-Mining-Studio-V4.1.exe'
$Data = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio-Regtest'
Start-Process -FilePath $Studio -ArgumentList @(
    '-DataDir', ('"' + $Data + '"'), '-RpcPort', '39548', '-P2PPort', '39448'
)
```

The node restores saved chain/checkpoint data and background progress from that directory. When upgrading the bundled daemon, stop mining and stop the old node before reopening the new Studio executable.

## Connection troubleshooting

- Confirm the source is running the same DNA regtest genesis and still advertises the peer endpoint you entered.
- Keep both computers' system clocks correct; an incorrect clock can prevent Tor connections.
- If no peer connects, inspect `$Data\dna-private-testnet\debug.log` and the Studio activity/error logs. Empty `getpeerinfo` means the node currently has no connected peer.
- If Tor ports 39060/39061 are occupied, the maintenance build selects and persists another available loopback pair in `miner-ui-v4-tor-ports.json`. It can reuse its own Tor instance for the same data directory and leaves unrelated processes running. Inspect the Studio activity/error logs if no available pair can be started.
- A height of 0 in a new directory is expected. Do not copy another user's wallet or Tor identity, and do not copy a live LevelDB directory to try to resume synchronization.
