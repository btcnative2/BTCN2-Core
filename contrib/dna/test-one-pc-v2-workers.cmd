@echo off
setlocal EnableExtensions
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-one-pc-v2-workers.ps1" %*
exit /b %ERRORLEVEL%
