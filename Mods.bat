@echo off
rem Double-click in Explorer (or run from a terminal) to choose mods and build.
cd /d "%~dp0"
where py >nul 2>nul
if errorlevel 1 (
    python tools\mods.py %*
) else (
    py -3 tools\mods.py %*
)
