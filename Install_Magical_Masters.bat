@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
set "GUI_PY=%SCRIPT_DIR%tools\magical_masters\installer_gui.py"

if not exist "%GUI_PY%" (
    echo ERROR: Could not find "%GUI_PY%".
    echo Please run this script from the Peggle 2 folder containing tools\magical_masters\.
    pause
    exit /b 1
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

echo Python 3 was not found in PATH.
echo Please install Python 3.10+ from https://www.python.org/downloads/ (check "Add Python to PATH").
pause
exit /b 1

:done
if %errorlevel% neq 0 (
    echo Installer exited with error %errorlevel%.
    pause
    exit /b %errorlevel%
)
exit /b 0
