@echo off
setlocal EnableExtensions
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-v2-regtest.ps1" %*
exit /b %ERRORLEVEL%
