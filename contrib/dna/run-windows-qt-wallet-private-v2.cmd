@echo off
setlocal EnableExtensions
set "WALLET_EXE=%LOCALAPPDATA%\BTCNative2\qt-build\bin\btcnative2-qt.exe"
if not exist "%WALLET_EXE%" (
    echo Build the Qt wallet first with contrib\native2\windows\Native2-Build-Qt-Wallet.cmd.
    exit /b 1
)
set "DNA_WALLET_DATA=%LOCALAPPDATA%\BTCNative2-DNA-Qt-Wallet"
if not exist "%DNA_WALLET_DATA%" mkdir "%DNA_WALLET_DATA%"
if errorlevel 1 exit /b 1
"%WALLET_EXE%" -regtest -server=1 -dnaprivatetestnet=1 -dnarequirerxproof=1 -dnarequirerxjobbinding=1 "-datadir=%DNA_WALLET_DATA%" %*
exit /b %ERRORLEVEL%
