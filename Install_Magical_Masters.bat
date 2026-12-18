@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
set "MM_DIR=%SCRIPT_DIR%tools\magical_masters"
set "GUI_PY=%MM_DIR%\installer_gui.py"
set "BOOTSTRAP_PS1=%MM_DIR%\bootstrap_portable.ps1"

if not exist "%GUI_PY%" (
    echo ERROR: Could not find "%GUI_PY%".
    echo Please run this script from the Peggle 2 folder containing tools\magical_masters\.
    pause
    exit /b 1
)

if defined RECOMPLAUNCHER_DATA (
    set "PORTABLE_DIR=%RECOMPLAUNCHER_DATA%\tools_portable"
) else (
    set "PORTABLE_DIR=%MM_DIR%\.portable"
)

set "PROBE=%PORTABLE_DIR%\.write-%RANDOM%-%RANDOM%"
mkdir "%PROBE%" 2>nul && (rmdir "%PROBE%") || set "PORTABLE_DIR=%LOCALAPPDATA%\Peggle2Recomp\portable"
set "PEGGLE_PORTABLE_DIR=%PORTABLE_DIR%"
if /i "%~1"=="--check-tools" set "GUI_PY=%MM_DIR%\bootstrap_tools.py"

if not exist "%PORTABLE_DIR%\python\python.exe" if exist "%BOOTSTRAP_PS1%" (
    where powershell >nul 2>&1 && powershell -NoProfile -ExecutionPolicy Bypass -File "%BOOTSTRAP_PS1%" -PortableDir "%PORTABLE_DIR%" -ScriptDir "%MM_DIR%"
)

if exist "%PORTABLE_DIR%\python\python.exe" (
    "%PORTABLE_DIR%\python\python.exe" "%GUI_PY%" %*
    goto :done
)

where python >nul 2>&1
if %errorlevel%==0 (
    python "%GUI_PY%" %*
    goto :done
)

where py >nul 2>&1
if %errorlevel%==0 (
    py -3 "%GUI_PY%" %*
    goto :done
)

echo ERROR: Could not bootstrap portable Python and no system Python 3 was found in PATH.
echo Re-run with an internet connection or install Python 3.10+ from https://www.python.org/downloads/
pause
exit /b 1

:done
if %errorlevel% neq 0 (
    echo Installer exited with error %errorlevel%.
    pause
    exit /b %errorlevel%
)
exit /b 0
