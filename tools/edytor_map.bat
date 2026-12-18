@echo off
rem Edytor map MDMP (docs/mapy.md, docs/mapy-duze.md): uruchamia map_editor.py obok Pythonem 3 z tkinter.
rem Bez argumentów otwiera okno; argumenty idą dalej, np.:
rem   edytor_map.bat --new duza.mdmap --size 2048x2048 --hills 60
rem   edytor_map.bat --info duza.mdmap
setlocal
chcp 65001 >nul
set "PY="
py -3 -c "import sys" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys" >nul 2>nul && set "PY=python"
if not defined PY goto nopython
%PY% -c "import sys, tkinter; sys.exit(0 if sys.version_info >= (3, 9) else 1)" >nul 2>nul || goto notk
%PY% -I "%~dp0map_editor.py" %*
set "CODE=%ERRORLEVEL%"
if not "%CODE%"=="0" pause
exit /b %CODE%

:nopython
echo Edytor map potrzebuje Pythona 3.9 lub nowszego, a tu go nie ma.
echo Zainstaluj go z https://www.python.org/downloads/ i w instalatorze zostaw zaznaczone
echo "tcl/tk and IDLE" oraz "py launcher". Potem uruchom ten plik jeszcze raz.
pause
exit /b 1

:notk
echo Python jest, ale bez tkinter albo starszy niż 3.9 (edytor potrzebuje obu).
echo Uruchom instalator Pythona z https://www.python.org/downloads/, wybierz Modify
echo i zaznacz "tcl/tk and IDLE". Potem uruchom ten plik jeszcze raz.
pause
exit /b 1
