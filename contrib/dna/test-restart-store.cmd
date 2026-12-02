@echo off
rem Run isolated DNA persistence restart test without changing machine execution policy.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-restart-store.ps1" %*
exit /b %ERRORLEVEL%
