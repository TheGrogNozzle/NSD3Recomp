@echo off
rem Start the headless host (a build configured with -DD3_HEADLESS_HOST=ON) and keep its log.
rem Usage: tools\run_headless_host.bat <build>\d3.exe <save folder> [player name]
rem The save folder holds the server's hero; use a copy, not the one you play with.
rem Set D3_SERVER_NO_HERO, D3_SERVER_CODE and D3_LDN_DATA_PORT first (docs/HOSTING.md).
rem Ctrl-C or closing the window stops it.
rem SPDX-License-Identifier: GPL-3.0-or-later
setlocal
if "%~2"=="" (
    echo usage: %~nx0 ^<d3.exe built with D3_HEADLESS_HOST=ON^> ^<save folder^> [player name] 1>&2
    exit /b 2
)
if not exist "%~f1" (
    echo %~1 is not a program 1>&2
    exit /b 2
)
if not exist "%~f2\" (
    echo %~2 is not a folder 1>&2
    exit /b 2
)
set "D3_SAVE_DIR=%~f2"
set "D3_PLAYER_NAME=%~3"
if "%D3_PLAYER_NAME%"=="" set "D3_PLAYER_NAME=Server"
echo Server '%D3_PLAYER_NAME%' starting; log: %D3_SAVE_DIR%\server.log
echo Players add it in Network Settings ^> Add online server (docs\HOSTING.md).
cd /d "%D3_SAVE_DIR%"
"%~f1" > "%D3_SAVE_DIR%\server.log" 2>&1
