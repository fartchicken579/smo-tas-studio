@echo off
title TAS Studio updater
rem in one block: this file is replaced while it runs
(
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install\update.ps1" %*
echo.
if not defined TS_NOPAUSE pause
exit /b
)
