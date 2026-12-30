@echo off
setlocal
cd /d "%~dp0"
set CXX=C:\MinGW\bin\g++.exe

"%CXX%" -m32 -shared -O2 -Wall -Wextra -fno-exceptions -fno-rtti -fno-stack-protector ^
  -mno-sse -mno-mmx -static-libgcc -static-libstdc++ -Wl,--subsystem,windows ^
  -o SonicHeroes.FreeFlight.asi FreeFlight.cpp -lm -luser32 -lgdi32 -lkernel32
if errorlevel 1 (
  echo BUILD FAILED
  exit /b 1
)
echo Built SonicHeroes.FreeFlight.asi
endlocal
