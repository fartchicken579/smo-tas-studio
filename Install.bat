@echo off
title TAS Studio installer
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install\install.ps1" %*
echo.
if not defined TS_NOPAUSE pause
