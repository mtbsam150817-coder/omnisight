@echo off
rem ReconX build script - needs a C++17 MinGW/LLVM-MinGW g++ on PATH
rem   winget install -e --id MartinStorsjo.LLVM-MinGW.UCRT
chcp 65001 >nul
cd /d "%~dp0"
if not exist build mkdir build
set FLAGS=-std=c++17 -O2 -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -Isrc
for %%f in (common http anim lookup modules tools livemap satview wireview case board ticker extra library bot report update gui main recon osint5 trace vault) do (
  echo  compiling %%f.cpp
  g++ %FLAGS% -c src\%%f.cpp -o build\%%f.o || goto :fail
)
echo  compiling resources (icon, manifest)
windres -I src src\app.rc -O coff -o build\app_res.o || goto :fail
rem Windows will not overwrite a running exe, but it will rename one out of the way,
rem so a rebuild works even with ReconX open. The old copy goes to build\.
if exist reconx.exe (
  if exist build\omnisight_prev.exe del /q build\omnisight_prev.exe 2>nul
  move /y reconx.exe build\omnisight_prev.exe >nul 2>nul
)
g++ build\common.o build\http.o build\anim.o build\lookup.o build\modules.o build\tools.o build\livemap.o build\satview.o build\wireview.o build\case.o build\board.o build\ticker.o build\extra.o build\library.o build\bot.o build\report.o build\update.o build\gui.o build\main.o build\recon.o build\app_res.o -o reconx.exe -static -Wl,--stack,16777216 -lwinhttp -lbcrypt -lws2_32 -lshell32 -lcomdlg32 -ladvapi32 -lole32 -luuid -lwindowscodecs -lgdi32 || goto :fail
echo.
echo  Built reconx.exe
exit /b 0
:fail
echo  Build failed.
exit /b 1
