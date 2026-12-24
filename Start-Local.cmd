@echo off
cd /d "%~dp0"
for %%F in (MoveRelay.exe build\Release\MoveRelay.exe dist\MoveRelay.exe) do (
    if exist "%%F" (
        start "" "%%F"
        exit /b 0
    )
)
echo Build MoveRelay and relayd_pg in Release mode first or use the Windows distribution.
pause
exit /b 1
