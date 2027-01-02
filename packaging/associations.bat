@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0runtime\associations.ps1" %*
set "result=%errorlevel%"
if not defined CI pause
exit /b %result%
