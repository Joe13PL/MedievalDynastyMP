@echo off
rem The packages to hand out: builds and tests (tools\build.bat), installs into an empty release\stage, and zips each part
rem into release\ with its SHA-256 (tools\package.py, which also checks what is in them). Nothing is taken from dist\,
rem where servers and clients that were run have left their keys, data and settings.
setlocal
call "%~dp0build.bat" || exit /b 1
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
if not exist "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
cd /d "%~dp0.." || exit /b 1
if exist release\stage rmdir /s /q release\stage
if exist release\stage exit /b 1
cmake --install build --prefix release\stage >nul || exit /b 1
python -I tools\package.py
