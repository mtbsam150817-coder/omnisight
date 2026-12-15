// ReconX — result model, configuration and search modules.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "http.hpp"

// ── configuration (data\config.json) ─────────────────────────────────────────
struct Config {
    bool intro = true;
    int timeout = 10;
    int threads = 16;
    std::string proxy;
    bool mask_ip = false;   // show the public IP in full; Settings → 5 masks it
    int bot_depth = 2;
    int bot_max = 20;
    bool bot_web = false;
    std::string scope = "fast";
    bool nsfw = false;
    int lookup_threads = 128;
    std::string reports;
    // self-update: "owner/repo" for GitHub releases, or an https URL to a manifest
    bool auto_update = true;
    std::string update_url = "mtbsam150817-coder/omnisight";
    // Start menu + desktop shortcuts, made once on first run (so deleting one sticks)
    bool shortcuts = true;
    bool shortcuts_made = false;
    bool arsenal_offered = false;   // first-run offer to install the recon tools, asked once
    bool auto_install = true;       // install the recon tools in the background on first start
    bool arsenal_auto_done = false; // that background install has been started once
    // external tools / keys (all optional)
    std::string shodan_key;
    std::string censys_token;   // Censys Platform personal access token
    std::string mapillary_token;   // Mapillary client token, for walking street-level photos
    std::string hibp_key;       // Have I Been Pwned API key (email searches)
    std::string serpapi_key;    // SerpApi key: Google Lens results for pictures, inside the console
    std::string virustotal_key;     // VirusTotal API key (threat intel)
    std::string abuseipdb_key;      // AbuseIPDB API key (threat intel, IPs)
    std::string windy_key;          // Windy webcams API key (public webcams worldwide on the map)
    std::string wigle_key;          // WiGLE "API name:API token" (Wi-Fi locator)
    std::string opensanctions_key;  // OpenSanctions API key (sanctions & PEP, optional)
    std::string discord_token;      // Discord bot token: full profiles in the Discord ID module (optional)
    std::string nmap_path, tshark_path, harvester_path, spiderfoot_path, voidaccess_path, netryx_path, python_path;
    void load();
    void save() const;
    void apply() const;
};
extern Config CONF;

// ── result model ─────────────────────────────────────────────────────────────
struct Finding {
    std::string section, key, value, url;
    bool hit = false;
    std::string tone;   // ok, warn, bad, accent or empty: how the app colours the value
};

struct Result {
    std::string kind, target, time;
    std::vector<Finding> findings;
    std::vector<std::pair<std::string, std::string>> links;   // numbered, openable
    std::vector<std::pair<std::string, std::string>> places;  // {label, "lat,lon"}: [e] shows them from above
    int hits = 0;
    std::string sec;
    std::string avatar, avatar_from;   // raw image bytes of the profile picture, for the HTML report
    std::vector<std::pair<std::string, std::string>> notes;   // (section, text): printed remarks, kept for the app
    bool mute = false;   // collect rows without printing them (enrichment drafts)
    json data;   // a module's structured payload, for the desktop app's own views (Minecraft, Discord …)

    Result(std::string k, std::string t);
    void section(const std::string& name);
    void kv(const std::string& key, const std::string& value, ui::RGB color = ui::TEXT, const std::string& url = "", bool hit = false);
    void link(const std::string& label, const std::string& url, const std::string& note = "");
    void note(const std::string& text, ui::RGB color = ui::DIM);
    std::vector<std::string> note_tones;   // parallel to notes
    void pivots(const std::vector<std::pair<std::string, std::string>>& items);
    json to_json() const;
};
using ResultPtr = std::shared_ptr<Result>;

namespace mod {

struct Opt {
    std::string scope;         // username scope override
    bool interactive = true;   // false inside the bot: never prompt
};

struct Module {
    std::string key, name, desc;
    std::function<ResultPtr(const std::string&, const Opt&)> fn;
    std::vector<std::string> related;   // library section keywords
};

const std::vector<Module>& all();
const Module* get(const std::string& key);
std::string title_of(const std::string& key);

extern bool BULK;
void banner(const std::string& title, const std::string& target, const std::string& subtitle = "");

// detection helpers
std::string detect(const std::string& s);   // email ip url file crypto phone domain username dorks | ""
bool is_email(const std::string& s);
bool is_ipv4(const std::string& s);
bool is_ip(const std::string& s);
bool is_domain(const std::string& s);
std::string registrable(std::string host);
std::vector<std::string> find_emails(const std::string& text, size_t max = 200);

// core modules (modules.cpp)
ResultPtr web(const std::string&, const Opt&);
ResultPtr username(const std::string&, const Opt&);
ResultPtr email(const std::string&, const Opt&);
ResultPtr phone(const std::string&, const Opt&);
ResultPtr domain(const std::string&, const Opt&);
ResultPtr ip(const std::string&, const Opt&);
ResultPtr url(const std::string&, const Opt&);
ResultPtr image(const std::string&, const Opt&);
ResultPtr crypto(const std::string&, const Opt&);
ResultPtr dorks(const std::string&, const Opt&);
ResultPtr hitta(const std::string&, const Opt&);   // hitta.se: Swedish public person directory

// v3.2 modules (extra.cpp)
ResultPtr wayback(const std::string&, const Opt&);      // Wayback Machine history, archived files
ResultPtr company(const std::string&, const Opt&);      // GLEIF + Wikidata company profile
ResultPtr sanctions(const std::string&, const Opt&);    // OFAC + UN lists, Wikidata public office
ResultPtr mailheader(const std::string&, const Opt&);   // e-mail header analysis (file or clipboard)
ResultPtr docmeta(const std::string&, const Opt&);      // PDF / Office / ODF metadata
ResultPtr threat(const std::string&, const Opt&);       // OTX, urlscan, AbuseIPDB, VirusTotal
ResultPtr activity(const std::string&, const Opt&);     // Reddit, GitHub, Bluesky activity + time zone
ResultPtr aircraft(const std::string&, const Opt&);     // adsbdb + adsb.lol
ResultPtr ship(const std::string&, const Opt&);         // MMSI / IMO, Digitraffic AIS
ResultPtr plate(const std::string&, const Opt&);        // Swedish number plates
ResultPtr multi(const std::string&, const Opt&);        // MultiSearch: every module that fits, one report
ResultPtr vin(const std::string&, const Opt&);          // VIN decoder (NHTSA vPIC)
ResultPtr name(const std::string&, const Opt&);
ResultPtr trace(const std::string&, const Opt&);        // identity trace: recursive lookups with confidence         // full name → Wikidata, GitHub, ORCID, handles
ResultPtr wigle(const std::string&, const Opt&);        // WiGLE Wi-Fi locator
ResultPtr asn(const std::string&, const Opt&);          // ASN & BGP (RIPEstat)
ResultPtr pgp(const std::string&, const Opt&);          // PGP keyservers
ResultPtr typo(const std::string&, const Opt&);         // lookalike domains
ResultPtr hashlookup(const std::string&, const Opt&);   // file hash lookup (CIRCL)
ResultPtr cve(const std::string&, const Opt&);          // CVE record, EPSS, CISA KEV
ResultPtr favicon(const std::string&, const Opt&);      // favicon hash for Shodan/FOFA/Censys
ResultPtr tor(const std::string&, const Opt&);          // Tor relays (Onionoo)
bool doc_fields(ResultPtr& res, const std::string& data);   // document metadata into res; false when not a document

// recon arsenal (tools.cpp)
ResultPtr harvester(const std::string&, const Opt&);
ResultPtr spiderfoot(const std::string&, const Opt&);
ResultPtr nmap(const std::string&, const Opt&);
ResultPtr wireshark(const std::string&, const Opt&);
ResultPtr shodan(const std::string&, const Opt&);
ResultPtr censys(const std::string&, const Opt&);
ResultPtr hibp(const std::string&, const Opt&);         // Have I Been Pwned: breaches, pastes, passwords
ResultPtr holehe(const std::string&, const Opt&);       // megadose/holehe
ResultPtr eyes(const std::string&, const Opt&);         // N0rz3/Eyes
ResultPtr phunter(const std::string&, const Opt&);      // N0rz3/Phunter
ResultPtr ghosttrack(const std::string&, const Opt&);   // GhostTrack features, built in
ResultPtr holmes(const std::string&, const Opt&);       // Lucksi/Mr.Holmes, own window
ResultPtr osintgram(const std::string&, const Opt&);    // Datalux/Osintgram, own window + browser
bool holehe_installed();
ResultPtr amass(const std::string&, const Opt&);       // OWASP Amass
ResultPtr reconng(const std::string&, const Opt&);     // lanmaster53/recon-ng
ResultPtr godseye(const std::string&, const Opt&);     // God's Eye View launcher + live map
ResultPtr livemap(const std::string&, const Opt&);     // live world map in the console (livemap.cpp)
ResultPtr satview(const std::string&, const Opt&);     // real satellite imagery in the console (satview.cpp)
bool satview_run(double lat, double lon, const std::string& label, int zoom, bool own_screen);
bool wire_view(const std::string& tshark, const std::string& file, const std::string& iface, const std::string& iface_label);   // Wireshark in the console (wireview.cpp)
std::string tshark_path();    // tshark.exe, if Wireshark is installed
std::string capture_path();   // a fresh .pcapng path for a live capture
int show_picture(const std::string& bytes, int max_cols, int max_rows);   // a real picture in the console (sixel); rows used
bool sixel_cells(int& cw, int& ch);                                        // sixel works here; cell size in pixels
std::string sixel_rgb(std::vector<unsigned char>&& rgb, int w, int h, int colors, int vscale, const std::vector<std::array<int, 3>>& keep);
ResultPtr darkweb(const std::string&, const Opt&);
ResultPtr geolocate(const std::string&, const Opt&);
bool place_lookup(const std::string& q, double& la, double& lo, std::string& label);   // OpenStreetMap search

// EXIF reader shared by image + geolocate. GPS stored as "lat, lon" under key "GPS".
std::vector<std::pair<std::string, std::string>> exif(const std::string& data);

// External tool discovery (tools.cpp)
struct ToolInfo {
    std::string name, path, install, homepage;
};
std::vector<ToolInfo> tool_status();
}  // namespace mod
