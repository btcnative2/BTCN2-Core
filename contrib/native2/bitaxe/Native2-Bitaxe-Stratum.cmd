@echo off
setlocal
where node.exe >NUL 2>&1
if errorlevel 1 (
    echo Node.js 18 or newer is required. Install Node.js and try again.
    exit /b 1
)
set "N2_DATA=%LOCALAPPDATA%\BTCNative2-2016"
echo BTC Native2 experimental SOLO Stratum V1 gateway
echo Default node datadir: "%N2_DATA%"
echo Use --host YOUR_PC_LAN_IP to bind only to your trusted LAN interface.
echo The existing main chain has insufficient difficulty for real Bitaxe mining.
echo Ctrl+C stops the gateway. The Native2 node keeps running.
node "%~dp0stratum-solo.js" --host 127.0.0.1 --port 3333 --rpc-port 19431 --datadir "%N2_DATA%" --share-difficulty 1024 --poll-seconds 5 %*
set "N2_RESULT=%ERRORLEVEL%"
if not "%N2_RESULT%"=="0" echo Gateway exited with code %N2_RESULT%.
endlocal & exit /b %N2_RESULT%
