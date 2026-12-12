@echo off
rem Build-and-run helper (dev): forwards to run.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run.ps1" %*
