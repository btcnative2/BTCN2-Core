# Copyright (c) 2026 BTC Native2 contributors
# GUI controller for the BTCN2 V4.1 mainnet capacity-ticket miner.
param(
    [ValidateSet('Status', 'StartNode', 'StopNode', 'StartMining', 'StopMining', 'SyncMeshPeers', 'SetRewardAddress', 'AddPeer', 'CreateBootstrapInvite', 'ImportBootstrapInvite', 'SetAutoStart', 'SetWindowsStartup', 'SetP2PFirewall')]
    [string]$Action = 'Status',
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$RpcPort = 19531,
    [ValidateRange(1, 65535)][int]$P2PPort = 19532,
    [ValidateRange(0, 1)][int]$Listen = 1,
    [ValidateRange(0, 2147483647)][int]$MaxBlocks = 0,
    [ValidateRange(1, 100000)][int]$RXTries = 300,
    [ValidateRange(1, 10000000)][int]$SHATries = 1000000,
    [string]$RewardAddress = '',
    [switch]$BackgroundWorker,
    [string]$Peer = '',
    [string]$Invite = '',
    [ValidateRange(0, 1)][int]$AutoStart = 1,
    [ValidateSet('Enable', 'Remove')][string]$FirewallMode = 'Enable'
)

$ErrorActionPreference = 'Stop'
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio' }
$DataDir = [IO.Path]::GetFullPath($DataDir)
$BlocksDir = Join-Path $DataDir 'blocks'
$bin = Join-Path $PSScriptRoot 'bin'
if (!(Test-Path (Join-Path $bin 'btcnative2d.exe'))) {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $bin = Join-Path $repo 'build-dna-wallet-release\bin'
}
$daemon = Join-Path $bin 'btcnative2d.exe'
$cli = Join-Path $bin 'bitcoin-cli.exe'
$worker = Join-Path $PSScriptRoot 'miner-ui-v4-worker.ps1'
if ($BackgroundWorker) {
    $bin = Join-Path $PSScriptRoot 'bin'
    $daemon = Join-Path $bin 'LedgerWorker.exe'
    $cli = Join-Path $bin 'bitcoin-cli.exe'
    $worker = Join-Path $PSScriptRoot 'ComputeWorker.exe'
}
$settingsPath = Join-Path $DataDir 'miner-ui-v4-settings.json'
$networkPath = Join-Path $DataDir 'miner-ui-v4-network.json'
$chainSettings = $(if (Test-Path -LiteralPath $networkPath) {
    Get-Content -LiteralPath $networkPath -Raw -Encoding UTF8 | ConvertFrom-Json
})
$studioRegtest = [string]$chainSettings.chain -eq 'regtest'
$bootstrapPath = Join-Path $PSScriptRoot 'bootstrap-peers.txt'
$meshScript = Join-Path $PSScriptRoot 'btcn2-mesh.ps1'
$autoNodeScript = Join-Path $PSScriptRoot 'miner-ui-v4-auto-node.ps1'
$firewallScript = Join-Path $PSScriptRoot 'miner-ui-v4-firewall.ps1'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$runValue = 'BTCNative2V41MiningStudioMainnetNode'
$statePath = Join-Path $DataDir 'miner-ui-v4-state.json'
$stopPath = Join-Path $DataDir 'miner-ui-v4-stop.request'
$rpcArgs = @("-datadir=$DataDir", "-rpcport=$RpcPort", '-rpcclienttimeout=20')
if ($studioRegtest) { $rpcArgs += @('-regtest', '-dnaprivatetestnet=1') }
$torDir = Join-Path $PSScriptRoot 'tor'
$torBinary = Join-Path $torDir 'tor.exe'
$torSocksPort = 39060
$torControlPort = 39061
$torPortsPath = Join-Path $DataDir 'miner-ui-v4-tor-ports.json'

function Read-TorPorts {
    if (!(Test-Path -LiteralPath $torPortsPath -PathType Leaf)) { return }
    $ports = Get-Content -LiteralPath $torPortsPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $socks = [int]$ports.socks_port
    $control = [int]$ports.control_port
    if ($ports.version -ne 1 -or $socks -lt 1024 -or $socks -gt 65535 -or
        $control -lt 1024 -or $control -gt 65535 -or $socks -eq $control) {
        throw 'Invalid bundled Tor port settings.'
    }
    $script:torSocksPort = $socks
    $script:torControlPort = $control
}

Read-TorPorts

function Test-OwnedBundledTor {
    $listeners = @(Get-NetTCPConnection -LocalAddress '127.0.0.1' -LocalPort $torSocksPort,$torControlPort -State Listen -ErrorAction SilentlyContinue)
    if ($listeners.Count -ne 2 -or @($listeners.OwningProcess | Select-Object -Unique).Count -ne 1) { return $false }
    $owner = Get-CimInstance Win32_Process -Filter "ProcessId=$($listeners[0].OwningProcess)" -ErrorAction SilentlyContinue
    $stateDir = Join-Path $DataDir 'tor'
    $oneFileCache = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1\MiningStudio-OneFile'
    $knownBinary = $owner -and ($owner.ExecutablePath -ieq $torBinary -or
        ($owner.ExecutablePath -like (Join-Path $oneFileCache 'app-*\tor\tor.exe')))
    $stateArgument = [regex]::Escape($stateDir)
    $ownsState = $owner -and $owner.CommandLine -and
        $owner.CommandLine -match ('(?i)(?:^|\s)--DataDirectory\s+(?:"' + $stateArgument + '"|' + $stateArgument + ')(?=\s|$)')
    return [bool]($knownBinary -and $ownsState)
}

function Ensure-BundledTor {
    if (!(Test-Path -LiteralPath $torBinary -PathType Leaf)) { return $false }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $lockId = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($DataDir.ToLowerInvariant()))).Replace('-', '') }
    finally { $sha.Dispose() }
    $mutex = [Threading.Mutex]::new($false, ('Local\BTCN2-Studio-Tor-' + $lockId))
    $locked = $false
    $process = $null
    $startedTorReady = $false
    try {
        try { $locked = $mutex.WaitOne(15000) }
        catch [Threading.AbandonedMutexException] { $locked = $true }
        if (!$locked) { throw 'Another Studio instance is starting Tor. Try again shortly.' }
        Read-TorPorts
        if (Test-OwnedBundledTor) { return $true }

        # Probe actual binds, including Windows excluded-port ranges, without adopting or stopping other processes.
        $candidates = @($torSocksPort) + @(39060..39258 | Where-Object { $_ % 2 -eq 0 })
        $selected = $false
        foreach ($candidate in ($candidates | Select-Object -Unique)) {
            $control = $(if ($candidate -eq $torSocksPort) { $torControlPort } else { $candidate + 1 })
            if (@($candidate,$control | Where-Object { $_ -in @($RpcPort,$P2PPort,($P2PPort + 1)) }).Count) { continue }
            $socksProbe = $null; $controlProbe = $null
            try {
                $socksProbe = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $candidate)
                $controlProbe = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $control)
                $socksProbe.Server.ExclusiveAddressUse = $true
                $controlProbe.Server.ExclusiveAddressUse = $true
                $socksProbe.Start(); $controlProbe.Start()
                $script:torSocksPort = [int]$candidate
                $script:torControlPort = [int]$control
                $selected = $true
            } catch [Net.Sockets.SocketException] {
                # Another process owns the pair, or Windows reserves it.
            } finally {
                if ($socksProbe) { $socksProbe.Stop() }
                if ($controlProbe) { $controlProbe.Stop() }
            }
            if ($selected) { break }
        }
        if (!$selected) { throw 'No available loopback port pair for bundled Tor.' }

        $stateDir = Join-Path $DataDir 'tor'
        New-Item -ItemType Directory -Path $stateDir -Force | Out-Null
        $torArgs = @('--DataDirectory', ('"' + $stateDir + '"'),
            '--SocksPort', "127.0.0.1:$torSocksPort", '--ControlPort', "127.0.0.1:$torControlPort",
            '--CookieAuthentication', '1', '--GeoIPFile', ('"' + (Join-Path $torDir 'data\geoip') + '"'),
            '--GeoIPv6File', ('"' + (Join-Path $torDir 'data\geoip6') + '"'))
        $process = Start-Process -FilePath $torBinary -ArgumentList $torArgs -WorkingDirectory $torDir -WindowStyle Hidden -PassThru
        for ($i = 0; $i -lt 100; ++$i) {
            if ($process.HasExited) { throw "Bundled Tor exited with code $($process.ExitCode)." }
            $listeners = @(Get-NetTCPConnection -LocalAddress '127.0.0.1' -LocalPort $torSocksPort,$torControlPort -State Listen -ErrorAction SilentlyContinue)
            if ($listeners.Count -eq 2 -and @($listeners | Where-Object { $_.OwningProcess -ne $process.Id }).Count -eq 0 -and (Test-OwnedBundledTor)) {
                $temporary = "$torPortsPath.$PID.tmp"
                try {
                    $ports = @{ version = 1; socks_port = $torSocksPort; control_port = $torControlPort }
                    [IO.File]::WriteAllText($temporary, ($ports | ConvertTo-Json), [Text.UTF8Encoding]::new($true))
                    Move-Item -LiteralPath $temporary -Destination $torPortsPath -Force
                } finally { Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue }
                $startedTorReady = $true
                return $true
            }
            Start-Sleep -Milliseconds 100
        }
        throw 'Bundled Tor did not become ready on its selected ports.'
    } finally {
        if ($process -and !$startedTorReady -and !$process.HasExited) {
            $process.Kill()
            [void]$process.WaitForExit(5000)
        }
        if ($locked) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
    }
}

function Invoke-Rpc([string]$Method, [string[]]$Arguments = @(), [string]$Wallet = '') {
    $old = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $commandArgs = @($rpcArgs)
        if ($Wallet) { $commandArgs += "-rpcwallet=$Wallet" }
        $commandArgs += $Method
        $commandArgs += $Arguments
        $out = & $cli @commandArgs 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $old }
    if ($code -ne 0) { throw "RPC $Method ($code): $($out -join ' ')" }
    return ($out -join "`n").Trim()
}

function Invoke-RpcJson([string]$Method, [string[]]$Arguments = @(), [string]$Wallet = '') {
    return (Invoke-Rpc $Method $Arguments $Wallet | ConvertFrom-Json)
}

function Read-Json([string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        try { return (Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { }
    }
    return $null
}

function Save-Json([object]$Object, [string]$Path) {
    $temp = "$Path.$PID.tmp"
    try {
        [IO.File]::WriteAllText($temp, ($Object | ConvertTo-Json -Depth 12), [Text.UTF8Encoding]::new($true))
        Move-Item -LiteralPath $temp -Destination $Path -Force
    } finally { Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue }
}

function Assert-Peer([string]$Address) {
    $Address = $Address.Trim()
    $parsed = [regex]::Match($Address, '^(?<host>\[[0-9a-fA-F:.%]+\]|[a-zA-Z0-9][a-zA-Z0-9.-]*):(?<port>[0-9]{1,5})$')
    if (!$parsed.Success) { throw 'Peer must be host:port, IPv4:port, or [IPv6]:port.' }
    $portNumber = [int]$parsed.Groups['port'].Value
    if ($portNumber -lt 1 -or $portNumber -gt 65535) { throw 'Peer port must be 1..65535.' }
    $hostName = $parsed.Groups['host'].Value
    if ($hostName.StartsWith('[')) {
        $ip = $null
        if (![Net.IPAddress]::TryParse($hostName.Trim('[', ']'), [ref]$ip) -or
            $ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetworkV6) {
            throw 'Invalid bracketed IPv6 peer address.'
        }
    } elseif ($hostName -match '(^\.|\.\.|\.$|^\-|\-$|\.\-|\-\.)') {
        throw 'Invalid hostname.'
    }
    return $Address
}

function Get-NetworkSettings {
    $settings = Read-Json $networkPath
    $peers = @()
    if ($settings -and $settings.peers) { $peers = @($settings.peers) }
    return [pscustomobject]@{
        listen = $(if ($settings -and $null -ne $settings.listen) { [int]$settings.listen } else { 1 })
        auto_start = $(if ($settings -and $null -ne $settings.auto_start) { [int]$settings.auto_start } else { 1 })
        peers = $peers
        chain = $(if ([string]$settings.chain -eq 'regtest') { 'regtest' } else { 'main' })
        trusted_capacity_checkpoint = [string]$settings.trusted_capacity_checkpoint
        dynamic_capacity_checkpoint = $(if ($settings -and $null -ne $settings.dynamic_capacity_checkpoint) { [bool]$settings.dynamic_capacity_checkpoint } else { !$BackgroundWorker })
    }
}

function Get-WindowsStartupEnabled {
    $savedCommand = (Get-ItemProperty -LiteralPath $runKey -Name $runValue -ErrorAction SilentlyContinue).$runValue
    if ([string]::IsNullOrWhiteSpace([string]$savedCommand)) { return $false }
    $expectedDataDir = '-DataDir "' + $DataDir + '"'
    return ($savedCommand.IndexOf($expectedDataDir, [StringComparison]::OrdinalIgnoreCase) -ge 0 -and
        $savedCommand.Contains("-RpcPort $RpcPort") -and $savedCommand.Contains("-P2PPort $P2PPort"))
}

function Get-P2PFirewallStatus {
    if (!(Test-Path -LiteralPath $daemon -PathType Leaf)) { return $false }
    try {
        $sha256 = [Security.Cryptography.SHA256]::Create()
        try { $hash = $sha256.ComputeHash([Text.Encoding]::UTF8.GetBytes($daemon.ToLowerInvariant())) }
        finally { $sha256.Dispose() }
        $suffix = (-join ($hash[0..5] | ForEach-Object { $_.ToString('x2') }))
        $name = "BTCNative2-V4.1-P2P-TCP-$P2PPort-$suffix"
        $rule = Get-NetFirewallRule -Name $name -ErrorAction SilentlyContinue
        if (!$rule -or $rule.Enabled -ne 'True' -or $rule.Direction -ne 'Inbound' -or $rule.Action -ne 'Allow') {
            return $false
        }
        $program = ($rule | Get-NetFirewallApplicationFilter -ErrorAction Stop).Program
        $port = ($rule | Get-NetFirewallPortFilter -ErrorAction Stop)
        return ($program -ieq $daemon -and $port.Protocol -eq 'TCP' -and [string]$port.LocalPort -eq [string]$P2PPort)
    } catch { return $false }
}

function Get-MeshState([string]$Mode = 'Status') {
    if (!(Test-Path -LiteralPath $meshScript -PathType Leaf)) {
        return [pscustomobject]@{ enabled = $false; state = 'Disabled'; ip = ''; peers = @(); error = '' }
    }
    $response = & $meshScript -Action $Mode -DataDir $DataDir
    return ($response | ConvertFrom-Json)
}

function Get-BootstrapPeers {
    $configured = @((Get-NetworkSettings).peers)
    $filePeers = @()
    if (!$studioRegtest -and (Test-Path -LiteralPath $bootstrapPath)) {
        $filePeers = @(Get-Content -LiteralPath $bootstrapPath -Encoding UTF8 |
            ForEach-Object { $_.Trim() } | Where-Object { $_ -and !$_.StartsWith('#') })
    }
    $validated = New-Object System.Collections.Generic.List[string]
    foreach ($entry in @($configured) + @($filePeers)) {
        if ([string]::IsNullOrWhiteSpace([string]$entry)) { continue }
        $peerAddress = Assert-Peer ([string]$entry)
        if (!$validated.Contains($peerAddress)) { $validated.Add($peerAddress) }
    }
    if ($validated.Count -gt 32) { throw 'Maximum 32 bootstrap peers per node.' }
    $mesh = Get-MeshState
    if ($mesh.enabled -and $mesh.state -eq 'Connected') {
        foreach ($entry in @($mesh.peers)) {
            if ($validated.Count -ge 32) { break }
            $peerAddress = Assert-Peer ([string]$entry)
            if (!$validated.Contains($peerAddress)) { $validated.Add($peerAddress) }
        }
    }
    return @($validated.ToArray())
}

function Ensure-ConfiguredPeers {
    foreach ($peerAddress in @(Get-BootstrapPeers)) {
        try { $null = Invoke-Rpc 'addnode' @($peerAddress, 'add') }
        catch {
            if ($_.Exception.Message -notmatch 'already added') { throw }
        }
    }
}

function Get-NodeProcess {
    $nodeName = [IO.Path]::GetFileName($daemon)
    $matches = @(Get-CimInstance Win32_Process -Filter "Name='$nodeName'" -ErrorAction SilentlyContinue |
        Where-Object { (!$BackgroundWorker -or $_.ExecutablePath -ieq $daemon) -and $_.CommandLine -and $_.CommandLine.Contains($DataDir) -and
            $_.CommandLine.Contains("-rpcport=$RpcPort") -and
            $_.CommandLine.Contains('-btcn2autobootstrap=1') })
    return ($matches | Select-Object -First 1)
}

function Get-MinerProcess {
    if ($BackgroundWorker) {
        return (Get-CimInstance Win32_Process -Filter "Name='ComputeWorker.exe'" -ErrorAction SilentlyContinue |
            Where-Object { $_.ExecutablePath -ieq $worker -and $_.CommandLine -and
                $_.CommandLine.Contains('-WorkerMode') -and $_.CommandLine.Contains($DataDir) -and
                $_.CommandLine.Contains("-RpcPort $RpcPort") } | Select-Object -First 1)
    }
    $matches = @(Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine.Contains('miner-ui-v4-worker.ps1') -and
            $_.CommandLine.Contains($DataDir) -and $_.CommandLine.Contains("-RpcPort $RpcPort") })
    return ($matches | Select-Object -First 1)
}

function Test-Ready {
    try { return ((Invoke-Rpc 'getblockcount') -match '^\d+$') } catch { return $false }
}

function Ensure-Wallet {
    $loaded = [string[]](Invoke-Rpc 'listwallets' | ConvertFrom-Json)
    if ($loaded -notcontains 'miner') {
        $list = Invoke-RpcJson 'listwalletdir'
        if (@($list.wallets | ForEach-Object { $_.name }) -contains 'miner') {
            $null = Invoke-Rpc 'loadwallet' @('miner')
        } else {
            $null = Invoke-Rpc 'createwallet' @('miner')
        }
    }
    $saved = Read-Json $settingsPath
    if (!$saved -or !$saved.sha_address) {
        $saved = [pscustomobject]@{
            sha_address = [string](Invoke-Rpc -Method 'getnewaddress' -Wallet 'miner')
            reward_address = ''
            rpc_port = $RpcPort
            created = (Get-Date).ToString('o')
        }
        Save-Json $saved $settingsPath
    } elseif ([int]$saved.rpc_port -ne $RpcPort) {
        throw "Data directory configured for RPC $($saved.rpc_port)."
    }
    return $saved
}

function Get-RewardAddress([object]$Settings) {
    if (!$Settings) { return '' }
    if ($Settings.reward_address) { return [string]$Settings.reward_address }
    return [string]$Settings.sha_address
}

function Assert-RewardAddress([string]$Address) {
    if (!$Address -or !(Invoke-RpcJson 'validateaddress' @($Address)).isvalid) {
        throw 'Invalid BTCN2 V4.1 mainnet payout address.'
    }
}

function Invoke-ExclusiveAction([scriptblock]$Operation) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $digest = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($DataDir.ToLowerInvariant())) }
    finally { $sha.Dispose() }
    $key = -join ($digest[0..15] | ForEach-Object { $_.ToString('x2') })
    $mutex = [Threading.Mutex]::new($false, "Local\BTCN2-V4-$key")
    $locked = $false
    try {
        $locked = $mutex.WaitOne(10000)
        if (!$locked) { throw 'Miner configuration is busy.' }
        & $Operation
    } finally {
        if ($locked) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
    }
}

function Get-Status {
    $process = Get-NodeProcess
    $miner = Get-MinerProcess
    $saved = Read-Json $settingsPath
    $workerState = Read-Json $statePath
    $networkSettings = Get-NetworkSettings
    $bootstrapCount = 0
    $bootstrapError = ''
    try { $bootstrapCount = @(Get-BootstrapPeers).Count }
    catch { $bootstrapError = $_.Exception.Message }
    $mesh = Get-MeshState
    $status = [ordered]@{
        online = $false; network = $(if ($studioRegtest) { 'BTCN2 REGTEST' } else { 'BTCN2 MAINNET' })
        pid = $(if ($process) { [int]$process.ProcessId } else { $null })
        sha_running = !!$miner; rx_running = !!$miner
        height = 0; headers = 0; difficulty = 0; bestblockhash = ''; peers = 0
        trusted_capacity_checkpoint = [string]$networkSettings.trusted_capacity_checkpoint
        dynamic_capacity_checkpoint = [bool]$networkSettings.dynamic_capacity_checkpoint
        randomx_background_height = 0; randomx_header_checkpoint_height = -1
        block_sync_progress = 0.0; initialblockdownload = $true
        randomx_background_remaining = 0; randomx_background_required = $false
        inbound_peers = 0; outbound_peers = 0; p2p_listening = $false
        listen_preference = [bool]$networkSettings.listen
        auto_start_preference = [bool]$networkSettings.auto_start
        windows_startup = [bool](Get-WindowsStartupEnabled)
        firewall_rule_ready = [bool](Get-P2PFirewallStatus)
        bootstrap_peers = $bootstrapCount
        bootstrap_error = $bootstrapError
        network_discovery_state = 'OFFLINE'; network_discovery_known_peers = 0
        network_discovery_inbound = 0; network_discovery_outbound = 0
        network_discovery_endpoints = @(); network_discovery_error = ''
        tor_bundled = [bool](Test-Path -LiteralPath $torBinary -PathType Leaf)
        tor_ready = [bool](Test-OwnedBundledTor)
        tor_socks_port = $torSocksPort; tor_control_port = $torControlPort
        mesh_enabled = [bool]$mesh.enabled; mesh_state = [string]$mesh.state
        mesh_ip = [string]$mesh.ip; mesh_peers = @($mesh.peers).Count
        mesh_error = [string]$mesh.error
        p2p_port = $P2PPort; public_ipv6_candidate = ''
        sha_hps = 0.0; rx_hps = 0.0; cpu_cores = [Environment]::ProcessorCount
        sha_address = $(if ($saved) { [string]$saved.sha_address } else { '' })
        reward_address = (Get-RewardAddress $saved)
        reward_external = [bool]($saved -and $saved.reward_address -and $saved.reward_address -ne $saved.sha_address)
        sha_trusted = 0; sha_immature = 0
        rx_address = $(if ($workerState -and $workerState.last_block) { $workerState.last_block.rx_digest_be } else { '' })
        proof_ready = [bool]($workerState -and $workerState.last_block -and $workerState.last_block.blockhash)
        proof_version = 4
        total_mined = $(if ($workerState) { [int64]$workerState.blocks_mined + [int64]$workerState.previous_sessions_blocks } else { 0 })
        total_sha_attempts = $(if ($workerState) { [int64]$workerState.sha_attempts_total } else { 0 })
        total_rx_checks = $(if ($workerState) { [int64]$workerState.rx_attempts_total } else { 0 })
        total_tickets = $(if ($workerState) { [int64]$workerState.tickets_found_total } else { 0 })
        last_block = $(if ($workerState) { $workerState.last_block } else { $null })
        last_error = $(if ($workerState) { [string]$workerState.last_error } else { '' })
        data_dir = $DataDir; blocks_dir = $BlocksDir
    }
    if (!(Test-Ready)) { return $status }
    $status.online = $true
    try {
        $chain = Invoke-RpcJson 'getblockchaininfo'
        $status.height = [int]$chain.blocks
        $status.headers = [int]$chain.headers
        $status.initialblockdownload = [bool]$chain.initialblockdownload
        $status.block_sync_progress = $(if ($status.headers -gt 0) {
            [math]::Min(1.0, [math]::Max(0.0, $status.height / [double]$status.headers))
        } else { 0.0 })
        $status.randomx_background_height = [int]$chain.randomx_background_height
        $status.randomx_background_remaining = [math]::Max(0, $status.height - $status.randomx_background_height)
        $status.randomx_background_required = $(if ($null -ne $chain.randomx_background_required) {
            [bool]$chain.randomx_background_required
        } else { [bool]($networkSettings.dynamic_capacity_checkpoint -or $networkSettings.trusted_capacity_checkpoint) })
        $status.randomx_header_checkpoint_height = [int]$chain.randomx_header_checkpoint_height
        $status.difficulty = [double]$chain.difficulty
        $status.bestblockhash = [string]$chain.bestblockhash
        try {
            $peerInfo = @(Invoke-RpcJson 'getpeerinfo')
            $status.peers = $peerInfo.Count
            $status.inbound_peers = @($peerInfo | Where-Object { $_.inbound }).Count
            $status.outbound_peers = $status.peers - $status.inbound_peers
            $status.p2p_listening = [bool]@(Get-NetTCPConnection -LocalPort $P2PPort -State Listen -ErrorAction SilentlyContinue |
                Where-Object { $_.OwningProcess -eq $process.ProcessId }).Count
        } catch { }
        try {
            $discovery = Invoke-RpcJson 'getnetworkdiscoveryinfo'
            $status.network_discovery_state = [string]$discovery.state
            $status.network_discovery_known_peers = [int]$discovery.known_peers
            $status.network_discovery_inbound = [int]$discovery.inbound
            $status.network_discovery_outbound = [int]$discovery.outbound
            $status.network_discovery_endpoints = @($discovery.local_endpoints)
        } catch { $status.network_discovery_error = $_.Exception.Message }
        try {
            $ipv6 = @(Get-NetIPAddress -AddressFamily IPv6 -AddressState Preferred -ErrorAction SilentlyContinue |
                Where-Object { $_.IPAddress -match '^[23][0-9a-fA-F]{3}:' } | Select-Object -First 1)
            if ($ipv6.Count) { $status.public_ipv6_candidate = [string]$ipv6[0].IPAddress }
        } catch { }
        if ($miner -and $workerState) {
            $status.sha_hps = [double]$workerState.sha_hps
            $status.rx_hps = [double]$workerState.rx_hps
        }
        try {
            $balance = Invoke-RpcJson -Method 'getbalances' -Wallet 'miner'
            $status.sha_trusted = [decimal]$balance.mine.trusted
            $status.sha_immature = [decimal]$balance.mine.immature
        } catch { }
        if ($process) {
            $proc = Get-Process -Id $process.ProcessId -ErrorAction SilentlyContinue
            if ($proc) { $status.cpu_seconds = [double]$proc.CPU }
        }
    } catch { $status.last_error = $_.Exception.Message }
    return $status
}

function Ensure-Node([int]$EnableListen) {
    if (!(Test-Ready)) {
        $torEnabled = Ensure-BundledTor
        $mesh = $(if ($torEnabled) { Get-MeshState } else { Get-MeshState 'Ensure' })
        if (!$torEnabled -and $mesh.enabled -and $mesh.state -ne 'Connected') {
            throw "BTCN2 mesh failed to connect: $($mesh.state) $($mesh.error)"
        }
        if (Get-NodeProcess) { throw 'V4 node process exists but RPC is unavailable. Check debug.log.' }
        if (Get-NetTCPConnection -LocalPort $RpcPort -State Listen -ErrorAction SilentlyContinue) {
            throw "RPC port $RpcPort is in use."
        }
        if ($RpcPort -eq $P2PPort) { throw 'RPC and P2P ports must differ.' }
        New-Item -ItemType Directory -Path $DataDir,$BlocksDir -Force | Out-Null
        $settings = Get-NetworkSettings
        $checkpoint = [string]$settings.trusted_capacity_checkpoint
        if ($checkpoint -and $checkpoint -notmatch '^[0-9a-fA-F]{64}$') {
            throw 'trusted_capacity_checkpoint must be a 64-character block hash.'
        }
        $settings.listen = $EnableListen
        Save-Json $settings $networkPath

        # Mainnet enforces the V4 capacity-ticket consensus rule intrinsically.
        # -dnarequirecapacityticket is only a regtest override and must not be passed here.
        $args = @('-btcn2autobootstrap=1',
            ('"-datadir=' + $DataDir + '"'), ('"-blocksdir=' + $DataDir + '"'), '-server=1', '-dnsseed=0',
            '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1',
            "-rpcport=$RpcPort", "-port=$P2PPort")
        if ($studioRegtest) { $args += @('-regtest=1', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1') }
        if ($checkpoint) { $args += "-dnatrustedcapacitycheckpoint=$checkpoint" }
        $args += ('-dnadynamiccapacitycheckpoint=' + [int][bool]$settings.dynamic_capacity_checkpoint)
        if ($torEnabled) {
            $args += @("-proxy=127.0.0.1:$torSocksPort", "-torcontrol=127.0.0.1:$torControlPort",
                '-onlynet=onion', '-listenonion=1', '-discover=0', '-dns=0', '-natpmp=0', '-landiscovery=0')
            if ($EnableListen) { $args += @('-listen=1', "-bind=127.0.0.1:$P2PPort=onion") }
            else { $args += '-listen=0' }
        } elseif ($EnableListen) {
            $args += '-listenonion=0'
            if ($mesh.enabled -and $mesh.state -eq 'Connected') {
                # Bind exclusively to the overlay and do not forward the P2P port on the LAN router.
                $args += @('-listen=1', "-bind=$($mesh.ip)", '-discover=0', '-natpmp=0')
            } else {
                $args += @('-listen=1', '-discover=1', '-natpmp=1', '-landiscovery=1',
                    '-landiscoverygroup=239.255.42.99', ("-landiscoveryport=" + ($P2PPort + 1)))
            }
        } else {
            $args += @('-listen=0', '-listenonion=0', '-natpmp=0', '-landiscovery=0')
        }
        foreach ($peerAddress in @(Get-BootstrapPeers)) {
            $args += "-addnode=$peerAddress"
        }
        $started = Start-Process -FilePath $daemon -ArgumentList $args -PassThru -WindowStyle Hidden
        for ($i = 0; $i -lt 80 -and !(Test-Ready); ++$i) {
            if ($started.HasExited) { throw "V4.1 mainnet node exited code $($started.ExitCode). See $DataDir\debug.log" }
            Start-Sleep -Milliseconds 400
        }
        if (!(Test-Ready)) { throw 'V4.1 mainnet node startup timed out. Check debug.log.' }
    }
    Ensure-ConfiguredPeers
    return Ensure-Wallet
}

if ($Action -ne 'Status' -and (!(Test-Path -LiteralPath $daemon) -or !(Test-Path -LiteralPath $cli))) {
    throw "Missing V4 Release node binaries in $bin"
}

switch ($Action) {
    'Status' { Get-Status | ConvertTo-Json -Depth 12 -Compress }
    'SyncMeshPeers' {
        if (!(Test-Ready)) { throw 'V4 node is not ready for mesh peer synchronization.' }
        $mesh = Get-MeshState
        if (!$mesh.enabled -or $mesh.state -ne 'Connected') { throw 'BTCN2 mesh is not connected.' }
        Ensure-ConfiguredPeers
        @{ status = 'OK'; action = $Action; discovered = @($mesh.peers).Count } | ConvertTo-Json -Compress
    }
    'StartNode' {
        $settings = Ensure-Node $Listen
        @{ status = 'OK'; action = $Action; sha_address = $settings.sha_address } | ConvertTo-Json -Compress
    }
    'StartMining' {
        Invoke-ExclusiveAction {
            if (Get-MinerProcess) { throw 'V4 mining worker already running.' }
            $settings = Ensure-Node $Listen
            if ($BackgroundWorker -and !$studioRegtest) {
                $chain = Invoke-RpcJson 'getblockchaininfo'
                if ($chain.initialblockdownload -or $chain.blocks -ne $chain.headers -or
                    [int](Invoke-Rpc 'getconnectioncount') -lt 1) {
                    throw 'Node started. Wait for mainnet peers and synchronization, then start mining again.'
                }
            }
            $payout = Get-RewardAddress $settings
            Assert-RewardAddress $payout
            if (!(Test-Path -LiteralPath $worker)) { throw "Missing V4 mining worker $worker" }
            Remove-Item -LiteralPath $stopPath -Force -ErrorAction SilentlyContinue
            $args = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $worker + '"'),
                '-DataDir', ('"' + $DataDir + '"'), '-RpcPort', "$RpcPort",
                '-ShaAddress', $payout, '-MaxBlocks', "$MaxBlocks",
                '-RXTries', "$RXTries", '-SHATries', "$SHATries")
            $workerHost = 'powershell.exe'
            if ($BackgroundWorker) {
                $workerHost = $worker
                $args = @('-WorkerMode') + $args[5..($args.Count - 1)]
            }
            $proc = Start-Process -FilePath $workerHost -ArgumentList $args -WindowStyle Hidden -PassThru `
                -RedirectStandardOutput (Join-Path $DataDir 'miner-ui-v4-worker.log') `
                -RedirectStandardError (Join-Path $DataDir 'miner-ui-v4-worker-errors.log')
            @{ status = 'OK'; action = $Action; pid = $proc.Id; payout = $payout } | ConvertTo-Json -Compress
        }
    }
    'StopMining' {
        New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
        Set-Content -LiteralPath $stopPath -Value 'Stop requested' -Encoding Ascii
        @{ status = 'OK'; action = $Action; detail = 'Worker stops after current RPC completes' } | ConvertTo-Json -Compress
    }
    'StopNode' {
        if (Get-MinerProcess) { throw 'Stop mining before stopping the V4 node.' }
        if (Test-Ready) { $null = Invoke-Rpc 'stop' }
        @{ status = 'OK'; action = $Action } | ConvertTo-Json -Compress
    }
    'SetRewardAddress' {
        Invoke-ExclusiveAction {
            if (!(Test-Ready)) { throw 'Start the V4 node first.' }
            if (Get-MinerProcess) { throw 'Stop mining before changing the reward address.' }
            $settings = Ensure-Wallet
            $address = $RewardAddress.Trim()
            if ($address) { Assert-RewardAddress $address }
            $settings.reward_address = $address
            Save-Json $settings $settingsPath
            @{ status = 'OK'; action = $Action; payout = (Get-RewardAddress $settings) } | ConvertTo-Json -Compress
        }
    }
    'AddPeer' {
        if (!(Test-Ready)) { throw 'Start the V4 node first.' }
        Invoke-ExclusiveAction {
            $address = Assert-Peer $Peer
            $settings = Get-NetworkSettings
            $peers = @($settings.peers)
            if ($peers -notcontains $address) {
                if ($peers.Count -ge 32) { throw 'Maximum 32 saved peers.' }
                $peers += $address
            }
            try { $null = Invoke-Rpc 'addnode' @($address, 'add') }
            catch {
                if ($_.Exception.Message -notmatch 'already added') { throw }
            }
            $settings.peers = $peers
            Save-Json $settings $networkPath
            @{ status = 'OK'; action = $Action; peer = $address; saved = $true } | ConvertTo-Json -Compress
        }
    }
    'CreateBootstrapInvite' {
        if (!(Test-Ready)) { throw 'Start the V4 node first.' }
        # Passing JSON null lets Core select its validated local endpoints. An
        # explicit [] means "use no endpoints" in the RPC contract.
        $inviteJson = Invoke-Rpc 'createbootstrapinvite' @('null', '3600', 'true')
        $inviteResponse = $inviteJson | ConvertFrom-Json
        $inviteValue = [string]($inviteResponse.PSObject.Properties['invite'].Value)
        $expiresValue = $inviteResponse.PSObject.Properties['expires_at'].Value
        @{ status = 'OK'; action = $Action; invite = $inviteValue; expires_at = $expiresValue } | ConvertTo-Json -Compress
    }
    'ImportBootstrapInvite' {
        if (!(Test-Ready)) { throw 'Start the V4 node first.' }
        if ([string]::IsNullOrWhiteSpace($Invite)) { throw 'Bootstrap Invite is empty.' }
        $result = Invoke-RpcJson 'importbootstrapinvite' @($Invite.Trim(), 'true')
        @{ status = 'OK'; action = $Action; endpoints = $result.endpoints; resolved = $result.resolved; added = $result.added; saved = $result.saved } | ConvertTo-Json -Compress
    }
    'SetAutoStart' {
        Invoke-ExclusiveAction {
            New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
            $settings = Get-NetworkSettings
            $settings.auto_start = $AutoStart
            Save-Json $settings $networkPath
            @{ status = 'OK'; action = $Action; auto_start = [bool]$AutoStart } | ConvertTo-Json -Compress
        }
    }
    'SetWindowsStartup' {
        Invoke-ExclusiveAction {
            if ($AutoStart) {
                if (!(Test-Path -LiteralPath $autoNodeScript -PathType Leaf)) {
                    throw "Windows startup script is missing: $autoNodeScript"
                }
                $powershell = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
                $command = '"' + $powershell + '" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "' + $autoNodeScript + '" -DataDir "' + $DataDir + '" -RpcPort ' + $RpcPort + ' -P2PPort ' + $P2PPort
                New-Item -Path $runKey -Force | Out-Null
                New-ItemProperty -Path $runKey -Name $runValue -Value $command -PropertyType String -Force | Out-Null
            } else {
                Remove-ItemProperty -LiteralPath $runKey -Name $runValue -ErrorAction SilentlyContinue
            }
            @{ status = 'OK'; action = $Action; windows_startup = [bool](Get-WindowsStartupEnabled) } | ConvertTo-Json -Compress
        }
    }
    'SetP2PFirewall' {
        Invoke-ExclusiveAction {
            if (!(Test-Path -LiteralPath $firewallScript -PathType Leaf)) {
                throw "Windows Firewall script missing: $firewallScript"
            }
            $powershell = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
            $command = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass',
                '-File', ('"' + $firewallScript + '"'), '-Mode', $FirewallMode,
                '-NodeBinary', ('"' + $daemon + '"'), '-P2PPort', "$P2PPort")
            $adminProcess = Start-Process -FilePath $powershell -ArgumentList $command -Verb RunAs -Wait -PassThru
            if ($adminProcess.ExitCode -ne 0) { throw "Windows Firewall setup exited $($adminProcess.ExitCode)." }
            @{ status = 'OK'; action = $Action; mode = $FirewallMode; firewall_rule_ready = [bool](Get-P2PFirewallStatus) } | ConvertTo-Json -Compress
        }
    }
}
