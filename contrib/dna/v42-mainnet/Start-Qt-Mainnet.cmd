@echo off
"%~dp0btcnative2-qt.exe" -chain=main -dnaprivatetestnet=0 -server=1 -rpcbind=127.0.0.1 -rpcallowip=127.0.0.1 -rpcport=19431 %*
