@echo off
cd /d "%~dp0"
python local_service.py
if errorlevel 1 pause
