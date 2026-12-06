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
rem /quiet: started hidden by OMNISIGHT on first start; output goes to data\install.log
set "QUIET="
if /i "%~2"=="/quiet" set "QUIET=1"

echo.
echo   ==========================================================
echo     OMNISIGHT v2  -  full tool installer
echo   ==========================================================
echo.
echo   This installs:
echo     system apps   Git, Python 3.12, Python 3.14, Nmap + Npcap,
echo                   Wireshark ^(tshark^), Maltego          via winget
echo     into tools\   theHarvester, SpiderFoot, VoidAccess, holehe, Eyes,
echo                   Phunter, Mr.Holmes, Osintgram, Amass, recon-ng,
echo                   God's Eye View ^(Node.js^),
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
    if defined QUIET echo   [DONE] winget missing
    if not defined QUIET pause
    exit /b 1
)

echo.
echo   ---- 1/3  System apps -------------------------------------
call :winget Git.Git "Git"
call :winget Python.Python.3.12 "Python 3.12"
call :winget Python.Python.3.14 "Python 3.14"
rem in the background the Nmap + Npcap window (Npcap needs clicks) waits until the end
if not defined QUIET call :winget_ui Insecure.Nmap "Nmap + Npcap"
call :winget WiresharkFoundation.Wireshark "Wireshark"
call :winget Maltego.Maltego "Maltego"
where node >nul 2>&1 || call :winget OpenJS.NodeJS.LTS "Node.js LTS"

rem make freshly installed git / py usable in this window without a restart
set "PATH=%ProgramFiles%\nodejs;%ProgramFiles%\Git\cmd;%LOCALAPPDATA%\Programs\Python\Launcher;%SystemRoot%;%PATH%"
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
call :holehe
call :eyes
call :phunter
call :mrholmes
call :osintgram
call :amass
call :reconng
call :godseye

echo.
echo   ---- 3/3  Netryx Astra V2 ---------------------------------
call :netryx
if defined QUIET call :winget_ui Insecure.Nmap "Nmap + Npcap"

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
if defined QUIET (
    echo   [DONE] ok=%OKS% fail=%FAILS%
    exit /b 0
)
pause
exit /b 0


rem ---------------------------------------------------------------------------
:winget
winget list -e --id %1 --accept-source-agreements >nul 2>&1
if "%errorlevel%"=="0" (
    echo   [OK] %~2 already installed
    set "OKS=%OKS% %~2,"
    exit /b 0
)
echo   [..] installing %~2
winget install -e --id %1 --source winget --accept-package-agreements --accept-source-agreements
if not "%errorlevel%"=="0" (
    echo   [!!] %~2 failed
    set "FAILS=%FAILS% %~2,"
) else (
    echo   [OK] %~2
    set "OKS=%OKS% %~2,"
)
exit /b 0

:winget_ui
winget list -e --id %1 --accept-source-agreements >nul 2>&1
if "%errorlevel%"=="0" (
    echo   [OK] %~2 already installed
    set "OKS=%OKS% %~2,"
    exit /b 0
)
echo   [..] installing %~2 - follow the installer window, keep Npcap ticked
winget install -e --id %1 --source winget --interactive --accept-package-agreements --accept-source-agreements
if not "%errorlevel%"=="0" (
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
echo   [..] theHarvester  ^(Python 3.14 or newer^)
set "HPY="
for %%v in (3.14 3.15 3.16 3.17) do if not defined HPY (py -%%v -c "import sys" >nul 2>&1 && set "HPY=%%v")
if not defined HPY set "HPY=3.14"
call :mkvenv venv-harvester %HPY% || goto :harvester_fail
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

:holehe
echo   [..] holehe  ^(Python 3.12^)
call :mkvenv venv-holehe 3.12 || goto :holehe_fail
"%TOOLS%\venv-holehe\Scripts\python.exe" -m pip install --upgrade holehe || goto :holehe_fail
echo   [OK] holehe
set "OKS=%OKS% holehe,"
exit /b 0
:holehe_fail
echo   [!!] holehe failed
set "FAILS=%FAILS% holehe,"
exit /b 0

rem  :pyclone <label> <url> <folder> <venv>  - git clone + venv + requirements.txt
:pyclone
echo   [..] %~1  ^(Python 3.12^)
call :clone %2 %3 || goto :pyclone_fail
call :mkvenv %4 3.12 || goto :pyclone_fail
"%TOOLS%\%~4\Scripts\python.exe" -m pip install -r "%TOOLS%\%~3\requirements.txt" || goto :pyclone_fail
echo   [OK] %~1
set "OKS=%OKS% %~1,"
exit /b 0
:pyclone_fail
echo   [!!] %~1 failed
set "FAILS=%FAILS% %~1,"
exit /b 1

:eyes
call :pyclone Eyes https://github.com/N0rz3/Eyes.git eyes venv-eyes
exit /b 0

:phunter
call :pyclone Phunter https://github.com/N0rz3/Phunter.git phunter venv-phunter
exit /b 0

:mrholmes
rem Mr.Holmes pins old library versions; if those will not build, fall back to current ones
echo   [..] Mr.Holmes  ^(Python 3.12^)
call :clone https://github.com/Lucksi/Mr.Holmes.git mrholmes || goto :mrholmes_fail
call :mkvenv venv-mrholmes 3.12 || goto :mrholmes_fail
"%TOOLS%\venv-mrholmes\Scripts\python.exe" -m pip install -r "%TOOLS%\mrholmes\requirements.txt" && goto :mrholmes_ok
echo   [..] retrying Mr.Holmes with current library versions
"%TOOLS%\venv-mrholmes\Scripts\python.exe" -m pip install PyQRCode phonenumbers requests pdfkit beautifulsoup4 stem || goto :mrholmes_fail
:mrholmes_ok
rem the settings Mr.Holmes's own auto-install mode writes (its installer also adds XAMPP, not needed here)
set "MH=%TOOLS%\mrholmes"
if not exist "%MH%\Configuration\Configuration.ini" (
    > "%MH%\Configuration\Configuration.ini" (
        echo ;THIS FILE HAS BEEN GENERATED FOR MR.HOLMES BY THE OMNISIGHT INSTALLER
        echo ;CHANGE THESE VALUES TO UPDATE YOUR SETTINGS, BUT DO NOT CHANGE THE PARAMETER NAMES
        echo.
        echo [Smtp]
        echo status= Disabled
        echo email= none
        echo password= none
        echo destination= none
        echo server= none
        echo port= none
        echo.
        echo [Settings]
        echo password= Holmes
        echo api_key= None
        echo proxy_list= Proxies/Proxy_list.txt
        echo useragent_list= Useragents/Useragent.txt
        echo show_logs= False
        echo database= False
        echo language= english
        echo date_format= eu
    )
    if exist "%MH%\Configuration\UNTILED.txt" del /q "%MH%\Configuration\UNTILED.txt"
)
if not exist "%MH%\GUI\Credentials\Login.json" > "%MH%\GUI\Credentials\Login.json" echo {"Database": {"Status": "Deactive"}}
if not exist "%MH%\GUI\Credentials\Users.json" > "%MH%\GUI\Credentials\Users.json" echo {"Users": [{"Username": "None", "Password": "None"}]}
if not exist "%MH%\GUI\Language\Language.json" > "%MH%\GUI\Language\Language.json" echo {"Language": {"Preference": "English"}}
if not exist "%MH%\Display\Display.txt" > "%MH%\Display\Display.txt" echo Desktop
if not exist "%MH%\GUI\Theme\Mode.json" > "%MH%\GUI\Theme\Mode.json" echo {"Color": {"Background": "Light"}}
echo   [OK] Mr.Holmes
set "OKS=%OKS% Mr.Holmes,"
exit /b 0
:mrholmes_fail
echo   [!!] Mr.Holmes failed
set "FAILS=%FAILS% Mr.Holmes,"
exit /b 0

:osintgram
call :pyclone Osintgram https://github.com/Datalux/Osintgram.git osintgram venv-osintgram
exit /b 0

:amass
echo   [..] OWASP Amass  ^(latest release, checksum verified^)
if exist "%TOOLS%\amass\amass_windows_amd64\amass.exe" (
    echo   [OK] Amass already installed
    set "OKS=%OKS% Amass,"
    exit /b 0
)
if not exist "%TOOLS%\amass" mkdir "%TOOLS%\amass"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; [Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12; $d='%TOOLS%\amass'; $r=Invoke-RestMethod 'https://api.github.com/repos/owasp-amass/amass/releases/latest'; $a=$r.assets.Where({$_.name -eq 'amass_windows_amd64.tar.gz'})[0]; $c=$r.assets.Where({$_.name -eq 'amass_checksums.txt'})[0]; $f=Join-Path $d 'amass.tgz'; $s=Join-Path $d 'checksums.txt'; Invoke-WebRequest $a.browser_download_url -OutFile $f -UseBasicParsing; Invoke-WebRequest $c.browser_download_url -OutFile $s -UseBasicParsing; $line=(Get-Content $s).Where({$_ -like '*windows_amd64*'})[0]; $want=($line -split ' ')[0]; if ((Get-FileHash $f -Algorithm SHA256).Hash -ne $want.ToUpper()) { throw 'checksum mismatch' }; & (Join-Path $env:SystemRoot 'System32\tar.exe') -xzf $f -C $d; if ($LASTEXITCODE) { throw 'unpack failed' }; Remove-Item $f; Write-Host ('   Amass ' + $r.tag_name)" || goto :amass_fail
echo   [OK] Amass
set "OKS=%OKS% Amass,"
exit /b 0
:amass_fail
echo   [!!] Amass failed
set "FAILS=%FAILS% Amass,"
exit /b 0

:reconng
rem OMNISIGHT patches two lines of recon-ng for Windows paths; undo that before updating
if exist "%TOOLS%\reconng\.git" git -C "%TOOLS%\reconng" checkout -- recon/core/base.py
echo   [..] recon-ng  ^(Python 3.12^)
call :clone https://github.com/lanmaster53/recon-ng.git reconng || goto :reconng_fail
call :mkvenv venv-reconng 3.12 || goto :reconng_fail
"%TOOLS%\venv-reconng\Scripts\python.exe" -m pip install -r "%TOOLS%\reconng\REQUIREMENTS" || goto :reconng_fail
echo   [OK] recon-ng
set "OKS=%OKS% recon-ng,"
exit /b 0
:reconng_fail
echo   [!!] recon-ng failed
set "FAILS=%FAILS% recon-ng,"
exit /b 0

:godseye
echo   [..] God's Eye View  ^(Node.js^)
where npm >nul 2>&1 || goto :godseye_nonode
call :clone https://github.com/bilawalsidhu/gods-eye-view.git godseye || goto :godseye_fail
pushd "%TOOLS%\godseye"
call npm ci --no-audit --no-fund
set "NPMERR=%errorlevel%"
popd
if not "%NPMERR%"=="0" goto :godseye_fail
echo   [OK] God's Eye View
set "OKS=%OKS% God's Eye View,"
exit /b 0
:godseye_nonode
echo   [!!] God's Eye View needs Node.js - open a new window and run install.bat again
:godseye_fail
echo   [!!] God's Eye View failed
set "FAILS=%FAILS% God's Eye View,"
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
