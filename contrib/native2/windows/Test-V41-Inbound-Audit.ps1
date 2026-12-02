$ErrorActionPreference='Stop'
$root=Join-Path ([IO.Path]::GetTempPath()) ('btcn2-inbound-audit-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
try{
    $mock=Join-Path $root 'mock-cli.ps1'
    @'
$method=$args[-1]
if($method -eq 'getnetworkdiscoveryinfo'){
    '{"network":"BTCN2-regtest","genesis":"0000000000000000000000000000000000000000000000000000000000000000","state":"REACHABLE","listening":true,"p2p_port":30582,"inbound":1,"outbound":0}'
    exit 0
}
if($method -eq 'getpeerinfo'){
    '[{"addr":"192.0.2.10:40000","inbound":true,"network":"ipv4","connection_type":"inbound","version":70016,"subver":"/N2:v4.1/"}]'
    exit 0
}
exit 1
'@ | Set-Content -LiteralPath $mock -Encoding utf8
    $audit=Join-Path $PSScriptRoot 'Audit-V41-Inbound.ps1'
    $result=& $audit -Mode Host -CliPath $mock -DataDir $root -RpcPort 30581 -Network regtest | ConvertFrom-Json
    if($result.audit_version -ne 1 -or $result.state_after -ne 'REACHABLE'){throw 'Unexpected audit state'}
    if($result.peers.Count -ne 1 -or !$result.peers[0].inbound){throw 'Inbound peer was not reported'}
    'INBOUND_AUDIT_SELF_TEST_PASS'
}finally{
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
