@echo off
setlocal
if not exist "%~dp0mods\GTA6Assistant.dll" (
  echo Install gta6-assistant into this Larp folder first.
  echo https://github.com/YG917/gta6-assistant
  exit /b 2
)
set "GTA6_WITH_ASSISTANT=1"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0bin\launch.ps1" %*
set "launchExit=%errorlevel%"
if not "%launchExit%"=="0" pause
exit /b %launchExit%
