# BTC Native2 V4 experimental Headscale/Tailscale overlay client.
# Read-only by default. Only Ensure performs network enrollment.
param(
    [ValidateSet('Status', 'Ensure', 'Peers')][string]$Action = 'Status',
    [string]$DataDir = '',
    [string]$ConfigPath = '',
    [string]$TailscaleExe = ''
)

$ErrorActionPreference = 'Stop'
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio' }
if (!$ConfigPath) { $ConfigPath = Join-Path $PSScriptRoot 'btcn2-mesh-config.json' }
$statePath = Join-Path $DataDir 'btcn2-mesh-state.json'

function Read-Json([string]$Path) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    return (Get-Content -LiteralPath $Path -Raw -Encoding UTF8 | ConvertFrom-Json)
}

function Get-ClientPath {
    if ($TailscaleExe) {
        if (!(Test-Path -LiteralPath $TailscaleExe -PathType Leaf)) { throw "Tailscale client missing: $TailscaleExe" }
        return $TailscaleExe
    }
    $installed = Join-Path $env:ProgramFiles 'Tailscale\tailscale.exe'
    if (Test-Path -LiteralPath $installed -PathType Leaf) { return $installed }
    $command = Get-Command 'tailscale.exe' -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    throw 'Tailscale for Windows must be installed before BTCN2 mesh enrollment.'
}

function Invoke-Client([string]$Executable, [string[]]$Arguments) {
    $previous = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & $Executable @Arguments 2>&1
        $exitCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $previous }
    if ($exitCode -ne 0) { throw "Tailscale command failed (exit $exitCode): $($output -join ' ')" }
    return ($output -join "`n").Trim()
}

function Assert-HttpsUrl([string]$Value, [string]$Name) {
    $url = $null
    if (![Uri]::TryCreate($Value, [UriKind]::Absolute, [ref]$url) -or
        $url.Scheme -ne 'https' -or !$url.Host -or $url.UserInfo -or $url.Fragment) {
        throw "$Name must be an absolute HTTPS URL without embedded credentials."
    }
    return $url.AbsoluteUri.TrimEnd('/')
}

function Get-ConfiguredMesh {
    $config = Read-Json $ConfigPath
    if (!$config -or !$config.enabled) { return $null }
    $server = Assert-HttpsUrl ([string]$config.login_server) 'login_server'
    $enroll = Assert-HttpsUrl ([string]$config.enrollment_url) 'enrollment_url'
    $port = [int]$config.p2p_port
    if ($port -lt 1 -or $port -gt 65535) { throw 'p2p_port must be 1..65535.' }
    return [pscustomobject]@{ server = $server; enrollment = $enroll; port = $port }
}

function Get-ClientState([string]$Executable) {
    $json = Invoke-Client $Executable @('status', '--json')
    return ($json | ConvertFrom-Json)
}

function Get-ControlServer([string]$Executable) {
    $prefs = Invoke-Client $Executable @('debug', 'prefs') | ConvertFrom-Json
    return ([string]$prefs.ControlURL).TrimEnd('/')
}

function Get-MeshIPv4([object]$ClientState) {
    foreach ($address in @($ClientState.Self.TailscaleIPs)) {
        $ip = $null
        if ([Net.IPAddress]::TryParse([string]$address, [ref]$ip) -and
            $ip.AddressFamily -eq [Net.Sockets.AddressFamily]::InterNetwork) {
            return [string]$address
        }
    }
    return ''
}

function Get-MeshPeers([object]$ClientState, [int]$Port) {
    $peers = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    if ($ClientState.Peer) {
        foreach ($item in @($ClientState.Peer.PSObject.Properties)) {
            if ($item.Value.Online -eq $false) { continue }
            foreach ($address in @($item.Value.TailscaleIPs)) {
                $ip = $null
                if ([Net.IPAddress]::TryParse([string]$address, [ref]$ip) -and
                    $ip.AddressFamily -eq [Net.Sockets.AddressFamily]::InterNetwork) {
                    $null = $peers.Add("${address}:$Port")
                    break
                }
            }
        }
    }
    return @($peers | Select-Object -First 32)
}

function Get-MeshStatus([object]$Config, [string]$Executable) {
    $client = Get-ClientState $Executable
    $actualServer = Get-ControlServer $Executable
    $marker = Read-Json $statePath
    $ownsSession = ($marker -and $marker.login_server -eq $Config.server -and
        $actualServer -eq $Config.server)
    $connected = ($client.BackendState -eq 'Running' -and $ownsSession)
    $foreignSession = ($actualServer -ne $Config.server -and
        ($client.BackendState -eq 'Running' -or $client.Self.ID -or $client.CurrentTailnet.Name))
    $state = if ($connected) { 'Connected' }
        elseif ($foreignSession -or $client.BackendState -eq 'Running') { 'ExistingTailnet' }
        elseif ($client.BackendState -eq 'NeedsLogin') { 'NeedsEnrollment' }
        else { [string]$client.BackendState }
    return [pscustomobject]@{
        enabled = $true
        state = $state
        ip = $(if ($connected) { Get-MeshIPv4 $client } else { '' })
        peers = $(if ($connected) { @(Get-MeshPeers $client $Config.port) } else { @() })
        error = ''
    }
}

function Assert-CanEnroll([object]$Config, [string]$Executable) {
    $client = Get-ClientState $Executable
    $actualServer = Get-ControlServer $Executable
    $marker = Read-Json $statePath
    if ($actualServer -ne $Config.server -and
        ($client.BackendState -eq 'Running' -or $client.Self.ID -or $client.CurrentTailnet.Name)) {
        throw 'Another Tailscale profile is configured. BTCN2 will not replace a personal VPN, even when it is offline.'
    }
    if ($client.BackendState -eq 'Running' -and
        (!$marker -or $marker.login_server -ne $Config.server -or $actualServer -ne $Config.server)) {
        throw 'A different Tailscale tailnet is active. BTCN2 will not replace an existing VPN session.'
    }
    if ($marker -and $marker.login_server -eq $Config.server -and $actualServer -ne $Config.server) {
        throw 'Tailscale control server changed since BTCN2 joined. Refusing to replace the current VPN profile.'
    }
    return $client
}

function Join-Mesh([object]$Config, [string]$Executable) {
    $client = Assert-CanEnroll $Config $Executable
    if ($client.BackendState -eq 'Running') { return (Get-MeshStatus $Config $Executable) }

    New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
    $idPath = Join-Path $DataDir 'btcn2-mesh-install-id.txt'
    if (Test-Path -LiteralPath $idPath) {
        $installId = (Get-Content -LiteralPath $idPath -Raw).Trim()
    } else {
        $installId = [guid]::NewGuid().ToString('D')
        [IO.File]::WriteAllText($idPath, $installId, [Text.Encoding]::ASCII)
    }
    $body = @{ install_id = $installId; network = 'BTCN2-V4-PRIVATE-REGTEST' } | ConvertTo-Json -Compress
    # The enrollment endpoint must issue a single-use, short-lived Headscale key.
    $reply = Invoke-RestMethod -Uri $Config.enrollment -Method Post -ContentType 'application/json' -Body $body -TimeoutSec 15
    $authKey = [string]$reply.auth_key
    if (!$authKey -or $authKey.Length -gt 2048 -or $authKey -notmatch '^(tskey-|hskey-)') {
        throw 'Mesh enrollment service returned an invalid auth_key.'
    }

    $keyFile = Join-Path $DataDir ('.btcn2-mesh-key-' + [guid]::NewGuid().ToString('N'))
    try {
        $null = New-Item -ItemType File -Path $keyFile -ErrorAction Stop
        $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
        $acl = New-Object Security.AccessControl.FileSecurity
        $acl.SetAccessRuleProtection($true, $false)
        $acl.SetOwner($identity.User)
        $acl.AddAccessRule((New-Object Security.AccessControl.FileSystemAccessRule($identity.User, 'FullControl', 'Allow')))
        $acl.AddAccessRule((New-Object Security.AccessControl.FileSystemAccessRule('NT AUTHORITY\SYSTEM', 'FullControl', 'Allow')))
        Set-Acl -LiteralPath $keyFile -AclObject $acl
        [IO.File]::WriteAllText($keyFile, $authKey, [Text.Encoding]::ASCII)
        $authKey = $null
        $null = Invoke-Client $Executable @('up', "--login-server=$($Config.server)",
            "--auth-key=file:$keyFile", '--advertise-tags=tag:btcn2-miner',
            '--accept-dns=false', '--accept-routes=false', '--ssh=false', '--timeout=45s')
    } finally {
        Remove-Item -LiteralPath $keyFile -Force -ErrorAction SilentlyContinue
    }

    $now = Get-Date -Format o
    @{ login_server = $Config.server; joined_at = $now } | ConvertTo-Json |
        Set-Content -LiteralPath $statePath -Encoding UTF8
    $result = Get-MeshStatus $Config $Executable
    if ($result.state -ne 'Connected' -or !$result.ip) {
        throw 'Tailscale enrollment completed but BTCN2 overlay IPv4 is not available.'
    }
    return $result
}

$config = $null
try {
    $config = Get-ConfiguredMesh
    if (!$config) {
        [pscustomobject]@{ enabled = $false; state = 'Disabled'; ip = ''; peers = @(); error = '' } |
            ConvertTo-Json -Depth 6 -Compress
        exit 0
    }
    $exe = Get-ClientPath
    $result = if ($Action -eq 'Ensure') { Join-Mesh $config $exe }
        else { Get-MeshStatus $config $exe }
    $result | ConvertTo-Json -Depth 6 -Compress
} catch {
    $message = $_.Exception.Message
    if ($Action -eq 'Ensure') { throw "BTCN2 mesh enrollment failed: $message" }
    [pscustomobject]@{ enabled = [bool]$config; state = 'Unavailable'; ip = ''; peers = @(); error = $message } |
        ConvertTo-Json -Depth 6 -Compress
}
