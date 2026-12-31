@echo off
rem Fetches the Visual Pinball helper scripts that many tables need.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0get-scripts.ps1"
pause
