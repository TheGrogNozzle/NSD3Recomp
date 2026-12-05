@echo off
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Host Server.bat: hosts an online server from the Windows release (docs/HOSTING.md).
rem Double-click it. The first time it builds the server (NSD3Recomp.exe --prepare --server)
rem and asks for the server's name and passcode, kept in recompdata\server-save. The server
rem runs in this window until Ctrl-C or the window is closed; it then closes the ports it
rem opened on the router. Its output is in recompdata\logs\server.log; the server shows the
rem lines that matter here.
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"
set "DATA=%~dp0recompdata"
if defined RECOMPLAUNCHER_DATA set "DATA=%RECOMPLAUNCHER_DATA%"
set "SERVER=%DATA%\build-server\d3.exe"
set "SAVE=%DATA%\server-save"
title Diablo III server

if not exist "%DATA%\built.txt" (
    echo The game is not set up yet. Set it up first ^(README.txt^), then start Host Server again.
    pause
    exit /b 1
)
if not exist "%SERVER%" goto build
if not exist "%DATA%\built-server.txt" goto build
goto ready
:build
echo Building the server: once, about as long as the game's own build took.
echo.
start /wait /b "" "%~dp0NSD3Recomp.exe" --prepare --server "--data=%DATA%"
if not exist "%DATA%\built-server.txt" (
    echo.
    echo The server could not be set up: the lines above say why.
    pause
    exit /b 1
)
:ready

if not exist "%SAVE%" mkdir "%SAVE%"
if not exist "%SAVE%\server-name.txt" (
    set "NAME="
    set /p "NAME=The server's name, as players' lists show it [Diablo Server]: "
    if "!NAME!"=="" set "NAME=Diablo Server"
    > "%SAVE%\server-name.txt" echo(!NAME!
)
:passcode
if not exist "%SAVE%\passcode.txt" (
    set "CODE="
    set /p "CODE=Choose a passcode players must type to join (a few words; share it only with them): "
    if "!CODE!"=="" goto passcode
    > "%SAVE%\passcode.txt" echo(!CODE!
)
set /p D3_PLAYER_NAME=<"%SAVE%\server-name.txt"
set /p D3_SERVER_CODE=<"%SAVE%\passcode.txt"
set "D3_SERVER_NO_HERO=1"
set "D3_SAVE_DIR=%SAVE%"
if not defined D3_LDN_DATA_PORT set "D3_LDN_DATA_PORT=41758"
if not defined D3_GAME_DIR set "D3_GAME_DIR=%DATA%\work\game"
if not defined D3_SNO_DIR set "D3_SNO_DIR=%DATA%\pack"

if not exist "%DATA%\logs" mkdir "%DATA%\logs"
set "D3_SERVER_LOG=%DATA%\logs\server.log"
if exist "%D3_SERVER_LOG%" move /y "%D3_SERVER_LOG%" "%DATA%\logs\server-1.log" >nul
echo Hosting '!D3_PLAYER_NAME!'. The name and passcode are in %SAVE%
echo (server-name.txt, passcode.txt): change them there, then start Host Server again.
echo Ctrl-C or closing this window stops the server ^(after Ctrl-C, answer Y to close
echo this window^). Its full output: %D3_SERVER_LOG%
echo The first time, Windows asks whether d3.exe may use the network: allow it.
echo.
rem The server shows the lines that matter here itself (D3_SERVER_LOG), and closes the
rem router's ports when it is stopped ("ldn: router: closed ..."). Windows then asks whether
rem to end this batch job, which is all that is left of it.
cd /d "%DATA%"
"%SERVER%"
echo.
echo The server stopped.
pause
