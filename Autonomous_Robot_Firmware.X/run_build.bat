@echo off
setlocal
cd /d "%~dp0"
set "MAKE=C:\Program Files\Microchip\MPLABX\v6.30\gnuBins\GnuWin32\bin\make.exe"
set "LOG=%~dp0build_output.txt"
echo === Build started %date% %time% === > "%LOG%"
echo Working directory: %CD% >> "%LOG%"
echo Using make: %MAKE% >> "%LOG%"
echo. >> "%LOG%"
"%MAKE%" build >> "%LOG%" 2>&1
set EXITCODE=%ERRORLEVEL%
echo. >> "%LOG%"
echo === Build finished %date% %time% exit code %EXITCODE% === >> "%LOG%"
exit /b %EXITCODE%
