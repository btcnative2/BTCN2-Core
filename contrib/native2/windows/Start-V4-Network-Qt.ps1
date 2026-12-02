param([string]$DataDir='', [switch]$ShowArguments, [switch]$TestMode)
$ErrorActionPreference='Stop'
$qt=Join-Path $PSScriptRoot 'app\btcnative2-qt.exe'
$cli=Join-Path $PSScriptRoot 'app\bin\bitcoin-cli.exe'
$helper=Join-Path $PSScriptRoot 'btcn2-network.exe'
$configPath=Join-Path $PSScriptRoot 'btcn2-mesh-config.json'
if(!$DataDir){
    $base=Join-Path $env:LOCALAPPDATA 'BTCNative2'
    $DataDir=Join-Path $base 'capacity-v4-qt-network'
    foreach($profile in @('capacity-v4-tailscale-b-qt','capacity-v4-onefile','capacity-v4-tailscale-a')){
        $candidate=Join-Path $base $profile
        if(Test-Path -LiteralPath $candidate -PathType Container){$DataDir=$candidate;break}
    }
}
$DataDir=[IO.Path]::GetFullPath($DataDir)
$state=Join-Path $DataDir 'btcn2-tsnet'
$rpcArgs=@('-regtest','-dnaprivatetestnet',('-datadir='+$DataDir),'-rpcport=30581','-rpcclienttimeout=1')

function Invoke-QtRpc([string]$Method,[string[]]$Values=@()) {
    $previous=$ErrorActionPreference
    try{$ErrorActionPreference='Continue';$reply=& $cli @rpcArgs $Method @Values 2>&1;$code=$LASTEXITCODE}
    finally{$ErrorActionPreference=$previous}
    if($code -ne 0){throw ($reply -join ' ')}
    return ($reply -join "`n")
}
function Add-QtPeer([string]$Peer) {
    try{$null=Invoke-QtRpc 'addnode' @($Peer,'add')}
    catch{if($_.Exception.Message -notmatch 'already added'){throw}}
}
$qtArgs=@('-regtest','-dnaprivatetestnet=1','-dnarequirecapacityticket=1','-checkblocks=1',('"-datadir='+$DataDir+'"'),'-server=1','-rpcbind=127.0.0.1','-rpcallowip=127.0.0.1','-rpcport=30581','-port=30582','-listen=1','-bind=127.0.0.1:30582','-bind=[::]:30582','-listenonion=0','-natpmp=0','-dnsseed=0','-discover=0','-connect=0')
$qtArgs=@('-lang=en')+$qtArgs
$qtArgs=@($qtArgs | Where-Object { $_ -ne '-bind=[::]:30582' })
# Delay peer connections until Qt has reported that at least one wallet is loaded.
# This prevents initial block delivery from competing with wallet initialization.
if($TestMode){$qtArgs+='-disablewallet'}
elseif(Test-Path -LiteralPath (Join-Path $DataDir 'dna-private-testnet\wallets\miner')){$qtArgs+='-wallet=miner'}
if($ShowArguments){@{datadir=$DataDir;arguments=$qtArgs;network='tsnet-mesh-only';mesh_target='127.0.0.1:30582'} | ConvertTo-Json -Depth 4;return}
foreach($file in @($qt,$cli,$helper,$configPath)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing package file: $file"}}
New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
$digest=[Security.Cryptography.SHA256]::Create()
try{$key=-join($digest.ComputeHash([Text.Encoding]::UTF8.GetBytes($DataDir.ToLowerInvariant()))[0..15] | ForEach-Object {$_.ToString('x2')})}finally{$digest.Dispose()}
$mutex=[Threading.Mutex]::new($false,('Local\BTCN2QtNetwork-'+$key))
function Show-ExistingWallet {
    $profileArg = '(?:^|\s)"?-datadir="?' + [regex]::Escape($DataDir) + '"?(?:\s|$)'
    $owner = Get-CimInstance Win32_Process -Filter "Name='btcnative2-qt.exe'" | Where-Object {
        $_.SessionId -eq (Get-Process -Id $PID).SessionId -and $_.CommandLine -match $profileArg
    } | Select-Object -First 1
    if (!$owner) { return $false }
    if (!('WalletWindow' -as [type])) {
        Add-Type -TypeDefinition @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class WalletWindow {
    private delegate bool Callback(IntPtr w, IntPtr data);
    [DllImport("user32")] private static extern bool EnumWindows(Callback cb, IntPtr data);
    [DllImport("user32")] private static extern uint GetWindowThreadProcessId(IntPtr w, out uint pid);
    [DllImport("user32", CharSet=CharSet.Unicode)] private static extern int GetWindowText(IntPtr w, StringBuilder text, int size);
    [DllImport("user32", CharSet=CharSet.Unicode)] private static extern uint RegisterWindowMessage(string name);
    [DllImport("user32")] private static extern bool AllowSetForegroundWindow(uint pid);
    [DllImport("user32", CharSet=CharSet.Unicode)] private static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr wParam, IntPtr lParam, uint flags, uint timeout, out UIntPtr reply);
    public static bool Restore(uint pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate(IntPtr w, IntPtr unused) {
            uint id;
            GetWindowThreadProcessId(w, out id);
            if (id != pid) return true;
            var title = new StringBuilder(512);
            GetWindowText(w, title, title.Capacity);
            if (!title.ToString().StartsWith("BTCN2 Core -", StringComparison.Ordinal)) return true;
            found = w;
            return false;
        }, IntPtr.Zero);
        if (found == IntPtr.Zero) return false;
        uint message = RegisterWindowMessage("BTCN2.Qt.ReopenWallet.V1");
        if (message == 0) return false;
        AllowSetForegroundWindow(pid);
        UIntPtr reply;
        return SendMessageTimeout(found, message, IntPtr.Zero, IntPtr.Zero, 2, 1500, out reply) != IntPtr.Zero && reply.ToUInt64() == 1;
    }
}
"@
    }
    return [WalletWindow]::Restore($owner.ProcessId)
}
$deadline = [datetime]::UtcNow.AddSeconds(45)
while ($true) {
    try { $acquired = $mutex.WaitOne(0) }
    catch [Threading.AbandonedMutexException] { $acquired = $true }
    if ($acquired) { break }
    if (Show-ExistingWallet) { Write-Output ('QtStarted profile='+$DataDir); return }
    if ([datetime]::UtcNow -ge $deadline) { throw 'BTCN2 did not confirm it could display the wallet. For an older version use the BTCN2 tray icon, select Exit, then open this EXE again.' }
    Start-Sleep -Milliseconds 500
}
$walletProcess=$null;$networkProcess=$null;$networkOwned=$false
try{
    $existing=@(Get-CimInstance Win32_Process | Where-Object {$_.Name -in @('btcnative2d.exe','btcnative2-qt.exe') -and $_.CommandLine -and $_.CommandLine.IndexOf($DataDir,[StringComparison]::OrdinalIgnoreCase) -ge 0})
    if($existing.Count -and (Show-ExistingWallet)){Write-Output ('QtStarted profile='+$DataDir);return}
    if($existing.Count){throw 'This wallet data directory is already open. Close its existing node/Qt window before opening this package.'}
    if(Get-NetTCPConnection -LocalPort 30581,30582 -State Listen -ErrorAction SilentlyContinue){throw 'Qt ports 30581/30582 are occupied. No existing node was stopped.'}
    # A previous launcher may have left its helper alive. There must be one
    # mesh helper per wallet profile; remove only helpers bound to this profile.
    $oldHelpers=@(Get-CimInstance Win32_Process | Where-Object {$_.Name -eq 'btcn2-network.exe' -and $_.CommandLine -and $_.CommandLine.IndexOf($DataDir,[StringComparison]::OrdinalIgnoreCase) -ge 0})
    foreach($old in $oldHelpers){try{Stop-Process -Id ([int]$old.ProcessId) -Force -ErrorAction Stop}catch{}}
    @{mesh_state='Starting';ipv6_peers=0;updated_at=[datetime]::UtcNow.ToString('o')} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $DataDir 'qt-network-status.json') -Encoding UTF8
    # Qt owns the full node. Never start a separate blockchain daemon here.
    $walletProcess=Start-Process -FilePath $qt -ArgumentList $qtArgs -PassThru -WindowStyle $(if($TestMode){'Hidden'}else{'Normal'})
    Start-Sleep -Milliseconds 700
    $walletProcess.Refresh()
    if($walletProcess.HasExited){throw 'Qt wallet exited during startup.'}
    Write-Output ('QtStarted profile='+$DataDir)
    $nextStart=[datetime]::MinValue;$lastSync=[datetime]::UtcNow;$walletReady=$false;$peersStarted=$false
    $managedPath=Join-Path $DataDir 'qt-tsnet-managed-peers.json'
    $managed=@()
    if(Test-Path -LiteralPath $managedPath){$managed=@(Get-Content -LiteralPath $managedPath -Raw | ConvertFrom-Json)}
    while(!$walletProcess.HasExited){
        if($walletReady -and (!$networkProcess -or $networkProcess.HasExited) -and [datetime]::UtcNow -ge $nextStart){
            try{
                $networkProcess=Start-Process -FilePath $helper -ArgumentList @('-config',('"'+$configPath+'"'),'-data-dir',('"'+$DataDir+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $DataDir 'qt-network.out.log') -RedirectStandardError (Join-Path $DataDir 'qt-network.log')
            }catch{Add-Content -LiteralPath (Join-Path $DataDir 'qt-network-launch.log') -Value $_.Exception.Message}
            $networkOwned=$true
            $nextStart=[datetime]::UtcNow.AddSeconds(10)
        }
        if([datetime]::UtcNow - $lastSync -ge [timespan]::FromSeconds(30)){
            try{
                $chain=Invoke-QtRpc 'getblockchaininfo' | ConvertFrom-Json
                $wallets=@(Invoke-QtRpc 'listwallets' | ConvertFrom-Json)
                $walletReady=$TestMode -or $wallets.Count -gt 0
                if($walletReady -and !$peersStarted){
                    $peersStarted=$true
                }
                $mesh=$null;$current=@()
                $statusFile=Join-Path $state 'network-status.json'
                if(Test-Path -LiteralPath $statusFile){
                    $saved=Get-Content -LiteralPath $statusFile -Raw | ConvertFrom-Json
                    if($networkProcess -and !$networkProcess.HasExited -and $saved.pid -eq $networkProcess.Id -and [DateTimeOffset]::UtcNow-([DateTimeOffset]$saved.updated_at) -lt [timespan]::FromSeconds(30)){$mesh=$saved}
                }
                if($mesh -and $mesh.state -eq 'Connected'){
                    $current=@($mesh.peers | Where-Object {$_ -match '^127\.0\.0\.1:[0-9]{1,5}$'} | Select-Object -Unique -First 32)
                    foreach($old in $managed){if($old -match '^127\.0\.0\.1:[0-9]{1,5}$' -and $old -notin $current){try{$null=Invoke-QtRpc 'addnode' @([string]$old,'remove')}catch{}}}
                    foreach($peer in $current){Add-QtPeer $peer}
                    $managed=$current
                    ConvertTo-Json -InputObject @($managed) | Set-Content -LiteralPath $managedPath -Encoding UTF8
                }
                $peers=Invoke-QtRpc 'getpeerinfo' | ConvertFrom-Json
                @{mesh_state=$(if($mesh){$mesh.state}else{'Starting'});mesh_ip=$(if($mesh){$mesh.ip}else{''});mesh_error=$(if($mesh){$mesh.error}else{''});wallet_ready=$walletReady;peer_sync_deferred=(!$peersStarted);ipv6_peers=@($peers | Where-Object {$_.addr.StartsWith('[')}).Count;mesh_bridges=$current;blocks=$chain.blocks;headers=$chain.headers;initialblockdownload=$chain.initialblockdownload;updated_at=[datetime]::UtcNow.ToString('o')} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $DataDir 'qt-network-status.json') -Encoding UTF8
                Remove-Item -LiteralPath (Join-Path $DataDir 'qt-peer-sync-error.log') -ErrorAction SilentlyContinue
            }catch{Set-Content -LiteralPath (Join-Path $DataDir 'qt-peer-sync-error.log') -Value $_.Exception.Message -Encoding UTF8}
            $lastSync=[datetime]::UtcNow
        }
        Start-Sleep -Seconds 4
        $walletProcess.Refresh()
    }
}finally{
    if($networkOwned -and $networkProcess -and !$networkProcess.HasExited){Stop-Process -Id $networkProcess.Id}
    $mutex.ReleaseMutex();$mutex.Dispose()
}
