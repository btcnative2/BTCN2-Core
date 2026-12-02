@echo off
setlocal EnableExtensions
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 1
set "VS_ROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_ROOT=%%i"
if not defined VS_ROOT exit /b 1
call "%VS_ROOT%\Common7\Tools\VsDevCmd.bat" -arch=amd64 >nul
if errorlevel 1 exit /b 1
set "CMAKE_EXE=%VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "NINJA_EXE=%VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
if not defined VCPKG_ROOT set "VCPKG_ROOT=%VS_ROOT%\VC\vcpkg"
set "SOURCE_ROOT=%~dp0..\..\.."
set "NATIVE2_BUILD=%LOCALAPPDATA%\BTCNative2\qt-release"
set "LOCAL_RANDOMX=%SOURCE_ROOT%\build-dna-check\RandomX"
if exist "%LOCAL_RANDOMX%\CMakeLists.txt" (
    set "NATIVE2_RANDOMX_SOURCE=-DFETCHCONTENT_SOURCE_DIR_DNA_RANDOMX=%LOCAL_RANDOMX%"
) else (
    set "NATIVE2_RANDOMX_SOURCE=-DFETCHCONTENT_FULLY_DISCONNECTED=OFF"
)
"%CMAKE_EXE%" -S "%SOURCE_ROOT%" -B "%NATIVE2_BUILD%" -G Ninja "-DCMAKE_MAKE_PROGRAM=%NINJA_EXE%" "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" "-DVCPKG_OVERLAY_PORTS=%SOURCE_ROOT%\contrib\dna\vcpkg-ports" -DVCPKG_TARGET_TRIPLET=x64-windows -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON "-DVCPKG_MANIFEST_FEATURES=qt;wallet" -DCMAKE_BUILD_TYPE=Release -DBUILD_GUI=ON -DENABLE_WALLET=ON -DBUILD_WALLET_TOOL=ON -DBUILD_TESTS=OFF -DBUILD_CLI=ON -DBUILD_DAEMON=ON -DBUILD_TX=OFF -DBUILD_UTIL=OFF -DWITH_ZMQ=OFF -DENABLE_IPC=OFF "-DCMAKE_CXX_FLAGS=/DWIN32 /EHsc" -DENABLE_DNA_RANDOMX=ON "%NATIVE2_RANDOMX_SOURCE%"
if errorlevel 1 exit /b 1
"%CMAKE_EXE%" --build "%NATIVE2_BUILD%" --target bitcoin-qt bitcoind bitcoin-cli bitcoin-wallet -j 2
if errorlevel 1 exit /b 1
for %%f in (event_core.dll event_extra.dll sqlite3.dll) do (
    if exist "%NATIVE2_BUILD%\vcpkg_installed\x64-windows\bin\%%f" copy /Y "%NATIVE2_BUILD%\vcpkg_installed\x64-windows\bin\%%f" "%NATIVE2_BUILD%\bin\%%f" >nul
)
set "WINDEPLOYQT=%NATIVE2_BUILD%\vcpkg_installed\x64-windows\tools\Qt6\bin\windeployqt.exe"
if not exist "%WINDEPLOYQT%" exit /b 1
"%WINDEPLOYQT%" --release --no-translations "%NATIVE2_BUILD%\bin\btcnative2-qt.exe"
if errorlevel 1 exit /b 1
exit /b 0
