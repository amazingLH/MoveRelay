@echo off
cd /d "%~dp0"
python local_service.py --check --interactive
set "rc=%errorlevel%"
python local_service.py --report
pause
exit /b %rc%
