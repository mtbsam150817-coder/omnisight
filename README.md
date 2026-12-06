# OMNISIGHT v2

An all-in-one OSINT console for Windows, opened like any other app. It is a native C++ program (a single `omnisight.exe`, no Python needed) and writes interactive HTML reports.

Type anything (a username, email, phone, domain, IP, URL, crypto wallet, file or full name) and the **search-everything bot** will:

1. work out what it is,
2. run every matching module,
3. mine the results for new identifiers (emails, usernames, domains, IPs) and investigate those too,
4. hand you one merged profile plus a link graph.

## Run

Double-click `omnisight.exe`. The first time, it also puts an **OMNISIGHT** icon in the Start menu
(so you can find it with Windows search) and on the desktop; after that, open it from either one
like any other app. It opens the OMNISIGHT console in Windows Terminal (or the classic console
when Windows Terminal is not installed).

```
omnisight.exe              (intro animation, then the console)
omnisight.exe --no-intro
omnisight.exe --window     (optional: the same engine in a clickable window instead)
```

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
| P | **hitta.se** | Swedish public directory. A name (optionally `Name, Town`) → street address with apartment number, postal town, municipality, county, phone numbers, age and date of birth, employer, registered vehicle and coordinates. Also who else is registered at the address, what the home is (type, size, rooms, year built) with Hemnet and Real AI value estimates plus area medians, and their previous addresses. Sweden only |
| A | **theHarvester** | Hosts, IPs and emails from 7 passive sources (CertSpotter, HackerTarget, RapidDNS, urlscan, Wayback, crt.sh, site crawl). Also runs and merges theHarvester itself if it is installed |
| D | **SpiderFoot** | Runs a SpiderFoot CLI scan (`sf.py`) and groups the events by type |
| N | **Nmap** | Asks you to confirm authorisation, then runs Nmap profiles and parses the XML. Without Nmap, uses a built-in TCP connect scan with banner grabbing |
| W | **Wireshark** | Analyses `.pcap`/`.pcapng` files: protocols, talkers, conversations, DNS, TLS SNI, HTTP, cleartext credentials. With tshark installed it also does live capture and full dissection |
| X | **Shodan** | Ports, hostnames, CPEs and CVEs via the free InternetDB. Add your API key in Settings → K for full host and domain data |
| Y | **Censys** | Host lookups from the Censys Platform API: open services with software and versions, TLS certificate names, HTTP page titles, ASN and BGP prefix, whois network, location, host names, labels, and CVEs or threats when Censys reports them. Give an IP, a domain (its first three addresses are looked up) or a certificate SHA-256. Needs a free personal access token from [accounts.censys.io](https://accounts.censys.io/settings/personal-access-tokens), pasted in Settings → Y. Each lookup spends one credit from the account's monthly allowance; search-everything runs only use Censys when a token is set |
| V | **Dark web** | Hudson Rock infostealer exposure, ransomware.live victim posts, AlienVault OTX, Tor exit check. Also runs VoidAccess if installed |
| G | **Geolocate** | EXIF GPS or `lat, lon` → reverse geocode, maps, SunCalc, Sentinel, AI geolocators. Launches Netryx Astra V2 if installed |
| M | **Maltego export** | Writes `.mtgx` (File → Open), GraphML and per-entity-type CSVs (Import → Graph from Table) |
| L / F | Tool library | 1,900+ tools from cipher387/osint_stuff_tool_collection, with similar tools combined |
| S | Save report | Self-contained HTML (overview, interactive force-directed link graph, filterable findings) plus JSON |

The bot never port-scans. Nmap only runs when you start it yourself and confirm you are authorised to scan the target.

## Optional external tools

Every module works without these, using OMNISIGHT's built-in engines. Install them for the full power of each tool.

**First start:** a copy downloaded on its own from GitHub (just `omnisight.exe`) downloads the search databases it needs (about 40 MB) the first time it runs. Then it lists the recon tools that are missing and asks whether to install them all. Answer yes, and the installer runs in its own window while you keep using OMNISIGHT. It only asks once; after that, press **I** (Tool status) and type `i` to install or update everything.

**By hand:** double-click `install.bat` (OMNISIGHT writes it next to itself the first time it runs the installer). It installs Git, Python 3.12 and 3.14, Nmap with Npcap, Wireshark and Maltego with winget. It puts theHarvester, SpiderFoot, VoidAccess and Netryx into a `tools\` folder next to the app, each in its own Python environment, and OMNISIGHT finds them there automatically. Run it again any time to update. Click Yes on the UAC prompts. When the Nmap installer opens, keep Npcap ticked.

Press **I** in the app to see what it has detected. To install by hand instead:

```
winget install -e --id Insecure.Nmap
winget install -e --id WiresharkFoundation.Wireshark
pip install git+https://github.com/laramies/theHarvester.git
git clone https://github.com/smicallef/spiderfoot   (then: pip install -r requirements.txt)
pip install voidaccess
git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool   (then run setup.bat)
```

If a tool isn't on PATH, set its location in Settings → T.

## Updates

OMNISIGHT keeps itself up to date, with no setup: new copies already point at
[mtbsam150817-coder/omnisight](https://github.com/mtbsam150817-coder/omnisight/releases).
Every few hours (at most four times a day) it quietly asks its update source whether a newer
version exists. If there is one, it downloads it, checks the
SHA-256, and puts it in place; the status line then reads **vX.Y.Z ready — restart**, and the
new build runs the next time OMNISIGHT is started. A search is never interrupted by this.

Two rules are never relaxed: the download must arrive over **HTTPS**, and its **SHA-256 must
match** the published hash before anything replaces the installed program. A release that
publishes no hash is refused rather than installed. Downgrades are never installed automatically.

Settings → **A** turns automatic updates off; Settings → **B** sets where they come from.
`/upgrade` checks immediately, and `/update` refreshes the app and the lookup databases together.

### Publishing a new version

```
release.bat 2.1.0 "https://example.com/omnisight/" "what changed in this version"
```

That sets the version, builds, hashes the exe, and fills `release\` with `omnisight.exe`,
`omnisight.exe.sha256` and `update.json`. Then publish it either way:

| Where | What to upload | What users set as their update source |
|---|---|---|
| GitHub | a release tagged `v2.1.0` with `omnisight.exe` and `omnisight.exe.sha256` attached | `owner/repo` |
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
  "url": "https://example.com/omnisight/omnisight.exe",
  "sha256": "9f2c…",
  "notes": "hitta.se household data"
}
```

## Build from source

You need a C++17 MinGW g++. LLVM-MinGW works: `winget install -e --id MartinStorsjo.LLVM-MinGW.UCRT`. Then run:

```
build.bat
```

The source is in `src/`. It is plain Win32: WinHTTP for HTTPS (with system certificate validation), bcrypt for hashes, Winsock for the port scanner and the app's local server, and nlohmann/json plus stb_image, which are vendored. The app's page is `src/gui_page.hpp`, its server is `src/gui.cpp`, and the icon, manifest and version details are in `src/app.rc`.

## Credits and licences

OMNISIGHT is GPL-3.0 (see `LICENSE`). It builds on, bundles data from, or drives:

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
- Censys Platform API (your own token), Shodan InternetDB, Hudson Rock, ransomware.live, AlienVault OTX, BigDataCloud, Photon and crt.sh: public APIs, subject to their own terms
- [Maltego](https://www.maltego.com/): OMNISIGHT exports files for it and does not bundle it

The external tools are launched as separate programs and are not shipped with OMNISIGHT.

**Use responsibly.** Verify every finding. Only investigate and scan what you are lawfully authorised to.
