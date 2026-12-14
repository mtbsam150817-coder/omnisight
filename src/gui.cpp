// ReconX — the desktop app.
//
// reconx.exe opens an app window (Microsoft Edge in app mode: no tabs, no address bar, its
// own taskbar entry) showing a page served by this process on 127.0.0.1. The page drives the
// same search engine the console uses, through a small JSON API.
//
// Only this machine can reach the server (it binds to loopback), and every API call must carry
// a random token that only the page knows, so other local programs and web pages cannot drive
// it. The Host header is checked too, which shuts out DNS-rebinding tricks.
#include "platform.hpp"
#ifndef _WIN32
#include <sys/file.h>
#include <sys/stat.h>
#endif

#ifdef _WIN32
#include <bcrypt.h>
#endif
#ifdef _WIN32
#include <commdlg.h>
#endif
#ifdef _WIN32
#include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <set>
#include <cstdio>
#include <map>
#include <set>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bot.hpp"
#include "common.hpp"
#include "gui_font.hpp"
#include "gui_icon.hpp"
#include "gui_page.hpp"
#include "http.hpp"
#include "library.hpp"
#include "lookup.hpp"
#include "modules.hpp"
#include "vault.hpp"
#include "intel.hpp"
#include "report.hpp"
#include "case.hpp"
#include "recon.hpp"
#include "update.hpp"

using namespace ui;

bool start_tool_installer(std::string& err);   // main.cpp

namespace mod { json geo_api(const std::map<std::string, std::string>& q); }

namespace {

// ── small helpers ────────────────────────────────────────────────────────────
#ifdef _WIN32
std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
#endif
double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string random_hex(size_t bytes) {
#ifdef _WIN32
    std::string raw(bytes, '\0');
    BCryptGenRandom(nullptr, (PUCHAR)&raw[0], (ULONG)bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#else
    std::string raw = plat::random_bytes(bytes);
#endif
    static const char* H = "0123456789abcdef";
    std::string out;
    for (unsigned char ch : raw) {
        out += H[ch >> 4];
        out += H[ch & 15];
    }
    return out;
}
std::string local_dir() {   // %LOCALAPPDATA%\ReconX, or ~/.local/state/reconx (older omnisight folders are reused)
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::string base = n && n < MAX_PATH ? narrow(std::wstring(buf, n)) : fsx::app_dir();
    std::string d = fsx::join(base, "ReconX");
    if (!fsx::exists(d) && fsx::exists(fsx::join(base, "ReconX"))) d = fsx::join(base, "ReconX");
#else
    std::string st = plat::env("XDG_STATE_HOME");
    std::string sb = st.empty() || st[0] != '/' ? plat::home() + "/.local/state" : st;
    std::string d = sb + "/reconx";
    if (!fsx::exists(d) && fsx::exists(sb + "/omnisight")) d = sb + "/omnisight";
#endif
    fsx::mkdirs(d);
    return d;
}
#ifdef _WIN32
std::string full_path(const std::string& p) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetFullPathNameW(wide(p).c_str(), MAX_PATH * 2, buf, nullptr);
    return n && n < MAX_PATH * 2 ? narrow(std::wstring(buf, n)) : p;
}
#else
std::string full_path(const std::string& p) {
    char* r = realpath(p.c_str(), nullptr);
    if (!r) return p;
    std::string o = r;
    free(r);
    return o;
}
#endif

// ── session state ────────────────────────────────────────────────────────────
std::string g_token;
int g_port = 0;
std::atomic<double> g_last_ping{0};
std::atomic<bool> g_pinged{false};

std::mutex g_smx;                      // session results
std::vector<ResultPtr> g_results;
std::vector<report::Link> g_links;
library::Library* g_lib = nullptr;
std::mutex g_libmx;

std::mutex g_ipmx;
std::string g_ip = "checking…";

struct Job {
    int id = 0;
    std::string kind, target;
    bool running = false;
    double started = 0, ended = 0;
    std::vector<std::string> log;
    size_t log_base = 0;               // index of log[0] since the job started
    std::string status;
    std::string question, answer;
    bool asking = false, answered = false;
    json results = json::array();
    json bot;                          // entities + merged profile, for a search-everything run
    std::string error;
};
std::mutex g_jmx;
std::condition_variable g_jcv;
Job g_job;
std::atomic<int> g_next_job{1};

void apply_config() {
    CONF.apply();
    bot::CFG.depth = CONF.bot_depth;
    bot::CFG.max_entities = CONF.bot_max;
    bot::CFG.web = CONF.bot_web;
}

json result_json(const Result& r, size_t index) {
    json j = r.to_json();
    j["index"] = index;
    json notes = json::array();
    for (size_t k = 0; k < r.notes.size(); k++)
        notes.push_back({{"section", r.notes[k].first}, {"text", r.notes[k].second}, {"tone", k < r.note_tones.size() ? r.note_tones[k] : ""}});
    j["notes"] = notes;
    j["title"] = mod::title_of(r.kind);
    return j;
}

std::string masked_ip() {
    std::lock_guard<std::mutex> g(g_ipmx);
    auto p = str::split(g_ip, '.');
    if (CONF.mask_ip && p.size() == 4) return p[0] + ".•••.•••." + p[3];
    return g_ip;
}

// ── hooks the engine calls while a search runs ───────────────────────────────
void sink_line(const std::string& line) {
    std::lock_guard<std::mutex> g(g_jmx);
    if (!g_job.running) return;
    std::string t = str::replace_all(line, "\r", "");
    if (str::trim(t).empty() && (g_job.log.empty() || str::trim(g_job.log.back()).empty())) return;
    g_job.log.push_back(t);
    if (g_job.log.size() > 6000) {
        g_job.log.erase(g_job.log.begin(), g_job.log.begin() + 1000);
        g_job.log_base += 1000;
    }
}
void status_line(const std::string& s) {
    std::lock_guard<std::mutex> g(g_jmx);
    if (g_job.running) g_job.status = str::squash(s);
}
// A module asked a question (Nmap authorisation, a profile choice …): show it in the window
// and wait for the person to answer it there. Stop answers "q", which backs out cleanly.
std::string ask_window(const std::string& prompt) {
    std::unique_lock<std::mutex> lk(g_jmx);
    if (!g_job.running) return "";
    g_job.question = prompt;
    g_job.answer.clear();
    g_job.asking = true;
    g_job.answered = false;
    while (!g_job.answered && !CANCEL) g_jcv.wait_for(lk, std::chrono::milliseconds(250));
    g_job.asking = false;
    g_job.question.clear();
    return CANCEL ? std::string("q") : g_job.answer;
}

// ── recent-result cache ──────────────────────────────────────────────────────
// Searching the same thing again within a few minutes (going back, re-opening a result, adding it
// to a case) answers instantly from memory. Only plain online lookups are kept; live data (ships,
// aircraft, scans, captures, files on disk) always runs fresh, and the Refresh button skips this.
struct Cached { double at; ResultPtr r; };
std::mutex g_cmx;
std::map<std::string, Cached> g_cache;
double cache_ttl(const std::string& kind, const std::string& target) {
    static const std::set<std::string> ok = {"username", "email", "phone", "domain", "ip", "url", "crypto", "hitta", "hibp",
                                             "holehe", "harvester", "shodan", "censys", "darkweb", "wayback", "company",
                                             "sanctions", "threat", "activity", "wigle", "breaches", "discord", "minecraft",
                                             "mcserver", "reddit", "web", "subdomains", "phunter", "ghosttrack",
                                             "asn", "pgp", "typo", "cve", "favicon", "tor", "tiktok", "roblox", "steam", "fivem", "platforms", "vin", "multi", "name"};
    if (!ok.count(kind)) return 0;
    if (kind == "breaches" && str::starts(str::lower(target), "password:")) return 0;   // never keep a password around
    return kind == "mcserver" ? 60 : 300;
}
std::string cache_key(const std::string& kind, const std::string& target) { return kind + "\x1f" + str::lower(str::trim(target)); }
ResultPtr cache_get(const std::string& kind, const std::string& target) {
    double ttl = cache_ttl(kind, target);
    if (ttl <= 0) return nullptr;
    std::lock_guard<std::mutex> g(g_cmx);
    auto it = g_cache.find(cache_key(kind, target));
    if (it == g_cache.end() || now_s() - it->second.at > ttl) return nullptr;
    return it->second.r;
}
void cache_put(const std::string& kind, const std::string& target, const ResultPtr& r) {
    if (!r || cache_ttl(kind, target) <= 0) return;
    std::lock_guard<std::mutex> g(g_cmx);
    if (g_cache.size() > 200) g_cache.clear();
    g_cache[cache_key(kind, target)] = {now_s(), r};
}

// ── running a search ─────────────────────────────────────────────────────────
bool start_job(const std::string& kind_in, const std::string& target, std::string& err, int& id, bool fresh = false) {
    std::string kind = kind_in;
    if (kind == "auto" || kind.empty()) kind = "bot";
    if (kind != "bot" && !mod::get(kind)) {
        err = "unknown module " + kind;
        return false;
    }
    if (kind == "bot" && mod::detect(target).empty()) {
        err = "Couldn't recognise that. Pick a module on the left, or check the spelling.";
        return false;
    }
    {
        std::lock_guard<std::mutex> g(g_jmx);
        if (g_job.running) {
            err = "A search is already running. Stop it first.";
            return false;
        }
        g_job = Job{};
        g_job.id = id = g_next_job++;
        g_job.kind = kind;
        g_job.target = kind == "breaches" && str::starts(str::lower(target), "password:") ? "password (hidden)" : target;
        g_job.running = true;
        g_job.started = now_s();
        g_job.status = kind == "bot" ? "Searching everything" : "Searching " + str::lower(mod::title_of(kind));
    }
    if (ResultPtr hit = fresh || kind == "bot" ? nullptr : cache_get(kind, target)) {
        json arr = json::array();
        {
            std::lock_guard<std::mutex> g(g_smx);
            size_t at = g_results.size();
            for (size_t i = 0; i < g_results.size(); i++)
                if (g_results[i] == hit) at = i;
            if (at == g_results.size()) g_results.push_back(hit);
            json rj = result_json(*hit, at);
            rj["cached"] = true;
            arr.push_back(rj);
        }
        std::lock_guard<std::mutex> g(g_jmx);
        g_job.results = arr;
        g_job.log.push_back("Loaded from the last few minutes \xe2\x80\x94 press Refresh for a new search.");
        g_job.running = false;
        g_job.ended = now_s();
        return true;
    }
    CANCEL = false;
    std::thread([kind, target] {
        std::vector<ResultPtr> got;
        std::vector<report::Link> lk;
        json botj;
        std::string error;
        try {
            if (kind == "bot") {
                bot::Investigation inv(target);
                inv.run();
                got = inv.all_results();
                lk = inv.links();
                json ents = json::array();
                size_t at = 0;
                for (auto& e : inv.entities) {
                    json idx = json::array();
                    for (size_t k = 0; k < e->results.size(); k++) idx.push_back(at + k);
                    at += e->results.size();
                    ents.push_back({{"id", e->id}, {"kind", e->kind}, {"value", e->value}, {"via", e->via},
                                    {"depth", e->depth}, {"hits", e->hits}, {"parent", e->parent ? e->parent->id : 0},
                                    {"results", idx}});
                }
                json prof = json::object();
                for (auto& kv : inv.profile()) prof[kv.first] = kv.second;
                botj = {{"entities", ents}, {"profile", prof}};
            } else {
                mod::Opt o;
                o.interactive = true;   // questions are answered in the window
                got.push_back(mod::get(kind)->fn(target, o));
                if (!CANCEL && got.back() && (!got.back()->findings.empty() || !got.back()->data.is_null())) cache_put(kind, target, got.back());
            }
        } catch (Back&) {
            error = "Stopped.";
        } catch (const std::exception& e) {
            error = std::string("Error: ") + e.what();
        }
        json arr = json::array();
        {
            std::lock_guard<std::mutex> g(g_smx);
            for (auto& r : got) {
                if (!r) continue;
                g_results.push_back(r);
                arr.push_back(result_json(*r, g_results.size() - 1));
            }
            g_links.insert(g_links.end(), lk.begin(), lk.end());
        }
        for (auto& r : got) if (r) vault::ingest(*r);   // the ReconX Database keeps everything found
        if (CANCEL && error.empty()) error = "Stopped — showing what was found so far.";
        CANCEL = false;
        std::lock_guard<std::mutex> g(g_jmx);
        g_job.results = arr;
        g_job.bot = botj;
        g_job.error = error;
        g_job.running = false;
        g_job.asking = false;
        g_job.ended = now_s();
    }).detach();
    return true;
}

json job_state(size_t since) {
    std::lock_guard<std::mutex> g(g_jmx);
    json j = {{"id", g_job.id},           {"kind", g_job.kind},     {"target", g_job.target},
              {"running", g_job.running}, {"status", g_job.status}, {"asking", g_job.asking},
              {"question", g_job.question}};
    double end = g_job.running ? now_s() : g_job.ended;
    j["elapsed"] = g_job.started > 0 ? end - g_job.started : 0;
    size_t from = since > g_job.log_base ? since - g_job.log_base : 0;
    json lines = json::array();
    for (size_t i = from; i < g_job.log.size(); i++) lines.push_back(g_job.log[i]);
    j["log"] = lines;
    j["next"] = g_job.log_base + g_job.log.size();
    if (!g_job.running && g_job.id) {
        j["results"] = g_job.results;
        j["bot"] = g_job.bot;
        j["error"] = g_job.error;
    }
    return j;
}

// ── settings ─────────────────────────────────────────────────────────────────
json settings_json() {
    return {{"timeout", CONF.timeout},
            {"threads", CONF.threads},
            {"proxy", CONF.proxy},
            {"mask_ip", CONF.mask_ip},
            {"reports", CONF.reports},
            {"bot_depth", CONF.bot_depth},
            {"bot_max", CONF.bot_max},
            {"bot_web", CONF.bot_web},
            {"scope", CONF.scope},
            {"nsfw", CONF.nsfw},
            {"lookup_threads", CONF.lookup_threads},
            {"shodan_key_set", !CONF.shodan_key.empty()},   // the key itself never leaves the program
            {"censys_token_set", !CONF.censys_token.empty()},
            {"hibp_key_set", !CONF.hibp_key.empty()},
            {"discord_token_set", !CONF.discord_token.empty()},
            {"serpapi_key_set", !CONF.serpapi_key.empty()},
            {"virustotal_key_set", !CONF.virustotal_key.empty()},
            {"abuseipdb_key_set", !CONF.abuseipdb_key.empty()},
            {"wigle_key_set", !CONF.wigle_key.empty()},
            {"windy_key_set", !CONF.windy_key.empty()},
            {"opensanctions_key_set", !CONF.opensanctions_key.empty()},
            {"mapillary_token_set", !CONF.mapillary_token.empty()},
            {"auto_update", CONF.auto_update},
            {"update_url", CONF.update_url},
            {"nmap_path", CONF.nmap_path},
            {"tshark_path", CONF.tshark_path},
            {"harvester_path", CONF.harvester_path},
            {"spiderfoot_path", CONF.spiderfoot_path},
            {"voidaccess_path", CONF.voidaccess_path},
            {"netryx_path", CONF.netryx_path},
            {"python_path", CONF.python_path}};
}

void apply_settings(const json& j) {
    auto I = [&](const char* k, int lo, int hi, int& dst) {
        if (j.contains(k) && j[k].is_number_integer()) dst = std::max(lo, std::min(hi, j[k].get<int>()));
    };
    auto B = [&](const char* k, bool& dst) {
        if (j.contains(k) && j[k].is_boolean()) dst = j[k].get<bool>();
    };
    auto S = [&](const char* k, std::string& dst) {
        if (j.contains(k) && j[k].is_string()) dst = str::trim(j[k].get<std::string>());
    };
    I("timeout", 3, 60, CONF.timeout);
    I("threads", 1, 48, CONF.threads);
    I("bot_depth", 0, 3, CONF.bot_depth);
    I("bot_max", 1, 60, CONF.bot_max);
    I("lookup_threads", 8, 128, CONF.lookup_threads);
    B("mask_ip", CONF.mask_ip);
    B("bot_web", CONF.bot_web);
    B("nsfw", CONF.nsfw);
    B("auto_update", CONF.auto_update);
    S("proxy", CONF.proxy);
    S("update_url", CONF.update_url);
    if (j.contains("scope") && j["scope"].is_string() && (j["scope"] == "fast" || j["scope"] == "full")) CONF.scope = j["scope"];
    if (j.contains("reports") && j["reports"].is_string() && !str::trim(j["reports"].get<std::string>()).empty())
        CONF.reports = str::trim(j["reports"].get<std::string>());
    if (j.contains("shodan_key") && j["shodan_key"].is_string()) CONF.shodan_key = str::trim(j["shodan_key"].get<std::string>());
    if (j.contains("censys_token") && j["censys_token"].is_string()) CONF.censys_token = str::trim(j["censys_token"].get<std::string>());
    if (j.contains("hibp_key") && j["hibp_key"].is_string()) CONF.hibp_key = str::trim(j["hibp_key"].get<std::string>());
    S("discord_token", CONF.discord_token);
    S("serpapi_key", CONF.serpapi_key);
    S("virustotal_key", CONF.virustotal_key);
    S("abuseipdb_key", CONF.abuseipdb_key);
    S("wigle_key", CONF.wigle_key);
    S("windy_key", CONF.windy_key);
    S("opensanctions_key", CONF.opensanctions_key);
    S("mapillary_token", CONF.mapillary_token);
    S("nmap_path", CONF.nmap_path);
    S("tshark_path", CONF.tshark_path);
    S("harvester_path", CONF.harvester_path);
    S("spiderfoot_path", CONF.spiderfoot_path);
    S("voidaccess_path", CONF.voidaccess_path);
    S("netryx_path", CONF.netryx_path);
    S("python_path", CONF.python_path);
    CONF.save();
    apply_config();
}

// ── native file picker ───────────────────────────────────────────────────────
#ifdef _WIN32
std::string pick_file(const std::string& mode) {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = GetForegroundWindow();
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 4;
    if (mode == "pcap")
        o.lpstrFilter = L"Packet captures (*.pcap;*.pcapng;*.cap)\0*.pcap;*.pcapng;*.cap\0All files\0*.*\0";
    else
        o.lpstrFilter = L"Images (*.jpg;*.jpeg;*.png;*.heic;*.tif;*.webp)\0*.jpg;*.jpeg;*.png;*.heic;*.tif;*.tiff;*.webp\0All files\0*.*\0";
    o.lpstrTitle = mode == "pcap" ? L"Choose a capture file" : L"Choose a file";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return "";
    return narrow(file);
}

#else
std::string pick_file(const std::string& mode) { return plat::pick_file(mode == "pcap" ? "Choose a capture file" : "Choose a file"); }

#endif
// ── HTTP ─────────────────────────────────────────────────────────────────────
struct Req {
    std::string method, path, body;
    std::map<std::string, std::string> query, headers;
};

bool read_req(SOCKET s, Req& r) {
    std::string buf;
    char tmp[16384];
    size_t hdr_end = std::string::npos;
    while (hdr_end == std::string::npos) {
        int n = recv(s, tmp, sizeof tmp, 0);
        if (n <= 0) return false;
        buf.append(tmp, n);
        hdr_end = buf.find("\r\n\r\n");
        if (buf.size() > 64 * 1024 && hdr_end == std::string::npos) return false;
    }
    std::string head = buf.substr(0, hdr_end);
    std::vector<std::string> lines = str::split(head, '\n');
    if (lines.empty()) return false;
    std::vector<std::string> first = str::split(str::trim(lines[0]), ' ');
    if (first.size() < 2) return false;
    r.method = first[0];
    std::string target = first[1];
    size_t q = target.find('?');
    r.path = target.substr(0, q);
    if (q != std::string::npos)
        for (auto& kv : str::split(target.substr(q + 1), '&')) {
            size_t e = kv.find('=');
            if (e == std::string::npos) continue;
            r.query[str::urldec(kv.substr(0, e))] = str::urldec(str::replace_all(kv.substr(e + 1), "+", " "));
        }
    for (size_t i = 1; i < lines.size(); i++) {
        size_t c2 = lines[i].find(':');
        if (c2 == std::string::npos) continue;
        r.headers[str::lower(str::trim(lines[i].substr(0, c2)))] = str::trim(lines[i].substr(c2 + 1));
    }
    size_t len = 0;
    if (r.headers.count("content-length")) len = (size_t)std::strtoull(r.headers["content-length"].c_str(), nullptr, 10);
    if (len > 16 * 1024 * 1024) return false;
    r.body = buf.substr(hdr_end + 4);
    while (r.body.size() < len) {
        int n = recv(s, tmp, sizeof tmp, 0);
        if (n <= 0) return false;
        r.body.append(tmp, n);
    }
    r.body.resize(std::min(r.body.size(), len));
    return true;
}

void send_all(SOCKET s, const std::string& data) {
    size_t off = 0;
    while (off < data.size()) {
        int n = send(s, data.data() + off, (int)std::min<size_t>(data.size() - off, 1 << 20), 0);
        if (n <= 0) return;
        off += (size_t)n;
    }
}

void respond(SOCKET s, int code, const std::string& type, const std::string& body, bool page = false) {
    const char* txt = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 403 ? "Forbidden" : code == 404 ? "Not Found"
                    : code == 409 ? "Conflict" : "Error";
    std::string h = "HTTP/1.1 " + std::to_string(code) + " " + txt + "\r\n";
    h += "Content-Type: " + type + "\r\n";
    h += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    h += "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n";
    if (page)
        h += "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
             "img-src 'self' data: https:; font-src 'self'; connect-src 'self'; frame-src https://www.youtube-nocookie.com; "
             "base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n";
    h += "\r\n";
    send_all(s, h + body);
}
void reply(SOCKET s, const json& j, int code = 200) { respond(s, code, "application/json; charset=utf-8", j.dump(-1, ' ', false, json::error_handler_t::replace)); }
void fail(SOCKET s, int code, const std::string& msg) { reply(s, json{{"error", msg}}, code); }

json body_json(const Req& r) {
    json j = json::parse(r.body.empty() ? "{}" : r.body, nullptr, false);
    return j.is_object() ? j : json::object();
}
std::string jstr(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : ""; }

// ── cases ────────────────────────────────────────────────────────────────────
bool slug_ok(const std::string& s) {
    if (s.empty() || s.size() > 80) return false;
    for (char ch : s)
        if (!(isalnum((unsigned char)ch) || ch == '-')) return false;
    return true;
}
const std::vector<std::string> STATUSES = {"open", "in_progress", "closed", "archived"};
const std::vector<std::string> PRIORITIES = {"low", "medium", "high", "critical"};
const std::vector<std::string> CATEGORIES = {"person", "organization", "infrastructure", "account", "incident", "gaming", "other"};
bool one_of(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

json case_info_json(const cases::Info& i) {
    return {{"slug", i.slug},         {"name", i.name},         {"created", i.created},   {"updated", i.updated},
            {"status", i.status},     {"priority", i.priority}, {"category", i.category}, {"description", i.description},
            {"searches", i.searches}, {"notes", i.notes},       {"hits", i.hits},         {"kinds", i.kinds},
            {"evidence", i.evidence}, {"haystack", i.haystack}};
}
json case_json(const cases::Case& c) {
    json res = json::array(), notes = json::array(), links = json::array();
    for (size_t i = 0; i < c.results.size(); i++) res.push_back(result_json(*c.results[i], i));
    for (size_t i = 0; i < c.notes.size(); i++) notes.push_back({{"index", i}, {"time", c.notes[i].time}, {"text", c.notes[i].text}, {"node", c.notes[i].node}});
    for (auto& l : c.links) links.push_back({{"from", l.from}, {"to", l.to}, {"label", l.label}});
    int hits = 0;
    for (auto& r : c.results) hits += r->hits;
    return {{"slug", c.slug},         {"name", c.name},         {"created", c.created},   {"updated", c.updated},
            {"status", c.status},     {"priority", c.priority}, {"category", c.category}, {"description", c.description},
            {"results", res},         {"notes", notes},         {"links", links},         {"hits", hits},
            {"current", c.slug == cases::current_slug()}};
}
void apply_case_meta(cases::Case& c, const json& in) {
    auto S = [&](const char* k) { return in.contains(k) && in[k].is_string() ? str::trim(in[k].get<std::string>()) : std::string(); };
    if (!S("name").empty()) c.name = S("name").substr(0, 120);
    if (one_of(STATUSES, S("status"))) c.status = S("status");
    if (one_of(PRIORITIES, S("priority"))) c.priority = S("priority");
    if (one_of(CATEGORIES, S("category"))) c.category = S("category");
    if (in.contains("description") && in["description"].is_string()) c.description = S("description").substr(0, 4000);
}

// ── the window frame ─────────────────────────────────────────────────────────
// The page draws its own title bar (logo, status, minimise / maximise / close). On Windows the
// browser's title bar and borders are cut off the app window with a window region, so only the
// page shows; dragging and resizing are done here, following the mouse, since the page cannot
// move its own window. Elsewhere the desktop's own frame stays and the page hides its buttons.
#ifdef _WIN32
HWND g_hwnd = nullptr;
std::mutex g_winmx;
std::atomic<bool> g_frameless{false};
std::atomic<bool> g_moving{false};
RECT g_clip{0, 0, 0, 0}, g_restore{0, 0, 0, 0};
bool g_fakemax = false;
struct FindTitle { std::wstring title; HWND found = nullptr; };
BOOL CALLBACK find_title(HWND h, LPARAM lp) {
    auto* c = (FindTitle*)lp;
    wchar_t cls[64], t[256];
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;
    int n = GetWindowTextW(h, t, 256);
    if (n > 0 && c->title == std::wstring(t, n)) {
        c->found = h;
        return FALSE;
    }
    return TRUE;
}
BOOL CALLBACK find_content(HWND h, LPARAM lp) {
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"Chrome_RenderWidgetHostHWND") == 0 && IsWindowVisible(h)) {
        RECT r;
        GetWindowRect(h, &r);
        auto* best = (std::pair<HWND, long>*)lp;
        long a = (r.right - r.left) * (r.bottom - r.top);
        if (a > best->second) *best = {h, a};
    }
    return TRUE;
}
// Where the page sits inside the window, in window coordinates.
bool content_rect(HWND w, RECT& out) {
    std::pair<HWND, long> best{nullptr, 0};
    EnumChildWindows(w, find_content, (LPARAM)&best);
    if (!best.first) return false;
    RECT wr, cr;
    GetWindowRect(w, &wr);
    GetWindowRect(best.first, &cr);
    out = {cr.left - wr.left, cr.top - wr.top, cr.right - wr.left, cr.bottom - wr.top};
    return out.right - out.left > 200 && out.bottom - out.top > 150;
}
const int CORNER = 74;   // how far each corner's curve reaches along the edges, in CSS pixels
const double SQ = 3.0;   // superellipse power: rounder than 4, still easing into the straight edges with no sudden bend   // corner radius of the built-in frame, in pixels (the page draws the same)
// the corner in screen pixels grow with the display scale (125 %, 150 % …)
double scale_of(HWND w) {
    UINT dpi = GetDpiForWindow(w);
    return (dpi ? dpi : 96) / 96.0;
}
void edge_kick();
void frame_check(HWND w);
// Windows 11 draws its own 1px border, rounded corners and shadow around the whole window,
// title bar included, even when only the page is left visible. Those showed as thin lines
// above and beside the app. Turn them off while the built-in frame is on.
void dwm_frame(HWND w, bool own) {
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttr set = [] {
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        return m ? (SetAttr)(void*)GetProcAddress(m, "DwmSetWindowAttribute") : nullptr;
    }();
    if (!set) return;
    DWORD policy = own ? 1 : 0;                       // DWMWA_NCRENDERING_POLICY: disabled / as the style says
    DWORD border = own ? 0xFFFFFFFE : 0xFFFFFFFF;     // DWMWA_BORDER_COLOR: none / default
    DWORD corner = own ? 1 : 0;                       // DWMWA_WINDOW_CORNER_PREFERENCE: square / default
    set(w, 2, &policy, sizeof policy);
    set(w, 34, &border, sizeof border);               // Windows 11 only; older versions ignore it
    set(w, 33, &corner, sizeof corner);
    static HWND done = nullptr;   // let Windows redraw the frame once after a change
    if (own != (done == w)) {
        done = own ? w : nullptr;
        SetWindowPos(w, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}
// The window's shape: a rectangle whose corners are superellipse curves, a pixel inside the edge.
HRGN squircle_rgn(const RECT& c, double k) {
    int in = std::max(1, (int)std::lround(k));
    double E = CORNER * k - in;
    double l = c.left + in, t = c.top + in, rgt = c.right - in, b = c.bottom - in;
    struct Q { double ox, oy, sx, sy; } qs[4] = {{rgt - E, t + E, 1, -1}, {l + E, t + E, -1, -1}, {l + E, b - E, -1, 1}, {rgt - E, b - E, 1, 1}};
    std::vector<POINT> pts;
    const int STEPS = 64;
    for (int q = 0; q < 4; q++)
        for (int i = 0; i <= STEPS; i++) {
            double a = (q % 2 ? STEPS - i : i) * (3.14159265358979 / 2) / STEPS;
            double x = std::pow(std::cos(a), 2 / SQ), y = std::pow(std::sin(a), 2 / SQ);
            pts.push_back({(LONG)std::lround(qs[q].ox + qs[q].sx * E * x), (LONG)std::lround(qs[q].oy + qs[q].sy * E * y)});
        }
    return CreatePolygonRgn(pts.data(), (int)pts.size(), WINDING);
}
void clip_now(HWND w) {
    RECT c;
    if (!content_rect(w, c)) return;
    // A window's shape can only keep or drop whole pixels, so its curve has steps. Cut it a pixel
    // inside the real edge; the edge layer below draws the smooth outline over those steps.
    double k = scale_of(w);
    HRGN rg = g_fakemax || IsZoomed(w) ? CreateRectRgn(c.left, c.top, c.right, c.bottom) : squircle_rgn(c, k);
    dwm_frame(w, true);
    SetWindowRgn(w, rg, TRUE);   // the system owns the region from here on
    g_clip = c;
    edge_kick();
}
void unclip(HWND w) {
    SetWindowRgn(w, nullptr, TRUE);
    dwm_frame(w, false);
    edge_kick();
}

// ── the smooth edge ─────────────────────────────────────────────────────────────────────────
// A see-through, click-through layer that sits on the window (owned by it, so it stays right
// above it) and paints an anti-aliased rounded outline where the window's stepped edge is.
std::atomic<HWND> g_edge{nullptr};
HWINEVENTHOOK g_edge_hook = nullptr;
const UINT EDGE_SYNC = WM_APP + 7;
struct EdgeBmp { HDC dc = nullptr; HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; int w = 0, h = 0, r = 0; } g_eb;

void edge_paint(int W, int H, double k) {
    int R = (int)std::lround(CORNER * k);
    if (g_eb.dc && g_eb.w == W && g_eb.h == H && g_eb.r == R) return;
    if (g_eb.dc) {
        SelectObject(g_eb.dc, g_eb.old);
        DeleteObject(g_eb.bmp);
        DeleteDC(g_eb.dc);
        g_eb = {};
    }
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    g_eb.dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    g_eb.bmp = CreateDIBSection(g_eb.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!g_eb.bmp || !bits) return;
    g_eb.old = SelectObject(g_eb.dc, g_eb.bmp);
    g_eb.w = W, g_eb.h = H, g_eb.r = R;
    auto* px = (uint32_t*)bits;
    std::fill(px, px + (size_t)W * H, 0u);
    const double band = 3.4 * k, line = 1.3 * k, feather = 1.6;    // feather: how soft the outer edge is, in pixels
    const double cx = W / 2.0, cy = H / 2.0, hx = W / 2.0 - R, hy = H / 2.0 - R;
    const double base[3] = {8, 7, 7}, edge[3] = {52, 48, 48};      // BGR: the page's black, and a soft light outline
    int B = R + (int)std::ceil(band) + 2;
    for (int y = 0; y < H; y++) {
        bool rowband = y < B || y >= H - B;
        for (int x = 0; x < W; x++) {
            if (!rowband && x >= B && x < W - B) { x = W - B - 1; continue; }
            // distance to the superellipse edge (negative inside), to first order
            double qx = std::fabs(x + .5 - cx) - hx, qy = std::fabs(y + .5 - cy) - hy, d;
            if (qx <= 0 && qy <= 0) d = std::max(qx, qy) - R;
            else if (qy <= 0) d = qx - R;
            else if (qx <= 0) d = qy - R;
            else {
                double rn = std::pow(std::pow(qx, SQ) + std::pow(qy, SQ), 1 / SQ);
                double g = std::sqrt(std::pow(qx, 2 * SQ - 2) + std::pow(qy, 2 * SQ - 2)) / std::pow(rn, SQ - 1);
                d = (rn - R) / g;
            }
            double a = std::clamp(.5 - d / feather, 0.0, 1.0) - std::clamp(.5 - (d + band), 0.0, 1.0);
            if (a <= 0) continue;
            double t = std::clamp(-d / line, 0.0, 1.0);
            t = t * t * (3 - 2 * t);
            uint32_t A = (uint32_t)std::lround(a * 255), c[3];
            for (int i = 0; i < 3; i++) c[i] = (uint32_t)std::lround((edge[i] + (base[i] - edge[i]) * t) * a);
            px[(size_t)y * W + x] = (A << 24) | (c[2] << 16) | (c[1] << 8) | c[0];
        }
    }
}
// Put the layer on the window, or hide it (maximised, minimised, normal frame).
void edge_sync() {
    if (!g_edge) return;
    HWND w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    RECT c, wr;
    if (!w || !IsWindow(w) || !g_frameless || g_fakemax || IsZoomed(w) || IsIconic(w) || !IsWindowVisible(w) ||
        !content_rect(w, c) || !GetWindowRect(w, &wr)) {
        ShowWindow(g_edge, SW_HIDE);
        return;
    }
    int W = c.right - c.left, H = c.bottom - c.top;
    edge_paint(W, H, scale_of(w));
    if (!g_eb.dc) return;
    POINT pos{wr.left + c.left, wr.top + c.top}, src{0, 0};
    SIZE sz{W, H};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g_edge, nullptr, &pos, &sz, g_eb.dc, &src, 0, &bf, ULW_ALPHA);
    if (!IsWindowVisible(g_edge)) ShowWindow(g_edge, SW_SHOWNOACTIVATE);
}
void CALLBACK edge_moved(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG, DWORD, DWORD) {
    HWND w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    if (h == w && obj == OBJID_WINDOW) {
        if (g_frameless && !g_moving && IsWindow(w)) frame_check(w);   // straight away, not at the next poll
        edge_sync();
    }
}
void CALLBACK edge_restored(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG, DWORD, DWORD) {
    HWND w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    if (h != w || obj != OBJID_WINDOW || !g_frameless || !IsWindow(w)) return;
    frame_check(w);   // MINIMIZESTART marks it minimised; MINIMIZEEND cuts it again straight away
    if (ev == EVENT_SYSTEM_MINIMIZEEND) edge_sync();
}
void CALLBACK edge_front(HWINEVENTHOOK, DWORD, HWND h, LONG, LONG, DWORD, DWORD) {
    HWND w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    if (h == w && g_edge) {
        edge_sync();
        SetWindowPos(g_edge, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}
// Should the smooth edge be showing, and is it where the window is? (checked with the frame)
bool edge_right() {
    HWND e = g_edge, w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    if (!e || !w) return true;
    RECT c, wr, er;
    bool want = IsWindow(w) && g_frameless && !g_fakemax && !IsZoomed(w) && !IsIconic(w) && IsWindowVisible(w) && content_rect(w, c) && GetWindowRect(w, &wr);
    if (!want) return !IsWindowVisible(e);
    if (!IsWindowVisible(e) || !GetWindowRect(e, &er)) return false;
    return er.left == wr.left + c.left && er.top == wr.top + c.top && er.right - er.left == c.right - c.left && er.bottom - er.top == c.bottom - c.top;
}
LRESULT CALLBACK edge_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == EDGE_SYNC) {
        edge_sync();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
// One thread owns the layer and its message loop; it builds a new layer for each new window.
void edge_start(HWND app) {
    std::thread([app] {
        WNDCLASSW wc{};
        wc.lpfnWndProc = edge_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ReconXEdge";
        RegisterClassW(&wc);
        HWND e = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ReconXEdge", L"", WS_POPUP,
                                 0, 0, 0, 0, app, nullptr, wc.hInstance, nullptr);
        if (!e) return;
        if (GetWindow(e, GW_OWNER) != app) SetWindowLongPtrW(e, GWLP_HWNDPARENT, (LONG_PTR)app);   // stay right above the window
        DWORD pid = 0;
        GetWindowThreadProcessId(app, &pid);
        HWINEVENTHOOK hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, edge_moved, pid, 0,
                                             WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        // minimise / restore: re-cut the window the moment it comes back
        HWINEVENTHOOK hook2 = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, edge_restored, pid, 0,
                                              WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        // brought to the front: put the smooth edge back on top of it at once
        HWINEVENTHOOK hook3 = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, edge_front, 0, 0, WINEVENT_OUTOFCONTEXT);
        g_edge = e;
        g_edge_hook = hook;
        edge_sync();
        MSG msg;
        while (IsWindow(e) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (!IsWindow(app)) break;
        }
        if (hook) UnhookWinEvent(hook);
        if (hook2) UnhookWinEvent(hook2);
        if (hook3) UnhookWinEvent(hook3);
        if (g_edge == e) g_edge = nullptr;
        if (IsWindow(e)) DestroyWindow(e);
    }).detach();
}
void edge_kick() {
    if (g_edge) PostMessageW(g_edge, EDGE_SYNC, 0, 0);
}
// Is the window still cut to our shape? Ours lies inside the page area; after a minimise and
// restore (or a resize) the browser sets a region of its own that covers the whole window, its
// title bar included, so "has a region" is not enough.
bool region_ok(HWND w, const RECT& c) {
    HRGN probe = CreateRectRgn(0, 0, 0, 0);
    int kind = GetWindowRgn(w, probe);
    RECT b{};
    if (kind != ERROR && kind != NULLREGION) GetRgnBox(probe, &b);
    DeleteObject(probe);
    if (kind == ERROR || kind == NULLREGION) return false;
    return b.left >= c.left && b.top >= c.top && b.right <= c.right && b.bottom <= c.bottom;
}
std::mutex g_checkmx;
void frame_check(HWND w) {
    std::lock_guard<std::mutex> g(g_checkmx);
    static bool was_min = false;
    static int force = 0;   // after a restore, cut again for a second: the browser resets its shape in stages
    if (IsIconic(w)) { was_min = true; return; }
    RECT c;
    if (!content_rect(w, c)) return;
    if (was_min) force = 12;
    was_min = false;
    if (force > 0) { force--; clip_now(w); return; }
    if (!region_ok(w, c) || memcmp(&c, &g_clip, sizeof c) != 0) clip_now(w);
}
// Keeps the cut in place: the browser resets the region when the window is resized or restored,
// and the page area moves when it is maximised.
void frame_watch() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                HWND w;
                {
                    std::lock_guard<std::mutex> g(g_winmx);
                    w = g_hwnd;
                }
                if (!w || !IsWindow(w)) continue;
                if (!edge_right()) edge_kick();   // the smooth edge went missing or was left behind: put it back
                if (!g_frameless || g_moving) continue;
                frame_check(w);
            }
        }).detach();
    });
}
// The page fills the screen's work area (the browser's own maximise would leave a gap where its
// hidden title bar is).
void toggle_max(HWND w) {
    if (IsZoomed(w)) ShowWindow(w, SW_RESTORE);
    if (g_fakemax) {
        g_fakemax = false;
        SetWindowPos(w, nullptr, g_restore.left, g_restore.top, g_restore.right - g_restore.left, g_restore.bottom - g_restore.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        edge_kick();
        return;
    }
    RECT c;
    if (!content_rect(w, c)) {
        ShowWindow(w, SW_MAXIMIZE);
        return;
    }
    RECT wr;
    GetWindowRect(w, &wr);
    g_restore = wr;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
    RECT a = mi.rcWork;
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int x = a.left - c.left, y = a.top - c.top;
    int nw = (a.right - a.left) + c.left + (ww - c.right), nh = (a.bottom - a.top) + c.top + (wh - c.bottom);
    g_fakemax = true;
    SetWindowPos(w, nullptr, x, y, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
    edge_kick();
}
// Follow the mouse until its button comes up: moving (edge empty) or resizing from an edge.
// Wait for the next frame the screen shows, so the window moves in step with the display. DwmFlush
// is loaded at run time; without it, a short sleep.
static void frame_wait() {
    using Fn = HRESULT(WINAPI*)();
    static Fn flush = [] { HMODULE m = LoadLibraryW(L"dwmapi.dll"); return m ? (Fn)(void*)GetProcAddress(m, "DwmFlush") : (Fn) nullptr; }();
    if (flush && SUCCEEDED(flush())) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
}
static bool button_down() { return GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000; }

// Hand the drag to Windows' own move loop, the one a normal title bar uses: it is as smooth as
// moving any window, and snapping works. Whether that works on this computer is learnt on the
// first drag and remembered, so later drags start at once, with no waiting to find out.
static std::atomic<int> g_native{0};   // 0 not known yet, 1 Windows moves it, -1 ReconX moves it
static bool native_move(HWND w, POINT p0) {
    if (g_native < 0) return false;
    RECT a;
    GetWindowRect(w, &a);
    PostMessageW(w, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, MAKELPARAM(p0.x, p0.y));
    if (g_native > 0) return true;
    int still = 0;
    for (int i = 0; i < 2000; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        RECT b;
        GetWindowRect(w, &b);
        if (b.left != a.left || b.top != a.top) { g_native = 1; return true; }   // it moves by itself
        if (!button_down()) return true;                                         // a click, not a drag: decide next time
        POINT p;
        GetCursorPos(&p);
        // the mouse is moving and the window has stayed put for a couple of frames: Windows did not take it
        if (std::abs(p.x - p0.x) + std::abs(p.y - p0.y) > 6 && ++still >= 16) { g_native = -1; return false; }
    }
    return false;
}

void follow_mouse(HWND w, const std::string& edge) {
    if (g_moving.exchange(true)) return;
    std::thread([w, edge] {
        POINT p0;
        GetCursorPos(&p0);
        if (edge.empty() && g_fakemax) {   // dragging a maximised window: restore it under the cursor
            RECT cur;
            GetWindowRect(w, &cur);
            double fx = (p0.x - cur.left) / double(std::max<LONG>(1, cur.right - cur.left));
            g_fakemax = false;
            int rw = g_restore.right - g_restore.left, rh = g_restore.bottom - g_restore.top;
            SetWindowPos(w, nullptr, p0.x - int(fx * rw), cur.top, rw, rh, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (edge.empty() && native_move(w, p0)) {
            while (button_down()) std::this_thread::sleep_for(std::chrono::milliseconds(15));
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            if (IsZoomed(w)) {   // Windows snapped it to fill the screen: use ReconX's own maximise instead
                ShowWindow(w, SW_RESTORE);
                toggle_max(w);
            } else {
                POINT p;
                GetCursorPos(&p);
                MONITORINFO mi{sizeof mi};
                GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
                if (p.y <= mi.rcMonitor.top + 2) toggle_max(w);
            }
            g_moving = false;
            return;
        }
        // Our own loop: move once per screen frame, without waiting for the window to answer. If
        // the mouse got ahead while we found out which way works, the window glides to it over a
        // few frames instead of jumping.
        RECT r0;
        GetWindowRect(w, &r0);
        POINT last{-99999, -99999};
        double cx = r0.left, cy = r0.top;
        while (button_down()) {
            POINT p;
            GetCursorPos(&p);
            int dx = p.x - p0.x, dy = p.y - p0.y;
            if (edge.empty()) {
                double tx = r0.left + dx, ty = r0.top + dy, gap = std::abs(tx - cx) + std::abs(ty - cy);
                if (gap > 0.5) {
                    double k = gap > 24 ? .45 : 1.0;   // far behind: close most of the gap each frame
                    cx += (tx - cx) * k;
                    cy += (ty - cy) * k;
                    if (std::abs(tx - cx) + std::abs(ty - cy) < 1) cx = tx, cy = ty;
                    SetWindowPos(w, nullptr, (int)std::lround(cx), (int)std::lround(cy), 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                }
            } else if (p.x != last.x || p.y != last.y) {
                last = p;
                {
                    int nw = r0.right - r0.left, nh = r0.bottom - r0.top;
                    if (edge.find('r') != std::string::npos) nw = std::max(880, nw + dx);
                    if (edge.find('b') != std::string::npos) nh = std::max(560, nh + dy);
                    SetWindowPos(w, nullptr, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                }
            }
            frame_wait();
        }
        if (edge.empty()) {   // let go at the top of the screen: fill it, as Windows does
            POINT p;
            GetCursorPos(&p);
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
            if (p.y <= mi.rcMonitor.top + 2) toggle_max(w);
        }
        g_moving = false;
    }).detach();
}
#endif

json window_op(const json& in) {
    std::string op = in.contains("op") && in["op"].is_string() ? in["op"].get<std::string>() : "";
#ifdef _WIN32
    if (op == "bind") {
        std::string t = in.contains("title") && in["title"].is_string() ? in["title"].get<std::string>() : "";
        FindTitle f{wide(t)};
        for (int i = 0; i < 25 && !f.found; i++) {
            EnumWindows(find_title, (LPARAM)&f);
            if (!f.found) std::this_thread::sleep_for(std::chrono::milliseconds(80));
        }
        if (!f.found) return {{"native", false}};
        {
            std::lock_guard<std::mutex> g(g_winmx);
            g_hwnd = f.found;
        }
        bool on = !in.contains("frameless") || !in["frameless"].is_boolean() || in["frameless"].get<bool>();
        g_frameless = on;
        if (!g_edge || !IsWindow(g_edge)) edge_start(f.found);
        if (on) clip_now(f.found);
        frame_watch();
        return {{"native", true}, {"frameless", on}};
    }
    HWND w;
    {
        std::lock_guard<std::mutex> g(g_winmx);
        w = g_hwnd;
    }
    if (!w || !IsWindow(w)) return {{"native", false}};
    if (op == "frameless") {
        bool on = in.contains("on") && in["on"].is_boolean() && in["on"].get<bool>();
        g_frameless = on;
        if (on) clip_now(w);
        else {
            if (g_fakemax) toggle_max(w);
            unclip(w);
        }
    } else if (op == "min") ShowWindow(w, SW_MINIMIZE);
    else if (op == "max") toggle_max(w);
    else if (op == "close") PostMessageW(w, WM_CLOSE, 0, 0);
    else if (op == "drag") follow_mouse(w, "");
    else if (op == "resize") follow_mouse(w, in.contains("edge") && in["edge"].is_string() ? in["edge"].get<std::string>() : "br");
    return {{"native", true}, {"frameless", g_frameless.load()}, {"max", g_fakemax || IsZoomed(w)}};
#else
    (void)op;
    return {{"native", false}};
#endif
}

// ── pictures from the web, for the page (its CSP only lets it load from here) ─
std::mutex g_imgmx;
std::map<std::string, std::string> g_imgs;
bool img_host_ok(const std::string& url) {
    std::string h = str::lower(str::host_of(url));
    if (!str::starts(str::lower(url), "https://")) return false;
    for (const char* ok : {"logos.haveibeenpwned.com", "xposedornot.com", "cdn.discordapp.com", "media.discordapp.net",
                           "textures.minecraft.net", "avatars.githubusercontent.com", "www.gravatar.com", "gravatar.com"})
        if (h == ok) return true;
    // a site's own icon, for services with no logo built in (Shodan, Censys, WiGLE …)
    if (h == "www.google.com" && str::starts(url, "https://www.google.com/s2/favicons?")) return true;
    return false;
}
std::string sniff_image(const std::string& b) {
    if (b.size() < 12) return "";
    const unsigned char* u = (const unsigned char*)b.data();
    if (u[0] == 0x89 && u[1] == 'P') return "image/png";
    if (u[0] == 0xFF && u[1] == 0xD8) return "image/jpeg";
    if (u[0] == 'G' && u[1] == 'I') return "image/gif";
    if (u[0] == 'R' && u[1] == 'I' && u[8] == 'W') return "image/webp";
    if (b.find("<svg") != std::string::npos && b.find("<script") == std::string::npos) return "image/svg+xml";
    return "";
}

// ── the console views, each in a terminal of its own ─────────────────────────
bool launch_console(const std::vector<std::string>& args) {
#ifdef _WIN32
    wchar_t exe[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    if (!n) return false;
    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\" --cli";
    for (auto& a : args) cmd += L" \"" + wide(str::replace_all(a, "\"", "")) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    std::string cmd = plat::shell_quote(plat::self_exe()) + " --cli";
    for (auto& a : args) cmd += " " + plat::shell_quote(a);
    return plat::open_terminal("ReconX", cmd, fsx::app_dir());
#endif
}

json tool_json(const library::Tool* t) {
    return {{"name", t->name}, {"url", t->url}, {"desc", t->desc}, {"cli", t->cli}, {"groups", t->groups}};
}

void handle(SOCKET s) {
    Req r;
    if (!read_req(s, r)) return;
    // DNS rebinding guard: only answer requests addressed to this exact loopback origin
    std::string want = "127.0.0.1:" + std::to_string(g_port);
    if (r.headers["host"] != want) return respond(s, 403, "text/plain", "forbidden");

    if (r.method == "GET" && r.path == "/") {
        if (r.query["t"] != g_token) return respond(s, 403, "text/plain", "Open ReconX from reconx.exe.");
        std::string page = str::replace_all(GUI_PAGE, "%%TOKEN%%", g_token);
        page = str::replace_all(page, "%%VERSION%%", OMNISIGHT_VERSION);
        return respond(s, 200, "text/html; charset=utf-8", page, true);
    }
    if (r.method == "GET" && r.path == "/font/inter.woff2")
        return respond(s, 200, "font/woff2", std::string((const char*)INTER_WOFF2, sizeof INTER_WOFF2));
    if (r.method == "GET" && (r.path == "/icon.png" || r.path == "/favicon.ico"))
        return respond(s, 200, "image/png", std::string((const char*)ICON_PNG, sizeof ICON_PNG));
    if (r.method == "GET" && r.path == "/img") {
        if (r.query["t"] != g_token) return respond(s, 403, "text/plain", "forbidden");
        std::string u = r.query["u"];
        if (!img_host_ok(u)) return respond(s, 403, "text/plain", "not an allowed picture host");
        std::string body;
        {
            std::lock_guard<std::mutex> g(g_imgmx);
            auto it = g_imgs.find(u);
            if (it != g_imgs.end()) body = it->second;
        }
        if (body.empty()) {
            http::Resp hr = http::get(u, 15, 3'000'000);
            if (!hr.ok() || sniff_image(hr.body).empty()) return respond(s, 404, "text/plain", "no picture");
            body = hr.body;
            std::lock_guard<std::mutex> g(g_imgmx);
            if (g_imgs.size() > 1500) g_imgs.clear();
            g_imgs[u] = body;
        }
        std::string h = "HTTP/1.1 200 OK\r\nContent-Type: " + sniff_image(body) + "\r\nContent-Length: " + std::to_string(body.size()) +
                        "\r\nCache-Control: private, max-age=86400\r\nX-Content-Type-Options: nosniff\r\n"
                        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'\r\nConnection: close\r\n\r\n";
        return send_all(s, h + body);
    }
    if (!str::starts(r.path, "/api/")) return respond(s, 404, "text/plain", "not found");
    if (r.headers["x-omni-token"] != g_token) return fail(s, 403, "forbidden");
    g_last_ping = now_s();
    g_pinged = true;
    std::string api = r.path.substr(5);
    json in = body_json(r);

    if (api == "ping") return reply(s, json{{"ok", true}});
    if (api == "info") {
        auto cs = lookup::stats();
        json mods = json::array();
        for (auto& m : mod::all()) mods.push_back({{"key", m.key}, {"name", m.name}, {"desc", m.desc}});
        size_t ntools, nres;
        {
            std::lock_guard<std::mutex> g(g_libmx);
            ntools = g_lib->tools.size();
        }
        {
            std::lock_guard<std::mutex> g(g_smx);
            nres = g_results.size();
        }
        return reply(s, json{{"version", OMNISIGHT_VERSION},
                             {"update_ready", upd::ready()},
                             {"sherlock", cs.sherlock},
                             {"maigret", cs.maigret},
                             {"consensus", cs.consensus + cs.user_rules + cs.email_rules},
                             {"db_built", str::human_date(cs.built)},
                             {"tools", ntools},
                             {"results", nres},
                             {"modules", mods},
                             {"ip", masked_ip()},
                             {"proxy", !CONF.proxy.empty()},
                             {"shodan", !CONF.shodan_key.empty()},
                             {"reports", CONF.reports}});
    }
    if (api == "run" && r.method == "POST") {
        std::string err, target = str::trim(jstr(in, "target"));
        if (target.empty()) return fail(s, 400, "Type something to search for.");
        int id = 0;
        bool fresh = in.contains("fresh") && in["fresh"].is_boolean() && in["fresh"].get<bool>();
        if (!start_job(jstr(in, "kind"), target, err, id, fresh)) return fail(s, 409, err);
        return reply(s, json{{"id", id}});
    }
    if (api == "job") {
        size_t since = r.query.count("since") ? (size_t)std::strtoull(r.query["since"].c_str(), nullptr, 10) : 0;
        return reply(s, job_state(since));
    }
    if (api == "answer" && r.method == "POST") {
        {
            std::lock_guard<std::mutex> g(g_jmx);
            g_job.answer = jstr(in, "text");
            g_job.answered = true;
        }
        g_jcv.notify_all();
        return reply(s, json{{"ok", true}});
    }
    if (api == "cancel" && r.method == "POST") {
        CANCEL = true;
        g_jcv.notify_all();
        return reply(s, json{{"ok", true}});
    }
    if (api == "session") {
        json arr = json::array();
        std::lock_guard<std::mutex> g(g_smx);
        for (size_t i = 0; i < g_results.size(); i++) arr.push_back(result_json(*g_results[i], i));
        return reply(s, json{{"results", arr}});
    }
    if (api == "clear" && r.method == "POST") {
        std::lock_guard<std::mutex> g(g_smx);
        g_results.clear();
        g_links.clear();
        return reply(s, json{{"ok", true}});
    }
    if (api == "db") return reply(s, json{{"stats", vault::stats()}, {"recent", vault::recent(70)}});
    if (api == "db-search") return reply(s, vault::search(r.query.count("q") ? r.query["q"] : jstr(in, "q")));
    if (api == "db-clear" && r.method == "POST") { vault::clear(); return reply(s, json{{"ok", true}}); }
    if (api == "intel") return reply(s, json{{"info", intel::info()}, {"update", intel::update_status()}});
    if (api == "intel-search") return reply(s, intel::search(r.query.count("q") ? r.query["q"] : jstr(in, "q"), 60));
    if (api == "intel-datasets") return reply(s, intel::datasets());
    if (api == "intel-browse")
        return reply(s, intel::browse(r.query.count("ds") ? r.query["ds"] : jstr(in, "ds"), r.query.count("f") ? r.query["f"] : jstr(in, "f"),
                                      r.query.count("o") ? std::atoi(r.query["o"].c_str()) : 0, r.query.count("n") ? std::atoi(r.query["n"].c_str()) : 100));
    if (api == "intel-bulk" && r.method == "POST") return reply(s, intel::bulk(jstr(in, "text")));
    if (api == "intel-update" && r.method == "POST") {
        std::string err;
        bool ok = intel::start_update(err);
        return reply(s, json{{"ok", ok}, {"error", err}, {"update", intel::update_status()}});
    }
    if (api == "graph") {
        report::Graph gr;
        {
            std::lock_guard<std::mutex> g(g_smx);
            gr = report::build_graph(g_results, g_links);
        }
        json nodes = json::array(), edges = json::array();
        for (auto& n : gr.nodes) nodes.push_back({{"id", n.id}, {"type", n.type}, {"label", n.label}, {"url", n.url}});
        for (auto& e : gr.edges) edges.push_back({{"from", e.from}, {"to", e.to}, {"label", e.label}});
        return reply(s, json{{"nodes", nodes}, {"edges", edges}});
    }
    if (api == "report" && r.method == "POST") {
        std::lock_guard<std::mutex> g(g_smx);
        if (g_results.empty()) return fail(s, 400, "Nothing to save yet — run a search first.");
        auto p = report::save(g_results, g_links, CONF.reports);
        return reply(s, json{{"html", p.first}, {"json", p.second}});
    }
    if (api == "maltego" && r.method == "POST") {
        std::lock_guard<std::mutex> g(g_smx);
        if (g_results.empty()) return fail(s, 400, "Nothing to export yet — run a search first.");
        auto f = report::export_maltego(g_results, g_links, CONF.reports);
        return reply(s, json{{"files", f}});
    }
    if (api == "open" && r.method == "POST") {
        std::string t = str::trim(jstr(in, "target"));
        std::string lt = str::lower(t);
        if (str::starts(lt, "https://") || str::starts(lt, "http://")) {
            fsx::open_url(t);
            return reply(s, json{{"ok", true}});
        }
        // local files: only what ReconX itself wrote into the reports folder
        std::string full = str::lower(full_path(t)), rep = str::lower(full_path(CONF.reports));
        if (!t.empty() && fsx::exists(t) && str::starts(full, rep)) {
            fsx::open_url(t);
            return reply(s, json{{"ok", true}});
        }
        return fail(s, 403, "Only web links and files in the reports folder can be opened.");
    }
    if (api == "geo") return reply(s, mod::geo_api(r.query));
    if (api == "tiktok") return reply(s, mod::tiktok_api(r.query));
    if (api == "pick" && r.method == "POST") return reply(s, json{{"path", pick_file(jstr(in, "mode"))}});
    if (api == "library") {
        std::lock_guard<std::mutex> g(g_libmx);
        std::string q = str::trim(r.query["q"]), grp = r.query["group"];
        json groups = json::array();
        for (auto& gg : g_lib->groups)
            groups.push_back({{"key", gg.key}, {"name", gg.name}, {"count", g_lib->in_group(gg.key).size()}});
        json tools = json::array();
        std::vector<const library::Tool*> found;
        if (!q.empty()) found = g_lib->search(q, grp, 400);
        else if (!grp.empty()) {
            found = g_lib->in_group(grp);
            std::sort(found.begin(), found.end(), [](auto* a, auto* b) { return str::lower(a->name) < str::lower(b->name); });
        }
        size_t total = found.size();
        for (size_t i = 0; i < found.size() && i < 400; i++) tools.push_back(tool_json(found[i]));
        return reply(s, json{{"groups", groups}, {"tools", tools}, {"total", total}, {"count", g_lib->tools.size()},
                             {"built", g_lib->built}, {"source", library::REPO_URL}});
    }
    if (api == "tools") {
        json arr = json::array();
        for (auto& t : mod::tool_status())
            arr.push_back({{"name", t.name}, {"path", t.path}, {"install", t.install}, {"homepage", t.homepage}});
        return reply(s, json{{"tools", arr}});
    }
    if (api == "settings") {
        if (r.method == "POST") apply_settings(in);
        return reply(s, settings_json());
    }
    if (api == "upgrade" && r.method == "POST") {
        if (upd::source().empty()) return reply(s, json{{"ok", false}, {"message", "No update source is set (Settings → Update source)."}});
        upd::Release rel;
        std::string err;
        if (!upd::check(rel, err)) return reply(s, json{{"ok", false}, {"message", "Update check failed: " + err}});
        if (!upd::newer(rel.version, OMNISIGHT_VERSION))
            return reply(s, json{{"ok", true}, {"message", "ReconX is up to date (" OMNISIGHT_VERSION ")."}});
        if (!upd::install(rel, err)) return reply(s, json{{"ok", false}, {"message", "Update failed: " + err}});
        return reply(s, json{{"ok", true}, {"ready", rel.version}, {"message", "Version " + rel.version + " is installed. Restart ReconX to use it."}});
    }
    if (api == "update-data" && r.method == "POST") {
        std::vector<std::string> msgs;
        auto got = lookup::update();
        msgs.push_back(got.empty() ? "Lookup database update failed (kept the current data)." : "Lookup database updated: " + str::join(got, ", "));
        http::Resp hr = http::get(library::SOURCE_URL, 30, 20'000'000);
        if (!hr.ok() || hr.body.find('|') == std::string::npos)
            msgs.push_back("Library update failed (" + (hr.status ? std::to_string(hr.status) : hr.error) + ").");
        else {
            std::lock_guard<std::mutex> g(g_libmx);
            size_t before = g_lib->tools.size();
            fsx::write(fsx::join(fsx::app_dir(), "data\\source_README.md"), hr.body);
            library::build(hr.body, g_lib->path);
            g_lib->load();
            msgs.push_back("Library updated: " + std::to_string(before) + " → " + std::to_string(g_lib->tools.size()) + " tools.");
        }
        return reply(s, json{{"messages", msgs}});
    }
    if (api == "copy" && r.method == "POST") {   // clipboard, for install commands
        std::string t = jstr(in, "text");
#ifndef _WIN32
        plat::clipboard_set(t);
#else
        std::wstring w = wide(t);
        if (OpenClipboard(nullptr)) {
            EmptyClipboard();
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
            if (h) {
                memcpy(GlobalLock(h), w.c_str(), (w.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
            }
            CloseClipboard();
        }
#endif
        return reply(s, json{{"ok", true}});
    }
    // ── cases ──
    if (api == "cases") {
        json arr = json::array();
        for (auto& i : cases::list()) arr.push_back(case_info_json(i));
        return reply(s, json{{"cases", arr}, {"current", cases::current_slug()}, {"statuses", STATUSES},
                             {"priorities", PRIORITIES}, {"categories", CATEGORIES}});
    }
    if (api == "case") {
        std::string slug = r.query["slug"];
        if (!slug.empty() && !slug_ok(slug)) return fail(s, 400, "bad case id");
        cases::Case c;
        if (!cases::peek(slug, c)) return fail(s, 404, "No such case.");
        return reply(s, case_json(c));
    }
    if (str::starts(api, "case/") && r.method == "POST") {
        std::string op = api.substr(5), slug = jstr(in, "slug");
        if (op == "create") {
            std::string made = cases::create(jstr(in, "name"));
            cases::edit(made, [&](cases::Case& c) { apply_case_meta(c, in); });
            cases::Case c;
            cases::peek(made, c);
            return reply(s, case_json(c));
        }
        if (!slug_ok(slug)) return fail(s, 400, "bad case id");
        if (op == "delete") return cases::remove(slug) ? reply(s, json{{"ok", true}}) : fail(s, 404, "No such case.");
        if (op == "open") return cases::open(slug) ? reply(s, json{{"ok", true}}) : fail(s, 404, "No such case.");
        if (op == "report") {   // a case report the page put together: saved in the reports folder, under a name ReconX picks
            std::string html = jstr(in, "html");
            if (html.size() < 64 || !str::starts(str::lower(html.substr(0, 15)), "<!doctype html")) return fail(s, 400, "Empty report.");
            { cases::Case probe; if (!cases::peek(slug, probe)) return fail(s, 404, "No such case."); }
            fsx::mkdirs(CONF.reports);
            std::string path = fsx::join(CONF.reports, slug + "-report-" + str::now_stamp() + ".html");
            fsx::write(path, html);
            return reply(s, json{{"html", path}});
        }
        bool ok = false;
        std::string err = "No such case.";
        if (op == "update") ok = cases::edit(slug, [&](cases::Case& c) { apply_case_meta(c, in); });
        else if (op == "note") {
            std::string text = str::trim(jstr(in, "text"));
            if (text.empty()) return fail(s, 400, "Write something first.");
            ok = cases::edit(slug, [&](cases::Case& c) { c.notes.push_back({str::now_iso(), jstr(in, "node"), text.substr(0, 20000)}); });
        } else if (op == "note-delete" || op == "result-delete") {
            size_t idx = in.contains("index") && in["index"].is_number_unsigned() ? in["index"].get<size_t>() : (size_t)-1;
            ok = cases::edit(slug, [&](cases::Case& c) {
                if (op == "note-delete" && idx < c.notes.size()) c.notes.erase(c.notes.begin() + (long)idx);
                if (op == "result-delete" && idx < c.results.size()) c.results.erase(c.results.begin() + (long)idx);
            });
        } else if (op == "add") {   // a result from this session into the case
            ResultPtr res;
            {
                std::lock_guard<std::mutex> g(g_smx);
                size_t idx = in.contains("index") && in["index"].is_number_unsigned() ? in["index"].get<size_t>() : (size_t)-1;
                if (idx < g_results.size()) res = g_results[idx];
            }
            if (!res) return fail(s, 400, "That result is gone — search again.");
            ok = cases::edit(slug, [&](cases::Case& c) {
                for (auto& x : c.results)
                    if (x == res) return;
                c.results.push_back(res);
            });
        } else return fail(s, 404, "unknown call");
        if (!ok) return fail(s, 404, err);
        cases::Case c;
        cases::peek(slug, c);
        return reply(s, case_json(c));
    }
    // ── breaches: the whole public catalogue ──
    if (api == "breach-catalog") {
        const json& cat = mod::breach_catalog();
        return reply(s, json{{"breaches", cat}, {"count", cat.size()}});
    }
    if (api == "win" && r.method == "POST") return reply(s, window_op(in));
    if (api == "install-tools" && r.method == "POST") {
        std::string err;
        if (!start_tool_installer(err)) return fail(s, 500, "Could not start the installer: " + err);
        return reply(s, json{{"ok", true}});
    }
    // ── the console-only views ──
    if (api == "launch" && r.method == "POST") {
        std::string what = jstr(in, "what"), arg = str::trim(jstr(in, "arg"));
        std::vector<std::string> args;
        if (what == "cli") args = {"--no-intro"};
        else if (what == "map") args = arg.empty() ? std::vector<std::string>{"--map"} : std::vector<std::string>{"--map", arg};
        else if (what == "sat" && !arg.empty()) args = {"--sat", arg};
        else if (what == "board") args = {"--board"};
        else if (what == "wire") args = {"--wire", arg.empty() ? "live" : arg};
        else if (str::starts(what, "run:")) {   // a module that needs a console of its own (scans, menu-driven tools)
            static const std::set<std::string> ok = {"nmap", "holmes", "osintgram", "reconng", "image"};
            std::string k = what.substr(4);
            if (!ok.count(k)) return fail(s, 400, "Nothing to open.");
            args = {"--no-intro", "--run", k};
            if (!arg.empty()) args.push_back(arg);
        }
        else return fail(s, 400, "Nothing to open.");
        if (!launch_console(args)) return fail(s, 500, "Could not open a terminal window.");
        return reply(s, json{{"ok", true}});
    }
    return fail(s, 404, "unknown call");
}

// ── the window ───────────────────────────────────────────────────────────────
#ifdef _WIN32
std::wstring reg_path(HKEY root, const wchar_t* exe) {
    std::wstring key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe;
    wchar_t buf[MAX_PATH * 2];
    DWORD sz = sizeof buf;
    if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) {
        std::wstring p(buf);
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    }
    return L"";
}
std::wstring find_app_browser() {
    for (const wchar_t* exe : {L"msedge.exe", L"chrome.exe", L"brave.exe"}) {
        for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
            std::wstring p = reg_path(root, exe);
            if (!p.empty()) return p;
        }
    }
    for (const wchar_t* var : {L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA"}) {
        wchar_t base[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(var, base, MAX_PATH);
        if (!n || n >= MAX_PATH) continue;
        std::wstring p = std::wstring(base) + L"\\Microsoft\\Edge\\Application\\msedge.exe";
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    }
    return L"";
}

// Opens the app window. Returns the browser process when it is a fresh one (so closing the
// window can end ReconX), or nullptr when an existing one took the window over.
HANDLE open_window(const std::string& url) {
    std::wstring br = find_app_browser();
    if (br.empty()) {   // no Chromium browser: an ordinary tab still works
        ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return nullptr;
    }
    std::string profile = fsx::join(local_dir(), "window");
    fsx::mkdirs(profile);
    std::wstring cmd = L"\"" + br + L"\" --app=\"" + wide(url) + L"\" --user-data-dir=\"" + wide(profile) +
                       L"\" --no-first-run --no-default-browser-check --disable-sync --hide-crash-restore-bubble"
                       L" --disable-features=msEdgeSidebarV2,msHubApps,EdgeCollections,Translate --window-size=1440,920"
                       L" --enable-gpu-rasterization --enable-zero-copy";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cl(cmd.begin(), cmd.end());
    cl.push_back(0);
    if (!CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return nullptr;
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

#else
// A Chromium-family browser gives an app window (--app: no tabs, no address bar); any other
// browser still works through xdg-open, as an ordinary tab.
std::string find_app_browser() {
    for (const char* exe : {"chromium", "chromium-browser", "google-chrome-stable", "google-chrome", "brave-browser", "brave",
                            "microsoft-edge-stable", "microsoft-edge", "vivaldi-stable", "vivaldi"}) {
        std::string p = fsx::find_on_path(exe);
        if (!p.empty()) return p;
    }
    return "";
}

// Opens the app window. Returns the browser's process id when it is a fresh one of our own (so
// closing the window can end ReconX), or -1 when a tab or an existing browser took it over.
long open_window(const std::string& url) {
    std::string br = find_app_browser();
    if (br.empty()) {
        fsx::open_url(url);
        return -1;
    }
    std::string profile = fsx::join(local_dir(), "window");
    fsx::mkdirs(profile);
    std::vector<std::string> argv = {br, "--app=" + url, "--user-data-dir=" + profile, "--no-first-run", "--no-default-browser-check",
                                     "--disable-sync", "--hide-crash-restore-bubble", "--disable-features=Translate", "--window-size=1440,920",
                                     "--class=reconx"};
    long pid = plat::spawn_argv(argv, "", -1, -1, -1, false);
    if (pid < 0) {
        fsx::open_url(url);
        return -1;
    }
    return pid;
}

#endif
}   // namespace

#ifdef _WIN32
// An older ReconX may still have its window open. Close it so only the new one is on screen;
// that copy then stops by itself once its window is gone.
BOOL CALLBACK close_old(HWND h, LPARAM) {
    wchar_t cls[64], title[64];
    if (!IsWindowVisible(h) || !GetClassNameW(h, cls, 64) || wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;
    int n = GetWindowTextW(h, title, 64);
    if (n > 0 && (wcscmp(title, L"ReconX") == 0 || wcscmp(title, L"OMNISIGHT") == 0)) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}
void close_old_windows() {
    // the older copies' locks: app.json (before 3.5.0) and app-<version>.json
    bool other = fsx::is_file(fsx::join(local_dir(), "app.json"));
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW(wide(fsx::join(local_dir(), "app-*.json")).c_str(), &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (std::wstring(fd.cFileName) != wide(std::string("app-") + OMNISIGHT_VERSION + ".json")) other = true;
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    if (other) EnumWindows(close_old, 0);
}
#endif

int gui_main() {
    // one copy at a time: a second double-click just brings up another window on the first
    // Each version keeps its own lock, so a new download never just reopens an older copy that is
    // still running in the background (that showed the old page with the new .exe).
    std::string lockfile = fsx::join(local_dir(), std::string("app-") + OMNISIGHT_VERSION + ".json");
#ifdef _WIN32
    HANDLE single = CreateMutexW(nullptr, TRUE, (L"Local\\ReconX_app_" + wide(OMNISIGHT_VERSION)).c_str());
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        json j = json::parse(fsx::read(lockfile, 10'000), nullptr, false);
        if (j.is_object() && j.contains("port") && j.contains("token")) {
            HANDLE h = open_window("http://127.0.0.1:" + std::to_string(j["port"].get<int>()) + "/?t=" + j["token"].get<std::string>());
            if (h) CloseHandle(h);
            return 0;
        }
    }

    close_old_windows();
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
#else
    chmod(local_dir().c_str(), 0700);   // the token below is what keeps other users out
    int single = open(fsx::join(local_dir(), std::string("app-") + OMNISIGHT_VERSION + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (single >= 0 && flock(single, LOCK_EX | LOCK_NB) != 0) {   // another copy is running
        json j = json::parse(fsx::read(lockfile, 10'000), nullptr, false);
        if (j.is_object() && j.contains("port") && j.contains("token")) {
            open_window("http://127.0.0.1:" + std::to_string(j["port"].get<int>()) + "/?t=" + j["token"].get<std::string>());
            return 0;
        }
    }
#endif
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
#ifdef _WIN32
    BOOL excl = TRUE;
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
#endif
    if (ls == INVALID_SOCKET || bind(ls, (sockaddr*)&a, sizeof a) != 0 || listen(ls, 64) != 0) {
#ifdef _WIN32
        MessageBoxW(nullptr, L"ReconX could not start its window (no local port was free).", L"ReconX", MB_ICONERROR);
#else
        fprintf(stderr, "ReconX could not start its window (no local port was free).\n");
#endif
        return 1;
    }
#ifdef _WIN32
    int alen = sizeof a;
#else
    socklen_t alen = sizeof a;
#endif
    getsockname(ls, (sockaddr*)&a, &alen);
    g_port = ntohs(a.sin_port);
    g_token = random_hex(24);
    fsx::write(lockfile, json{{"port", g_port}, {"token", g_token}}.dump());
#ifndef _WIN32
    chmod(lockfile.c_str(), 0600);
#endif

    CONF.load();
    apply_config();
    upd::sweep();
    upd::begin_background_check();
    lookup::preload();
    static library::Library lib{fsx::join(fsx::app_dir(), "data\\tools.json")};
    if (lib.tools.empty() && fsx::is_file(fsx::join(fsx::app_dir(), "data\\source_README.md"))) {
        library::build(fsx::read(fsx::join(fsx::app_dir(), "data\\source_README.md")), lib.path);
        lib.load();
    }
    g_lib = &lib;
    std::thread([] {
        auto r = http::get("https://api.ipify.org", 8);
        std::lock_guard<std::mutex> g(g_ipmx);
        g_ip = r.ok() && r.body.size() < 50 ? str::trim(r.body) : "offline";
    }).detach();

    SINK = sink_line;
    STATUS = status_line;
    ASKER = ask_window;
    OPEN_CONSOLE = launch_console;

    std::thread([ls] {
        for (;;) {
            SOCKET c = accept(ls, nullptr, nullptr);
            if (c == INVALID_SOCKET) continue;
            std::thread([c] {
                set_recv_timeout(c, 30000);
                try {
                    handle(c);
                } catch (...) {
                }
                shutdown(c, SD_SEND);
                closesocket(c);
            }).detach();
        }
    }).detach();

    double opened = now_s();
#ifdef _WIN32
    HANDLE browser = open_window("http://127.0.0.1:" + std::to_string(g_port) + "/?t=" + g_token);
#else
    long browser_pid = open_window("http://127.0.0.1:" + std::to_string(g_port) + "/?t=" + g_token);
    bool browser = browser_pid > 0;
#endif

    // Stay up while the window is open. A browser process of our own ends when its last
    // window closes; when an existing one took the window, the page's heartbeat tells us.
    for (;;) {
#ifdef _WIN32
        if (browser && WaitForSingleObject(browser, 1000) == WAIT_OBJECT_0) {
            CloseHandle(browser);
            browser = nullptr;
#else
        if (browser && (Sleep(1000), !plat::running(browser_pid))) {
            browser = false;
#endif
            if (now_s() - opened > 8) break;   // the person closed the window
        } else if (!browser)
            Sleep(1000);
        double t = now_s();
        if (!browser) {
            if (g_pinged && t - g_last_ping > 150) break;    // window gone (timers in a hidden page tick at least once a minute)
            if (!g_pinged && t - opened > 120) break;        // the window never came up
        }
    }
#ifdef _WIN32
    DeleteFileW(wide(lockfile).c_str());
    ExitProcess(0);
#else
    plat::remove_file(lockfile);
    exit(0);
#endif
}
