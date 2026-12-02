# Start an isolated V4 capacity-ticket node on machine A.
param([Parameter(Mandatory = $true)][string]$LocalIP, [switch]$ShowArguments)
$ErrorActionPreference = 'Stop'
$dataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2\capacity-v4-tailscale-a'
$daemon = Join-Path $PSScriptRoot 'bin\btcnative2d.exe'
$cli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
foreach ($file in @($daemon, $cli)) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing $file" }
}
$argsList = @('-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
    ('"-datadir=' + $dataDir + '"'), '-server=1', '-rpcbind=127.0.0.1',
    '-rpcallowip=127.0.0.1', '-rpcport=30571', '-port=30572', '-listen=1',
    "-bind=$($localIP):30572", '-connect=0', '-listenonion=0',
    '-natpmp=0', '-dnsseed=0', '-discover=0', '-printtoconsole=0')
if ($ShowArguments) { Write-Output ($argsList -join ' '); return }
$assigned = @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
    Where-Object { $_.IPAddress -eq $localIP -and $_.InterfaceAlias -like '*Tailscale*' })
if ($assigned.Count -ne 1) { throw "Tailscale address $localIP is not assigned to this PC." }
if (Get-NetTCPConnection -LocalPort 30571 -State Listen -ErrorAction SilentlyContinue) {
    throw 'RPC port 30571 is already occupied.'
}
if (Get-NetTCPConnection -LocalPort 30572 -State Listen -ErrorAction SilentlyContinue) {
    throw 'P2P port 30572 is already occupied.'
}
New-Item -ItemType Directory -Path $dataDir -Force | Out-Null
$node = Start-Process -FilePath $daemon -ArgumentList $argsList -WindowStyle Hidden -PassThru
for ($i = 0; $i -lt 120; ++$i) {
    if ($node.HasExited) { throw "V4 node exited $($node.ExitCode). See $dataDir\dna-private-testnet\debug.log" }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $height = & $cli -regtest '-dnaprivatetestnet=1' "-datadir=$dataDir" '-rpcport=30571' getblockcount 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    if ($code -eq 0) {
        Write-Output "V4 node A ready. PID=$($node.Id) Height=$height P2P=$($localIP):30572"
        Write-Output "DataDir=$dataDir"
        return
    }
    Start-Sleep -Milliseconds 500
}
throw "V4 node RPC did not become ready. See $dataDir\dna-private-testnet\debug.log"
