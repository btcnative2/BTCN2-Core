@echo off
setlocal
"%~dp0bitcoin-cli.exe" -chain=main -datadir="%LOCALAPPDATA%\BTCNative2-2016" getblockchaininfo
if errorlevel 1 pause
endlocal
