@echo off
call "%~dp0..\..\dna\build-windows-qt-wallet.cmd" %*
exit /b %ERRORLEVEL%
