@echo off
setlocal EnableExtensions
set "WALLET_EXE=%~dp0btcnative2-qt.exe"
if not exist "%WALLET_EXE%" (
    echo btcnative2-qt.exe is missing from this folder.
    exit /b 1
)
set "WALLET_DATA=%LOCALAPPDATA%\BTCNative2-V3-Qt-Wallet"
if not exist "%WALLET_DATA%" mkdir "%WALLET_DATA%"
if errorlevel 1 exit /b 1
"%WALLET_EXE%" -regtest -server=1 -dnaprivatetestnet=1 -dnarequiresameattempt=1 "-datadir=%WALLET_DATA%" -rpcport=30371 -port=30372 -listen=1 -bind=127.0.0.1 -listenonion=0 -natpmp=0 -dnsseed=0 -discover=0 -addnode=127.0.0.1:30172 %*
exit /b %ERRORLEVEL%
