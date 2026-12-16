@echo off
cd /d "%~dp0"
where py >nul 2>nul
if errorlevel 1 (
  python installer\serve.py --open
) else (
  py -3 installer\serve.py --open
)
if errorlevel 1 pause
