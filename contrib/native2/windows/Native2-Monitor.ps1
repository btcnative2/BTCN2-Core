# Read-only BTC Native2 CPU mining monitor. PowerShell 5.1 compatible.
[CmdletBinding()]
param(
    [ValidateRange(1, 3600)]
    [int]$IntervalSeconds = 5,
    [ValidateRange(0, 1000000)]
    [int]$Samples = 0,
    [string]$CsvPath = '',
    [string]$DataDir = '',
    [ValidateRange(0, 65535)]
    [int]$RpcPort = 0
)

$ErrorActionPreference = 'Stop'
$cli = Join-Path $PSScriptRoot 'bitcoin-cli.exe'
$dataDir = if ($DataDir) { $DataDir } else { Join-Path $env:LOCALAPPDATA 'BTCNative2-2016' }
$metricsDir = Join-Path $dataDir 'cpu-miner'
if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
    throw "bitcoin-cli.exe not found alongside monitor: $cli"
}
if (-not (Test-Path -LiteralPath $metricsDir)) {
    New-Item -ItemType Directory -Path $metricsDir -Force | Out-Null
}
if (-not $CsvPath) { $CsvPath = Join-Path $metricsDir 'mining-metrics.csv' }
$csvParent = Split-Path -Parent $CsvPath
if ($csvParent -and -not (Test-Path -LiteralPath $csvParent)) {
    New-Item -ItemType Directory -Path $csvParent -Force | Out-Null
}

function Invoke-Native2Rpc([string]$method) {
    $argsList = @("-datadir=$dataDir", '-chain=main', '-rpcclienttimeout=5')
    if ($RpcPort -gt 0) { $argsList += "-rpcport=$RpcPort" }
    $lastFailure = ''
    for ($attempt = 1; $attempt -le 3; ++$attempt) {
        $previousPreference = $ErrorActionPreference
        try {
            # In Windows PowerShell 5.1, stderr from an external .exe is an
            # ErrorRecord. Capture it without terminating at the invocation.
            $ErrorActionPreference = 'Continue'
            $response = @(& $cli @argsList $method 2>&1)
            $rpcExit = $LASTEXITCODE
        } catch {
            $response = @($_.Exception.Message)
            $rpcExit = 1
        } finally {
            $ErrorActionPreference = $previousPreference
        }
        if ($rpcExit -eq 0) {
            return ($response | Out-String | ConvertFrom-Json -ErrorAction Stop)
        }
        $lastFailure = ($response | Out-String).Trim()
        if ($attempt -lt 3) { Start-Sleep -Seconds 1 }
    }
    throw "RPC $method failed after 3 attempts: $lastFailure"
}

function Get-NodeProcess {
    # Mining runs in bitcoind, not the PowerShell RPC worker.
    $nodes = @(Get-CimInstance Win32_Process -Filter "Name='btcnative2d.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine.IndexOf($dataDir, [StringComparison]::OrdinalIgnoreCase) -ge 0 })
    if ($nodes.Count -ne 1) { return $null }
    return Get-Process -Id $nodes[0].ProcessId -ErrorAction SilentlyContinue
}

function Get-SystemCpu {
    try {
        $counter = Get-CimInstance Win32_PerfFormattedData_PerfOS_Processor -Filter "Name='_Total'" -ErrorAction Stop
        if ($null -ne $counter) { return [Math]::Round([double]$counter.PercentProcessorTime, 1) }
    } catch { }
    return $null
}

function Get-Snapshot {
    $info = Invoke-Native2Rpc 'getmininginfo'
    if ($info.chain -ne 'main') { throw 'Monitor requires the Native2 main chain.' }
    $stats = $null
    try { $stats = Invoke-Native2Rpc 'getcpuminingstats' } catch { }
    $proc = Get-NodeProcess
    $cpuSeconds = $null
    $nodePid = $null
    if ($null -ne $proc) {
        $nodePid = [int]$proc.Id
        $cpuSeconds = [double]$proc.TotalProcessorTime.TotalSeconds
    }
    return [pscustomobject]@{
        Captured = Get-Date
        Height = [long]$info.blocks
        Bits = [string]$info.bits
        Difficulty = [double]$info.difficulty
        Hashes = $(if ($null -ne $stats) { [double]$stats.total_hashes } else { $null })
        ActiveHps = $(if ($null -ne $stats) { [double]$stats.active_hashrate_hps } else { $null })
        NodePid = $nodePid
        NodeCpuSeconds = $cpuSeconds
        SystemCpuPercent = Get-SystemCpu
    }
}

function Format-Metric($value, [string]$format = 'N2') {
    if ($null -eq $value) { return 'N/A' }
    return ([double]$value).ToString($format, [Globalization.CultureInfo]::InvariantCulture)
}

Write-Output 'BTC Native2 | SHA256d CPU mining telemetry (Ctrl+C to stop monitor)'
Write-Output "Interval: ${IntervalSeconds}s | Samples: $(if ($Samples -eq 0) {'unlimited'} else {$Samples}) | CSV: $CsvPath"
try {
    $previous = Get-Snapshot
} catch {
    Write-Warning "Cannot connect to BTC Native2 RPC: $($_.Exception.Message)"
    Write-Output 'Check that btcnative2d.exe is running and listening on the configured RPC port.'
    exit 1
}
if ($null -eq $previous.Hashes) {
    Write-Warning 'Node does not expose getcpuminingstats yet. H/s will be N/A until it runs the updated btcnative2d.exe.'
}
Write-Output "Initial height=$($previous.Height), bits=$($previous.Bits), difficulty=$($previous.Difficulty)"

$count = 0
while ($Samples -eq 0 -or $count -lt $Samples) {
    Start-Sleep -Seconds $IntervalSeconds
    try { $current = Get-Snapshot } catch {
        Write-Warning $_.Exception.Message
        continue
    }
    $elapsed = ($current.Captured - $previous.Captured).TotalSeconds
    if ($elapsed -le 0) { $previous = $current; continue }
    $blocksDelta = [long]($current.Height - $previous.Height)
    $blocksPerMinute = if ($blocksDelta -gt 0) { $blocksDelta * 60.0 / $elapsed } else { 0.0 }
    $secondsPerBlock = if ($blocksDelta -gt 0) { $elapsed / $blocksDelta } else { $null }
    $retargetHeight = ([long][Math]::Floor($current.Height / 2016) + 1) * 2016
    $remaining = $retargetHeight - $current.Height
    $etaHours = if ($blocksDelta -gt 0) { ($remaining * $elapsed / $blocksDelta) / 3600.0 } else { $null }

    $hashesDelta = $null
    $hashrateHps = $null
    if ($null -ne $current.Hashes -and $null -ne $previous.Hashes -and $current.Hashes -ge $previous.Hashes) {
        $hashesDelta = $current.Hashes - $previous.Hashes
        $hashrateHps = $hashesDelta / $elapsed
    }

    $cpuCoreEquivalent = $null
    $nodeCpuPercent = $null
    if ($null -ne $current.NodePid -and $current.NodePid -eq $previous.NodePid -and
        $null -ne $current.NodeCpuSeconds -and $null -ne $previous.NodeCpuSeconds -and
        $current.NodeCpuSeconds -ge $previous.NodeCpuSeconds) {
        $cpuCoreEquivalent = ($current.NodeCpuSeconds - $previous.NodeCpuSeconds) / $elapsed
        $nodeCpuPercent = [Math]::Min(100.0, 100.0 * $cpuCoreEquivalent / [Environment]::ProcessorCount)
    }

    $row = [pscustomobject][ordered]@{
        Timestamp = $current.Captured.ToString('o')
        Height = $current.Height
        Bits = $current.Bits
        Difficulty = $current.Difficulty
        Hashes_Delta = $hashesDelta
        Hashrate_Hps = $hashrateHps
        Active_Hashrate_Hps_Since_Startup = $current.ActiveHps
        Node_PID = $current.NodePid
        Node_CPU_Percent = $nodeCpuPercent
        Node_CPU_Core_Equivalent = $cpuCoreEquivalent
        System_CPU_Percent = $current.SystemCpuPercent
        Blocks_Delta = $blocksDelta
        Blocks_Per_Minute = $blocksPerMinute
        Seconds_Per_Block = $secondsPerBlock
        Next_Retarget_Height = $retargetHeight
        Blocks_Remaining = $remaining
        ETA_Hours_Observed_Pace = $etaHours
    }
    $row | Export-Csv -LiteralPath $CsvPath -NoTypeInformation -Append -Encoding UTF8
    Write-Output ('[{0:HH:mm:ss}] height={1} bits={2} difficulty={3:N6} | CPU Hashrate={4} H/s (active avg={5} H/s)' -f $current.Captured, $current.Height, $current.Bits, $current.Difficulty, (Format-Metric $hashrateHps), (Format-Metric $current.ActiveHps))
    Write-Output ('  bitcoind CPU={0}% ({1} cores) | system CPU={2}% | blocks={3} in {4:N1}s ({5} blocks/min, {6} s/block)' -f (Format-Metric $nodeCpuPercent 'N1'), (Format-Metric $cpuCoreEquivalent), (Format-Metric $current.SystemCpuPercent 'N1'), $blocksDelta, $elapsed, (Format-Metric $blocksPerMinute), (Format-Metric $secondsPerBlock))
    Write-Output ('  retarget at {0:N0}, remaining={1:N0} | ETA at observed pace={2} hours (estimate only)' -f $retargetHeight, $remaining, (Format-Metric $etaHours))
    if ($blocksDelta -lt 0) { Write-Warning 'Chain height decreased: possible reorganization.' }
    $previous = $current
    $count++
}
