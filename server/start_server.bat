@echo off
rem Starts the server from its own folder (its settings, resources, data and identity lie there).
cd /d "%~dp0" || exit /b 1
mdmp_server.exe --config server.cfg
pause
