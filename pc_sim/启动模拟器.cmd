@echo off
setlocal
set "PY=C:\esp\v6.1.1\tools\python\v6.1.1\venv\Scripts\python.exe"
if not exist "%PY%" goto :failed
"%PY%" "%~dp0build_pc.py"
if errorlevel 1 goto :failed
"%~dp0build\shooting_simulator_pc.exe"
if errorlevel 1 goto :failed
exit /b 0
:failed
echo Simulator launch failed. Run setup.ps1 and inspect the errors above.
pause
exit /b 1
