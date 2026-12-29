@echo off
title TAS Studio live script
set PY=python
where py >nul 2>nul && set PY=py -3
%PY% --version >nul 2>nul || (echo Python 3 is needed for live scripts: https://www.python.org/downloads/ & pause & exit /b 1)
%PY% "%~dp0live\live.py" %*
echo.
pause
