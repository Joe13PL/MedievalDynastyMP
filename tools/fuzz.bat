@echo off
rem Builds the fuzz programs (AddressSanitizer and libFuzzer, MSVC) in build-fuzz and runs them: all of them at once for
rem SECONDS each, or only the ones named. Cases that took them further stay in build-fuzz\corpus; what is found is
rem written to build-fuzz\findings.
rem   tools\fuzz.bat              every program, 60 seconds
rem   tools\fuzz.bat 3600         every program, an hour
rem   tools\fuzz.bat 600 server   one of them
setlocal
set "SECONDS_EACH=%~1"
if "%SECONDS_EACH%"=="" set "SECONDS_EACH=60"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
if not exist "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
cd /d "%~dp0.." || exit /b 1
cmake -S . -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMDMP_FUZZ=ON -DMDMP_MARIADB_DIR=none || exit /b 1
cmake --build build-fuzz --target fuzzers || exit /b 1
python -I "%~dp0fuzz_run.py" %SECONDS_EACH% %2 %3 %4 %5 %6 %7
