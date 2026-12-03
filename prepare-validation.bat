@echo off
setlocal
chcp 65001 >nul

set "SCRIPT_PATH=%~dp0scripts\prepare-validation.ps1"
if not exist "%SCRIPT_PATH%" set "SCRIPT_PATH=%~dp0prepare-validation.ps1"
if not exist "%SCRIPT_PATH%" (
  echo [LG Hub Lite] Missing scripts\prepare-validation.ps1
  pause
  exit /b 1
)

rem 便携包固定使用同目录 CLI；源码检出使用本仓库的默认构建目录。
set "CLI_PATH=%~dp0lghub-lite-cli.exe"
if not exist "%CLI_PATH%" if exist "%~dp0CMakeLists.txt" if exist "%~dp0src\main.cpp" set "CLI_PATH=%~dp0build\lghub-lite-cli.exe"

set "WIZARD_PS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if not exist "%WIZARD_PS%" (
  echo [LG Hub Lite] Windows PowerShell ^(powershell.exe^) was not found.
  pause
  exit /b 1
)

"%WIZARD_PS%" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_PATH%" -CliPath "%CLI_PATH%"
set "EXIT_CODE=%ERRORLEVEL%"
if not "%EXIT_CODE%"=="0" (
  echo.
  echo [LG Hub Lite] 引导程序异常退出 / Setup exited with error %EXIT_CODE%.
  pause
)
exit /b %EXIT_CODE%
