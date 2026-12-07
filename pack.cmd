@echo off
rem Double-click or run "pack.cmd" from cmd/PowerShell - it bypasses the execution policy for this call only.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0pack.ps1" %*
