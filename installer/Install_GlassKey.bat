@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install_GlassKey.ps1" -SourceDir "%~dp0."
if errorlevel 1 (
    echo.
    echo Installation did not complete.
)
echo.
pause
