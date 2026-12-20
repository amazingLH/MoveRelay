@echo off
cd /d "%~dp0"
if exist MoveRelay.exe (start "" MoveRelay.exe) else (start "" dist\MoveRelay.exe)
