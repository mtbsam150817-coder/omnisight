@echo off
rem OMNISIGHT v2 build script - needs a C++17 MinGW/LLVM-MinGW g++ on PATH
rem   winget install -e --id MartinStorsjo.LLVM-MinGW.UCRT
chcp 65001 >nul
cd /d "%~dp0"
if not exist build mkdir build
set FLAGS=-std=c++17 -O2 -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -Isrc
for %%f in (common http anim lookup modules tools library bot report update main) do (
  echo  compiling %%f.cpp
  g++ %FLAGS% -c src\%%f.cpp -o build\%%f.o || goto :fail
)
rem Windows will not overwrite a running exe, but it will rename one out of the way,
rem so a rebuild works even with OMNISIGHT open. The old copy goes to build\.
if exist omnisight.exe (
  if exist build\omnisight_prev.exe del /q build\omnisight_prev.exe 2>nul
  move /y omnisight.exe build\omnisight_prev.exe >nul 2>nul
)
g++ build\common.o build\http.o build\anim.o build\lookup.o build\modules.o build\tools.o build\library.o build\bot.o build\report.o build\update.o build\main.o -o omnisight.exe -static -Wl,--stack,16777216 -lwinhttp -lbcrypt -lws2_32 -lshell32 || goto :fail
echo.
echo  Built omnisight.exe
exit /b 0
:fail
echo  Build failed.
exit /b 1
