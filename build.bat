@echo off
setlocal EnableDelayedExpansion

:: ============================================================
::  MyVH — Windows Build Script
::  Usage:  build.bat [Release|Debug] [options]
::
::  Options (pass as extra arguments):
::    tls    — enable TLS (requires mbedTLS)
::    nat    — enable NAT traversal (requires libjuice)
::    gui    — build Win32 system tray GUI
::    tests  — build unit tests
::    all    — enable everything
:: ============================================================

:: ── Default configuration ───────────────────────────────────
set BUILD_CONFIG=Release
set OPT_TLS=OFF
set OPT_NAT=OFF
set OPT_GUI=ON
set OPT_TESTS=OFF
set OPT_RELAY=OFF

:: ── Parse arguments ─────────────────────────────────────────
for %%A in (%*) do (
    if /I "%%A"=="Debug"   set BUILD_CONFIG=Debug
    if /I "%%A"=="Release" set BUILD_CONFIG=Release
    if /I "%%A"=="tls"     set OPT_TLS=ON
    if /I "%%A"=="nat"     set OPT_NAT=ON
    if /I "%%A"=="gui"     set OPT_GUI=ON
    if /I "%%A"=="tests"   set OPT_TESTS=ON
    if /I "%%A"=="all"     (
        set OPT_TLS=ON
        set OPT_NAT=ON
        set OPT_GUI=ON
        set OPT_TESTS=ON
    )
)

:: ── Locate CMake ─────────────────────────────────────────────
where cmake >nul 2>&1
if errorlevel 1 (
    echo [ERROR] cmake not found on PATH.
    echo         Install CMake from https://cmake.org/download/ and add to PATH.
    exit /b 1
)
for /f "tokens=*" %%V in ('cmake --version ^| findstr /r "[0-9][0-9]*\.[0-9]"') do (
    echo [INFO]  Found %%V
    goto :cmake_ok
)
:cmake_ok

:: ── Convert PNG icons to ICO (requires PowerShell) ───────────
if not exist "src\gui\app.ico" (
    echo [INFO]  Converting PNG icons to ICO ...
    powershell -NoProfile -ExecutionPolicy Bypass -File "tools\convert_icons.ps1"
    if errorlevel 1 (
        echo [WARN]  Icon conversion failed — default Windows icon will be used.
    )
)

:: ── CMake configure ──────────────────────────────────────────
set BUILD_DIR=build

echo.
echo [INFO]  Configuring (config=%BUILD_CONFIG%, TLS=%OPT_TLS%, NAT=%OPT_NAT%, GUI=%OPT_GUI%, TESTS=%OPT_TESTS%)
echo.

cmake -S . -B "%BUILD_DIR%" ^
    -G "Visual Studio 16 2019" -A x64 ^
    -DMYVH_ENABLE_TLS=%OPT_TLS% ^
    -DMYVH_ENABLE_NAT=%OPT_NAT% ^
    -DMYVH_BUILD_TESTS=%OPT_TESTS% ^
    -DMYVH_BUILD_RELAY=%OPT_RELAY% ^
    -DMYVH_BUILD_GUI=%OPT_GUI%

if errorlevel 1 (
    echo.
    echo [ERROR] CMake configuration failed.
    exit /b 1
)

:: ── CMake build ───────────────────────────────────────────────
echo.
echo [INFO]  Building all targets (%BUILD_CONFIG%) ...
echo.

cmake --build "%BUILD_DIR%" --config %BUILD_CONFIG% --parallel

if errorlevel 1 (
    echo.
    echo [ERROR] Build failed.
    exit /b 1
)

:: ── Report output paths ───────────────────────────────────────
echo.
echo ============================================================
echo  Build succeeded  (%BUILD_CONFIG%)
echo ============================================================
if exist "%BUILD_DIR%\src\server\%BUILD_CONFIG%\MyVH-Server.exe" (
    echo   Server : %BUILD_DIR%\src\server\%BUILD_CONFIG%\MyVH-Server.exe
)
if exist "%BUILD_DIR%\src\client\%BUILD_CONFIG%\MyVH-Client.exe" (
    echo   Client : %BUILD_DIR%\src\client\%BUILD_CONFIG%\MyVH-Client.exe
)
if exist "%BUILD_DIR%\src\gui\%BUILD_CONFIG%\MyVH-GUI.exe" (
    echo   GUI    : %BUILD_DIR%\src\gui\%BUILD_CONFIG%\MyVH-GUI.exe
)
echo ============================================================
echo.

:: ── Optional: run tests ───────────────────────────────────────
if "%OPT_TESTS%"=="ON" (
    echo [INFO]  Running tests ...
    ctest --test-dir "%BUILD_DIR%" -C %BUILD_CONFIG% --output-on-failure
)

endlocal
