@echo off
setlocal EnableExtensions
rem Run the isolated single-PC SHA + RandomX regtest miner under PowerShell 5.1 or later.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0one-pc-miner.ps1" %*
exit /b %ERRORLEVEL%
