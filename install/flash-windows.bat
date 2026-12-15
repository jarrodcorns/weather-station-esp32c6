@echo off
REM Sedgefield Wind - double-click installer for the ESP32-C6 (Windows).
REM   Double-click          = FRESH install (erases the board, then writes the latest release)
REM   flash-windows.bat update [COM7]   = firmware-only update, keeps settings + history
REM Uses flash-windows.ps1 next to this file if present, otherwise downloads install/flash.ps1 from GitHub.
setlocal
set ARGS=
if /i "%~1"=="update" set ARGS=-Update
if not "%~2"=="" set ARGS=%ARGS% -Port %~2
if exist "%~dp0flash-windows.ps1" (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-windows.ps1" %ARGS%
) else (
  powershell -NoProfile -ExecutionPolicy Bypass -Command "& ([scriptblock]::Create((irm https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.ps1))) %ARGS%"
)
echo.
pause
endlocal
