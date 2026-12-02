@echo off
setlocal
rem Run only the bundled, local Native2 miner script with a process-scoped
rem PowerShell policy override. System and user policy remain unchanged.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Native2-CPU-Miner.ps1" %*
set "N2_EXIT=%ERRORLEVEL%"
endlocal & exit /b %N2_EXIT%
