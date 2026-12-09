// OMNISIGHT v2 — the desktop app.
//
// omnisight.exe opens an app window (Microsoft Edge in app mode: no tabs, no address bar, its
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
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bot.hpp"
#include "common.hpp"
#include "gui_icon.hpp"
#include "gui_page.hpp"
#include "http.hpp"
#include "library.hpp"
#include "lookup.hpp"
#include "modules.hpp"
#include "report.hpp"
#include "update.hpp"

using namespace ui;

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
std::string local_dir() {   // %LOCALAPPDATA%\OMNISIGHT, or ~/.local/state/omnisight
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::string base = n && n < MAX_PATH ? narrow(std::wstring(buf, n)) : fsx::app_dir();
    std::string d = fsx::join(base, "OMNISIGHT");
#else
    std::string st = plat::env("XDG_STATE_HOME");
    std::string d = (st.empty() || st[0] != '/' ? plat::home() + "/.local/state" : st) + "/omnisight";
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
    for (auto& n : r.notes) notes.push_back({{"section", n.first}, {"text", n.second}});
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

// ── running a search ─────────────────────────────────────────────────────────
bool start_job(const std::string& kind_in, const std::string& target, std::string& err, int& id) {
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
        g_job.target = target;
        g_job.running = true;
        g_job.started = now_s();
        g_job.status = kind == "bot" ? "Searching everything" : "Searching " + str::lower(mod::title_of(kind));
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
    if (len > 4 * 1024 * 1024) return false;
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
             "img-src 'self' data:; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n";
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
        if (r.query["t"] != g_token) return respond(s, 403, "text/plain", "Open OMNISIGHT from omnisight.exe.");
        std::string page = str::replace_all(GUI_PAGE, "%%TOKEN%%", g_token);
        page = str::replace_all(page, "%%VERSION%%", OMNISIGHT_VERSION);
        return respond(s, 200, "text/html; charset=utf-8", page, true);
    }
    if (r.method == "GET" && (r.path == "/icon.png" || r.path == "/favicon.ico"))
        return respond(s, 200, "image/png", std::string((const char*)ICON_PNG, sizeof ICON_PNG));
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
        if (!start_job(jstr(in, "kind"), target, err, id)) return fail(s, 409, err);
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
        // local files: only what OMNISIGHT itself wrote into the reports folder
        std::string full = str::lower(full_path(t)), rep = str::lower(full_path(CONF.reports));
        if (!t.empty() && fsx::exists(t) && str::starts(full, rep)) {
            fsx::open_url(t);
            return reply(s, json{{"ok", true}});
        }
        return fail(s, 403, "Only web links and files in the reports folder can be opened.");
    }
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
            return reply(s, json{{"ok", true}, {"message", "OMNISIGHT is up to date (" OMNISIGHT_VERSION ")."}});
        if (!upd::install(rel, err)) return reply(s, json{{"ok", false}, {"message", "Update failed: " + err}});
        return reply(s, json{{"ok", true}, {"ready", rel.version}, {"message", "Version " + rel.version + " is installed. Restart OMNISIGHT to use it."}});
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
// window can end OMNISIGHT), or nullptr when an existing one took the window over.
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
                       L" --disable-features=msEdgeSidebarV2,msHubApps,EdgeCollections,Translate --window-size=1440,920";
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
// closing the window can end OMNISIGHT), or -1 when a tab or an existing browser took it over.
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
                                     "--class=omnisight"};
    long pid = plat::spawn_argv(argv, "", -1, -1, -1, false);
    if (pid < 0) {
        fsx::open_url(url);
        return -1;
    }
    return pid;
}

#endif
}   // namespace

int gui_main() {
    // one copy at a time: a second double-click just brings up another window on the first
    std::string lockfile = fsx::join(local_dir(), "app.json");
#ifdef _WIN32
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\OMNISIGHT_v2_app");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        json j = json::parse(fsx::read(lockfile, 10'000), nullptr, false);
        if (j.is_object() && j.contains("port") && j.contains("token")) {
            HANDLE h = open_window("http://127.0.0.1:" + std::to_string(j["port"].get<int>()) + "/?t=" + j["token"].get<std::string>());
            if (h) CloseHandle(h);
            return 0;
        }
    }

    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
#else
    chmod(local_dir().c_str(), 0700);   // the token below is what keeps other users out
    int single = open(fsx::join(local_dir(), "app.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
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
        MessageBoxW(nullptr, L"OMNISIGHT could not start its window (no local port was free).", L"OMNISIGHT", MB_ICONERROR);
#else
        fprintf(stderr, "OMNISIGHT could not start its window (no local port was free).\n");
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
