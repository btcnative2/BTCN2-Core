@echo off
setlocal EnableExtensions
set "WALLET_EXE=%LOCALAPPDATA%\BTCNative2\qt-build\bin\btcnative2-qt.exe"
if not exist "%WALLET_EXE%" (
    echo Build the Qt wallet first with contrib\native2\windows\Native2-Build-Qt-Wallet.cmd.
    exit /b 1
)
rem V3 must have its own chainstate and wallet directory; V2 blocks are incompatible.
set "NATIVE2_WALLET_DATA=%LOCALAPPDATA%\BTCNative2-V3-Qt-Wallet"
if not exist "%NATIVE2_WALLET_DATA%" mkdir "%NATIVE2_WALLET_DATA%"
if errorlevel 1 exit /b 1
"%WALLET_EXE%" -regtest -server=1 -dnaprivatetestnet=1 -dnarequiresameattempt=1 "-datadir=%NATIVE2_WALLET_DATA%" %*
exit /b %ERRORLEVEL%
