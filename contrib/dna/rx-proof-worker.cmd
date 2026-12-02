@echo off
setlocal EnableExtensions
rem Launch or inspect the independent RandomX regtest worker with Windows PowerShell.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0rx-proof-worker.ps1" %*
exit /b %ERRORLEVEL%
