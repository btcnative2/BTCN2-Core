# Copyright (c) 2026 BTC Native2 contributors
# A local-only controller for the BTC Native2 V3 mining dashboard.
param(
    [ValidateSet('Status', 'PreviewNode', 'StartNode', 'StopNode', 'StartMining', 'StopMining', 'SetRewardAddress')]
    [string]$Action = 'Status',
    [ValidateRange(0, 65535)] [int]$RpcPort = 0,
    [ValidateRange(0, 65535)] [int]$P2PPort = 0,
    [ValidateRange(0, 100000)] [int]$MaxBlocks = 0,
    [string]$DataDir = '',
    [string]$RewardAddress = ''
)

$ErrorActionPreference = 'Stop'
$portableBin = Join-Path $PSScriptRoot 'bin'
$isPortable = Test-Path (Join-Path $portableBin 'btcnative2d.exe')
$packageSettings = $null
if ($isPortable) {
    $packageSettingsFile = Join-Path $PSScriptRoot 'miner-edition.json'
    if (Test-Path -LiteralPath $packageSettingsFile) {
        $packageSettings = Get-Content -LiteralPath $packageSettingsFile -Raw -Encoding UTF8 | ConvertFrom-Json
    }
}
$openTestnet = $isPortable -and $packageSettings -and $packageSettings.network_mode -eq 'open-testnet'
if ($openTestnet) { . (Join-Path $PSScriptRoot 'v3-open-peers.ps1') }
if ($isPortable) {
    $binDir = $portableBin
} else {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $binDir = Join-Path $repo 'build-dna-wallet\bin'
}
if ($RpcPort -eq 0) { $RpcPort = if ($packageSettings) { [int]$packageSettings.rpc_port } elseif ($isPortable) { 30171 } else { 29871 } }
if ($P2PPort -eq 0) { $P2PPort = if ($packageSettings) { [int]$packageSettings.p2p_port } elseif ($isPortable) { 30172 } else { 29872 } }
$daemon = Join-Path $binDir $(if ($isPortable) { 'btcnative2d.exe' } else { 'bitcoind-v3.exe' })
$cli = Join-Path $binDir 'bitcoin-cli.exe'
$minerWorker = Join-Path $PSScriptRoot 'miner-ui-v3-worker.ps1'
if (!$DataDir) {
    $dataName = if ($packageSettings) { [string]$packageSettings.data_name } elseif ($isPortable) { 'solo-miner-v3' } else { 'miner-ui-v3' }
    $DataDir = Join-Path $env:LOCALAPPDATA "BTCNative2\$dataName"
}
$DataDir = [IO.Path]::GetFullPath($DataDir)
$settingsPath = Join-Path $DataDir 'miner-ui-settings.json'
$minerStatePath = Join-Path $DataDir 'miner-ui-v3-state.json'
$minerStopPath = Join-Path $DataDir 'miner-ui-v3-stop.request'
$vpnSettingsPath = Join-Path $DataDir 'p2p-vpn.json'
$onionSettingsPath = Join-Path $DataDir 'v3-open-onion.json'

function Get-OnionSettings {
    if (!$openTestnet -or !(Test-Path -LiteralPath $onionSettingsPath -PathType Leaf)) { return $null }
    $settings = Get-Content -LiteralPath $onionSettingsPath -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($name in @('tor_binary', 'tor_config', 'hostname_file', 'socks_port')) {
        if (!$settings.$name) { throw "Missing $name in $onionSettingsPath" }
    }
    foreach ($path in @([string]$settings.tor_binary, [string]$settings.tor_config, [string]$settings.hostname_file)) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "V3 onion file not found: $path" }
    }
    $socksPort = [int]$settings.socks_port
    if ($socksPort -lt 1 -or $socksPort -gt 65535) { throw 'Invalid V3 onion SOCKS port.' }
    $onion = [IO.File]::ReadAllText([string]$settings.hostname_file).Trim()
    if ($onion -notmatch '^[a-z2-7]{56}\.onion$') { throw 'Invalid V3 onion hostname.' }
    return [pscustomobject]@{ tor_binary = [string]$settings.tor_binary
        tor_config = [string]$settings.tor_config; socks_port = $socksPort; onion = $onion }
}

function Ensure-OnionTor {
    $settings = Get-OnionSettings
    if (!$settings) { return }
    $running = @(Get-CimInstance Win32_Process -Filter "Name='tor.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.ExecutablePath -ieq $settings.tor_binary -and
            $_.CommandLine -and $_.CommandLine.Contains($settings.tor_config) } |
        Select-Object -First 1)
    if (!$running) {
        $process = Start-Process -FilePath $settings.tor_binary `
            -ArgumentList @('-f', ('"' + $settings.tor_config + '"')) `
            -WorkingDirectory (Split-Path $settings.tor_binary -Parent) -WindowStyle Hidden -PassThru
        $torPid = $process.Id
    } else { $torPid = [int]$running[0].ProcessId }
    for ($i = 0; $i -lt 120; ++$i) {
        if (!(Get-Process -Id $torPid -ErrorAction SilentlyContinue)) { throw 'V3 onion Tor process stopped.' }
        $listener = Get-NetTCPConnection -LocalAddress '127.0.0.1' -LocalPort $settings.socks_port `
            -State Listen -ErrorAction SilentlyContinue | Where-Object { $_.OwningProcess -eq $torPid }
        if ($listener) { return }
        Start-Sleep -Milliseconds 500
    }
    throw 'V3 onion Tor SOCKS listener did not start within one minute.'
}

function Get-P2PBindArguments {
    if ($openTestnet) { return @() }
    $bindings = @('-bind=127.0.0.1')
    if (!(Test-Path -LiteralPath $vpnSettingsPath -PathType Leaf)) { return $bindings }
    $vpnSettings = Get-Content -LiteralPath $vpnSettingsPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $ip = $null
    if (!$vpnSettings.local_vpn_ip -or
        ![Net.IPAddress]::TryParse([string]$vpnSettings.local_vpn_ip, [ref]$ip) -or
        $ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
        throw "Invalid IPv4 address in $vpnSettingsPath"
    }
    $octets = $ip.GetAddressBytes()
    if ($octets[0] -ne 100 -or $octets[1] -lt 64 -or $octets[1] -gt 127) {
        throw 'VPN P2P bind address must be a Tailscale IPv4 address (100.64.0.0/10).'
    }
    $bindings += "-bind=$ip"
    if ($vpnSettings.connect_to_peer -eq $true) {
        $peer = $null
        if (!$vpnSettings.peer_vpn_ip -or
            ![Net.IPAddress]::TryParse([string]$vpnSettings.peer_vpn_ip, [ref]$peer) -or
            $peer.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
            throw "Invalid peer IPv4 address in $vpnSettingsPath"
        }
        $peerOctets = $peer.GetAddressBytes()
        if ($peerOctets[0] -ne 100 -or $peerOctets[1] -lt 64 -or $peerOctets[1] -gt 127 -or $peer.Equals($ip)) {
            throw 'VPN P2P peer must be another Tailscale IPv4 address (100.64.0.0/10).'
        }
        if ([int]$vpnSettings.p2p_port -ne $P2PPort) {
            throw "VPN P2P configuration port does not match node port $P2PPort."
        }
        $peerPort = [int]$vpnSettings.peer_p2p_port
        if ($peerPort -lt 1 -or $peerPort -gt 65535) { throw 'Invalid peer P2P port.' }
        $bindings += "-addnode=${peer}:${peerPort}"
    }
    return $bindings
}

function Get-NodeArguments {
    $arguments = @('-regtest', ('"-datadir=' + $DataDir + '"'), "-rpcport=$RpcPort",
        "-port=$P2PPort", '-server=1', '-rpcbind=127.0.0.1', '-listen=1',
        '-rpcallowip=127.0.0.1', '-listenonion=0', '-dnsseed=0',
        '-printtoconsole=0', '-fallbackfee=0.0001', '-dnaprivatetestnet=1',
        '-dnarequiresameattempt=1')
    if ($openTestnet) {
        $onionSettings = Get-OnionSettings
        if ($onionSettings) {
            $arguments += @('-natpmp=0', '-discover=0', "-bind=127.0.0.1:${P2PPort}=onion",
                "-onion=127.0.0.1:$($onionSettings.socks_port)",
                "-externalip=$($onionSettings.onion):$P2PPort")
        } else {
            $arguments += @('-natpmp=1', '-discover=1')
        }
        $arguments += @(Get-V3OpenPeerArguments -Directory $PSScriptRoot -AllowEmpty:([bool]$packageSettings.first_seed_node))
    } else {
        $arguments += @('-natpmp=0', '-discover=0')
    }
    $arguments += @(Get-P2PBindArguments)
    return $arguments
}

function Invoke-Node([string]$Method, [string[]]$Params = @()) {
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & $cli '-regtest' '-dnaprivatetestnet=1' "-datadir=$DataDir" "-rpcport=$RpcPort" '-rpcclienttimeout=20' $Method @Params 2>&1
        $exitCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    if ($exitCode -ne 0) { throw "Node RPC $Method failed ($exitCode): $($output -join ' ')" }
    return ($output -join "`n").Trim()
}

function Invoke-NodeJson([string]$Method, [string[]]$Params = @()) {
    return ConvertFrom-Json -InputObject (Invoke-Node $Method $Params)
}

function Invoke-Wallet([string]$Wallet, [string]$Method, [object[]]$Params = @()) {
    $cookiePath = Join-Path $DataDir 'dna-private-testnet\.cookie'
    $cookie = [IO.File]::ReadAllText($cookiePath).Trim()
    $auth = [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes($cookie))
    $body = ConvertTo-Json -InputObject @{ jsonrpc = '1.0'; id = 'miner-ui'; method = $Method; params = $Params } -Compress -Depth 12
    $uri = "http://127.0.0.1:$RpcPort/wallet/$([Uri]::EscapeDataString($Wallet))"
    $response = Invoke-RestMethod -Uri $uri -Method Post -Headers @{ Authorization = "Basic $auth" } `
        -ContentType 'application/json' -Body $body -TimeoutSec 15
    if ($null -ne $response.error) { throw "Wallet $Wallet $Method failed: $($response.error.message)" }
    return $response.result
}

function Read-JsonFile([string]$Path) {
    if (Test-Path -LiteralPath $Path) { return (Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json) }
    return $null
}

function Save-JsonFile([string]$Path, [object]$Value) {
    $temp = "$Path.$PID.tmp"
    $Value | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $temp -Encoding UTF8
    Move-Item -LiteralPath $temp -Destination $Path -Force
}

function Get-NodeProcess {
    $processName = [IO.Path]::GetFileName($daemon)
    $matches = @(Get-CimInstance Win32_Process -Filter "Name='$processName'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine.Contains($DataDir) -and
            $_.CommandLine.Contains("-rpcport=$RpcPort") -and
            $_.ExecutablePath -ieq $daemon })
    return ($matches | Select-Object -First 1)
}

function Test-Ready {
    if (!(Get-NodeProcess)) { return $false }
    try { return (Invoke-Node 'getblockcount') -match '^\d+$' }
    catch { return $false }
}

function Test-Worker([object]$State, [string]$ScriptName) {
    if ($State -and $State.pid) {
        $process = Get-CimInstance Win32_Process -Filter "ProcessId=$($State.pid)" -ErrorAction SilentlyContinue
        if ($process -and $process.CommandLine -like "*$ScriptName*" -and
            $process.CommandLine.Contains($DataDir)) { return $true }
    }
    # Recover status if a worker launched before its first state write.
    $running = @(Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine.Contains($DataDir) -and
            $_.CommandLine -like "*$ScriptName*" -and
            ($ScriptName -ne 'rx-proof-worker.ps1' -or $_.CommandLine -like '*-Action Run*') })
    return $running.Count -gt 0
}

function Ensure-Wallets {
    # PowerShell 5.1 may return a JSON array as one nested pipeline item.
    $loaded = [string[]](ConvertFrom-Json -InputObject (Invoke-Node 'listwallets'))
    $available = Invoke-NodeJson 'listwalletdir'
    $names = @($available.wallets | ForEach-Object { $_.name })
    foreach ($name in @('SHA-Miner')) {
        if ($loaded -contains $name) { continue }
        if ($names -contains $name) {
            Invoke-Node 'loadwallet' @($name) | Out-Null
        } else {
            Invoke-Node 'createwallet' @($name) | Out-Null
        }
    }
    $settings = Read-JsonFile $settingsPath
    if (!$settings -or !$settings.sha_address) {
        $settings = [ordered]@{
            rpc_port = $RpcPort
            p2p_port = $P2PPort
            sha_wallet = 'SHA-Miner'
            sha_address = [string](Invoke-Wallet 'SHA-Miner' 'getnewaddress')
            created = (Get-Date).ToString('o')
        }
        Save-JsonFile $settingsPath $settings
    } elseif ([int]$settings.rpc_port -ne $RpcPort) {
        throw "This mining data directory belongs to RPC port $($settings.rpc_port)."
    }
    return $settings
}

function Get-RewardAddress([object]$Settings) {
    if (!$Settings) { return '' }
    if ($Settings.reward_address) { return [string]$Settings.reward_address }
    return [string]$Settings.sha_address
}

function Assert-ValidRewardAddress([string]$Address) {
    if ([string]::IsNullOrWhiteSpace($Address)) { throw 'The mining reward address is empty.' }
    $validation = Invoke-NodeJson 'validateaddress' @($Address)
    if (!$validation.isvalid) {
        throw 'Invalid BTCN2 address for this private regtest network. Check the receiving wallet network.'
    }
}

# Serialize address changes with worker starts across controller processes.
function Invoke-ExclusiveMiningAction([scriptblock]$Operation) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($DataDir.ToLowerInvariant()))
    } finally { $sha.Dispose() }
    $key = -join ($digest[0..15] | ForEach-Object { $_.ToString('x2') })
    $mutex = New-Object -TypeName Threading.Mutex -ArgumentList @($false, "Local\BTCN2-V3-$key")
    $locked = $false
    try {
        $locked = $mutex.WaitOne(10000)
        if (!$locked) { throw 'Mining configuration is busy. Retry after the current action completes.' }
        & $Operation
    } finally {
        if ($locked) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
    }
}

function Get-Status {
    $node = Get-NodeProcess
    $minerState = Read-JsonFile $minerStatePath
    $settings = Read-JsonFile $settingsPath
    $minerRunning = Test-Worker $minerState 'miner-ui-v3-worker.ps1'
    $state = [ordered]@{
        online = $false; network = 'BTC NATIVE2 V3 PRIVATE REGTEST'; pid = $(if ($node) { $node.ProcessId } else { $null })
        sha_running = $minerRunning; rx_running = $minerRunning
        height = 0; difficulty = 0; bestblockhash = ''; sha_hps = 0; rx_hps = 0
        cpu_percent = 0; cpu_cores = [Environment]::ProcessorCount
        sha_address = $(if ($settings) { $settings.sha_address } else { '' })
        reward_address = (Get-RewardAddress $settings)
        reward_external = [bool]($settings -and (Get-RewardAddress $settings) -ne $settings.sha_address)
        rx_address = $(if ($minerState -and $minerState.last_block) { $minerState.last_block.rx_digest_be } else { '' })
        sha_trusted = 0; sha_immature = 0; rx_trusted = 0; rx_immature = 0
        proof_ready = [bool]($minerState -and $minerState.last_block -and $minerState.last_block.rx_digest_be)
        proof_version = 3
        total_mined = $(if ($minerState) { [int]$minerState.blocks_mined + [int]$minerState.previous_sessions_blocks } else { 0 })
        total_sha_attempts = $(if ($minerState) { [int64]$minerState.sha_attempts_total } else { 0 })
        total_rx_checks = $(if ($minerState) { [int64]$minerState.rx_checks_total } else { 0 })
        last_block = $(if ($minerState) { $minerState.last_block } else { $null })
        last_error = $(if ($minerState -and $minerState.last_error) { [string]$minerState.last_error } else { '' })
        data_dir = $DataDir
    }
    if (!(Test-Ready)) { return $state }
    $state.online = $true
    try {
        $blockchain = Invoke-NodeJson 'getblockchaininfo'
        $state.height = [int]$blockchain.blocks
        $state.bestblockhash = [string]$blockchain.bestblockhash
        $state.difficulty = [double]$blockchain.difficulty
        if ($minerRunning -and $minerState) {
            $state.sha_hps = [double]$minerState.sha_hps
            $state.rx_hps = [double]$minerState.rx_hps
        }
        try {
            $balance = Invoke-Wallet 'SHA-Miner' 'getbalances'
            $state.sha_trusted = [decimal]$balance.mine.trusted
            $state.sha_immature = [decimal]$balance.mine.immature
        } catch { }
        if ($node) {
            $process = Get-Process -Id $node.ProcessId -ErrorAction SilentlyContinue
            if ($process) { $state.cpu_seconds = [double]$process.CPU }
        }
    } catch { $state.last_error = $_.Exception.Message }
    return $state
}

if ($Action -ne 'Status' -and (!(Test-Path $daemon) -or !(Test-Path $cli))) {
    throw 'Wallet-enabled BTC Native2 node is missing. Check the local bin folder or the development wallet build.'
}

switch ($Action) {
    'Status' {
        Get-Status | ConvertTo-Json -Depth 9 -Compress
    }
    'PreviewNode' {
        Write-Output ((Get-NodeArguments) -join ' ')
    }
    'StartNode' {
        if ($openTestnet) { Ensure-OnionTor }
        if (!(Test-Ready)) {
            if (Get-NodeProcess) { throw 'Owned node process exists but RPC has not become ready.' }
            # Never attach to another Bitcoin node that happens to use this port.
            $listener = Get-NetTCPConnection -LocalPort $RpcPort -State Listen -ErrorAction SilentlyContinue
            if ($listener) { throw "RPC port $RpcPort is already in use by another process." }
            New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
            $arguments = @(Get-NodeArguments)
            $started = Start-Process -FilePath $daemon -ArgumentList $arguments -WindowStyle Hidden -PassThru
            for ($i = 0; $i -lt 1200 -and !(Test-Ready); ++$i) {
                if ($started.HasExited) { throw "Node exited code $($started.ExitCode). Inspect $DataDir\regtest\debug.log" }
                Start-Sleep -Milliseconds 300
            }
            if (!(Test-Ready)) { throw 'The BTCN2 node did not expose RPC within 6 minutes.' }
        }
        $settings = Ensure-Wallets
        [ordered]@{ status = 'OK'; action = 'StartNode'; pid = (Get-NodeProcess).ProcessId
            sha_address = $settings.sha_address } | ConvertTo-Json -Compress
    }
    'StartMining' {
        Invoke-ExclusiveMiningAction {
            $minerState = Read-JsonFile $minerStatePath
            if (Test-Worker $minerState 'miner-ui-v3-worker.ps1') {
                throw 'V3 dual-PoW worker is already running for this data directory.'
            }
            if (!(Test-Ready)) { throw 'Start the isolated BTCN2 V3 private-regtest node first.' }
            $settings = Ensure-Wallets
            $payout = Get-RewardAddress $settings
            Assert-ValidRewardAddress $payout
            Remove-Item -LiteralPath $minerStopPath -Force -ErrorAction SilentlyContinue
            $arguments = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $minerWorker + '"'),
                '-DataDir', ('"' + $DataDir + '"'), '-RpcPort', "$RpcPort", '-MaxBlocks', "$MaxBlocks",
                '-ShaAddress', $payout)
            $process = Start-Process -FilePath 'powershell.exe' -ArgumentList $arguments -WindowStyle Hidden -PassThru `
                -RedirectStandardOutput (Join-Path $DataDir 'miner-ui-v3-worker.log') `
                -RedirectStandardError (Join-Path $DataDir 'miner-ui-v3-worker-errors.log')
            [ordered]@{ status = 'OK'; action = 'StartMining'; miner_pid = $process.Id
                reward_address = $payout } | ConvertTo-Json -Compress
        }
    }
    'SetRewardAddress' {
        Invoke-ExclusiveMiningAction {
            $minerState = Read-JsonFile $minerStatePath
            if (Test-Worker $minerState 'miner-ui-v3-worker.ps1') {
                throw 'Stop mining before changing the reward address.'
            }
            if (!(Test-Ready)) { throw 'Start the isolated BTCN2 V3 private-regtest node first.' }
            $settings = Ensure-Wallets
            $address = $RewardAddress.Trim()
            if ($address) { Assert-ValidRewardAddress $address }
            # Empty address restores the original SHA-Miner wallet payout.
            $saved = Read-JsonFile $settingsPath
            $saved | Add-Member -NotePropertyName reward_address -NotePropertyValue $address -Force
            Save-JsonFile $settingsPath $saved
            [ordered]@{ status = 'OK'; action = 'SetRewardAddress'
                reward_address = (Get-RewardAddress $saved)
                reward_external = [bool]($address -and $address -ne $saved.sha_address) } | ConvertTo-Json -Compress
        }
    }
    'StopMining' {
        New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
        Set-Content -LiteralPath $minerStopPath -Value 'Stop requested' -Encoding Ascii
        [ordered]@{ status = 'OK'; action = 'StopMining'; detail = 'Cooperative stop requested' } | ConvertTo-Json -Compress
    }
    'StopNode' {
        $minerState = Read-JsonFile $minerStatePath
        if (Test-Worker $minerState 'miner-ui-v3-worker.ps1') {
            throw 'Stop the V3 mining worker before stopping the node.'
        }
        $node = Get-NodeProcess
        if ($node) {
            Invoke-Node 'stop' | Out-Null
            $process = Get-Process -Id $node.ProcessId -ErrorAction SilentlyContinue
            if ($process -and !$process.WaitForExit(20000)) { throw 'Node shutdown timed out.' }
        }
        [ordered]@{ status = 'OK'; action = 'StopNode' } | ConvertTo-Json -Compress
    }
}
