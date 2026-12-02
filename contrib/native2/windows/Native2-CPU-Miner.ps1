# BTC Native2 CPU solo miner (real SHA256d proof-of-work via Bitcoin Core's
# generatetoaddress implementation). Use with an isolated experimental node.
[CmdletBinding()]
param(
    [ValidateSet('Start', 'Run', 'Status', 'Stop')]
    [string]$Action = 'Status',
    [string]$Address = '',
    [ValidateRange(0, 86400)]
    [int]$IntervalSeconds = 15,
    [ValidateRange(0, 1000000)]
    [int]$MaxBlocks = 0,
    [ValidateRange(1, 50000000)]
    [int]$MaxTries = 8000000,
    [ValidateRange(1, 8)]
    [int]$Threads = 8,
    [ValidateRange(1, 64)]
    [int]$BlocksPerCall = 8
)

$ErrorActionPreference = 'Stop'
$cli = Join-Path $PSScriptRoot 'bitcoin-cli.exe'
$dataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-2016'
$stateDir = Join-Path $dataDir 'cpu-miner'
$pidFile = Join-Path $stateDir 'miner.pid'
$stopFile = Join-Path $stateDir 'stop.request'
$statusFile = Join-Path $stateDir 'status.json'
$logFile = Join-Path $stateDir 'miner.log'

function Get-MinerProcess {
    if (-not (Test-Path -LiteralPath $pidFile)) { return $null }
    $parsedPid = 0
    if (-not [int]::TryParse((Get-Content -LiteralPath $pidFile -Raw).Trim(), [ref]$parsedPid)) { return $null }
    $process = Get-Process -Id $parsedPid -ErrorAction SilentlyContinue
    if ($null -eq $process -or $process.ProcessName -notmatch '^(pwsh|powershell)$') { return $null }
    return $process
}

function Invoke-Native2Cli([string[]]$RpcArgs) {
    $result = & $cli "-datadir=$dataDir" '-chain=main' @RpcArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "RPC failed: $($result -join ' ')" }
    return $result
}

function Ensure-MinerWalletLoaded {
    # PowerShell 5.1 wraps JSON arrays emitted through the pipeline as an
    # additional array element. Convert from the complete JSON string instead.
    $wallets = ConvertFrom-Json -InputObject (Invoke-Native2Cli @('listwallets') | Out-String)
    if ($wallets -contains 'miner') { return }

    # Only load an existing local wallet, never create or overwrite one.
    $available = Invoke-Native2Cli @('listwalletdir') | Out-String | ConvertFrom-Json
    if (@($available.wallets | Where-Object { $_.name -eq 'miner' }).Count -ne 1) {
        throw 'Wallet miner is not found in this node data directory. No wallet was created.'
    }
    try {
        Invoke-Native2Cli @('loadwallet', 'miner') | Out-Null
        Write-Output 'Existing wallet miner loaded automatically.'
        # Successful loadwallet RPC confirms that the wallet is available.
        # A subsequent listwallets call can race with the load transition.
        return
    } catch {
        # Another process may have loaded this wallet after listwallets.
        $wallets = ConvertFrom-Json -InputObject (Invoke-Native2Cli @('listwallets') | Out-String)
        if ($wallets -notcontains 'miner') { throw }
    }
}

function Write-MinerStatus([hashtable]$value) {
    $value | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $statusFile -Encoding UTF8
}

function Write-MinerLog([string]$message) {
    $line = ('[{0:yyyy-MM-dd HH:mm:ss}] {1}' -f (Get-Date), $message)
    Add-Content -LiteralPath $logFile -Value $line -Encoding UTF8
    Write-Output $line
}

if ($Action -ne 'Status' -and -not (Test-Path -LiteralPath $cli -PathType Leaf)) {
    throw "Missing bitcoin-cli.exe beside script: $cli"
}

if ($Action -in @('Start', 'Run')) {
    if (-not $Address.StartsWith('btn21')) { throw 'Supply your Native2 Bech32 address with -Address btn21...' }
    $blockchain = Invoke-Native2Cli @('getblockchaininfo') | Out-String | ConvertFrom-Json
    if ($blockchain.chain -ne 'main') { throw 'Not connected to BTC Native2 main chain.' }
    Ensure-MinerWalletLoaded
    $addressInfo = Invoke-Native2Cli @('-rpcwallet=miner', 'getaddressinfo', $Address) | Out-String | ConvertFrom-Json
    if (-not $addressInfo.ismine) { throw 'The destination address does not belong to the loaded miner wallet.' }
    if (-not (Test-Path -LiteralPath $stateDir)) { New-Item -ItemType Directory -Path $stateDir -Force | Out-Null }
}

switch ($Action) {
    Start {
        $existing = Get-MinerProcess
        if ($existing) { Write-Output "CPU miner already running: PID $($existing.Id)"; break }
        Remove-Item -LiteralPath $stopFile, $pidFile -ErrorAction SilentlyContinue
        $shell = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
        $argsLine = '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Action Run -Address "' + $Address + '" -IntervalSeconds ' + $IntervalSeconds + ' -MaxBlocks ' + $MaxBlocks + ' -MaxTries ' + $MaxTries + ' -Threads ' + $Threads + ' -BlocksPerCall ' + $BlocksPerCall
        $process = Start-Process -FilePath $shell -ArgumentList $argsLine -PassThru -WindowStyle Hidden
        Write-Output "Started BTC Native2 CPU miner PID=$($process.Id), interval=${IntervalSeconds}s, threads=$Threads, batch=$BlocksPerCall."
        Write-Output "Status: .\Native2-CPU-Miner.cmd -Action Status"
        Write-Output "Stop:   .\Native2-CPU-Miner.cmd -Action Stop"
        break
    }
    Run {
        $existing = Get-MinerProcess
        if ($existing -and $existing.Id -ne $PID) { throw "CPU miner already running: PID $($existing.Id)" }
        Set-Content -LiteralPath $pidFile -Value $PID -Encoding ASCII
        $started = Get-Date
        $count = 0
        $lastHash = ''
        $lastError = ''
        Write-MinerLog "CPU PoW worker started PID=$PID, address=$Address, interval=${IntervalSeconds}s, maxtries=$MaxTries, threads=$Threads, batch=$BlocksPerCall."
        try {
            while (-not (Test-Path -LiteralPath $stopFile)) {
                if ($MaxBlocks -gt 0 -and $count -ge $MaxBlocks) { break }
                $iteration = [System.Diagnostics.Stopwatch]::StartNew()
                try {
                    $remaining = if ($MaxBlocks -gt 0) { $MaxBlocks - $count } else { $BlocksPerCall }
                    $requestCount = [Math]::Min($BlocksPerCall, $remaining)
                    # ConvertFrom-Json returns the hash array directly in
                    # Windows PowerShell 5.1; @() would nest it and miscount.
                    $hashes = ConvertFrom-Json -InputObject (Invoke-Native2Cli @('generatetoaddress', [string]$requestCount, $Address, [string]$MaxTries, [string]$Threads) | Out-String)
                    $iteration.Stop()
                    if ($hashes.Count -gt 0) {
                        $height = [int](Invoke-Native2Cli @('getblockcount') | Select-Object -First 1)
                        $lastError = ''
                        $count += $hashes.Count
                        $lastHash = [string]$hashes[-1]
                        Write-MinerLog ('MINED height={0}..{1} count={2} last_hash={3} duration={4:N3}s total={5}' -f ($height - $hashes.Count + 1), $height, $hashes.Count, $lastHash, $iteration.Elapsed.TotalSeconds, $count)
                    } else {
                        $height = [int](Invoke-Native2Cli @('getblockcount') | Select-Object -First 1)
                        Write-MinerLog "No block found within maxtries=$MaxTries; trying again."
                    }
                } catch {
                    $lastError = $_.Exception.Message
                    $height = -1
                    Write-MinerLog "RPC error: $lastError"
                }
                Write-MinerStatus @{
                    pid = $PID; started = $started.ToString('o'); last_update = (Get-Date).ToString('o')
                    blocks_mined = $count; last_height = $height; last_hash = $lastHash
                    last_error = $lastError; address = $Address; interval_seconds = $IntervalSeconds
                    threads = $Threads; blocks_per_call = $BlocksPerCall
                    mining_method = 'Bitcoin Core generatetoaddress / SHA256d parallel'
                }
                $pause = if ($lastError) { [Math]::Max(5, $IntervalSeconds) } else { $IntervalSeconds }
                for ($i = 0; $i -lt $pause; ++$i) {
                    if (Test-Path -LiteralPath $stopFile) { break }
                    Start-Sleep -Seconds 1
                }
            }
        } finally {
            Write-MinerLog "CPU worker stopped. Total accepted blocks this run: $count."
            if ((Get-MinerProcess).Id -eq $PID) { Remove-Item -LiteralPath $pidFile -ErrorAction SilentlyContinue }
            Remove-Item -LiteralPath $stopFile -ErrorAction SilentlyContinue
        }
        break
    }
    Status {
        $process = Get-MinerProcess
        if ($process) { Write-Output "CPU miner RUNNING, PID=$($process.Id), CPU seconds=$([Math]::Round($process.CPU,2))" }
        else { Write-Output 'CPU miner STOPPED' }
        if (Test-Path -LiteralPath $statusFile) { Get-Content -LiteralPath $statusFile -Raw }
        if (Test-Path -LiteralPath $logFile) { Get-Content -LiteralPath $logFile -Tail 5 }
        break
    }
    Stop {
        $process = Get-MinerProcess
        if (-not $process) { Write-Output 'CPU miner already stopped'; break }
        Set-Content -LiteralPath $stopFile -Value 'stop' -Encoding ASCII
        Write-Output "Stop requested for PID=$($process.Id). BTC Native2 node remains running."
        break
    }
}
