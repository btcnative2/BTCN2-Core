@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-three-wallets.ps1" %*
exit /b %ERRORLEVEL%
