@echo off
rem Runs the tests of the databases and the gamemode on a MariaDB server, after tools\build.bat. The settings file names
rem two databases whose names start with "mdmp_test"; the tests empty them. See docs\database.md.
rem   tools\test_mariadb.bat [settings file]          (default: tests\mariadb\test.local.cfg)
setlocal
set "MDMP_TEST_DB=%~f1"
if "%~1"=="" set "MDMP_TEST_DB=%~dp0..\tests\mariadb\test.local.cfg"
if not exist "%MDMP_TEST_DB%" (
    echo There is no %MDMP_TEST_DB%
    exit /b 1
)
cd /d "%~dp0..\build" || exit /b 1
set FAILED=0
for %%t in (test_database test_accounts test_items test_rp test_economy) do (
    echo == %%t
    .\%%t.exe
    if errorlevel 1 set FAILED=1
)
if "%FAILED%"=="1" (
    echo Some tests failed on the database server.
    exit /b 1
)
echo All the tests passed on the database server.
