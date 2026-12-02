# Launch the WPF miner and report unexpected startup errors.
param(
    [string]$DataDir = '',
    [ValidateRange(0, 65535)][int]$RpcPort = 0,
    [ValidateRange(0, 65535)][int]$P2PPort = 0
)
$ErrorActionPreference = 'Stop'
try {
    & (Join-Path $PSScriptRoot 'miner-ui-v4.ps1') -DataDir $DataDir -RpcPort $RpcPort -P2PPort $P2PPort
} catch {
    $message = $_.Exception.ToString()
    $logFile = Join-Path $env:TEMP 'BTCN2-Capacity-V4-startup-error.log'
    try { [IO.File]::WriteAllText($logFile, $message) } catch { }
    try {
        Add-Type -AssemblyName PresentationFramework
        [void][System.Windows.MessageBox]::Show(
            "BTC Native2 V4 failed to start.`n`n$message`n`nError log: $logFile",
            'BTC Native2 V4 startup error',
            [System.Windows.MessageBoxButton]::OK,
            [System.Windows.MessageBoxImage]::Error
        )
    } catch { Write-Error $message }
    exit 1
}
