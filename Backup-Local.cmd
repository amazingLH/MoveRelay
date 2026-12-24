@echo off
cd /d "%~dp0"
python backup.py
set "rc=%errorlevel%"
pause
exit /b %rc%
