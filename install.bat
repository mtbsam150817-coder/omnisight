@echo off
rem ===========================================================================
rem  OMNISIGHT v2 - installs every external tool the app can use.
rem  Safe to run again: anything already installed is skipped or updated.
rem ===========================================================================
setlocal EnableExtensions
chcp 65001 >nul
cd /d "%~dp0"
title OMNISIGHT installer
set "ROOT=%~dp0"
set "TOOLS=%ROOT%tools"
set "FAILS="
set "OKS="

echo.
echo   ==========================================================
echo     OMNISIGHT v2  -  full tool installer
echo   ==========================================================
echo.
echo   This installs:
echo     system apps   Git, Python 3.12, Python 3.14, Nmap + Npcap,
echo                   Wireshark ^(tshark^), Maltego          via winget
echo     into tools\   theHarvester, SpiderFoot, VoidAccess,
echo                   Netryx Astra V2                       via git + pip
echo.
echo   Notes
echo     - Windows will show UAC prompts for the system apps: click Yes.
echo     - The Nmap installer opens its own window. Keep "Npcap" ticked
echo       ^(needed for live capture in Wireshark/tshark^) and click through.
echo     - Netryx downloads large AI models ^(several GB^) and wants an NVIDIA GPU.
echo     - Expect 10-40 minutes depending on your connection.
echo     - A Shodan API key is optional: add it inside OMNISIGHT, Settings - K.
echo.
rem started by OMNISIGHT after you said yes: no second confirmation
if /i "%~1"=="/auto" goto :start
echo   Close this window now to cancel, or
pause
:start

where winget >nul 2>&1
if errorlevel 1 (
    echo.
    echo   [!!] winget was not found. Install "App Installer" from the Microsoft Store,
    echo        then run install.bat again.
    pause
    exit /b 1
)

echo.
echo   ---- 1/3  System apps -------------------------------------
call :winget Git.Git "Git"
call :winget Python.Python.3.12 "Python 3.12"
call :winget Python.Python.3.14 "Python 3.14"
call :winget_ui Insecure.Nmap "Nmap + Npcap"
call :winget WiresharkFoundation.Wireshark "Wireshark"
call :winget Maltego.Maltego "Maltego"

rem make freshly installed git / py usable in this window without a restart
set "PATH=%ProgramFiles%\Git\cmd;%LOCALAPPDATA%\Programs\Python\Launcher;%SystemRoot%;%PATH%"
set "HAVEGIT=1"
set "HAVEPY=1"
where git >nul 2>&1 || set "HAVEGIT="
where py >nul 2>&1 || set "HAVEPY="
if not defined HAVEGIT echo   [!!] git is not on PATH yet - open a new window and run install.bat again.
if not defined HAVEPY echo   [!!] the py launcher is not on PATH yet - open a new window and run install.bat again.
if not defined HAVEGIT goto :summary
if not defined HAVEPY goto :summary

if not exist "%TOOLS%" mkdir "%TOOLS%"

echo.
echo   ---- 2/3  OSINT tools ^(tools\^) ----------------------------
call :harvester
call :spiderfoot
call :voidaccess

echo.
echo   ---- 3/3  Netryx Astra V2 ---------------------------------
call :netryx

:summary
cd /d "%ROOT%"
echo.
echo   ==========================================================
echo     Done
echo   ==========================================================
if defined OKS echo   Installed / up to date: %OKS%
if defined FAILS (
    echo   Problems with: %FAILS%
    echo   Scroll up for the error, fix it, and run install.bat again.
) else (
    echo   Everything installed.
)
echo.
echo   In OMNISIGHT, press I to check what it detected.
echo.
pause
exit /b 0


rem ---------------------------------------------------------------------------
:winget
winget list -e --id %1 --accept-source-agreements >nul 2>&1
if not errorlevel 1 (
    echo   [OK] %~2 already installed
    set "OKS=%OKS% %~2,"
    exit /b 0
)
echo   [..] installing %~2
winget install -e --id %1 --source winget --accept-package-agreements --accept-source-agreements
if errorlevel 1 (
    echo   [!!] %~2 failed
    set "FAILS=%FAILS% %~2,"
) else (
    echo   [OK] %~2
    set "OKS=%OKS% %~2,"
)
exit /b 0

:winget_ui
winget list -e --id %1 --accept-source-agreements >nul 2>&1
if not errorlevel 1 (
    echo   [OK] %~2 already installed
    set "OKS=%OKS% %~2,"
    exit /b 0
)
echo   [..] installing %~2 - follow the installer window, keep Npcap ticked
winget install -e --id %1 --source winget --interactive --accept-package-agreements --accept-source-agreements
if errorlevel 1 (
    echo   [!!] %~2 failed
    set "FAILS=%FAILS% %~2,"
) else (
    echo   [OK] %~2
    set "OKS=%OKS% %~2,"
)
exit /b 0

rem  :mkvenv <folder> <python version>
:mkvenv
if exist "%TOOLS%\%~1\Scripts\python.exe" exit /b 0
py -%~2 -c "import sys" >nul 2>&1
if errorlevel 1 (
    echo   [!!] Python %~2 not found for %~1
    exit /b 1
)
py -%~2 -m venv "%TOOLS%\%~1"
if errorlevel 1 exit /b 1
"%TOOLS%\%~1\Scripts\python.exe" -m pip install -q --upgrade pip
exit /b 0

rem  :clone <url> <folder>
:clone
if exist "%TOOLS%\%~2\.git" (
    git -C "%TOOLS%\%~2" pull --ff-only
) else (
    git clone --depth 1 %1 "%TOOLS%\%~2"
)
exit /b %errorlevel%

:harvester
echo   [..] theHarvester  ^(Python 3.14^)
call :mkvenv venv-harvester 3.14 || goto :harvester_fail
"%TOOLS%\venv-harvester\Scripts\python.exe" -m pip install --upgrade "git+https://github.com/laramies/theHarvester.git" || goto :harvester_fail
echo   [OK] theHarvester
set "OKS=%OKS% theHarvester,"
exit /b 0
:harvester_fail
echo   [!!] theHarvester failed
set "FAILS=%FAILS% theHarvester,"
exit /b 0

:spiderfoot
echo   [..] SpiderFoot  ^(Python 3.12^)
call :clone https://github.com/smicallef/spiderfoot.git spiderfoot || goto :spiderfoot_fail
call :mkvenv venv-spiderfoot 3.12 || goto :spiderfoot_fail
"%TOOLS%\venv-spiderfoot\Scripts\python.exe" -m pip install -r "%TOOLS%\spiderfoot\requirements.txt" || goto :spiderfoot_fail
echo   [OK] SpiderFoot
set "OKS=%OKS% SpiderFoot,"
exit /b 0
:spiderfoot_fail
echo   [!!] SpiderFoot failed
set "FAILS=%FAILS% SpiderFoot,"
exit /b 0

:voidaccess
echo   [..] VoidAccess  ^(Python 3.12^)
call :mkvenv venv-voidaccess 3.12 || goto :voidaccess_fail
"%TOOLS%\venv-voidaccess\Scripts\python.exe" -m pip install --upgrade "git+https://github.com/katrielmoses/voidaccess.git" || goto :voidaccess_fail
echo   [OK] VoidAccess
set "OKS=%OKS% VoidAccess,"
exit /b 0
:voidaccess_fail
echo   [!!] VoidAccess failed
set "FAILS=%FAILS% VoidAccess,"
exit /b 0

:netryx
echo   [..] Netryx Astra V2  ^(runs its own setup.bat^)
call :clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool.git netryx || goto :netryx_fail
rem run Netryx's own setup in a child shell so it cannot change our variables
cmd /c ""%TOOLS%\netryx\setup.bat" < nul"
if errorlevel 1 goto :netryx_fail
echo   [OK] Netryx Astra V2
set "OKS=%OKS% Netryx,"
exit /b 0
:netryx_fail
echo   [!!] Netryx failed - see tools\netryx\installer.log
set "FAILS=%FAILS% Netryx,"
exit /b 0
