@echo off
rem Double-click in Explorer to set up the game from your own files, and to play it.
cd /d "%~dp0"
if exist .venv\Scripts\python.exe (
    .venv\Scripts\python.exe tools\installer.py %*
    goto :eof
)
rem The fallback is for a missing py launcher only, not for an installer that stopped with an error.
where py >nul 2>nul
if errorlevel 1 (
    python tools\installer.py %*
) else (
    py -3 tools\installer.py %*
)
