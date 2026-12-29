@echo off
rem dirlab for cmd.exe: the same arguments as dirlab.ps1 / dirlab.sh.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0dirlab.ps1" %*
exit /b %ERRORLEVEL%
