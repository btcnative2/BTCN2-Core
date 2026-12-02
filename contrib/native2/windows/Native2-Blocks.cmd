@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Native2-Blocks.ps1" %*
set "N2_EXIT=%ERRORLEVEL%"
endlocal & exit /b %N2_EXIT%
