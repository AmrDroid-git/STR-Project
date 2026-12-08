@echo off
cd /d "%~dp0"
set PATH=C:\msys64\ucrt64\bin;%PATH%
python backend\server.py
pause
