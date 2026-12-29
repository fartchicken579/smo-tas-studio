@echo off
title TAS Studio uninstaller
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install\install.ps1" -Remove %*
echo.
if not defined TS_NOPAUSE pause
