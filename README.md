# ReconX

<img src="linux/reconx.png" width="96" align="right" alt="ReconX logo">

A beginner-friendly OSINT desktop app for Windows and Linux. It is one native C++ program
(`reconx.exe` on Windows, `reconx` on Linux, no Python needed) with a dark, minimal
desktop window, and it still includes the full console app it grew out of (formerly OMNISIGHT).

Type anything (a username, email, phone, domain, IP, URL, crypto wallet, Discord ID,
Minecraft name or server, file or full name) and the **search-everything bot** will:

1. work out what it is,
2. run every matching module,
3. mine the results for new identifiers (emails, usernames, domains, IPs) and investigate those too,
4. hand you one merged profile plus a link graph.

## Run

Open **ReconX** from the Start menu or your desktop's app menu, or start `reconx` / `reconx.exe`.
The first run adds the menu entry and icon.

```
reconx                  the desktop app (default)
reconx --cli            the console app (intro animation, then the menus)
reconx --cli --no-intro
reconx --json <module> <target>   one search, the result as JSON on stdout
```

On Linux the window needs a graphical session. From a plain TTY or over SSH, `reconx` starts the
console instead. Set `RECONX_CLI=1` to always get the console.

### The desktop app

- **Home**: one search box that recognises what you typed, plus quick-launch tiles, a rotating
  globe and the latest additions.
- **Discover**: every module, grouped by category, each with examples to try.
- **Discord ID**: a user ID gives the creation date (decoded from the snowflake), avatar, banner,
  badges, Nitro and accent colour. An invite link gives the server's name, icon, banner, member
  and online counts, features and inviter. Full user profiles need a Discord bot token
  (Settings → API keys); without one you get everything the ID itself reveals.
- **Minecraft**: a Java profile with a 3D skin preview you can tilt, head, cape, UUID and short
  UUID, names used and username history, plus NameMC/LABY links and a skin download.
- **Minecraft server**: the MOTD with its colours, logo, IP and port (SRV records followed),
  version and software, players online with a sample, plugins and mods, the detected anticheat,
  and where the server is hosted.
- **Breaches**: which known data breaches an email address or website appears in, each with its
  date, size, exposed data types and description, and a browsable catalogue of every known
  breach. It also checks a password against Pwned Passwords; only the first 5 characters of its
  SHA-1 hash are sent. ReconX shows *which* breaches, never leaked records.
- **Cases**: investigations with a status (open, in progress, closed, archived), priority,
  category and description. Add any result as evidence, write notes, and filter or search them.
- **Link graph**: every finding of the session as a Maltego-style graph, with HTML report and
  Maltego export.
- **Tools & consoles**: open the live map, satellite view, case board, packet capture or the full
  console, see which external tools are installed, and install all of them with one button.
- **Settings**: speed, the bot, proxy and IP masking, API keys, reports and updates.

Searching the same thing again within a few minutes (60 s for Minecraft servers) answers
instantly from memory. The **Refresh** button runs it fresh. Live data (ships, aircraft, scans,
captures, local files) and password checks are never cached.

### The console app

Typing `q` at any prompt returns to the main menu. Ctrl+C stops a running search. Type `/help` for all commands.
Settings → **L** removes the Start menu and desktop icons, or puts them back.

## Modules

| Key | Module | What it does |
|---|---|---|
| 1 | Username | Sherlock (478 sites) + Maigret (8,500+ more sites) + Consensus (9,400+ checks), combined into one search with duplicates removed, and every hit re-checked with a random control name to drop false positives. Each site is judged by its own project's detection rules. The fast scope runs about 3,000 checks, including Maigret's 500 most popular sites; the full scope runs all of them. Opens with a profile card: the account picture beside the username, real name, location and the notable sites the account was found on. On a terminal that supports sixel (Windows Terminal 1.22+, WezTerm, mintty, foot) the real photograph is drawn, five rows tall; elsewhere it falls back to half-block characters. The full-size original is always written to `reports\avatar_<name>.jpg` and embedded in the HTML report. Candidates from every site found are scored, so a real photograph beats a site's default letter tile. When no site publishes one, a marker generated from the name is shown instead, and labelled as such |
| 2 | Email | MX/SPF/DMARC, provider, Gravatar, account-registration checks, hashes |
| 3 | Phone | Country and carrier info, messenger pivots |
| 4 | Domain | WHOIS/RDAP, DNS, certificates, subdomains |
| 5 | IP | Geo, ASN, reverse DNS, abuse contacts |
| 6 | Website | Redirects, tech stack, trackers, security headers, emails |
| 7 | Image / File | EXIF and GPS, hashes |
| 8 | Crypto | BTC/ETH balance and activity |
| 9 | Dorks | Google, GitHub and Shodan dork builder |
| P | **hitta.se** | Swedish public directory. A name (optionally `Name, Town`) → street address with apartment number, postal town, municipality, county, phone numbers, age and date of birth, employer, registered vehicle and coordinates, with clickable Google Earth, Google Maps and Street View links to where they live. Also who else is registered at the address, what the home is (type, size, rooms, year built) with Hemnet and Real AI value estimates plus area medians, and their previous addresses. Sweden only |
| J | **Have I Been Pwned** | An email address → every breach it appears in (date, size, what was exposed, description) and pastes, with a summary of all exposed data types. Needs your own API key from [haveibeenpwned.com/API/Key](https://haveibeenpwned.com/API/Key), pasted in Settings → H. Free without a key: a domain → breaches of that site, `latest` → the newest breach added, and `p` → check a password against Pwned Passwords (typing hidden; only the first 5 characters of its SHA-1 hash are sent) |
| K | **holehe** | An email address → which of 120+ sites have an account registered on it, with the masked recovery email or phone number some sites reveal. Runs [holehe](https://github.com/megadose/holehe) |
| O | **Eyes** | An email address → accounts and profile details on Bitmoji, Duolingo, GitHub, Gravatar, Imgur, Mail.ru, Pastebin, Proton, Instagram and X. Runs [Eyes](https://github.com/N0rz3/Eyes) (archived by its author) |
| T | **Phunter** | A phone number (with country code) → validity, operator, location, reputation and spam reports; or a `.txt` of numbers. Then optionally the Amazon link check, or the Pages Blanches owner lookup for French numbers, in their own window. Runs [Phunter](https://github.com/N0rz3/Phunter) |
| Z | **GhostTrack** | The trackers from [GhostTrack](https://github.com/HunxByts/GhostTrack), built in: an IP → full ipwho.is details (location, network, time zone) with Google Earth and Maps links; `me` → your own public IP; a phone number → the phone module; a username → the username search |
| A | **theHarvester** | Hosts, IPs and emails from 7 passive sources (CertSpotter, HackerTarget, RapidDNS, urlscan, Wayback, crt.sh, site crawl). Also runs and merges theHarvester itself if it is installed |
| D | **SpiderFoot** | Runs a SpiderFoot CLI scan (`sf.py`) and groups the events by type |
| N | **Nmap** | Asks you to confirm authorisation, then runs Nmap profiles and parses the XML. Without Nmap, uses a built-in TCP connect scan with banner grabbing |
| W | **Wireshark** | Analyses `.pcap`/`.pcapng` files: protocols, talkers, conversations, DNS, TLS SNI, HTTP, cleartext credentials. With tshark installed it also does live capture and full dissection |
| X | **Shodan** | Ports, hostnames, CPEs and CVEs via the free InternetDB. Add your API key in Settings → K for full host and domain data |
| Y | **Censys** | Host lookups from the Censys Platform API: open services with software and versions, TLS certificate names, HTTP page titles, ASN and BGP prefix, whois network, location, host names, labels, and CVEs or threats when Censys reports them. Give an IP, a domain (its first three addresses are looked up) or a certificate SHA-256. Needs a free personal access token from [accounts.censys.io](https://accounts.censys.io/settings/personal-access-tokens), pasted in Settings → Y. Each lookup spends one credit from the account's monthly allowance; search-everything runs only use Censys when a token is set |
| V | **Dark web** | Hudson Rock infostealer exposure, ransomware.live victim posts, AlienVault OTX, Tor exit check. Also runs VoidAccess if installed |
| G | **Geolocate** | EXIF GPS or `lat, lon` → reverse geocode, maps, SunCalc, Sentinel, AI geolocators. Launches Netryx Astra V2 if installed |
| MH | **Mr.Holmes** | Opens [Mr.Holmes](https://github.com/Lucksi/Mr.Holmes) in its own window: usernames, phone numbers, domains and IPs, dorks, people and email searches, with its own reports |
| OG | **Osintgram** | Starts the [Osintgram](https://github.com/Datalux/Osintgram) web app and opens it in your browser: Instagram profile, posts, captions, comments, likes, hashtags, tagged users and tagged places on a map. You enter a HikerAPI key or an Instagram login in its page; use a separate account, not your own |
| AM | **Amass** | [OWASP Amass](https://github.com/owasp-amass/amass) maps a domain's attack surface: subdomains with their addresses from 50+ passive sources, in a 3, 10 or 30 minute run. Passive by default; DNS brute force and active mode (zone transfers, certificate grabs) are opt-in, and active mode asks you to confirm you are authorised. Also shows what changed since the last run and links an interactive D3 graph. Results stay in Amass's own database, so later runs add to them |
| RN | **recon-ng** | Runs [recon-ng](https://github.com/lanmaster53/recon-ng) modules on a domain in its own workspace (HackerTarget, certificate transparency, mail servers and SPF ranges, ThreatMiner, PGP key servers, DNS resolve) and shows the hosts, contacts and other tables it collected. Afterwards, press `c` to keep going in the recon-ng console in that workspace, or `w` for recon-web. With no domain it opens the console |
| GV | **Live map** | A live world map drawn in the console, inspired by God's Eye View: flights (OpenSky worldwide, adsb.lol when zoomed in), military aircraft, satellites (CelesTrak), earthquakes (USGS), natural events (NASA EONET), Baltic ships (Digitraffic AIS) and the day/night line. Drag to pan, scroll to zoom, click any object for its details and clickable links; `/` searches for a place, `g` opens Google Earth. Press `w` (or run `/godseye` and type 3) to start the full 3D [God's Eye View](https://github.com/bilawalsidhu/gods-eye-view) app in your browser |
| SV | **Satellite view** | Real aerial photos of any address inside the console (`/sat <place>`), with street and place names: drag to pan, scroll to zoom, click any spot to see its address. Press Space to walk at street level through Mapillary's street photos: up steps forward, down goes back, left/right turn (360° photos turn smoothly), with a small map showing where you are and which way you face. Walking needs a free Mapillary client token (mapillary.com/dashboard/developers), asked for once and kept in Settings → W. Google Earth links in results (hitta.se, the live map, geolocation) open here; `g` opens real Google Earth at the same spot, `v` Street View. Needs a terminal that can show images (sixel), such as Windows Terminal 1.22 or newer; others get a coarser block version. `reconx.exe --sat "place"` opens it directly |
| M | **Maltego export** | Writes `.mtgx` (File → Open), GraphML and per-entity-type CSVs (Import → Graph from Table) |
| L / F | Tool library | 1,900+ tools from cipher387/osint_stuff_tool_collection, with similar tools combined |
| S | Save report | Self-contained HTML (overview, interactive force-directed link graph, filterable findings) plus JSON |
| AS | **ASN & BGP** | An AS number, IP address or domain → who owns the network, its country and registry, every IPv4 and IPv6 prefix it announces (with the total address space), and its BGP upstreams and downstreams with the biggest ones named. From RIPEstat, no key needed |
| PG | **PGP keys** | An email address, name or key ID → public PGP keys on the Ubuntu keyserver with their user IDs, algorithm, creation and expiry dates and whether they are revoked, plus whether keys.openpgp.org holds a key whose owner confirmed the address. Names and emails found in the keys become pivots. No key needed |
| TY | **Lookalike domains** | A domain → hundreds of typo, swapped-letter, look-alike-character (`rn`→`m`, `l`→`1`), added-word (`-login`, `-secure`) and other-TLD variants, checked in DNS. Shows which are registered, their IP, mail server and name servers, and marks parked ones. Look-alikes that can send email come first, since those are the ones used for phishing |
| HL | **Hash lookup** | An MD5, SHA-1 or SHA-256 hash, or a file (it is hashed locally) → whether it is a known file from published software (NIST NSRL and Linux distributions, via CIRCL hashlookup), with its name, product and package. Links to VirusTotal, MalwareBazaar and Hybrid Analysis for malware verdicts. No key needed |
| CV | **CVE lookup** | A CVE ID → title, description, CVSS score and vector, weakness (CWE), affected products and versions, whether CISA lists it as exploited in the wild (and used by ransomware), and its EPSS chance of being exploited in the next 30 days. Links to NVD, Exploit-DB, GitHub proof-of-concepts and advisories, Shodan and the record's own references. From MITRE, FIRST and CISA, no key needed |
| FV | **Favicon hash** | A domain or URL → its favicon and the Shodan favicon hash (MurmurHash3 of the base64 icon, the `http.favicon.hash` filter) plus its MD5, with one-click searches on Shodan, FOFA, Censys and ZoomEye. Servers with the same icon often run the same site: origin servers hidden behind Cloudflare, staging copies, phishing kits |
| TR | **Tor relays** | An IP, relay fingerprint, nickname or contact text → matching Tor relays with flags (Exit, Guard, Authority…), addresses, exit IPs, country, network, Tor version, contact and operator family. Answers "is this IP a Tor exit node?". From the Tor Project's Onionoo, no key needed |

The bot never port-scans. Nmap only runs when you start it yourself and confirm you are authorised to scan the target.

## Optional external tools

Every module works without these, using ReconX's built-in engines. Install them for the full power of each tool.

**First start:** the first time ReconX starts and recon tools are missing, it starts the full installer hidden in the background right away, while the search databases download (about 40 MB, for a copy downloaded on its own) and the intro plays. Progress shows in the status bar ("Installing tools · 7 done · SpiderFoot"), the full output goes to `data\install.log`, and the install keeps going if you close ReconX. Only Windows' own permission prompts (UAC) for the system apps appear; the Nmap + Npcap installer opens last, because Npcap's licence needs a few clicks (keep Npcap ticked). This happens once; Settings → **I** turns it off, and **I** (Tool status) → `i` runs the installer again in a window to update everything.

**By hand:** double-click `install.bat` (ReconX writes it next to itself the first time it runs the installer). It installs Git, Python 3.12 and 3.14, Nmap with Npcap, Wireshark and Maltego with winget. It puts theHarvester, SpiderFoot, VoidAccess, holehe, Eyes, Phunter, Mr.Holmes, Osintgram, recon-ng and Netryx into a `tools\` folder next to the app, each in its own Python environment, downloads the latest Amass release (checksum verified), and installs Node.js LTS and God's Eye View, and ReconX finds them there automatically. Run it again any time to update. Click Yes on the UAC prompts. When the Nmap installer opens, keep Npcap ticked.

Press **I** in the app to see what it has detected. To install by hand instead:

```
winget install -e --id Insecure.Nmap
winget install -e --id WiresharkFoundation.Wireshark
pip install git+https://github.com/laramies/theHarvester.git
git clone https://github.com/smicallef/spiderfoot   (then: pip install -r requirements.txt)
pip install voidaccess
pip install holehe
git clone https://github.com/N0rz3/Eyes        (then: pip install -r requirements.txt)
git clone https://github.com/N0rz3/Phunter     (then: pip install -r requirements.txt)
git clone https://github.com/Lucksi/Mr.Holmes  (then: pip install -r requirements.txt)
git clone https://github.com/Datalux/Osintgram (then: pip install -r requirements.txt)
git clone https://github.com/lanmaster53/recon-ng   (then: pip install -r REQUIREMENTS)
git clone https://github.com/bilawalsidhu/gods-eye-view   (then: npm ci; needs Node.js)
Amass: unzip amass_windows_amd64.zip from https://github.com/owasp-amass/amass/releases into tools\amass
git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool   (then run setup.bat)
```

If a tool isn't on PATH, set its location in Settings → T.

## Updates

ReconX keeps itself up to date, with no setup: new copies already point at
[mtbsam150817-coder/omnisight](https://github.com/mtbsam150817-coder/omnisight/releases).
Every few hours (at most four times a day) it quietly asks its update source whether a newer
version exists. If there is one, it downloads it, checks the
SHA-256, and puts it in place; the status line then reads **vX.Y.Z ready — restart**, and the
new build runs the next time ReconX is started. A search is never interrupted by this.

Two rules are never relaxed: the download must arrive over **HTTPS**, and its **SHA-256 must
match** the published hash before anything replaces the installed program. A release that
publishes no hash is refused rather than installed. Downgrades are never installed automatically.

Settings → **A** turns automatic updates off; Settings → **B** sets where they come from.
`/upgrade` checks immediately, and `/update` refreshes the app and the lookup databases together.

### Publishing a new version

```
release.bat 2.1.0 "https://example.com/omnisight/" "what changed in this version"
```

That sets the version, builds, hashes the exe, and fills `release\` with `reconx.exe`,
`reconx.exe.sha256` and `update.json`. Then publish it either way:

| Where | What to upload | What users set as their update source |
|---|---|---|
| GitHub | a release tagged `v2.1.0` with `reconx.exe` and `reconx.exe.sha256` attached | `owner/repo` |
| Your own host | all three files to the base URL you passed | `https://example.com/omnisight/update.json` |

Installed copies pick it up on their own from there — nothing else to do.

Always publish a **new** version rather than replacing the files on an existing release.
GitHub caches release assets, so a re-upload to the same tag can keep serving the old binary
for a while; the hash still matches, because the old `.sha256` is served with it, so nothing
breaks — users simply stay on the previous build longer than you expect.

The manifest is small enough to write by hand if you prefer:

```json
{
  "version": "2.1.0",
  "url": "https://example.com/omnisight/reconx.exe",
  "sha256": "9f2c…",
  "notes": "hitta.se household data"
}
```

## Build from source

On Windows you need a C++17 MinGW g++. LLVM-MinGW works: `winget install -e --id MartinStorsjo.LLVM-MinGW.UCRT`. Then run:

```
build.bat
```

The source is in `src/`. It is plain Win32: WinHTTP for HTTPS (with system certificate validation), bcrypt for hashes, Winsock for the port scanner and the app's local server, and nlohmann/json plus stb_image, which are vendored. The app's page is `src/gui_page.hpp`, its server is `src/gui.cpp`, and the icon, manifest and version details are in `src/app.rc`.

## Linux and Gentoo

ReconX also builds as a native Linux program. The Windows parts have POSIX counterparts: libcurl replaces WinHTTP, OpenSSL replaces bcrypt, and the console input layer runs on a raw tty with xterm mouse reporting. All modules, the live map, the board and the desktop window work the same way.

### Gentoo

The repository has an ebuild overlay in `gentoo/` with a live `net-analyzer/reconx-9999` package. See `gentoo/README.md` for how to add it. In short:

```
git clone https://github.com/mtbsam150817-coder/omnisight.git /var/db/repos/omnisight-src
printf '[omnisight]\nlocation = /var/db/repos/omnisight-src/gentoo\n' > /etc/portage/repos.conf/omnisight.conf
echo 'net-analyzer/reconx **' >> /etc/portage/package.accept_keywords/reconx
emerge -av net-analyzer/reconx
```

USE `webp` decodes WebP pictures with libwebp.

### Other distributions

You need a C++17 compiler, GNU make, pkg-config and the libcurl and OpenSSL headers (`net-misc/curl`, `dev-libs/openssl`; on Debian `libcurl4-openssl-dev libssl-dev`). Then:

```
make                     # or: make WEBP=1
sudo make install PREFIX=/usr
```

You can also run `./reconx` straight from the checkout. It then keeps its data in the checkout's `data/` folder, as on Windows.

### Where things live

- **Program data** (cases, config, the tools the installer sets up) goes in `~/.local/share/reconx`. Set `RECONX_HOME` to use another folder (`OMNISIGHT_HOME` still works). On first run it is seeded from `/usr/share/reconx`. An existing `~/.local/share/omnisight` from an older version keeps being used.
- **Desktop-app state** goes in `~/.local/state/reconx` (or the older `omnisight` folder if it exists).
- **The tool installer** is `install.sh`. The first-run offer, **Install all tools** in the app and `i` in the console's tool status screen run it, or you can run `/usr/share/reconx/install.sh` yourself. It installs system packages with `emerge --noreplace` through sudo (on Gentoo; elsewhere it tells you what to install), then sets up the Python tools in their own venvs under `tools/`.

### Differences from Windows

- **Self-update works the same as on Windows** for a copy you own (the release download, or a source checkout): `/upgrade` and the background check fetch `reconx-linux-x86_64` from the latest GitHub release, verify its SHA-256 and swap it in. A copy installed by `emerge` into `/usr/bin` is left to the package manager.
- **Packet capture** needs `net-analyzer/wireshark[sharkd]`, and your user must be in the `pcap` group.
- **The desktop window** opens in Chromium, Chrome, Brave, Edge or Vivaldi as an app window, and falls back to your default browser through `xdg-open`.
- **Clipboard** uses `wl-copy`/`wl-paste`, `xclip` or `xsel`, and falls back to the terminal's OSC 52.
- **File picker** uses `zenity` or `kdialog`.
- **Pictures** in the terminal use sixel where the terminal supports it (foot, WezTerm, xterm -ti vt340, konsole), and half-block characters elsewhere.

## Credits and licences

ReconX is GPL-3.0 (see `LICENSE`). It builds on, bundles data from, or drives:

- [Sherlock](https://github.com/sherlock-project/sherlock): MIT
- [Maigret](https://github.com/soxoj/maigret): MIT (site database in `data/maigret`)
- [Consensus OSINT](https://github.com/OSINT-Experts-Society/Consensus-OSINT): GPL-3.0
- [osint_stuff_tool_collection](https://github.com/cipher387/osint_stuff_tool_collection): tool list
- [theHarvester](https://github.com/laramies/theHarvester): GPL-2.0
- [SpiderFoot](https://github.com/smicallef/spiderfoot): MIT
- [Nmap](https://github.com/nmap/nmap): Nmap Public Source License
- [Wireshark](https://github.com/wireshark/wireshark): GPL-2.0
- [VoidAccess](https://github.com/katrielmoses/voidaccess): MIT
- [Netryx Astra V2](https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool): see its repository
- [holehe](https://github.com/megadose/holehe), [Eyes](https://github.com/N0rz3/Eyes), [Phunter](https://github.com/N0rz3/Phunter), [Mr.Holmes](https://github.com/Lucksi/Mr.Holmes), [Osintgram](https://github.com/Datalux/Osintgram): GPL-3.0
- [OWASP Amass](https://github.com/owasp-amass/amass): Apache-2.0
- [recon-ng](https://github.com/lanmaster53/recon-ng): GPL-3.0. On Windows, ReconX changes two lines of its local copy (marked `ReconX-win`) so marketplace modules install; the installer undoes this before updating
- [God's Eye View](https://github.com/bilawalsidhu/gods-eye-view): MIT; the name is the author's trademark. ReconX launches it as a separate app; the console Live map is ReconX's own
- Live map data: [Natural Earth](https://www.naturalearthdata.com/) (public domain, bundled as `src/worldmap.bin`), OpenSky Network, adsb.lol (ODbL), adsbdb, CelesTrak, USGS, NASA EONET and Fintraffic Digitraffic (CC BY 4.0): public feeds, subject to their own terms
- Street-level photos: [Mapillary](https://www.mapillary.com/) contributors, CC BY-SA 4.0 (your own free token)
- Satellite view imagery: Esri World Imagery and Esri reference layers (Maxar, Earthstar Geographics and the GIS user community), shown with attribution
- [GhostTrack](https://github.com/HunxByts/GhostTrack): its features are re-implemented in ReconX; no code is copied
- [Have I Been Pwned](https://haveibeenpwned.com/): breach data under CC BY 4.0; email searches use your own API key
- Censys Platform API (your own token), ipwho.is, ipify, Shodan InternetDB, Hudson Rock, ransomware.live, AlienVault OTX, BigDataCloud, Photon and crt.sh: public APIs, subject to their own terms
- [Maltego](https://www.maltego.com/): ReconX exports files for it and does not bundle it

The external tools are launched as separate programs and are not shipped with ReconX.

**Use responsibly.** Verify every finding. Only investigate and scan what you are lawfully authorised to.
