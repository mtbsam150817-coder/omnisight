@echo off
rem ReconX build script - needs a C++17 MinGW/LLVM-MinGW g++ on PATH
rem   winget install -e --id MartinStorsjo.LLVM-MinGW.UCRT
chcp 65001 >nul
cd /d "%~dp0"
if not exist build mkdir build
set FLAGS=-std=c++17 -O2 -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -Isrc
for %%f in (common http anim lookup modules tools livemap satview wireview case board ticker extra library bot report update gui main recon osint5 trace vault intel) do (
  echo  compiling %%f.cpp
  g++ %FLAGS% -c src\%%f.cpp -o build\%%f.o || goto :fail
)
if not exist build\sqlite3.o (
  echo  compiling sqlite3.c ^(SQLite with full-text search^)
  gcc -O2 -DSQLITE_ENABLE_FTS5 -DSQLITE_THREADSAFE=1 -DSQLITE_DQS=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -c src\vendor\sqlite3.c -o build\sqlite3.o || goto :fail
)
echo  compiling resources (icon, manifest)
windres -I src src\app.rc -O coff -o build\app_res.o || goto :fail
rem Windows will not overwrite a running exe, but it will rename one out of the way,
rem so a rebuild works even with ReconX open. The old copy goes to build\.
if exist reconx.exe (
  if exist build\omnisight_prev.exe del /q build\omnisight_prev.exe 2>nul
  move /y reconx.exe build\omnisight_prev.exe >nul 2>nul
)
g++ build\*.o -o reconx.exe -static -Wl,--stack,16777216 -lwinhttp -lbcrypt -lws2_32 -lshell32 -lcomdlg32 -ladvapi32 -lole32 -luuid -lwindowscodecs -lgdi32 || goto :fail
echo.
echo  Built reconx.exe
exit /b 0
:fail
echo  Build failed.
exit /b 1
