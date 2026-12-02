@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-v2-regtest.ps1" -DnaPrivateTestnet -PrimaryRpcPort 39443 -PeerRpcPort 39446 -PrimaryP2PPort 39444 %*
exit /b %ERRORLEVEL%
