@echo off
rem OMNISIGHT v2 — prepare a release that installed copies will pick up by themselves.
rem
rem   release.bat 2.1.0 "https://example.com/omnisight/" "what changed"
rem
rem Builds the exe, hashes it, and writes two files into release\ :
rem   omnisight.exe          the build users download
rem   omnisight.exe.sha256   the hash, for a GitHub release
rem   update.json            the manifest, if you host the files yourself
rem
rem Publishing is then either:
rem   GitHub   create a release tagged v<version>, attach omnisight.exe and
rem            omnisight.exe.sha256. Users set their update source to owner/repo.
rem   Own host upload all three files to <base-url>. Users set their update source
rem            to <base-url>update.json.
setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "VER=%~1"
set "BASE=%~2"
set "NOTES=%~3"
if "%VER%"=="" (
  echo  usage: release.bat ^<version^> [base-url] [notes]
  echo  example: release.bat 2.1.0 "https://example.com/omnisight/" "hitta.se household data"
  exit /b 1
)

echo  working in %CD%
echo  setting the version to %VER%
> src\version_gen.hpp echo #pragma once
>> src\version_gen.hpp echo #define OMNISIGHT_VERSION "%VER%"
findstr /c:"%VER%" src\version_gen.hpp >nul
if errorlevel 1 (
  echo  could not write src\version_gen.hpp
  goto :fail
)

call "%~dp0build.bat"
if errorlevel 1 goto :fail

if not exist release mkdir release
copy /y omnisight.exe release\omnisight.exe >nul
if errorlevel 1 goto :fail

for /f "skip=1 tokens=1 delims= " %%h in ('certutil -hashfile release\omnisight.exe SHA256') do (
  if not defined SHA set "SHA=%%h"
)
if not defined SHA goto :fail
echo  sha256 %SHA%
> release\omnisight.exe.sha256 echo %SHA%

if "%BASE%"=="" (
  set "URL=https://CHANGE-ME/omnisight.exe"
) else (
  set "URL=%BASE%omnisight.exe"
)
> release\update.json echo {
>> release\update.json echo   "version": "%VER%",
>> release\update.json echo   "url": "!URL!",
>> release\update.json echo   "sha256": "%SHA%",
>> release\update.json echo   "notes": "%NOTES%"
>> release\update.json echo }

echo.
echo  release\ is ready:
dir /b release
echo.
echo  Installed copies check their update source every few hours and will install
echo  %VER% on their own. Nothing else to do once these files are published.
exit /b 0

:fail
echo  Release failed.
exit /b 1
