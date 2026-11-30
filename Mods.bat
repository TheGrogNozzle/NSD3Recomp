@echo off
rem Double-click in Explorer (or run from a terminal) to choose mods and build.
cd /d "%~dp0"
where py >nul 2>nul && (py -3 tools\mods.py %*) || (python tools\mods.py %*)
