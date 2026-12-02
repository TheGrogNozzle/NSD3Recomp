@echo off
rem Double-click in Explorer to set up the game from your own files, and to play it.
cd /d "%~dp0"
if exist .venv\Scripts\python.exe (.venv\Scripts\python.exe tools\installer.py %* & goto :eof)
where py >nul 2>nul && (py -3 tools\installer.py %*) || (python tools\installer.py %*)
