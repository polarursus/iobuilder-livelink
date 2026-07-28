@echo off
setlocal
rem Relaunches itself elevated (UAC) when not running as administrator.
fltmc >nul 2>&1
if %errorlevel% == 0 goto :run

echo Administrator rights are required - requesting elevation (UAC prompt)...
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
if not %errorlevel% == 0 (
    echo Elevation was cancelled - nothing was changed.
    pause
)
endlocal ^& exit /b

:run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0nic-lowlatency.ps1"
set _ec=%errorlevel%
echo.
pause
endlocal ^& exit /b %_ec%
