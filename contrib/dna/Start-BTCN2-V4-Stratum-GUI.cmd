@echo off
setlocal
where pyw >nul 2>nul
if not errorlevel 1 (
  pyw -3 "%~dp0btcn2-v4-stratum-ui.py"
  exit /b %errorlevel%
)
where pythonw >nul 2>nul
if not errorlevel 1 (
  pythonw "%~dp0btcn2-v4-stratum-ui.py"
  exit /b %errorlevel%
)
echo Python 3.10+ with tkinter is required to run the BTCN2 V4.1 Stratum GUI.
pause
exit /b 1
