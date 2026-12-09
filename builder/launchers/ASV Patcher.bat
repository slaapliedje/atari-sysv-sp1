@echo off
rem Double-click to start the ASV patcher.
cd /d "%~dp0"
where py >nul 2>nul && (py -3 builder\launch.py & goto :end)
where python >nul 2>nul && (python builder\launch.py & goto :end)
echo Python 3 is not installed. Get it from https://www.python.org/downloads/
echo (tick "Add python.exe to PATH" in the installer), then double-click this again.
pause
:end
