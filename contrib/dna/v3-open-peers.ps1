# Copyright (c) 2026 BTC Native2 contributors
# Shared bootstrap address parser for the experimental V3 open testnet.
function Get-V3OpenPeerArguments {
    param([string]$Directory, [string]$PeerFile = '', [switch]$AllowEmpty)

    $path = if ($PeerFile) { $PeerFile } else { Join-Path $Directory 'v3-open-peers.txt' }
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
        if ($AllowEmpty) { return @() }
        throw "V3 bootstrap peers are missing: $path"
    }

    $result = @()
    $seen = @{}
    foreach ($line in [IO.File]::ReadAllLines($path)) {
        $peer = $line.Split('#')[0].Trim()
        if (!$peer) { continue }
        if ($peer -notmatch '^([A-Za-z0-9][A-Za-z0-9.-]*):(\d{1,5})$') {
            throw "Invalid V3 bootstrap peer '$peer' in $path; expected host:port."
        }
        $hostName = $matches[1]
        $port = [int]$matches[2]
        if ($port -lt 1 -or $port -gt 65535 -or $hostName -match '^\.|\.\.|\.$' -or
            $hostName -eq 'localhost' -or $hostName -match '\.(invalid|example|test|local)$') {
            throw "Invalid V3 bootstrap peer '$peer' in $path."
        }
        $ip = $null
        if ([Net.IPAddress]::TryParse($hostName, [ref]$ip)) {
            if ($ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
                throw "Only public IPv4 or DNS names are supported in $path."
            }
            $octets = $ip.GetAddressBytes()
            if ($octets[0] -in @(0, 10, 127) -or $octets[0] -ge 224 -or
                ($octets[0] -eq 100 -and $octets[1] -ge 64 -and $octets[1] -le 127) -or
                ($octets[0] -eq 169 -and $octets[1] -eq 254) -or
                ($octets[0] -eq 172 -and $octets[1] -ge 16 -and $octets[1] -le 31) -or
                ($octets[0] -eq 192 -and $octets[1] -eq 168) -or
                ($octets[0] -eq 192 -and $octets[1] -eq 0 -and $octets[2] -eq 2) -or
                ($octets[0] -eq 198 -and $octets[1] -in @(18, 19)) -or
                ($octets[0] -eq 198 -and $octets[1] -eq 51 -and $octets[2] -eq 100) -or
                ($octets[0] -eq 203 -and $octets[1] -eq 0 -and $octets[2] -eq 113)) {
                throw "V3 bootstrap peer '$peer' is not a public IPv4 address."
            }
        }
        if ($seen.ContainsKey($peer.ToLowerInvariant())) { continue }
        $seen[$peer.ToLowerInvariant()] = $true
        $result += "-addnode=$peer"
    }
    if (!$result -and !$AllowEmpty) {
        throw "No V3 bootstrap peer configured in $path. Add a reachable V3 node before joining the open testnet."
    }
    if ($result.Count -gt 8) { throw 'At most eight V3 bootstrap peers are supported.' }
    return $result
}
