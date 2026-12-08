@echo off
rem The server for Linux, cross-built with Zig (cmake\zig-linux.cmake), installed into the folder given (by default
rem release\stage-linux\server). Set MDMP_ZIG to zig.exe when it is not at C:\zg\zig-x86_64-windows-0.17.0\zig.exe.
rem MariaDB: built with the headers of the Windows installation; the server loads the system's libmariadb.so.3 when used.
setlocal
if not defined MDMP_ZIG set "MDMP_ZIG=C:\zg\zig-x86_64-windows-0.17.0\zig.exe"
set "STAGE=%~1"
if not defined STAGE set "STAGE=%~dp0..\release\stage-linux"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
if not exist "%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
cd /d "%~dp0.." || exit /b 1
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/zig-linux.cmake -DMDMP_ZIG="%MDMP_ZIG%" || exit /b 1
cmake --build build-linux --target mdmp_server mdmp_list || exit /b 1
cmake --install build-linux --prefix "%STAGE%" >nul || exit /b 1
echo Linux server installed into %STAGE%\server
