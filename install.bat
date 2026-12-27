@echo off
setlocal
set "MODDIR=%~dp0"
set "GAME=%~1"
if "%GAME%"=="" set "GAME=%MODDIR%..\SONICHEROES"

if not exist "%GAME%\Tsonic_win.exe" (
  echo Game not found: "%GAME%\Tsonic_win.exe"
  echo Usage: install.bat "D:\Path\To\SONICHEROES"
  exit /b 1
)

if not exist "%GAME%\scripts" mkdir "%GAME%\scripts"
if not exist "%GAME%\dvdroot\scripts" mkdir "%GAME%\dvdroot\scripts"

copy /y "%MODDIR%asi\SonicHeroes.FreeFlight.asi" "%GAME%\scripts\" >nul
copy /y "%MODDIR%asi\SonicHeroes.FreeFlightMouse.asi" "%GAME%\scripts\" >nul
copy /y "%MODDIR%asi\SonicHeroes.FreeFlight.asi" "%GAME%\dvdroot\scripts\" >nul
copy /y "%MODDIR%asi\SonicHeroes.FreeFlightMouse.asi" "%GAME%\dvdroot\scripts\" >nul
copy /y "%MODDIR%asi\SonicHeroes.FreeFlight.asi" "%GAME%\dvdroot\" >nul

echo Installed Free Flight mod to "%GAME%"
echo Make sure the game has an ASI loader (dinput8.dll) next to Tsonic_win.exe.
endlocal
