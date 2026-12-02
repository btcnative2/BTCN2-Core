@echo off
setlocal EnableExtensions
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Native2-Start-V3-Open-Testnet.ps1" %*
exit /b %ERRORLEVEL%
