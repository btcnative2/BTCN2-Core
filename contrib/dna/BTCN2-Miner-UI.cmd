@echo off
setlocal
start "BTC Native2 Mining Studio" powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0miner-ui-launch.ps1"
endlocal
