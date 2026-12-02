@echo off
setlocal
rem Only this child process bypasses the PowerShell script execution policy.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Native2-Monitor.ps1" %*
set "N2_EXIT=%ERRORLEVEL%"
endlocal & exit /b %N2_EXIT%
