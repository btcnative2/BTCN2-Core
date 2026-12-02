@echo off
setlocal
set "N2DATA=%LOCALAPPDATA%\BTCNative2-2016"
if not exist "%N2DATA%" mkdir "%N2DATA%"
if not exist "%N2DATA%\bitcoin.conf" (
    copy "%~dp0bitcoin.conf.example" "%N2DATA%\bitcoin.conf" >NUL
)
echo BTC Native2 experimental offline node. Data directory: "%N2DATA%"
echo Close this window with Ctrl+C or run Native2-Stop.cmd from another window.
"%~dp0btcnative2d.exe" -chain=main -datadir="%N2DATA%" -server=1 -listen=0 -connect=0 -dnsseed=0 -discover=0
if errorlevel 1 pause
endlocal
