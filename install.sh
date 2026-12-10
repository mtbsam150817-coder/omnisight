#!/usr/bin/env bash
# ===========================================================================
#  OMNISIGHT - installs every external tool the app can use (Linux).
#  Safe to run again: anything already installed is skipped or updated.
#
#    install.sh            asks before it starts
#    install.sh --auto     started by OMNISIGHT after you said yes
#    install.sh --quiet    started hidden by OMNISIGHT: never asks for a password;
#                          system packages it cannot install are listed instead
#
#  System packages come from Portage on Gentoo (sudo emerge). On other
#  distributions the script prints the packages to install yourself.
#  Everything else goes into tools/ next to OMNISIGHT, without root.
# ===========================================================================
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOOLS="$ROOT/tools"
LOG="$ROOT/data/install.log"
AUTO=0
QUIET=0
for a in "$@"; do
    case "$a" in
        --auto|/auto) AUTO=1 ;;
        --quiet|/quiet) QUIET=1 ;;
    esac
done
OKS=""
FAILS=""
ok()   { echo "  [OK] $1"; OKS="$OKS $1,"; }
fail() { echo "  [!!] $1 failed${2:+ - $2}"; FAILS="$FAILS $1,"; }
step() { echo "  [..] $*"; }
have() { command -v "$1" >/dev/null 2>&1; }

mkdir -p "$ROOT/data" "$TOOLS"
# In a terminal, keep a copy of everything in data/install.log: OMNISIGHT shows its progress.
if [ "$QUIET" = 0 ]; then
    : > "$LOG"
    exec > >(tee -a "$LOG") 2>&1
fi

cat <<'EOF'

  ==========================================================
    OMNISIGHT  -  full tool installer (Linux)
  ==========================================================

  This installs:
    system packages  git, Python 3, Nmap, Wireshark (tshark +
                     sharkd), Node.js + npm          via emerge
    into tools/      theHarvester, SpiderFoot, VoidAccess, holehe,
                     Eyes, Phunter, Mr.Holmes, Osintgram, Amass,
                     recon-ng, God's Eye View (Node.js),
                     Netryx Astra V2                  via git + pip

  Notes
    - System packages need root: sudo asks for your password.
    - Live capture needs you in the "pcap" group (Gentoo:
      gpasswd -a $USER pcap, then log in again).
    - Netryx downloads large AI models (several GB) and wants an NVIDIA GPU.
    - Expect 10-40 minutes depending on your connection.
    - Maltego is not packaged here: OMNISIGHT's exports open in Maltego
      from maltego.com/downloads.

EOF
if [ "$AUTO" = 0 ] && [ "$QUIET" = 0 ]; then
    read -r -p "  Press Enter to start, or Ctrl+C to cancel. " _
fi

# ---------------------------------------------------------------------------
echo
echo "  ---- 1/3  System packages ---------------------------------"

# What each tool is called on this system.
declare -A GENTOO=(
    [git]="dev-vcs/git"
    [python3]="dev-lang/python"
    [python3.12]="dev-lang/python:3.12"
    [nmap]="net-analyzer/nmap"
    [tshark]="net-analyzer/wireshark"
    [npm]="net-libs/nodejs"
    [tar]="app-arch/tar"
    [curl]="net-misc/curl"
)
MISSING_CMDS=()
for cmd in git python3 python3.12 nmap tshark npm tar curl; do
    if have "$cmd"; then
        echo "  [OK] $cmd already installed"
    elif [ "$cmd" = python3.12 ] && { have python3.11 || have python3.10; }; then
        echo "  [OK] python3.11/3.10 found (works for the tools too)"
    else
        MISSING_CMDS+=("$cmd")
    fi
done
if have tshark && ! have sharkd; then
    echo "  [..] sharkd is missing: rebuild Wireshark with USE=\"sharkd\" for the console viewer"
fi

if [ "${#MISSING_CMDS[@]}" -gt 0 ]; then
    if have emerge; then
        ATOMS=()
        for cmd in "${MISSING_CMDS[@]}"; do ATOMS+=("${GENTOO[$cmd]}"); done
        # Wireshark: tshark plus sharkd (the console viewer); Node.js with npm
        PKGUSE=""
        case " ${ATOMS[*]} " in *" net-analyzer/wireshark "*) PKGUSE="$PKGUSE net-analyzer/wireshark sharkd" ;; esac
        case " ${ATOMS[*]} " in *" net-libs/nodejs "*) PKGUSE="$PKGUSE net-libs/nodejs npm" ;; esac
        case " ${ATOMS[*]} " in *" dev-lang/python:3.12 "*) PKGUSE="$PKGUSE dev-lang/python:3.12 tk ensurepip" ;; esac
        SUDO=""
        [ "$(id -u)" -ne 0 ] && SUDO="sudo"
        CAN=1
        if [ -n "$SUDO" ]; then
            if ! have sudo; then CAN=0
            elif [ "$QUIET" = 1 ] && ! sudo -n true 2>/dev/null; then CAN=0
            fi
        fi
        if [ "$CAN" = 1 ]; then
            step "emerge ${ATOMS[*]}"
            if [ -n "$PKGUSE" ]; then
                echo "       (USE flags: $PKGUSE - add them to /etc/portage/package.use if emerge asks)"
            fi
            if $SUDO emerge --noreplace --verbose "${ATOMS[@]}"; then
                for cmd in "${MISSING_CMDS[@]}"; do ok "$cmd"; done
            else
                fail "system packages" "run: sudo emerge --ask ${ATOMS[*]}"
            fi
        else
            for cmd in "${MISSING_CMDS[@]}"; do
                echo "  [!!] $cmd needs root - run: sudo emerge --ask ${GENTOO[$cmd]}"
                FAILS="$FAILS $cmd,"
            done
        fi
    else
        for cmd in "${MISSING_CMDS[@]}"; do
            if [ "$cmd" = python3.12 ]; then
                echo "  [!!] python3.12 is missing: SpiderFoot, VoidAccess and Netryx need Python 3.10-3.12"
                echo "       Debian/Ubuntu: sudo apt install python3.12 python3.12-venv python3-tk"
                echo "                      (older Ubuntu: add the deadsnakes PPA first)"
                echo "       Fedora:        sudo dnf install python3.12 python3.12-tkinter"
                echo "       Arch:          yay -S python312   (AUR)"
                FAILS="$FAILS $cmd,"
                continue
            fi
            echo "  [!!] $cmd is missing - install it with your package manager"
            FAILS="$FAILS $cmd,"
        done
    fi
fi
hash -r

if ! have git || ! have python3; then
    echo "  [!!] git and Python 3 are needed for the rest - install them, then run install.sh again."
    echo "  [DONE] ok=$OKS fail=$FAILS"
    exit 1
fi

# The newest Python at or above a version (python3.14, python3.13 …), else python3.
pick_python() {   # $1 = minimum minor version (3.X)
    local min="$1" v
    for v in 20 19 18 17 16 15 14 13 12 11; do
        [ "$v" -lt "$min" ] && break
        if have "python3.$v"; then echo "python3.$v"; return 0; fi
    done
    echo python3
}
# Most tools pin libraries (lxml, spaCy, torch) that only ship for Python 3.10-3.12, so the
# default venv Python is the oldest supported one present, not the newest.
pick_compat_python() {
    local v
    for v in 12 11 10 13; do
        if have "python3.$v"; then echo "python3.$v"; return 0; fi
    done
    pick_python 12
}
PY="$(pick_compat_python)"
HPY="$(pick_python 14)"
[ "$HPY" = python3 ] && HPY="$PY"

# mkvenv <folder> [python]
mkvenv() {
    local dir="$TOOLS/$1" py="${2:-$PY}"
    if [ -x "$dir/bin/python" ]; then
        # made with another Python (say 3.14 before 3.12 was installed): build it again
        local want have_v
        want="$("$py" -c 'import sys; print(sys.version_info[:2])' 2>/dev/null)"
        have_v="$("$dir/bin/python" -c 'import sys; print(sys.version_info[:2])' 2>/dev/null)"
        [ -n "$want" ] && [ "$want" = "$have_v" ] && return 0
        echo "       rebuilding $1 for $py"
        rm -rf -- "$dir"
    fi
    "$py" -m venv "$dir" || { echo "  [!!] $py could not make a venv (Gentoo: dev-lang/python needs USE=ensurepip)"; return 1; }
    "$dir/bin/python" -m pip install -q --upgrade pip
}
# clone <url> <folder>
clone() {
    if [ -d "$TOOLS/$2/.git" ]; then
        git -C "$TOOLS/$2" pull --ff-only
    else
        git clone --depth 1 "$1" "$TOOLS/$2"
    fi
}
pip_in() { local v="$1"; shift; "$TOOLS/$v/bin/python" -m pip install "$@"; }

# ---------------------------------------------------------------------------
echo
echo "  ---- 2/3  OSINT tools (tools/) ----------------------------"

step "theHarvester  ($HPY)"
if mkvenv venv-harvester "$HPY" && pip_in venv-harvester --upgrade "git+https://github.com/laramies/theHarvester.git"; then
    ok theHarvester
else fail theHarvester "it wants a recent Python (3.14 or newer works best)"; fi

step "SpiderFoot"
if clone https://github.com/smicallef/spiderfoot.git spiderfoot && mkvenv venv-spiderfoot &&
    pip_in venv-spiderfoot -r "$TOOLS/spiderfoot/requirements.txt"; then
    ok SpiderFoot
else fail SpiderFoot; fi

step "VoidAccess"
if mkvenv venv-voidaccess && pip_in venv-voidaccess --upgrade "git+https://github.com/katrielmoses/voidaccess.git"; then
    ok VoidAccess
else fail VoidAccess; fi

step "holehe"
if mkvenv venv-holehe && pip_in venv-holehe --upgrade holehe; then ok holehe; else fail holehe; fi

# pyclone <label> <url> <folder> <venv>
pyclone() {
    step "$1"
    if clone "$2" "$3" && mkvenv "$4" && pip_in "$4" -r "$TOOLS/$3/requirements.txt"; then ok "$1"; else fail "$1"; fi
}
pyclone Eyes https://github.com/N0rz3/Eyes.git eyes venv-eyes
pyclone Phunter https://github.com/N0rz3/Phunter.git phunter venv-phunter

step "Mr.Holmes"
mrholmes_ok=0
if clone https://github.com/Lucksi/Mr.Holmes.git mrholmes && mkvenv venv-mrholmes; then
    if pip_in venv-mrholmes -r "$TOOLS/mrholmes/requirements.txt"; then
        mrholmes_ok=1
    else
        step "retrying Mr.Holmes with current library versions"
        pip_in venv-mrholmes PyQRCode phonenumbers requests pdfkit beautifulsoup4 stem && mrholmes_ok=1
    fi
fi
if [ "$mrholmes_ok" = 1 ]; then
    # the settings Mr.Holmes's own auto-install mode writes
    MH="$TOOLS/mrholmes"
    if [ ! -f "$MH/Configuration/Configuration.ini" ]; then
        mkdir -p "$MH/Configuration"
        cat > "$MH/Configuration/Configuration.ini" <<'EOF'
;THIS FILE HAS BEEN GENERATED FOR MR.HOLMES BY THE OMNISIGHT INSTALLER
;CHANGE THESE VALUES TO UPDATE YOUR SETTINGS, BUT DO NOT CHANGE THE PARAMETER NAMES

[Smtp]
status= Disabled
email= none
password= none
destination= none
server= none
port= none

[Settings]
password= Holmes
api_key= None
proxy_list= Proxies/Proxy_list.txt
useragent_list= Useragents/Useragent.txt
show_logs= False
database= False
language= english
date_format= eu
EOF
        rm -f "$MH/Configuration/UNTILED.txt"
    fi
    mkdir -p "$MH/GUI/Credentials" "$MH/GUI/Language" "$MH/GUI/Theme" "$MH/Display"
    [ -f "$MH/GUI/Credentials/Login.json" ] || echo '{"Database": {"Status": "Deactive"}}' > "$MH/GUI/Credentials/Login.json"
    [ -f "$MH/GUI/Credentials/Users.json" ] || echo '{"Users": [{"Username": "None", "Password": "None"}]}' > "$MH/GUI/Credentials/Users.json"
    [ -f "$MH/GUI/Language/Language.json" ] || echo '{"Language": {"Preference": "English"}}' > "$MH/GUI/Language/Language.json"
    [ -f "$MH/Display/Display.txt" ] || echo 'Desktop' > "$MH/Display/Display.txt"
    [ -f "$MH/GUI/Theme/Mode.json" ] || echo '{"Color": {"Background": "Light"}}' > "$MH/GUI/Theme/Mode.json"
    ok Mr.Holmes
else fail Mr.Holmes; fi

pyclone Osintgram https://github.com/Datalux/Osintgram.git osintgram venv-osintgram

step "OWASP Amass  (latest release, checksum verified)"
case "$(uname -m)" in
    x86_64|amd64) AARCH=amd64 ;;
    aarch64|arm64) AARCH=arm64 ;;
    *) AARCH="" ;;
esac
if [ -x "$TOOLS/amass/amass_linux_$AARCH/amass" ]; then
    echo "  [OK] Amass already installed"
    OKS="$OKS Amass,"
elif [ -z "$AARCH" ]; then
    fail Amass "no release for $(uname -m); try: go install github.com/owasp-amass/amass/v5/...@master"
else
    mkdir -p "$TOOLS/amass"
    if python3 - "$TOOLS/amass" "$AARCH" <<'EOF'
import hashlib, json, sys, tarfile, urllib.request, os
d, arch = sys.argv[1], sys.argv[2]
want = f"amass_linux_{arch}.tar.gz"
rel = json.load(urllib.request.urlopen("https://api.github.com/repos/owasp-amass/amass/releases/latest", timeout=60))
assets = {a["name"]: a["browser_download_url"] for a in rel["assets"]}
if want not in assets or "amass_checksums.txt" not in assets:
    sys.exit(f"   {want} is not in release {rel['tag_name']}")
data = urllib.request.urlopen(assets[want], timeout=300).read()
sums = urllib.request.urlopen(assets["amass_checksums.txt"], timeout=60).read().decode()
line = next((l for l in sums.splitlines() if l.strip().endswith(want)), "")
if not line or hashlib.sha256(data).hexdigest() != line.split()[0].lower():
    sys.exit("   checksum mismatch - discarded")
path = os.path.join(d, "amass.tgz")
open(path, "wb").write(data)
with tarfile.open(path) as t:
    for m in t.getmembers():   # nothing may land outside tools/amass
        if m.name.startswith("/") or ".." in m.name.split("/") or not (m.isfile() or m.isdir()):
            sys.exit("   unexpected entry in the archive: " + m.name)
    t.extractall(d)
os.remove(path)
print("   Amass " + rel["tag_name"])
EOF
    then
        chmod +x "$TOOLS/amass/amass_linux_$AARCH/amass" 2>/dev/null
        ok Amass
    else fail Amass; fi
fi

step "recon-ng"
if [ -d "$TOOLS/reconng/.git" ]; then   # a copy patched by the Windows build: undo before updating
    git -C "$TOOLS/reconng" checkout -- recon/core/base.py 2>/dev/null
fi
if clone https://github.com/lanmaster53/recon-ng.git reconng && mkvenv venv-reconng &&
    pip_in venv-reconng -r "$TOOLS/reconng/REQUIREMENTS"; then
    ok recon-ng
else fail recon-ng; fi

step "God's Eye View  (Node.js)"
if ! have npm; then
    fail "God's Eye View" "needs Node.js with npm (Gentoo: emerge --ask net-libs/nodejs with USE=npm)"
elif clone https://github.com/bilawalsidhu/gods-eye-view.git godseye && (cd "$TOOLS/godseye" && npm ci --no-audit --no-fund); then
    ok "God's Eye View"
else fail "God's Eye View"; fi

# ---------------------------------------------------------------------------
echo
echo "  ---- 3/3  Netryx Astra V2 ---------------------------------"
step "Netryx Astra V2"
if clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool.git netryx; then
    if [ -f "$TOOLS/netryx/setup.sh" ]; then
        if (cd "$TOOLS/netryx" && bash ./setup.sh < /dev/null); then ok Netryx; else fail Netryx "see tools/netryx"; fi
    elif [ -f "$TOOLS/netryx/requirements.txt" ]; then
        if mkvenv netryx/venv && "$TOOLS/netryx/venv/bin/python" -m pip install -r "$TOOLS/netryx/requirements.txt"; then
            ok Netryx
        else fail Netryx; fi
    else
        fail Netryx "it has no Linux setup; see its README"
    fi
else fail Netryx; fi

# ---------------------------------------------------------------------------
cd "$ROOT" || exit 1
echo
echo "  =========================================================="
echo "    Done"
echo "  =========================================================="
[ -n "$OKS" ] && echo "  Installed / up to date:$OKS"
if [ -n "$FAILS" ]; then
    echo "  Problems with:$FAILS"
    echo "  Scroll up for the error, fix it, and run install.sh again."
else
    echo "  Everything installed."
fi
echo
echo "  In OMNISIGHT, press I to check what it detected."
echo
echo "  [DONE] ok=$OKS fail=$FAILS"
exit 0
