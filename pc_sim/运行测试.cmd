@echo off
setlocal
set "PY=C:\esp\v6.1.1\tools\python\v6.1.1\venv\Scripts\python.exe"
if not exist "%PY%" (
  echo Local Python missing. Run setup.ps1.
  exit /b 2
)
"%PY%" "%~dp0run_tests.py" %*
set "RC=%ERRORLEVEL%"
echo Results are in "%~dp0out" and the latest Markdown report in "%~dp0".
exit /b %RC%
