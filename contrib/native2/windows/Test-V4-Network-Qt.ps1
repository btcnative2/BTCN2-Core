param([string]$Launcher=(Join-Path $PSScriptRoot 'Start-V4-Network-Qt.ps1'))
$ErrorActionPreference='Stop'
$tokens=$null;$errors=$null
$ast=[Management.Automation.Language.Parser]::ParseFile($Launcher,[ref]$tokens,[ref]$errors)
if($errors.Count){throw ($errors|Out-String)}
$function=$ast.FindAll({param($n)$n -is [Management.Automation.Language.FunctionDefinitionAst]},$true) | Where-Object Name -eq 'Read-IPv6Seeds'
Invoke-Expression $function.Extent.Text
$seedPath=Join-Path ([IO.Path]::GetTempPath()) ('btcn2-seed-test-'+[guid]::NewGuid().ToString('N')+'.txt')
try{
    Set-Content -LiteralPath $seedPath -Value @('# test fixture only','[2606:4700:4700::1111]:30552')
    if(@(Read-IPv6Seeds).Count -ne 1){throw 'Valid IPv6 seed rejected'}
    foreach($bad in @('127.0.0.1:30551','[::1]:30552','[fe80::1]:30552','[2405::1]:30551','[2405::1]:30552 -rpcallowip=0.0.0.0/0')){
        Set-Content -LiteralPath $seedPath -Value $bad
        $rejected=$false
        try{$null=Read-IPv6Seeds}catch{$rejected=$true}
        if(!$rejected){throw "Unsafe seed accepted: $bad"}
    }
    'QT_IPV6_BOOTSTRAP_VALIDATION_PASS'
}finally{Remove-Item -LiteralPath $seedPath -ErrorAction SilentlyContinue}
