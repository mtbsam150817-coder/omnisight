// ReconX — core search modules (each merges what many single-purpose tools do).
#include "modules.hpp"
#include "intel.hpp"
#include "recon.hpp"

#include "platform.hpp"
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <future>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <thread>

#include "anim.hpp"
#include "data_tables.hpp"
#include "lookup.hpp"
#include "pool.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_FAILURE_STRINGS
#include "vendor/stb_image.h"

using namespace ui;

// ── config ───────────────────────────────────────────────────────────────────
Config CONF;

static std::string config_path() { return fsx::join(fsx::app_dir(), "data\\config.json"); }

void Config::load() {
    reports = fsx::join(fsx::app_dir(), "reports");
    std::string raw = fsx::read(config_path());
    json j = json::parse(raw.empty() ? "{}" : raw, nullptr, false);
    if (!j.is_object()) return;
    auto B = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
    auto I = [&](const char* k, int& v) { if (j.contains(k) && j[k].is_number_integer()) v = j[k].get<int>(); };
    auto S = [&](const char* k, std::string& v) { if (j.contains(k) && j[k].is_string()) v = j[k].get<std::string>(); };
    B("intro", intro); I("timeout", timeout); I("threads", threads); S("proxy", proxy); B("mask_ip_v2", mask_ip);   // new key: the old one defaulted to masked
    I("bot_depth", bot_depth); I("bot_max", bot_max); B("bot_web", bot_web); S("scope", scope); B("nsfw", nsfw);
    I("lookup_threads", lookup_threads);
    if (!j.contains("lookup_v2") && lookup_threads == 64) lookup_threads = 128;   // the old default: move it to the faster one
    S("reports", reports); B("auto_update", auto_update); S("update_url", update_url); B("shortcuts", shortcuts); B("shortcuts_made", shortcuts_made); B("arsenal_offered", arsenal_offered); B("auto_install", auto_install); B("arsenal_auto_done", arsenal_auto_done);
    S("shodan_key", shodan_key); S("censys_token", censys_token); S("mapillary_token", mapillary_token); S("hibp_key", hibp_key); S("serpapi_key", serpapi_key); S("nmap_path", nmap_path);
    S("virustotal_key", virustotal_key); S("abuseipdb_key", abuseipdb_key); S("wigle_key", wigle_key); S("windy_key", windy_key); S("opensanctions_key", opensanctions_key); S("discord_token", discord_token);
    S("tshark_path", tshark_path); S("harvester_path", harvester_path); S("spiderfoot_path", spiderfoot_path);
    S("voidaccess_path", voidaccess_path); S("netryx_path", netryx_path); S("python_path", python_path);
    if (reports.empty()) reports = fsx::join(fsx::app_dir(), "reports");
}

void Config::save() const {
    json j = {{"intro", intro}, {"timeout", timeout}, {"threads", threads}, {"proxy", proxy}, {"mask_ip_v2", mask_ip},
              {"bot_depth", bot_depth}, {"bot_max", bot_max}, {"bot_web", bot_web}, {"scope", scope}, {"nsfw", nsfw},
              {"lookup_threads", lookup_threads}, {"lookup_v2", true}, {"reports", reports}, {"auto_update", auto_update}, {"update_url", update_url}, {"shortcuts", shortcuts}, {"shortcuts_made", shortcuts_made}, {"arsenal_offered", arsenal_offered}, {"auto_install", auto_install}, {"arsenal_auto_done", arsenal_auto_done},
              {"shodan_key", shodan_key}, {"censys_token", censys_token}, {"mapillary_token", mapillary_token}, {"hibp_key", hibp_key}, {"serpapi_key", serpapi_key}, {"nmap_path", nmap_path},
              {"virustotal_key", virustotal_key}, {"abuseipdb_key", abuseipdb_key}, {"wigle_key", wigle_key}, {"windy_key", windy_key}, {"opensanctions_key", opensanctions_key}, {"discord_token", discord_token},
              {"tshark_path", tshark_path}, {"harvester_path", harvester_path}, {"spiderfoot_path", spiderfoot_path},
              {"voidaccess_path", voidaccess_path}, {"netryx_path", netryx_path}, {"python_path", python_path}};
    fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
    fsx::write(config_path(), j.dump(2));
    apply();
}

void Config::apply() const {
    http::SETTINGS.timeout = timeout;
    if (http::SETTINGS.proxy != str::trim(proxy)) {
        http::SETTINGS.proxy = str::trim(proxy);
        http::reset_sessions();
    }
    lookup::CFG.scope = scope;
    lookup::CFG.nsfw = nsfw;
    lookup::CFG.threads = lookup_threads;
    lookup::CFG.timeout = std::min(timeout, 10);
}

// ── result ───────────────────────────────────────────────────────────────────
Result::Result(std::string k, std::string t) : kind(std::move(k)), target(std::move(t)), time(str::now_iso()) {}

void Result::section(const std::string& name) {
    sec = name;
    if (QUIET || mute) return;
    out("");
    out("  " + acc("▸ ", true) + wht(str::upper(name), true));
}

static std::string tone_of(RGB c) {
    auto same = [&](RGB o) { return c.r == o.r && c.g == o.g && c.b == o.b; };
    return same(OK) ? "ok" : same(BAD) ? "bad" : same(WARN) ? "warn" : same(ACCENT) ? "accent" : "";
}
void Result::kv(const std::string& key, const std::string& value, RGB color, const std::string& url, bool hit) {
    if (str::trim(value).empty()) return;
    findings.push_back({sec, key, value, url, hit, tone_of(color)});
    if (hit) hits++;
    std::string tag;
    if (!url.empty()) {
        links.push_back({key, url});
        tag = faint(" [" + std::to_string(links.size()) + "]");
    }
    if (QUIET || mute) return;
    int w = width() - 26;
    std::string shown = c(trunc(value, w), color);
    out("    " + dim(pad(trunc(key, 16), 17)) + (url.empty() ? shown : href(url, shown)) + tag);
}

void Result::link(const std::string& label, const std::string& url, const std::string& note_) {
    links.push_back({label, url});
    findings.push_back({sec, label, note_.empty() ? url : note_, url, false});
    if (QUIET || mute) return;
    char n[16];
    snprintf(n, sizeof n, "[%2zu]", links.size());
    out("    " + acc(n) + " " + c(pad(trunc(label, 21), 22), TEXT) + href(url, faint(trunc(url, width() - 34))));
}

void Result::note(const std::string& text, RGB color) {
    if (notes.size() < 200) { notes.push_back({sec, text}); note_tones.push_back(tone_of(color)); }
    if (QUIET || mute) return;
    out("    " + c(text, color));
}

void Result::pivots(const std::vector<std::pair<std::string, std::string>>& items) {
    section("Pivot links");
    for (auto& p : items) link(p.first, p.second);
}

// RDAP (registration data). IANA's bootstrap file names the registry server for every TLD, so
// lookups go straight to the source (rdap.org, a convenience redirector, only as a fallback).
static json rdap_domain(const std::string& dom) {
    static std::mutex m;
    static json boot;
    static bool tried = false;
    {
        std::lock_guard<std::mutex> g(m);
        if (!tried) {
            tried = true;
            boot = http::get_json("https://data.iana.org/rdap/dns.json", 15);
        }
    }
    std::string tld = str::lower(dom.substr(dom.find_last_of('.') + 1));
    if (boot.is_object() && boot.contains("services") && boot["services"].is_array())
        for (auto& sv : boot["services"]) {
            if (!sv.is_array() || sv.size() < 2 || !sv[0].is_array() || !sv[1].is_array() || sv[1].empty()) continue;
            bool match = false;
            for (auto& t : sv[0])
                if (t.is_string() && t.get<std::string>() == tld) match = true;
            if (!match) continue;
            for (auto& u : sv[1]) {
                if (!u.is_string()) continue;
                std::string base = u.get<std::string>();
                if (!base.empty() && base.back() != '/') base += '/';
                json j = http::get_json(base + "domain/" + dom, 15);
                if (j.is_object() && !j.empty() && !j.contains("errorCode")) return j;
            }
        }
    return http::get_json("https://rdap.org/domain/" + dom, 15);
}
// ARIN answers for its own space and redirects every other address to the right registry
static json rdap_ip(const std::string& addr) {
    json j = http::get_json("https://rdap.arin.net/registry/ip/" + addr, 15);
    if (j.is_object() && !j.empty() && !j.contains("errorCode")) return j;
    return http::get_json("https://rdap.org/ip/" + addr, 15);
}

json Result::to_json() const {
    json f = json::array();
    for (auto& x : findings)
        f.push_back({{"section", x.section}, {"key", x.key}, {"value", x.value}, {"url", x.url}, {"hit", x.hit}, {"tone", x.tone}});
    json out = {{"type", kind}, {"target", target}, {"time", time}, {"hits", hits}, {"findings", f}};
    if (avatar.size() > 32) {   // the real picture travels with the report, as a data URI
        const unsigned char* b = (const unsigned char*)avatar.data();
        const char* mime = b[0] == 0x89 ? "image/png"
                           : b[0] == 0xFF && b[1] == 0xD8 ? "image/jpeg"
                           : b[0] == 'G' && b[1] == 'I' ? "image/gif"
                           : b[0] == 'R' && b[1] == 'I' ? "image/webp"
                                                        : nullptr;
        if (mime) {
            out["avatar"] = std::string("data:") + mime + ";base64," + hashing::b64_encode(avatar);
            out["avatar_from"] = avatar_from;
        }
    }
    if (!data.is_null()) out["data"] = data;
    return out;
}

namespace mod {

bool BULK = false;

void banner(const std::string& title, const std::string& target, const std::string& subtitle) {
    if (QUIET) return;
    int w = width();
    if (BULK) out("\n" + rule(w - 1));
    else clear();
    auto eye = anim::eye_lines();
    std::string sub = subtitle;
    if (sub.empty()) {
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &t);
        char b[64];
        strftime(b, sizeof b, "%d %b %Y · %H:%M:%S", &tm);
        sub = b;
    }
    outl(box({eye[1] + "   " + acc("RECONX", true) + dim("  ›  ") + wht(title, true),
              eye[2] + "   " + dim("Target  ") + wht(target, true),
              eye[3] + "   " + dim(sub)},
             w));
}

// ── detection ────────────────────────────────────────────────────────────────
static bool rx(const std::string& pat, const std::string& s, bool icase = false) {
    try {
        auto fl = std::regex::ECMAScript;
        if (icase) fl |= std::regex::icase;
        return std::regex_match(s, std::regex(pat, fl));
    } catch (...) {
        return false;
    }
}

bool is_email(const std::string& s) { return rx(R"(^[A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}$)", s); }
bool is_ipv4(const std::string& s) {
    auto p = str::split(s, '.');
    if (p.size() != 4) return false;
    for (auto& x : p) {
        if (!str::is_digits(x) || x.size() > 3 || std::stoi(x) > 255 || (x.size() > 1 && x[0] == '0')) return false;
    }
    return true;
}
static bool is_ipv6(const std::string& s, unsigned char* out16 = nullptr) {
    if (s.find(':') == std::string::npos) return false;
    unsigned char buf[16];
    if (InetPtonA(AF_INET6, s.c_str(), buf) != 1) return false;
    if (out16) memcpy(out16, buf, 16);
    return true;
}
bool is_ip(const std::string& s) { return is_ipv4(s) || is_ipv6(s); }
bool is_domain(const std::string& s) {
    return s.size() >= 4 && s.size() <= 253 && rx(R"(^([a-z0-9]([a-z0-9\-]{0,61}[a-z0-9])?\.)+[a-z]{2,63}$)", s, true);
}
static const char* BTC = R"(^(bc1[a-z0-9]{25,90}|[13][a-km-zA-HJ-NP-Z1-9]{25,34})$)";
static const char* ETH = R"(^0x[a-fA-F0-9]{40}$)";
static const char* LTC = R"(^(ltc1[a-z0-9]{25,90}|[LM][a-km-zA-HJ-NP-Z1-9]{26,33})$)";
static const char* DOGE = R"(^D[5-9A-HJ-NP-U][1-9A-HJ-NP-Za-km-z]{32}$)";

std::string detect(const std::string& in) {
    std::string s = str::trim(in);
    if (s.empty()) return "";
    if (is_email(s)) return "email";
    if (is_ip(s)) return "ip";
    std::string l = str::lower(s);
    if (str::starts(l, "http://") || str::starts(l, "https://")) return "url";
    std::string unq = s;
    if (unq.size() > 1 && unq.front() == '"' && unq.back() == '"') unq = unq.substr(1, unq.size() - 2);
    if ((unq.find('\\') != std::string::npos || unq.find(':') == 1) && fsx::is_file(unq)) return "file";
    if (rx(ETH, s) || rx(BTC, s) || rx(LTC, s) || rx(DOGE, s)) return "crypto";
    int digits = 0;
    for (char ch : s) digits += isdigit((unsigned char)ch) ? 1 : 0;
    std::string nospace = str::replace_all(s, " ", "");
    if (rx(R"(^\+?[\d\s().\-]{7,20}$)", s) && digits >= 7 && (s[0] == '+' || str::starts(s, "00") || str::is_digits(nospace)))
        return "phone";
    if (is_domain(s)) return "domain";
    if (rx(R"(^[A-Za-z0-9._\-]{2,40}$)", s)) return "username";
    if (s.find(' ') != std::string::npos && s.size() >= 3 && s.size() <= 80) return "dorks";
    return "";
}

std::string registrable(std::string host) {
    host = str::lower(str::trim(host));
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (str::starts(host, "www.")) host = host.substr(4);
    auto parts = str::split(host, '.');
    size_t n = parts.size();
    static const std::set<std::string> sl = {"co", "com", "org", "net", "ac", "gov", "edu"};
    if (n > 2 && sl.count(parts[n - 2]) && parts[n - 1].size() == 2) return parts[n - 3] + "." + parts[n - 2] + "." + parts[n - 1];
    if (n >= 2) return parts[n - 2] + "." + parts[n - 1];
    return host;
}

std::vector<std::string> find_emails(const std::string& text, size_t max) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto lp = [](char ch) { return isalnum((unsigned char)ch) || strchr("._%+-", ch); };
    auto dp = [](char ch) { return isalnum((unsigned char)ch) || ch == '.' || ch == '-'; };
    for (size_t at = text.find('@'); at != std::string::npos && out.size() < max; at = text.find('@', at + 1)) {
        size_t a = at, b = at + 1;
        while (a > 0 && lp(text[a - 1])) a--;
        while (b < text.size() && dp(text[b])) b++;
        if (a == at || b == at + 1) continue;
        std::string local = text.substr(a, at - a), dom = text.substr(at + 1, b - at - 1);
        while (!dom.empty() && (dom.back() == '.' || dom.back() == '-')) dom.pop_back();
        while (!local.empty() && local[0] == '.') local.erase(0, 1);
        size_t dot = dom.rfind('.');
        if (local.empty() || dot == std::string::npos) continue;
        std::string tld = dom.substr(dot + 1);
        if (tld.size() < 2 || !std::all_of(tld.begin(), tld.end(), [](char ch) { return isalpha((unsigned char)ch); })) continue;
        std::string e = local + "@" + dom;
        std::string le = str::lower(e);
        static const char* bad[] = {".png", ".jpg", ".jpeg", ".svg", ".webp", ".gif", ".css", ".js"};
        bool skip = false;
        for (auto* x : bad) if (str::ends(le, x)) skip = true;
        if (skip || seen.count(le)) continue;
        seen.insert(le);
        out.push_back(e);
    }
    return out;
}

// all absolute URLs inside a text blob
static std::vector<std::string> find_urls(const std::string& text, size_t max = 2000) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (size_t p = text.find("http"); p != std::string::npos && out.size() < max; p = text.find("http", p + 4)) {
        size_t s = p;
        if (text.compare(p, 7, "http://") == 0) s = p + 7;
        else if (text.compare(p, 8, "https://") == 0) s = p + 8;
        else continue;
        size_t e = s;
        while (e < text.size() && !strchr("\"'<>() \t\r\n\\`,", text[e])) e++;
        std::string u = text.substr(p, e - p);
        while (!u.empty() && (u.back() == '.' || u.back() == ';')) u.pop_back();
        if (u.size() <= 10 || seen.count(u)) continue;
        seen.insert(u);
        out.push_back(u);
    }
    return out;
}

static std::string tag_text(const std::string& html, const std::string& tag) {
    std::string low = str::lower(html.substr(0, 400'000));
    size_t i = low.find("<" + tag);
    while (i != std::string::npos && i + tag.size() + 1 < low.size() && isalnum((unsigned char)low[i + tag.size() + 1]))
        i = low.find("<" + tag, i + 1);
    if (i == std::string::npos) return "";
    size_t j = low.find('>', i);
    size_t k = j == std::string::npos ? j : low.find("</" + tag, j);
    if (k == std::string::npos) return "";
    return str::squash(str::html_unesc(str::strip_tags(html.substr(j + 1, k - j - 1))));
}

static std::string meta_content(const std::string& html, const std::string& name) {
    std::string low = str::lower(html.substr(0, 400'000));
    for (const char* q : {"\"", "'"}) {
        std::string needle = std::string("name=") + q + name + q;
        size_t p = low.find(needle);
        if (p == std::string::npos) needle = std::string("property=") + q + name + q, p = low.find(needle);
        if (p == std::string::npos) continue;
        size_t ts = low.rfind('<', p), te = low.find('>', p);
        if (ts == std::string::npos || te == std::string::npos) continue;
        std::string tag = html.substr(ts, te - ts);
        std::string ltag = str::lower(tag);
        size_t c = ltag.find("content=");
        if (c == std::string::npos) continue;
        char qc = tag[c + 8];
        if (qc != '"' && qc != '\'') continue;
        size_t e = tag.find(qc, c + 9);
        if (e == std::string::npos) continue;
        return str::squash(str::html_unesc(tag.substr(c + 9, e - c - 9)));
    }
    return "";
}

static std::vector<std::string> fingerprint(const std::map<std::string, std::string>& headers, const std::string& body) {
    std::string hb;
    for (auto& h : headers) hb += h.first + ": " + str::lower(h.second) + "\n";
    std::string bl = str::lower(body);
    std::vector<std::string> seen;
    for (auto& t : tables::TECH) {
        const std::string& name = std::get<0>(t);
        if (std::find(seen.begin(), seen.end(), name) != seen.end()) continue;
        if ((std::get<1>(t) == 'h' ? hb : bl).find(std::get<2>(t)) != std::string::npos) seen.push_back(name);
    }
    return seen;
}

static std::string q(const std::string& s) { return http::q(s); }

// ── WEB SEARCH ───────────────────────────────────────────────────────────────
static std::mutex g_web_mx;
static std::chrono::steady_clock::time_point g_web_last;

static void polite() {
    std::lock_guard<std::mutex> g(g_web_mx);
    auto now = std::chrono::steady_clock::now();
    double gap = 1.5 - std::chrono::duration<double>(now - g_web_last).count();
    if (gap > 0) std::this_thread::sleep_for(std::chrono::duration<double>(gap));
    g_web_last = std::chrono::steady_clock::now();
}

struct Hit { std::string url, title, snip; };

static std::string between(const std::string& s, size_t from, const std::string& a, const std::string& b, size_t* end = nullptr) {
    size_t i = s.find(a, from);
    if (i == std::string::npos) return "";
    i += a.size();
    size_t j = s.find(b, i);
    if (j == std::string::npos) return "";
    if (end) *end = j + b.size();
    return s.substr(i, j - i);
}

static std::vector<Hit> search_engines(const std::string& query) {
    std::vector<Hit> items;
    polite();
    auto r = http::post("https://html.duckduckgo.com/html/", "q=" + q(query), "application/x-www-form-urlencoded");
    const std::string& t = r.body;
    for (size_t p = t.find("class=\"result__a\""); p != std::string::npos; p = t.find("class=\"result__a\"", p + 10)) {
        std::string href = between(t, p, "href=\"", "\"");
        size_t te = 0;
        std::string title = between(t, p, ">", "</a>", &te);
        size_t sp = t.find("class=\"result__snippet\"", p);
        size_t next = t.find("class=\"result__a\"", p + 10);
        std::string snip;
        if (sp != std::string::npos && (next == std::string::npos || sp < next)) snip = between(t, sp, ">", "</a>");
        href = str::html_unesc(href);
        size_t u = href.find("uddg=");
        if (href.find("duckduckgo.com/l/?") != std::string::npos && u != std::string::npos) {
            std::string v = href.substr(u + 5);
            size_t amp = v.find('&');
            href = str::urldec(amp == std::string::npos ? v : v.substr(0, amp));
        }
        items.push_back({href, str::html_unesc(str::strip_tags(title)), str::html_unesc(str::strip_tags(snip))});
    }
    if (items.empty()) {
        polite();
        auto b = http::get("https://www.bing.com/search?q=" + q(query) + "&count=20");
        const std::string& s = b.body;
        for (size_t p = s.find("<li class=\"b_algo\""); p != std::string::npos;) {
            size_t next = s.find("<li class=\"b_algo\"", p + 10);
            std::string seg = s.substr(p, next == std::string::npos ? std::string::npos : next - p);
            p = next;
            size_t h2 = seg.find("<h2");
            if (h2 == std::string::npos) continue;
            std::string href = str::html_unesc(between(seg, h2, "href=\"", "\""));
            std::string title = between(seg, seg.find("<a", h2), ">", "</a>");
            std::string snip = between(seg, 0, "<p", "</p>");
            size_t gt = snip.find('>');
            if (gt != std::string::npos) snip = snip.substr(gt + 1);
            if (href.find("bing.com/ck/a") != std::string::npos) {
                size_t u = href.find("&u=");
                if (u == std::string::npos) u = href.find("?u=");
                if (u == std::string::npos) continue;
                std::string v = href.substr(u + 3);
                size_t amp = v.find('&');
                if (amp != std::string::npos) v = v.substr(0, amp);
                if (!str::starts(v, "a1")) continue;
                href = hashing::b64url_decode(v.substr(2));
            }
            if (!str::starts(href, "http") || str::host_of(href).find("bing.com") != std::string::npos) continue;
            items.push_back({href, str::html_unesc(str::strip_tags(title)), str::html_unesc(str::strip_tags(snip))});
        }
    }
    return items;
}

ResultPtr web(const std::string& query_in, const Opt&) {
    std::string query = str::trim(query_in);
    auto res = std::make_shared<Result>("web", query);
    banner("Web search", query, "three searches at once · profiles · reference · news · documents · contacts in the snippets");
    std::string term = query;
    while (!term.empty() && term[0] == '"') term.erase(0, 1);
    while (!term.empty() && term.back() == '"') term.pop_back();
    bool harvest = str::starts(term, "@");
    std::string t2 = str::lower(harvest ? term.substr(1) : term);
    std::string Q = "\"" + (harvest ? t2 : term) + "\"";
    std::vector<Hit> items;
    {
        Spinner sp("searching the web three ways");
        std::vector<std::string> qs = {Q};
        if (!harvest) {
            qs.push_back(Q + " linkedin OR facebook OR instagram OR tiktok OR youtube");
            qs.push_back(Q + " filetype:pdf");
        }
        std::vector<std::vector<Hit>> got(qs.size());
        for (size_t i = 0; i < qs.size(); i++) {   // one after another: search engines block bursts
            got[i] = search_engines(qs[i]);
            if (got[i].empty() && i) { std::this_thread::sleep_for(std::chrono::milliseconds(2500)); got[i] = search_engines(qs[i]); }
            if (i == 0 && got[0].empty()) break;
        }
        std::set<std::string> seen;
        for (auto& g : got)
            for (auto& h : g) {
                std::string k = str::lower(h.url);
                while (!k.empty() && k.back() == '/') k.pop_back();
                if (seen.insert(k).second) items.push_back(h);
            }
    }
    std::vector<std::string> words;
    for (auto& w : str::split(t2, ' ')) if (!w.empty()) words.push_back(w);
    std::vector<Hit> kept;
    for (auto& it : items) {
        std::string hay = str::lower(it.url + " " + it.title + " " + it.snip);
        bool all = true;
        for (auto& w : words) if (hay.find(w) == std::string::npos) all = false;
        if (all) kept.push_back(it);
    }
    if (harvest) {
        res->section("Emails at " + t2);
        std::set<std::string> got;
        for (auto& it : kept)
            for (auto& e : find_emails(it.snip + " " + it.title))
                if (str::ends(str::lower(e), t2) && got.insert(str::lower(e)).second) res->kv("Email", str::lower(e), OK, it.url, true);
        if (got.empty()) res->kv("Notice", "no addresses at " + t2 + " in the results", DIM);
        return res;
    }
    auto host_of = [](const std::string& u) { std::string h = str::host_of(u); return str::starts(h, "www.") ? h.substr(4) : h; };
    auto any = [](const std::string& h, std::initializer_list<const char*> l) { for (auto x : l) if (h == x || str::ends(h, std::string(".") + x)) return true; return false; };
    std::map<std::string, std::vector<const Hit*>> cat;
    static const char* ORDER[] = {"Profiles and accounts", "Reference", "News and articles", "Documents", "Other pages"};
    const Hit* wiki = nullptr;
    for (auto& it : kept) {
        std::string h = host_of(it.url), lu = str::lower(it.url);
        std::string c;
        if (any(h, {"linkedin.com", "facebook.com", "instagram.com", "x.com", "twitter.com", "tiktok.com", "youtube.com", "reddit.com", "github.com", "gitlab.com",
                    "bsky.app", "threads.net", "pinterest.com", "medium.com", "substack.com", "twitch.tv", "soundcloud.com", "flickr.com", "vk.com", "t.me", "mastodon.social"}))
            c = ORDER[0];
        else if (any(h, {"wikipedia.org", "wikidata.org", "britannica.com", "baike.baidu.com", "fandom.com", "imdb.com", "crunchbase.com", "allabolag.se", "opencorporates.com"}))
            c = ORDER[1];
        else if (str::ends(lu, ".pdf") || str::ends(lu, ".docx") || str::ends(lu, ".doc") || str::ends(lu, ".xlsx") || str::ends(lu, ".pptx") || lu.find(".pdf?") != std::string::npos)
            c = ORDER[3];
        else if (rx(R"((news|times|post|herald|tribune|guardian|bbc|cnn|reuters|bloomberg|forbes|wsj|verge|techcrunch|wired|aftonbladet|expressen|svd|dn\.se|gp\.se|zdnet|arstechnica|theregister|engadget|nbc|cbs|abc|fox|sky|independent|telegraph|spiegel|lemonde))", h))
            c = ORDER[2];
        else c = ORDER[4];
        cat[c].push_back(&it);
        if (!wiki && str::ends(h, "wikipedia.org") && lu.find("/wiki/") != std::string::npos) wiki = &it;
    }
    // a Wikipedia article among the results: its summary and picture say who or what this is
    if (wiki) {
        std::string h = str::host_of(wiki->url), path = wiki->url.substr(wiki->url.find("/wiki/") + 6);
        path = path.substr(0, path.find_first_of("?#"));
        std::string lang = h.substr(0, h.find('.'));
        json sm = http::get_json("https://" + lang + ".wikipedia.org/api/rest_v1/page/summary/" + path, 10);
        if (sm.is_object() && sm.contains("title")) {
            res->section("Who or what this is (Wikipedia)");
            res->kv("Article", sm.value("title", ""), OK, sm.contains("content_urls") ? sm["content_urls"].value("desktop", json::object()).value("page", wiki->url) : wiki->url, true);
            if (!sm.value("description", "").empty()) res->kv("In short", sm.value("description", ""), ACCENT, "", true);
            std::string ex = sm.value("extract", "");
            if (!ex.empty()) res->kv("Summary", trunc(ex, 420));
            if (sm.contains("thumbnail") && sm["thumbnail"].is_object()) {
                auto img = http::get(sm["thumbnail"].value("source", ""), 10, 3'000'000);
                if (img.ok() && img.body.size() > 200) { res->avatar = img.body; res->avatar_from = "Wikipedia"; }
            }
        }
    }
    int total = 0;
    for (auto c : ORDER) {
        auto it = cat.find(c);
        if (it == cat.end()) continue;
        res->section(std::string(c) + " (" + std::to_string(it->second.size()) + ")");
        int n = 0;
        for (auto* h : it->second) {
            if (n++ >= 12) break;
            std::string title = trunc(h->title, 80), snip = trunc(h->snip, 160);
            res->kv(host_of(h->url).empty() ? "result" : host_of(h->url), title + (snip.empty() ? "" : " — " + snip), TEXT, h->url, c == std::string(ORDER[0]) || c == std::string(ORDER[1]));
            total++;
        }
    }
    // contact details that the snippets themselves show
    std::set<std::string> emails, phones;
    for (auto& it : kept) {
        for (auto& e : find_emails(it.snip + " " + it.title)) emails.insert(str::lower(e));
        std::smatch m;
        std::string s = it.snip;
        static const std::regex PH(R"((\+\d{1,3}[\s.-]?\(?\d{1,4}\)?([\s.-]?\d{2,4}){2,4}))");
        for (auto b = std::sregex_iterator(s.begin(), s.end(), PH); b != std::sregex_iterator() && phones.size() < 10; ++b) phones.insert(str::trim((*b)[1].str()));
    }
    if (!emails.empty() || !phones.empty()) {
        res->section("Contact details in the results");
        for (auto& e : emails) res->kv("Email", e, OK, "omnisight://email/" + http::q(e), true);
        for (auto& p : phones) res->kv("Phone", p, OK, "omnisight://phone/" + http::q(p), true);
    }
    if (kept.empty()) res->kv("Notice", "no web results: search engines may be rate-limiting this IP (try again in a few minutes)", WARN);
    else res->note(std::to_string(kept.size()) + " results that contain every word, from " + std::to_string(items.size()) + " found by three searches.", DIM);
    std::string qq = http::q(Q);
    res->pivots({{"Google", "https://www.google.com/search?q=" + qq}, {"Bing", "https://www.bing.com/search?q=" + qq},
                 {"DuckDuckGo", "https://duckduckgo.com/?q=" + qq}, {"Yandex", "https://yandex.com/search/?text=" + qq},
                 {"Google News", "https://news.google.com/search?q=" + qq}, {"→ Dork builder", "omnisight://dorks/" + http::q(term)}});
    return res;
}

// ── 1. USERNAME ──────────────────────────────────────────────────────────────
static const char* const NOTABLE[] = {"GitHub",    "GitLab",    "Reddit",  "X / Twitter", "Twitter",   "Instagram", "YouTube",  "TikTok",
                                "Facebook",  "LinkedIn",  "Twitch",  "Steam",       "Telegram",  "Discord",   "Mastodon", "Bluesky",
                                "Keybase",   "HackerNews", "Medium", "Spotify",     "SoundCloud", "Pinterest", "Tumblr",  "Flickr",
                                "Docker Hub", "PyPI",     "npm",     "StackOverflow", "Patreon",  "Kick",      "Snapchat", "VK"};

// ── avatars in the console ───────────────────────────────────────────────────
// A decoded picture, 3 bytes per pixel.
struct Pic {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    bool ok() const { return w > 0 && h > 0 && px.size() >= (size_t)w * h * 3; }
    const unsigned char* at(int x, int y) const { return px.data() + ((size_t)y * w + x) * 3; }
};

static Pic decode_pic(const std::string& data) {
    Pic p;
    int w = 0, h = 0, comp = 0;
    unsigned char* raw = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &comp, 3);
    if (!raw) return p;
    if (w > 0 && h > 0) {
        p.w = w;
        p.h = h;
        p.px.assign(raw, raw + (size_t)w * h * 3);
    }
    stbi_image_free(raw);
    return p;
}

// Box-average down to the wanted size: every source pixel contributes, so a 900×900
// photo shrunk to 96×96 stays smooth instead of going speckled like nearest-neighbour.
static Pic resize_pic(const Pic& s, int tw, int th) {
    Pic d;
    if (!s.ok() || tw <= 0 || th <= 0) return d;
    d.w = tw;
    d.h = th;
    d.px.assign((size_t)tw * th * 3, 0);
    // crop to a centred square first, so a portrait is not squashed
    int side = std::min(s.w, s.h), ox = (s.w - side) / 2, oy = (s.h - side) / 2;
    for (int y = 0; y < th; y++)
        for (int x = 0; x < tw; x++) {
            int x0 = ox + x * side / tw, x1 = std::max(x0 + 1, ox + (x + 1) * side / tw);
            int y0 = oy + y * side / th, y1 = std::max(y0 + 1, oy + (y + 1) * side / th);
            long r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < std::min(s.h, y1); yy++)
                for (int xx = x0; xx < std::min(s.w, x1); xx++) {
                    const unsigned char* p = s.at(xx, yy);
                    r += p[0];
                    g += p[1];
                    b += p[2];
                    n++;
                }
            unsigned char* o = d.px.data() + ((size_t)y * tw + x) * 3;
            o[0] = (unsigned char)(n ? r / n : 0);
            o[1] = (unsigned char)(n ? g / n : 0);
            o[2] = (unsigned char)(n ? b / n : 0);
        }
    return d;
}

// Sixel: the real picture, drawn by the terminal itself. Each sixel character carries six
// vertical pixels of one colour, so the image is emitted in bands of six rows.
// Median cut: split the colours actually in this picture into N boxes and take the average of
// each, so a face gets a palette of its own skin tones instead of a fixed cube's nearest guesses.
static std::vector<ui::RGB> palette_for(const Pic& p, int want) {
    std::vector<std::array<unsigned char, 3>> all;
    all.reserve((size_t)p.w * p.h);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const unsigned char* q = p.at(x, y);
            all.push_back({q[0], q[1], q[2]});
        }
    struct Box {
        size_t lo, hi;
        int widest = 0, span = 0;
    };
    auto measure = [&](Box& b) {
        int mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
        for (size_t i = b.lo; i < b.hi; i++)
            for (int k = 0; k < 3; k++) {
                mn[k] = std::min<int>(mn[k], all[i][k]);
                mx[k] = std::max<int>(mx[k], all[i][k]);
            }
        b.span = 0;
        for (int k = 0; k < 3; k++)
            if (mx[k] - mn[k] >= b.span) {
                b.span = mx[k] - mn[k];
                b.widest = k;
            }
    };
    std::vector<Box> boxes{{0, all.size(), 0, 0}};
    measure(boxes[0]);
    while ((int)boxes.size() < want) {
        size_t pick = 0;
        int best = 0;
        for (size_t i = 0; i < boxes.size(); i++)
            if (boxes[i].span > best && boxes[i].hi - boxes[i].lo > 1) {
                best = boxes[i].span;
                pick = i;
            }
        if (!best) break;
        Box& b = boxes[pick];
        int k = b.widest;
        size_t mid = b.lo + (b.hi - b.lo) / 2;
        std::nth_element(all.begin() + b.lo, all.begin() + mid, all.begin() + b.hi,
                         [k](const auto& x, const auto& y) { return x[k] < y[k]; });
        Box right{mid, b.hi, 0, 0};
        b.hi = mid;
        measure(b);
        measure(right);
        boxes.push_back(right);
    }
    std::vector<ui::RGB> pal;
    for (auto& b : boxes) {
        long s[3] = {0, 0, 0};
        for (size_t i = b.lo; i < b.hi; i++)
            for (int k = 0; k < 3; k++) s[k] += all[i][k];
        long n = (long)(b.hi - b.lo);
        if (!n) continue;
        pal.push_back({int(s[0] / n), int(s[1] / n), int(s[2] / n)});
    }
    if (pal.empty()) pal.push_back({0, 0, 0});
    return pal;
}

static std::string sixel(const Pic& p) {
    if (!p.ok()) return "";
    std::vector<ui::RGB> pal = palette_for(p, 200);
    const int NP = (int)pal.size();
    // map every pixel to its nearest palette entry once
    std::vector<unsigned char> idx((size_t)p.w * p.h, 0);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const unsigned char* q = p.at(x, y);
            long best = -1;
            int bi = 0;
            for (int i = 0; i < NP; i++) {
                long dr = q[0] - pal[i].r, dg = q[1] - pal[i].g, db = q[2] - pal[i].b;
                long d = dr * dr + dg * dg + db * db;
                if (best < 0 || d < best) {
                    best = d;
                    bi = i;
                }
            }
            idx[(size_t)y * p.w + x] = (unsigned char)bi;
        }
    auto reg = [&](int x, int y) { return (int)idx[(size_t)y * p.w + x]; };
    std::string out = "\x1bP0;1;0q\"1;1;" + std::to_string(p.w) + ";" + std::to_string(p.h);
    std::vector<char> used((size_t)NP, 0);
    for (unsigned char v : idx) used[v] = 1;
    char buf[64];
    for (int i = 0; i < NP; i++) {
        if (!used[i]) continue;
        snprintf(buf, sizeof buf, "#%d;2;%d;%d;%d", i, pal[i].r * 100 / 255, pal[i].g * 100 / 255, pal[i].b * 100 / 255);
        out += buf;
    }
    for (int band = 0; band * 6 < p.h; band++) {
        bool first = true;
        for (int i = 0; i < NP; i++) {
            if (!used[i]) continue;
            // the run of sixel characters this colour contributes to this band
            std::string run;
            bool any = false;
            char prev = 0;
            int rep = 0;
            auto flush = [&] {
                if (!rep) return;
                if (rep > 3) {
                    snprintf(buf, sizeof buf, "!%d%c", rep, prev);
                    run += buf;
                } else
                    run.append((size_t)rep, prev);
                rep = 0;
            };
            for (int x = 0; x < p.w; x++) {
                int bits = 0;
                for (int k = 0; k < 6; k++) {
                    int y = band * 6 + k;
                    if (y < p.h && reg(x, y) == i) bits |= 1 << k;
                }
                char ch = (char)(0x3F + bits);
                if (bits) any = true;
                if (ch == prev)
                    rep++;
                else {
                    flush();
                    prev = ch;
                    rep = 1;
                }
            }
            flush();
            if (!any) continue;
            if (!first) out += '$';   // back to the left edge, same band
            first = false;
            snprintf(buf, sizeof buf, "#%d", i);
            out += buf;
            out += run;
        }
        out += '-';   // next band
    }
    return out + "\x1b\\";
}

// Fallback for terminals with no sixel: each cell holds two pixels, the upper half block ▀
// in the foreground colour with the cell background showing through underneath.
static std::vector<std::string> block_rows(const Pic& src, int cols, int rows) {
    Pic p = resize_pic(src, cols, rows * 2);
    if (!p.ok()) return {};
    std::vector<std::string> out;
    char buf[48];
    for (int r = 0; r < rows; r++) {
        std::string line;
        for (int c = 0; c < cols; c++) {
            const unsigned char* t = p.at(c, r * 2);
            const unsigned char* b = p.at(c, r * 2 + 1);
            snprintf(buf, sizeof buf, "\x1b[38;2;%d;%d;%dm\x1b[48;2;%d;%d;%dm", t[0], t[1], t[2], b[0], b[1], b[2]);
            line += buf;
            line += "▀";
        }
        out.push_back(line + ui::RESET);
    }
    return out;
}

// When no site publishes a picture, draw a marker from the name itself, so the slot is never
// empty — a symmetric 5×5 pattern in the sakura palette. It is generated, not a photo, and said so.
static Pic identicon(const std::string& user, int size) {
    std::string h = hashing::sha256(str::lower(user));
    if (h.size() < 20) h.resize(20, '\0');
    auto by = [&](int i) { return (unsigned char)h[(size_t)i % h.size()]; };
    ui::RGB ink{255, 121, 176}, bg{40, 18, 30};
    ink.r = 200 + by(0) % 56;
    ink.g = 70 + by(1) % 120;
    ink.b = 140 + by(2) % 110;
    Pic p;
    p.w = p.h = size;
    p.px.assign((size_t)size * size * 3, 0);
    bool cell[5][5] = {};
    for (int x = 0; x < 3; x++)
        for (int y = 0; y < 5; y++) {
            bool on = (by(3 + x * 5 + y) & 0x3) > 1;
            cell[y][x] = cell[y][4 - x] = on;
        }
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int gx = std::min(4, x * 5 / size), gy = std::min(4, y * 5 / size);
            ui::RGB col = cell[gy][gx] ? ink : bg;
            unsigned char* o = p.px.data() + ((size_t)y * size + x) * 3;
            o[0] = (unsigned char)col.r;
            o[1] = (unsigned char)col.g;
            o[2] = (unsigned char)col.b;
        }
    return p;
}

// Does this decode to a picture of a person rather than a site banner or a 1px spacer?
static bool plausible_avatar(const std::string& data) {
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &comp)) return false;
    if (w < 32 || h < 32) return false;
    double ratio = (double)w / h;
    return ratio > 0.55 && ratio < 1.8;   // avatars are square-ish; banners and logos are wide
}

// og:image is what a site tells Facebook to show for a profile — on most of them that is the avatar
static std::string og_image(const std::string& html, const std::string& page_url) {
    static const char* KEYS[] = {"og:image:secure_url", "og:image", "twitter:image", "twitter:image:src"};
    for (const char* key : KEYS) {
        size_t pos = 0;
        while ((pos = html.find(key, pos)) != std::string::npos) {
            size_t tag = html.rfind('<', pos);
            size_t end = html.find('>', pos);
            pos += strlen(key);
            if (tag == std::string::npos || end == std::string::npos || end - tag > 600) continue;
            std::string el = html.substr(tag, end - tag);
            size_t c = el.find("content=");
            if (c == std::string::npos) continue;
            c += 8;
            if (c >= el.size()) continue;
            char quote = el[c];
            if (quote != '"' && quote != '\'') continue;
            size_t stop = el.find(quote, c + 1);
            if (stop == std::string::npos) continue;
            std::string u = str::html_unesc(str::trim(el.substr(c + 1, stop - c - 1)));
            if (u.size() > 8 && u.find("://") == std::string::npos) u = http::urljoin(page_url, u);
            if (str::starts(u, "http")) return u;
        }
    }
    return "";
}

// Some profile pages carry no og:image but do embed the avatar in their page JSON.
static std::string json_avatar(const std::string& html) {
    static const char* KEYS[] = {"\"avatar\":\"", "\"avatarUrl\":\"", "\"avatar_url\":\"", "\"profile_image_url_https\":\"",
                                 "\"profile_image_url\":\"", "\"profilePicture\":\"", "\"profile_pic_url\":\"",
                                 "\"imageMediumUrl\":\"", "\"image_large_url\":\"", "\"thumbnailUrl\":\""};
    for (const char* key : KEYS) {
        size_t pos = html.find(key);
        if (pos == std::string::npos) continue;
        pos += strlen(key);
        size_t stop = html.find('"', pos);
        if (stop == std::string::npos || stop - pos > 500) continue;
        std::string u = str::replace_all(html.substr(pos, stop - pos), "\\/", "/");
        u = str::html_unesc(u);
        if (str::starts(u, "//")) u = "https:" + u;
        if (str::starts(u, "http")) return u;
    }
    // YouTube hides the channel picture in an avatarViewModel block
    size_t av = html.find("avatarViewModel");
    if (av != std::string::npos) {
        size_t u = html.find("\"url\":\"", av);
        if (u != std::string::npos && u - av < 400) {
            u += 7;
            size_t stop = html.find('"', u);
            if (stop != std::string::npos && stop - u < 400) {
                std::string s = str::replace_all(html.substr(u, stop - u), "\\/", "/");
                if (str::starts(s, "//")) s = "https:" + s;
                if (str::starts(s, "http")) return s;
            }
        }
    }
    return "";
}

// How much picture is actually in this picture. A site's default tile — YouTube's coloured
// square with one letter, Gravatar's mystery head — is nearly all one colour, so the share
// taken by the commonest colour tells a real photograph from a placeholder.
static double detail_score(const Pic& src) {
    Pic p = resize_pic(src, 32, 32);
    if (!p.ok()) return -1;
    std::map<int, int> hist;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const unsigned char* q = p.at(x, y);
            hist[(q[0] >> 4 << 8) | (q[1] >> 4 << 4) | (q[2] >> 4)]++;
        }
    int top = 0;
    for (auto& kv : hist) top = std::max(top, kv.second);
    double dominant = (double)top / (p.w * p.h);
    return (1.0 - dominant) * 100.0 + std::min<double>(60, (double)hist.size());
}

// Returns the raw image bytes of the best avatar found, and names where it came from.
static std::string fetch_avatar(const std::string& user, const std::set<std::string>& sites, const std::string& email,
                                const std::vector<std::pair<std::string, std::string>>& profiles, std::string& from) {
    // 1. services that publish an avatar at a predictable address
    std::vector<std::pair<std::string, std::string>> direct;
    if (sites.count("GitHub") || sites.empty()) direct.push_back({"GitHub", "https://github.com/" + q(user) + ".png?size=200"});
    if (!email.empty())
        direct.push_back({"Gravatar", "https://www.gravatar.com/avatar/" + hashing::md5(str::lower(str::trim(email))) + "?s=200&d=404"});
    if (sites.count("GitLab")) direct.push_back({"GitLab", "https://gitlab.com/" + q(user) + ".png"});
    if (sites.count("Keybase")) direct.push_back({"Keybase", "https://keybase.io/" + q(user) + "/picture?format=square_200"});
    if (sites.count("Codeberg")) direct.push_back({"Codeberg", "https://codeberg.org/" + q(user) + ".png"});
    if (sites.count("Gitea")) direct.push_back({"Gitea", "https://gitea.com/" + q(user) + ".png"});
    if (sites.count("Reddit")) {   // Reddit publishes the avatar in its own JSON, not in og:image
        json j = http::get_json("https://www.reddit.com/user/" + q(user) + "/about.json", 8);
        if (j.is_object() && j.contains("data") && j["data"].is_object()) {
            for (const char* k : {"snoovatar_img", "icon_img"}) {
                if (!j["data"].contains(k) || !j["data"][k].is_string()) continue;
                std::string u = str::html_unesc(j["data"][k].get<std::string>());
                size_t qm = u.find('?');   // strip the resizing query, it often 403s
                if (qm != std::string::npos) u = u.substr(0, qm);
                if (str::starts(u, "http")) direct.push_back({"Reddit", u});
            }
        }
    }
    // Candidates are scored rather than taken first-come, so one site's default tile does not
    // beat a real photograph published somewhere else.
    std::string best;
    double best_score = -1;
    auto consider = [&](const std::string& name, const std::string& bytes) {
        if (!plausible_avatar(bytes)) return;
        Pic p = decode_pic(bytes);
        if (!p.ok()) return;
        double s = detail_score(p);
        if (s <= best_score) return;
        best_score = s;
        best = bytes;
        from = name;
    };
    auto good_enough = [&] { return best_score >= 95; };   // plainly a photograph, stop looking

    // Everything is fetched at once, then weighed in the same order as before, so the picture
    // chosen is the same one; only the waiting overlaps.
    auto image_of = [](const std::string& url, size_t min) -> std::string {
        http::Resp r = http::get(url, 8, 3'000'000);
        std::string ctype = str::lower(r.header("content-type"));
        if (!r.ok() || r.body.size() < min) return "";
        if (!str::starts(ctype, "image/") && ctype.find("octet-stream") == std::string::npos) return "";
        return r.body;
    };
    std::vector<std::future<std::string>> dget;
    for (auto& t : direct) {
        std::string u = t.second;
        dget.push_back(std::async(std::launch::async, [u, image_of] { return ui::CANCEL ? std::string() : image_of(u, 128); }));
    }
    std::vector<std::future<std::string>> pget;
    for (size_t i = 0; i < profiles.size() && i < 16; i++) {
        std::string u = profiles[i].second;
        pget.push_back(std::async(std::launch::async, [u, image_of]() -> std::string {
            if (ui::CANCEL) return "";
            http::Resp page = http::get(u, 12, 2'500'000);
            if (!page.ok() || page.body.empty()) return "";
            std::string img = og_image(page.body, page.url.empty() ? u : page.url);
            if (img.empty()) img = json_avatar(page.body);
            if (img.empty()) return "";
            return image_of(img, 512);
        }));
    }
    // Once a picture is chosen the fetches still running are left to finish on their own thread
    // (a future from std::async waits in its destructor), so a good early answer returns at once.
    struct Reap {
        std::vector<std::future<std::string>>* a;
        std::vector<std::future<std::string>>* b;
        ~Reap() { std::thread([d = std::move(*a), p = std::move(*b)]() mutable { d.clear(); p.clear(); }).detach(); }
    } reap{&dget, &pget};
    for (size_t i = 0; i < direct.size(); i++) {
        if (ui::CANCEL) break;
        std::string b = dget[i].get();
        if (b.empty()) continue;
        consider(direct[i].first, b);
        if (good_enough()) return best;
    }
    // 2. otherwise read the picture off a profile page that was actually found
    for (size_t i = 0; i < pget.size(); i++) {
        if (ui::CANCEL) break;
        std::string b = pget[i].get();
        if (b.empty()) continue;
        consider(profiles[i].first, b);
        if (good_enough()) return best;
    }
    return best;
}

// The picture on the left, the username and what was found beside it.

static void profile_card(Result& res, const std::string& user, const std::set<std::string>& sites, const std::string& email,
                         const std::vector<std::pair<std::string, std::string>>& profiles, size_t verified, size_t unverified,
                         size_t checks) {
    if (QUIET) return;
    const ui::Gfx& g = ui::gfx();
    // a small square stamp, not the old half-page tile. With sixel five rows is plenty; with
    // half blocks a cell only carries two pixels, so seven rows keeps a face readable.
    const int ROWS = g.sixel ? 5 : 7;
    std::string from, img;
    {
        Spinner sp("fetching profile picture");
        img = fetch_avatar(user, sites, email, profiles, from);
    }
    Pic photo = img.empty() ? Pic() : decode_pic(img);
    bool generated = false;
    if (!photo.ok()) {   // nothing published anywhere: draw a marker from the name, and label it
        photo = identicon(user, 120);
        generated = true;
    }
    std::string saved;
    if (!img.empty() && photo.ok()) {
        res.avatar = img;
        res.avatar_from = from;
        // also drop the full-size picture next to the reports, so it can be opened properly —
        // a console can only ever show a thumbnail of it
        const unsigned char* b = (const unsigned char*)img.data();
        const char* ext = b[0] == 0x89 ? "png" : b[0] == 'G' ? "gif" : b[0] == 'R' ? "webp" : "jpg";
        std::string safe;
        for (char ch : user) safe += (isalnum((unsigned char)ch) || ch == '-' || ch == '_') ? ch : '_';
        std::string dir = fsx::join(fsx::app_dir(), "reports");
        fsx::mkdirs(dir);
        std::string path = fsx::join(dir, "avatar_" + safe + "." + ext);
        if (fsx::write(path, img)) saved = path;
    }
    // square: as many pixels across as five rows are tall, then the matching number of cells
    int side = ROWS * g.ch;
    const int COLS = g.sixel ? std::max(4, (side + g.cw - 1) / g.cw) : ROWS * 2;
    std::vector<std::string> pic = g.sixel ? std::vector<std::string>() : block_rows(photo, COLS, ROWS);

    // a real name and where they are, when GitHub published them
    std::string real, place, bio;
    if (sites.count("GitHub")) {
        json g = http::get_json("https://api.github.com/users/" + q(user), 8);
        if (g.is_object() && g.contains("login")) {
            auto S = [&](const char* k) { return g.contains(k) && g[k].is_string() ? g[k].get<std::string>() : std::string(); };
            real = S("name");
            place = S("location");
            bio = str::squash(str::replace_all(S("bio"), "\n", " "));
        }
    }

    int w = std::max(24, width() - COLS - 10);
    std::vector<std::string> info;
    info.push_back(wht("@" + user, true) + (real.empty() ? "" : dim("   ") + c(real, WHITE)));
    if (!place.empty()) info.push_back(dim("from ") + c(place, TEXT));
    if (!bio.empty()) info.push_back(c(trunc(bio, w), TEXT));
    info.push_back(acc(std::to_string(verified) + " verified account" + (verified == 1 ? "" : "s"), true) +
                   dim("  ·  " + std::to_string(unverified) + " unverified  ·  " + str::fmt_int(checks) + " checked"));
    info.push_back("");

    std::vector<std::string> top;
    for (const char* n : NOTABLE)
        if (sites.count(n)) top.push_back(n);
    if (!top.empty()) {
        std::string row = dim("Found on  ");
        int used = 10;
        for (size_t i = 0; i < top.size(); i++) {
            std::string piece = (used > 10 ? ", " : "") + top[i];
            if (used + (int)vlen(piece) > w && info.size() < 8) {
                info.push_back(row);
                row = std::string(10, ' ') + c(top[i], WHITE);
                used = 10 + (int)vlen(top[i]);
            } else {
                row += c(piece, WHITE);
                used += (int)vlen(piece);
            }
        }
        if (!row.empty()) info.push_back(row);
        size_t rest = sites.size() - top.size();
        if (rest) info.push_back(dim("and " + std::to_string(rest) + " smaller sites — listed below"));
    }
    if (generated)
        info.push_back(faint("no picture published — marker drawn from the name"));
    else {
        info.push_back(faint("picture from " + from));
        if (!saved.empty()) info.push_back(faint("full size: " + saved));
        if (!g.sixel)
            info.push_back(faint("drawn in blocks — this console cannot show images; Windows Terminal can"));
    }

    res.section("Profile");
    int lines = std::max((int)info.size(), ROWS);
    int indent = 4 + COLS + 2;

    if (!g.sixel) {   // half blocks go through the normal note path
        for (int i = 0; i < lines; i++) {
            std::string left = i < (int)pic.size() ? pic[i] : std::string((size_t)COLS, ' ');
            res.note(left + "  " + (i < (int)info.size() ? info[i] : ""));
        }
        return;
    }

    // The terminal draws the picture itself. Reserve the rows first so no scroll happens
    // mid-draw, stamp the image, then come back and write the text beside it.
    Pic sized = resize_pic(photo, side, side);
    std::string s = sixel(sized);
    std::string buf(1, '\n');
    buf.append((size_t)lines - 1, '\n');
    buf += "\x1b[" + std::to_string(lines) + "A";   // back to the top of the card
    buf += "\x1b""7";                               // save that spot
    buf += "    ";
    buf += s;
    buf += "\x1b""8";                               // and return to it
    for (int i = 0; i < lines; i++) {
        buf += "\x1b[" + std::to_string(indent) + "G";
        if (i < (int)info.size()) buf += info[i];
        buf += "\x1b[K\n";
    }
    out(buf.substr(0, buf.size() - 1));
}

static void enrich(Result& res, const std::string& user, const std::set<std::string>& names) {
    if (names.count("GitHub")) {
        json g = http::get_json("https://api.github.com/users/" + q(user));
        if (g.is_object() && g.contains("login")) {
            auto S = [&](const char* k) { return g.contains(k) && g[k].is_string() ? g[k].get<std::string>() : std::string(); };
            res.kv("GitHub name", S("name"), OK, "", !S("name").empty());
            res.kv("GitHub email", S("email"), OK, "", !S("email").empty());
            res.kv("GitHub company", S("company"));
            res.kv("GitHub location", S("location"), OK, "", !S("location").empty());
            res.kv("GitHub bio", trunc(str::replace_all(S("bio"), "\n", " "), 100));
            std::string blog = S("blog");
            if (!blog.empty()) {
                std::string full = str::starts(blog, "http") ? blog : "https://" + blog;
                res.kv("Website", full, OK, full, true);
            }
            if (!S("twitter_username").empty())
                res.kv("Twitter / X", S("twitter_username"), OK, "https://x.com/" + S("twitter_username"), true);
            res.kv("GitHub created", S("created_at").substr(0, 10));
            res.kv("Repos/followers", std::to_string(g.value("public_repos", 0)) + " repos · " + std::to_string(g.value("followers", 0)) + " followers");
            json ev = http::get_json("https://api.github.com/users/" + q(user) + "/events/public");
            std::set<std::string> mails;
            if (ev.is_array())
                for (auto& e : ev) {
                    if (!e.is_object() || !e.contains("payload") || !e["payload"].is_object()) continue;
                    auto& pl = e["payload"];
                    if (!pl.contains("commits") || !pl["commits"].is_array()) continue;
                    for (auto& cm : pl["commits"]) {
                        if (!cm.contains("author") || !cm["author"].is_object()) continue;
                        std::string m = cm["author"].value("email", "");
                        if (!m.empty() && m.find("noreply") == std::string::npos && is_email(m)) mails.insert(str::lower(m));
                    }
                }
            int k = 0;
            for (auto& m : mails) if (k++ < 6) res.kv("Commit email", m, OK, "", true);
        }
    }
    if (names.count("Keybase")) {
        json k = http::get_json("https://keybase.io/_/api/1.0/user/lookup.json?usernames=" + q(user) + "&fields=proofs_summary,profile");
        if (k.is_object() && k.contains("them") && k["them"].is_array() && !k["them"].empty() && k["them"][0].is_object()) {
            auto& them = k["them"][0];
            if (them.contains("profile") && them["profile"].is_object()) {
                auto& p = them["profile"];
                std::string fn = p.value("full_name", "");
                res.kv("Keybase name", fn, OK, "", !fn.empty());
                res.kv("Keybase location", p.value("location", ""));
            }
            if (them.contains("proofs_summary") && them["proofs_summary"].is_object() && them["proofs_summary"].contains("all") &&
                them["proofs_summary"]["all"].is_array()) {
                int n = 0;
                for (auto& pr : them["proofs_summary"]["all"]) {
                    if (n++ >= 12 || !pr.is_object()) break;
                    res.kv("Proof: " + pr.value("proof_type", ""), pr.value("nametag", ""), OK, pr.value("service_url", ""), true);
                }
            }
        }
    }
}

// ── v5: read the profiles that were found, like Maigret does ─────────────────
// Each public profile page carries a name, a bio, a picture and often links to the person's other
// accounts. Reading them turns "this name is taken on 30 sites" into "this is probably one person,
// called X, from Y, who also runs these accounts", and every new handle or address is a lead.
namespace v5 {
struct Page { std::string site, url, name, bio, loc, avatar; std::vector<std::pair<std::string, std::string>> links; std::vector<std::string> emails; };

std::string host_of(const std::string& u) {
    size_t s = u.find("://"), b = s == std::string::npos ? 0 : s + 3;
    size_t e = u.find_first_of("/?#:", b);
    std::string h = str::lower(u.substr(b, e == std::string::npos ? std::string::npos : e - b));
    for (const char* p : {"www.", "m.", "mobile."}) if (str::starts(h, p)) h = h.substr(strlen(p));
    return h;
}
static std::string brand_of(const std::string& host) {
    auto parts = str::split(host, '.');
    return parts.size() >= 2 ? parts[parts.size() - 2] : host;
}
static const std::vector<std::pair<std::string, std::string>> SOC = {
    {"twitter.com", "X"}, {"x.com", "X"}, {"instagram.com", "Instagram"}, {"facebook.com", "Facebook"}, {"tiktok.com", "TikTok"},
    {"youtube.com", "YouTube"}, {"github.com", "GitHub"}, {"gitlab.com", "GitLab"}, {"linkedin.com", "LinkedIn"}, {"reddit.com", "Reddit"},
    {"twitch.tv", "Twitch"}, {"t.me", "Telegram"}, {"bsky.app", "Bluesky"}, {"threads.net", "Threads"}, {"pinterest.com", "Pinterest"},
    {"soundcloud.com", "SoundCloud"}, {"steamcommunity.com", "Steam"}, {"patreon.com", "Patreon"}, {"ko-fi.com", "Ko-fi"},
    {"buymeacoffee.com", "Buy Me a Coffee"}, {"linktr.ee", "Linktree"}, {"beacons.ai", "Beacons"}, {"carrd.co", "Carrd"}, {"bio.link", "bio.link"},
    {"medium.com", "Medium"}, {"substack.com", "Substack"}, {"mastodon.social", "Mastodon"}, {"keybase.io", "Keybase"},
    {"snapchat.com", "Snapchat"}, {"vk.com", "VK"}, {"kick.com", "Kick"}, {"roblox.com", "Roblox"}, {"discord.gg", "Discord server"},
    {"spotify.com", "Spotify"}, {"behance.net", "Behance"}, {"dribbble.com", "Dribbble"}, {"deviantart.com", "DeviantArt"}, {"tumblr.com", "Tumblr"}};
std::string social_name(const std::string& host) {
    for (auto& s : SOC) if (host == s.first || str::ends(host, "." + s.first)) return s.second;
    return "";
}
// The account name in a social link: x.com/name, youtube.com/@name, name.substack.com
std::string handle_of(const std::string& url) {
    std::string h = host_of(url);
    for (const char* sub : {"substack.com", "carrd.co", "tumblr.com", "deviantart.com", "bio.link"})
        if (str::ends(h, std::string(".") + sub)) return h.substr(0, h.size() - strlen(sub) - 1);
    size_t s = url.find("://"); size_t p = url.find('/', s == std::string::npos ? 0 : s + 3);
    if (p == std::string::npos) return "";
    std::string seg = url.substr(p + 1);
    seg = seg.substr(0, seg.find_first_of("/?#"));
    if (!seg.empty() && seg[0] == '@') seg = seg.substr(1);
    if (h == "bsky.app") {   // bsky.app/profile/name.bsky.social
        size_t q2 = url.find("/profile/");
        if (q2 == std::string::npos) return "";
        seg = url.substr(q2 + 9); seg = seg.substr(0, seg.find_first_of("/?#"));
        if (str::ends(seg, ".bsky.social")) seg = seg.substr(0, seg.size() - 12);
    }
    if (h == "reddit.com" || h == "youtube.com") {   // reddit.com/user/name, youtube.com/c/name
        auto parts = str::split(url.substr(p + 1), '/');
        if (parts.size() >= 2 && (parts[0] == "user" || parts[0] == "u" || parts[0] == "c")) seg = parts[1].substr(0, parts[1].find_first_of("?#"));
        else if (h == "youtube.com" && url.find("/@") == std::string::npos) return "";
    }
    static const std::set<std::string> SKIP = {"intent", "share", "sharer", "sharer.php", "home", "login", "signup", "hashtag", "search", "explore",
        "about", "legal", "privacy", "terms", "help", "policies", "p", "watch", "channel", "i", "tos", "settings", "download", "jobs", "careers",
        "company", "pages", "groups", "events", "status", "en", "contact", "support", "blog", "dialog", "plugins", "tr", "joinchat", "s", "results"};
    if (seg.empty() || SKIP.count(str::lower(seg)) || seg.size() > 40) return "";
    for (char ch : seg) if (!isalnum((unsigned char)ch) && ch != '_' && ch != '.' && ch != '-') return "";
    return seg;
}
// "torvalds (Linus Torvalds) · GitHub" → "Linus Torvalds"; "Jane Doe (@jane) | X" → "Jane Doe"
std::string clean_name(std::string t, const std::string& user, const std::string& site) {
    for (const char* tail : {"'s profile", "’s profile", "'s Profile"}) { size_t p = t.find(tail); if (p != std::string::npos) t = t.substr(0, p); }
    // split "A | B · C :: D" and keep the first part that is not the site's own name
    std::vector<std::string> parts{t};
    for (const char* sep : {" | ", " · ", " :: ", " - ", " — ", " – ", " on ", " • "}) {
        std::vector<std::string> nx;
        for (auto& p : parts) { size_t a = 0, b; while ((b = p.find(sep, a)) != std::string::npos) { nx.push_back(p.substr(a, b - a)); a = b + strlen(sep); } nx.push_back(p.substr(a)); }
        parts = nx;
    }
    std::string brand = str::lower(brand_of(host_of("https://" + site)));
    auto squash = [](std::string s) { s = str::lower(s); s.erase(std::remove(s.begin(), s.end(), ' '), s.end()); return s; };
    t.clear();
    for (auto& p : parts) { std::string s = str::trim(p); if (!s.empty() && squash(s).find(brand) == std::string::npos && brand.find(squash(s)) == std::string::npos) { t = s; break; } }
    std::string inner;
    size_t a = t.find('('), b = t.find(')', a == std::string::npos ? 0 : a);
    if (a != std::string::npos && b != std::string::npos) { inner = str::trim(t.substr(a + 1, b - a - 1)); t = t.substr(0, a) + t.substr(b + 1); }
    t = str::trim(t);
    auto norm = [](std::string s) { s = str::lower(s); s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '@' || c == ' '; }), s.end()); return s; };
    if (norm(t) == norm(user) && !inner.empty() && norm(inner) != norm(user) && inner[0] != '@') t = inner;
    std::string lt = str::lower(t);
    if (t.empty() || norm(t) == norm(user) || t.size() > 48 || lt.find(str::lower(brand_of(host_of("https://" + site)))) != std::string::npos ||
        lt.find(str::lower(site)) != std::string::npos)
        return "";
    for (const char* bad : {"profile", "log in", "login", "sign up", "not found", "404", "error", "page", "user", "account", "just a moment", "attention required",
                            "access denied", "redirect", "home", "welcome", "loading", "make your day", "watch", "videos", "official site", "sign in"})
        if (lt.find(bad) != std::string::npos) return "";
    return t;
}
std::string json_str(const std::string& body, const std::string& key) {
    std::string needle = "\"" + key + "\":\"";
    size_t p = body.find(needle);
    if (p == std::string::npos) { needle = "\"" + key + "\": \""; p = body.find(needle); }
    if (p == std::string::npos) return "";
    size_t s = p + needle.size(), e = body.find('"', s);
    if (e == std::string::npos || e - s < 2 || e - s > 60) return "";
    std::string v = body.substr(s, e - s);
    if (v.find('\\') != std::string::npos || v.find('<') != std::string::npos) return "";
    return v;
}
static bool generic_bio(const std::string& b) {
    std::string l = str::lower(b);
    for (const char* g : {"sign up", "log in to", "create an account", "join millions", "download the app", "the world's", "is a platform",
                          "welcome to", "discover ", "best place", "free online", "watch live", "get the app", "enable javascript", "cookies",
                          "one of the millions", "explore together", "check out", "on roblox", "steam community", "is on ", "has a profile", "see their"})
        if (l.find(g) != std::string::npos) return true;
    return false;
}
Page read(const std::string& site, const std::string& url, const std::string& user) {
    Page pg; pg.site = site; pg.url = url;
    http::Resp r = http::get(url, 9, 450'000);
    if (r.status != 200 || r.body.size() < 200) return pg;
    const std::string& h = r.body;
    std::string t = meta_content(h, "og:title");
    if (t.empty()) t = meta_content(h, "twitter:title");
    if (t.empty()) t = tag_text(h, "title");
    pg.name = clean_name(t, user, host_of(url));
    std::string d = meta_content(h, "og:description");
    if (d.empty()) d = meta_content(h, "description");
    if (!d.empty() && !generic_bio(d)) pg.bio = trunc(d, 220);
    for (const char* k : {"addressLocality", "location", "homeLocation"}) if (pg.loc.empty()) pg.loc = json_str(h, k);
    if (str::lower(pg.loc) == "null" || str::lower(pg.loc) == "none") pg.loc.clear();
    pg.avatar = meta_content(h, "og:image");
    std::string own = host_of(url), ownb = brand_of(own);
    std::set<std::string> seen;
    size_t lim = std::min<size_t>(h.size(), 450'000);
    {   // the site's own footer ("follow us on …") is not the person's
        std::string low = str::lower(h.substr(0, lim));
        size_t f = low.find("<footer");
        if (f != std::string::npos && f > lim / 3) lim = f;
    }
    for (size_t p = h.find("href=", 0); p != std::string::npos && p < lim && pg.links.size() < 12; p = h.find("href=", p + 5)) {
        char qc = p + 5 < h.size() ? h[p + 5] : 0;
        if (qc != '"' && qc != '\'') continue;
        size_t e = h.find(qc, p + 6);
        if (e == std::string::npos || e - p > 400) continue;
        std::string u = str::html_unesc(h.substr(p + 6, e - p - 6));
        if (str::starts(str::lower(u), "mailto:")) {
            std::string m = str::lower(u.substr(7, u.find('?') == std::string::npos ? std::string::npos : u.find('?') - 7));
            if (is_email(m) && brand_of(m.substr(m.find('@') + 1)) != ownb && std::find(pg.emails.begin(), pg.emails.end(), m) == pg.emails.end()) pg.emails.push_back(m);
            continue;
        }
        if (!str::starts(u, "http")) continue;
        std::string hh = host_of(u);
        if (hh == own || brand_of(hh) == ownb) continue;
        size_t ts = h.rfind('<', p), te = h.find('>', p);
        std::string tag = ts != std::string::npos && te != std::string::npos ? str::lower(h.substr(ts, te - ts)) : "";
        bool me = tag.find("rel=\"me") != std::string::npos || tag.find(" me\"") != std::string::npos || tag.find("rel='me") != std::string::npos;
        std::string sn = social_name(hh), hd = handle_of(u);
        if (sn.empty() && !me) continue;
        std::string lhd = str::lower(hd);
        if (!sn.empty() && (hd.empty() || lhd.find(ownb) != std::string::npos || (lhd.size() >= 4 && ownb.find(lhd) != std::string::npos) ||
                            lhd == str::lower(brand_of(hh))))
            continue;   // the site's own accounts (docker.run on Docker Hub, rubygems on RubyGems)
        std::string key = str::lower(u);
        while (!key.empty() && key.back() == '/') key.pop_back();
        if (!seen.insert(key).second) continue;
        pg.links.push_back({sn.empty() ? "Website" : sn, u});
    }
    for (auto& w : str::split(pg.bio, ' ')) {   // addresses written in the bio itself
        std::string m = str::lower(str::trim(w));
        while (!m.empty() && std::string(".,;:)!").find(m.back()) != std::string::npos) m.pop_back();
        if (is_email(m) && std::find(pg.emails.begin(), pg.emails.end(), m) == pg.emails.end()) pg.emails.push_back(m);
    }
    return pg;
}
// Maigret --permute: the same person often keeps a close variant of the name elsewhere.
std::vector<std::string> variants(const std::string& user) {
    std::vector<std::string> v, parts;
    std::string cur;
    for (char ch : user) { if (ch == '.' || ch == '_' || ch == '-') { if (!cur.empty()) parts.push_back(cur); cur.clear(); } else cur += ch; }
    if (!cur.empty()) parts.push_back(cur);
    auto add = [&](const std::string& s) { if (s.size() >= 3 && str::lower(s) != str::lower(user) && std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s); };
    if (parts.size() > 1) {
        for (const char* j : {"", ".", "_", "-"}) add(str::join(parts, j));
        std::vector<std::string> rev(parts.rbegin(), parts.rend());
        add(str::join(rev, "")); add(str::join(rev, "_"));
    }
    std::string base = user;
    while (!base.empty() && isdigit((unsigned char)base.back())) base.pop_back();
    if (base.size() >= 3 && base != user) add(base);
    std::string b = parts.size() > 1 ? str::join(parts, "") : base.size() >= 3 ? base : user;
    for (auto s : {b + "_", "_" + b, "real" + b, "the" + b, b + "official", "its" + b, b + "x", "x" + b}) add(s);
    if (v.size() > 10) v.resize(10);
    return v;
}
}   // namespace v5

ResultPtr username(const std::string& in, const Opt& opt) {
    std::string user = str::trim(in);
    while (!user.empty() && user[0] == '@') user.erase(0, 1);
    auto res = std::make_shared<Result>("username", user);
    auto st = lookup::stats();
    std::string sc = opt.scope.empty() ? lookup::CFG.scope : opt.scope;
    banner("Username search", user,
           "Sherlock " + std::to_string(st.sherlock) + " + Maigret " + str::fmt_int(st.maigret) + " sites + Consensus " + str::fmt_int(st.consensus + st.user_rules) +
               " checks · scope: " + sc);
    std::vector<lookup::Row> rows;
    {
        Spinner sp("starting lookups");
        rows = lookup::search_username(user, [&](int done, int total, int found, const std::string& msg) {
            sp.update(!msg.empty() ? msg : "checked " + str::fmt_int(done) + "/" + str::fmt_int(total) + " · " + std::to_string(found) + " found");
        }, sc);
    }
    std::vector<const lookup::Row*> verified, unverified;
    int fps = 0, blocked = 0;
    for (auto& r : rows) {
        if (r.status == lookup::FOUND) (r.verified ? verified : unverified).push_back(&r);
        else if (r.status == lookup::FALSE_POS) fps++;
        else if (r.status == lookup::BLOCKED || r.status == lookup::LIMITED) blocked++;
    }
    auto by_name = [](const lookup::Row* a, const lookup::Row* b) {
        bool sa = a->source == "sherlock", sb = b->source == "sherlock";
        if (sa != sb) return sa;
        return str::lower(a->name) < str::lower(b->name);
    };
    std::sort(verified.begin(), verified.end(), by_name);
    std::sort(unverified.begin(), unverified.end(), by_name);
    std::set<std::string> found_sites;
    for (auto* x : verified) found_sites.insert(x->name);
    std::string seed_email;
    for (auto* x : verified)
        for (auto& e : x->extra)
            if (seed_email.empty() && is_email(e.second)) seed_email = e.second;
    std::vector<std::pair<std::string, std::string>> profile_urls;
    for (auto* x : verified) profile_urls.push_back({x->name, x->url});
    for (auto* x : unverified) profile_urls.push_back({x->name, x->url});
    std::stable_sort(profile_urls.begin(), profile_urls.end(), [](const auto& a, const auto& b) {
        auto score = [](const std::string& n) {
            for (size_t i = 0; i < sizeof(NOTABLE) / sizeof(*NOTABLE); i++)
                if (n == NOTABLE[i]) return (int)i;
            return 99;
        };
        return score(a.first) < score(b.first);
    });
    profile_card(*res, user, found_sites, seed_email, profile_urls, verified.size(), unverified.size(), rows.size());

    res->section("Profile probes");
    std::set<std::string> shown;   // the site lists overlap ("RubyGems" and "Rubygems"): one row each
    for (auto* x : verified) {
        if (!shown.insert(str::lower(x->name)).second) continue;
        std::string url = x->url, val = x->url;
        if (str::starts(url, "https://api.mojang.com/users/profiles/minecraft/")) url = val = "https://namemc.com/profile/" + user;
        else if (str::lower(url).find(str::lower(user)) == std::string::npos)   // e.g. Discord: taken, but no page to link
            val = "username is taken (no public profile page)";
        res->kv(x->name, val, OK, url, true);
        for (auto& e : x->extra) {
            std::string k = str::lower(e.first);
            res->kv("  " + e.first, e.second, TEXT, "", k == "name" || k == "full name" || k == "location");
        }
    }
    if (verified.empty()) res->note("No verified accounts.");
    res->note(std::to_string(verified.size()) + " verified · " + std::to_string(unverified.size()) + " unverified · " +
                  std::to_string(fps) + " false positives removed · " + std::to_string(blocked) + " blocked · " +
                  str::fmt_int(rows.size()) + " checks run",
              ACCENT);
    if (!unverified.empty()) {
        res->section("Unverified (site blocked the control check)");
        int n = 0;
        for (auto* x : unverified) if (n++ < 40) res->kv(x->name, x->url, WARN, x->url);
    }
    // v5: open the profiles that were found and read who is behind them
    {
        std::vector<std::pair<std::string, std::string>> todo;
        std::set<std::string> hosts;
        for (auto& pu : profile_urls) {
            if (todo.size() >= 16) break;
            bool ver = std::any_of(verified.begin(), verified.end(), [&](auto* x) { return x->url == pu.second; });
            if (!ver || str::lower(pu.second).find(str::lower(user)) == std::string::npos || str::contains(pu.second, "/api/") || str::contains(pu.second, "api.")) continue;
            if (!hosts.insert(v5::host_of(pu.second)).second) continue;
            todo.push_back(pu);
        }
        std::vector<v5::Page> pages(todo.size());
        if (!todo.empty()) {
            Spinner sp("reading " + std::to_string(todo.size()) + " profiles for names, bios and linked accounts");
            parallel_for((int)todo.size(), 8, [&](int i) { pages[i] = v5::read(todo[i].first, todo[i].second, user); });
        }
        struct Tally { std::string shown; std::vector<std::string> sites; };
        std::map<std::string, Tally> nm, lc;
        std::map<std::string, std::pair<std::string, std::vector<std::string>>> links;   // url → platform, found on
        std::map<std::string, std::vector<std::string>> mails, handles;
        std::string avatar, avatar_site;
        json jp = json::array();
        for (auto& p : pages) {
            if (!p.name.empty()) { auto& t = nm[str::lower(p.name)]; if (t.shown.empty()) t.shown = p.name; t.sites.push_back(p.site); }
            if (!p.loc.empty()) { auto& t = lc[str::lower(p.loc)]; if (t.shown.empty()) t.shown = p.loc; t.sites.push_back(p.site); }
            if (avatar.empty() && !p.avatar.empty() && str::starts(p.avatar, "http")) { avatar = p.avatar; avatar_site = p.site; }
            // a site's own accounts (its "follow us" and source-code links) sit on every profile page, not just this person's
            static const std::set<std::string> SITE_OWN = {"otwcode", "transformativeworks", "otw_news", "ao3_status", "ao3org", "github", "twitter", "x",
                "instagram", "facebook", "youtube", "tiktok", "discord", "reddit", "telegram", "medium", "patreon", "share", "intent", "home", "login", "signup"};
            for (auto& l : p.links) {
                std::string hd = v5::handle_of(l.second);
                if (!hd.empty() && SITE_OWN.count(str::lower(hd))) continue;
                auto& e = links[l.second]; e.first = l.first; e.second.push_back(p.site);
                if (!hd.empty() && str::lower(hd) != str::lower(user) && l.first != "Website") handles[hd].push_back(p.site);
            }
            for (auto& m : p.emails) mails[m].push_back(p.site);
            if (!p.name.empty() || !p.bio.empty() || !p.links.empty())
                jp.push_back({{"site", p.site}, {"url", p.url}, {"name", p.name}, {"bio", p.bio}, {"location", p.loc}, {"links", (int)p.links.size()}});
        }
        auto ranked = [](std::map<std::string, Tally>& m) {
            std::vector<Tally> v;
            for (auto& x : m) v.push_back(x.second);
            std::sort(v.begin(), v.end(), [](const Tally& a, const Tally& b) { return a.sites.size() > b.sites.size(); });
            return v;
        };
        auto names_r = ranked(nm), locs_r = ranked(lc);
        int read_ok = (int)jp.size();
        if (!todo.empty()) {
            res->section("Identity (read from the profiles)");
            if (!names_r.empty()) {
                auto& t = names_r[0];
                res->kv("Most likely name", t.shown + "  ·  on " + std::to_string(t.sites.size()) + (t.sites.size() == 1 ? " site: " : " sites: ") + str::join(t.sites, ", "),
                        t.sites.size() > 1 ? OK : ACCENT, "", true);
                for (size_t i = 1; i < names_r.size() && i < 6; i++)
                    res->kv("Also shown as", names_r[i].shown + "  ·  " + str::join(names_r[i].sites, ", "));
            } else
                res->kv("Name", "no real name on the profiles that could be read", DIM);
            for (size_t i = 0; i < locs_r.size() && i < 4; i++)
                res->kv("Location", locs_r[i].shown + "  ·  " + str::join(locs_r[i].sites, ", "), ACCENT, "", true);
            if (!avatar.empty()) res->kv("Profile picture", avatar_site, TEXT, avatar);
            std::string conf = names_r.empty() ? "low: no names to compare" : names_r[0].sites.size() >= 3 ? "high: the same name on " + std::to_string(names_r[0].sites.size()) + " sites"
                               : names_r[0].sites.size() == 2 ? "medium: the same name on 2 sites" : "low: names differ between sites, they may be different people";
            res->kv("Same person?", conf, names_r.empty() || names_r[0].sites.size() < 2 ? WARN : OK);
            res->note("Read " + std::to_string(read_ok) + " of " + std::to_string(todo.size()) + " profile pages. Matching names across sites is a lead, not proof.", ACCENT);
            if (!links.empty() || !mails.empty() || !handles.empty()) {
                res->section("Leads found in the profiles");
                for (auto& m : mails) res->kv("Email", m.first + "  ·  from " + str::join(m.second, ", "), OK, "omnisight://email/" + m.first, true);
                int n = 0;
                for (auto& l : links) if (n++ < 24) res->kv(l.second.first, l.first, OK, l.first, true);
                std::set<std::string> done_h;
                for (auto& h : handles)
                    if (done_h.insert(str::lower(h.first)).second && done_h.size() <= 10)
                        res->kv("Other username", h.first + "  ·  linked from " + str::join(h.second, ", "), ACCENT, "omnisight://username/" + h.first, true);
            }
            if (!jp.empty()) {
                res->section("What the profiles say");
                for (auto& p : jp) {
                    std::string s = p["name"].get<std::string>(), b = p["bio"].get<std::string>(), l = p["location"].get<std::string>();
                    std::string v = s.empty() ? b : b.empty() ? s : s + " — " + b;
                    if (!l.empty()) v += "  (" + l + ")";
                    if (!v.empty()) res->kv(p["site"].get<std::string>(), v, TEXT, p["url"].get<std::string>());
                }
            }
        }
        json jn = json::array(), jl = json::array();
        for (auto& t : names_r) jn.push_back({{"name", t.shown}, {"sites", t.sites}});
        for (auto& t : locs_r) jl.push_back({{"location", t.shown}, {"sites", t.sites}});
        res->data["identity"] = {{"names", jn}, {"locations", jl}, {"avatar", avatar}, {"pages", jp}, {"read", read_ok}, {"tried", (int)todo.size()},
                                 {"links", (int)links.size()}, {"emails", (int)mails.size()}};
    }
    const std::set<std::string>& names = found_sites;
    if (names.count("GitHub") || names.count("Keybase")) {
        res->section("Profile intelligence");
        enrich(*res, user, names);
    }
    res->section("Manual check (sites block bots)");
    for (auto& m : tables::MANUAL) {
        std::string first = str::split(m.first, ' ')[0];
        if (!names.count(first)) res->link(m.first, str::replace_all(m.second, "{}", q(user)));
    }
    res->section("Close variants to try");
    for (auto& v : v5::variants(user)) res->kv("Variant", v, TEXT, "omnisight://username/" + v);
    res->pivots({{"Google exact match", "https://www.google.com/search?q=%22" + q(user) + "%22"},
                 {"WhatsMyName web", "https://whatsmyname.app/?q=" + q(user)},
                 {"Google: profiles that mention it", "https://www.google.com/search?q=%22" + q(user) + "%22+-site%3Agithub.com+(profile+OR+account+OR+%22follow%22)"}});
    return res;
}

// ── 2. EMAIL ─────────────────────────────────────────────────────────────────
ResultPtr email(const std::string& in, const Opt&) {
    std::string addr = str::lower(str::trim(in));
    auto res = std::make_shared<Result>("email", addr);
    banner("Email investigation", addr);
    size_t at = addr.find('@');
    std::string local = at == std::string::npos ? addr : addr.substr(0, at);
    std::string dom = at == std::string::npos ? "" : addr.substr(at + 1);
    res->section("Address");
    bool valid = is_email(addr);
    res->kv("Valid syntax", valid ? "yes" : "no", valid ? OK : BAD);
    res->kv("Local part", local);
    res->kv("Domain", dom);
    std::string kind = tables::DISPOSABLE.count(dom) ? "disposable / temporary" : tables::FREE_MAIL.count(dom) ? "free webmail" : "custom / corporate";
    res->kv("Provider type", kind, kind[0] == 'd' ? BAD : TEXT);
    if (local.find('+') != std::string::npos)
        res->kv("Sub-address", "uses +tag → base: " + local.substr(0, local.find('+')) + "@" + dom, WARN);
    if ((dom == "gmail.com" || dom == "googlemail.com") && local.find('.') != std::string::npos) {
        std::string c = str::replace_all(local, ".", "");
        res->kv("Gmail canonical", c.substr(0, c.find('+')) + "@gmail.com");
    }
    std::string md5 = hashing::md5(addr);
    std::vector<std::string> mx, txt, dmarc;
    http::Resp grav;
    json rd;
    {
        Spinner sp("resolving mail servers · Gravatar · RDAP");
        auto f1 = std::async(std::launch::async, [&] { return http::dns(dom, "MX"); });
        auto f2 = std::async(std::launch::async, [&] { return http::dns(dom, "TXT"); });
        auto f3 = std::async(std::launch::async, [&] { return http::dns("_dmarc." + dom, "TXT"); });
        auto f4 = std::async(std::launch::async, [&] { return http::get("https://api.gravatar.com/v3/profiles/" + hashing::sha256(addr), 8); });
        auto f5 = std::async(std::launch::async, [&] { return tables::FREE_MAIL.count(dom) ? json() : rdap_domain(dom); });
        mx = f1.get(); txt = f2.get(); dmarc = f3.get(); grav = f4.get(); rd = f5.get();
    }
    res->section("Mail infrastructure");
    bool null_mx = mx.size() == 1 && (mx[0] == "0 ." || mx[0] == "0 " || mx[0] == "0");   // RFC 7505: "accepts no mail"
    if (null_mx) res->kv("MX", "none (null MX: this domain accepts no mail)", BAD);
    else if (!mx.empty()) {
        std::sort(mx.begin(), mx.end(), [](const std::string& a, const std::string& b) {
            auto pa = str::split(a, ' ')[0], pb = str::split(b, ' ')[0];
            return (str::is_digits(pa) ? std::stoi(pa) : 99) < (str::is_digits(pb) ? std::stoi(pb) : 99);
        });
        for (size_t i = 0; i < mx.size() && i < 6; i++) res->kv("MX", mx[i]);
        std::string prov;
        for (auto& p : tables::MX_PROVIDERS)
            for (auto& m : mx)
                if (prov.empty() && str::lower(m).find(p.first) != std::string::npos) prov = p.second;
        res->kv("Mail provider", prov.empty() ? "self-hosted / other" : prov, ACCENT);
        res->kv("Deliverable", "domain accepts mail", OK);
    } else
        res->kv("MX", "none — domain cannot receive mail", BAD);
    std::string spf;
    for (auto& t : txt) if (spf.empty() && t.find("v=spf1") != std::string::npos) spf = t;
    auto unq = [](std::string s) { s.erase(std::remove(s.begin(), s.end(), '"'), s.end()); return s; };
    res->kv("SPF", spf.empty() ? "missing" : trunc(unq(spf), 90), spf.empty() ? WARN : TEXT);
    res->kv("DMARC", dmarc.empty() ? "missing" : trunc(unq(dmarc[0]), 90), dmarc.empty() ? WARN : TEXT);
    if (rd.is_object() && rd.contains("events") && rd["events"].is_array())
        for (auto& e : rd["events"])
            if (e.value("eventAction", "") == "registration") res->kv("Domain created", e.value("eventDate", "").substr(0, 10));

    res->section("Linked accounts");
    json gj = grav.status == 200 ? grav.js() : json();
    if (gj.is_object() && gj.contains("profile_url")) {   // Gravatar v3: what the owner chose to make public
        auto gs = [&](const char* k) { return gj.contains(k) && gj[k].is_string() ? gj[k].get<std::string>() : std::string(); };
        res->kv("Gravatar", gs("display_name").empty() ? "profile found" : gs("display_name"), OK, gs("profile_url"), true);
        res->kv("Location", gs("location"));
        res->kv("Job", str::trim(gs("job_title") + (gs("company").empty() ? "" : " at " + gs("company"))));
        res->kv("Pronouns", gs("pronouns"));
        res->kv("About", trunc(gs("description"), 160));
        if (gj.contains("verified_accounts") && gj["verified_accounts"].is_array()) {
            int n = 0;
            for (auto& a : gj["verified_accounts"])
                if (a.is_object() && !a.value("is_hidden", false) && n++ < 12) res->kv("Verified " + a.value("service_label", "account"), a.value("url", ""), OK, a.value("url", ""), true);
        }
        std::string th = gs("avatar_url");
        if (!th.empty()) { res->kv("Avatar", th, TEXT, th + "?s=400"); if (res->avatar.empty()) { std::string av = http::get(th + "?s=400", 8, 2'000'000).body; if (!av.empty()) { res->avatar = av; res->avatar_from = "Gravatar"; } } }
        std::string slug = str::host_of(gs("profile_url")) == "gravatar.com" ? gs("profile_url").substr(gs("profile_url").rfind('/') + 1) : "";
        if (!slug.empty()) res->kv("Gravatar username", slug, ACCENT, "omnisight://platforms/" + http::q("gravatar:" + slug), true);
    } else
        res->note("No public Gravatar profile.");

    // v5: who used this address in public code (gitfive-style) and on public PGP keys
    if (valid) {
        json gc, gu;
        http::Resp hkp, vks;
        {
            Spinner sp("GitHub commits · GitHub profiles · PGP key servers");
            std::vector<std::pair<std::string, std::string>> GH = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
            auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://api.github.com/search/commits?per_page=50&q=author-email:" + q(addr), 15, GH); });
            auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://api.github.com/search/users?q=" + q(addr) + "+in:email", 15, GH); });
            auto f3 = std::async(std::launch::async, [&] { return http::get("https://keyserver.ubuntu.com/pks/lookup?op=index&options=mr&exact=on&search=" + q(addr), 15); });
            auto f4 = std::async(std::launch::async, [&] { return http::get("https://keys.openpgp.org/vks/v1/by-email/" + q(addr), 15); });
            gc = f1.get(); gu = f2.get(); hkp = f3.get(); vks = f4.get();
        }
        res->section("Public code (GitHub)");
        std::map<std::string, int> logins, cnames;
        std::set<std::string> repos;
        std::string first, last;
        int total = gc.is_object() ? gc.value("total_count", 0) : 0;
        if (gc.is_object() && gc.contains("items") && gc["items"].is_array())
            for (auto& it : gc["items"]) {
                if (!it.is_object()) continue;
                if (it.contains("author") && it["author"].is_object()) logins[it["author"].value("login", "")]++;
                if (it.contains("commit") && it["commit"].is_object() && it["commit"].contains("author") && it["commit"]["author"].is_object()) {
                    auto& ca = it["commit"]["author"];
                    cnames[ca.value("name", "")]++;
                    std::string d = ca.value("date", "").substr(0, 10);
                    if (d < "2005-04-07" || d > "2100") d.clear();   // before git existed: a forged date
                    if (!d.empty()) { if (first.empty() || d < first) first = d; if (d > last) last = d; }
                }
                if (it.contains("repository") && it["repository"].is_object()) repos.insert(it["repository"].value("full_name", ""));
            }
        if (gu.is_object() && gu.contains("items") && gu["items"].is_array())
            for (auto& it : gu["items"]) if (it.is_object()) logins[it.value("login", "")] += 100;
        logins.erase(""); cnames.erase(""); repos.erase("");
        if (logins.empty() && total == 0)
            res->note(gc.is_object() && gc.contains("items") ? "No public GitHub commits or profiles use this address." : "GitHub search did not answer (it allows only a few searches a minute without a key).");
        std::vector<std::pair<std::string, int>> lv(logins.begin(), logins.end());
        std::sort(lv.begin(), lv.end(), [](auto& a, auto& b) { return a.second % 100 != b.second % 100 ? a.second % 100 > b.second % 100 : a.second > b.second; });
        for (size_t i = 0; i < lv.size() && i < 6; i++) {
            auto& l = lv[i];
            int commits = l.second % 100;
            std::string how = commits ? std::to_string(commits) + " of the sampled commits" : "";
            if (l.second >= 100) how += std::string(how.empty() ? "" : " · ") + "lists the address on the profile";
            res->kv("GitHub account", l.first + "  ·  " + how, i == 0 ? OK : TEXT, "https://github.com/" + l.first, i == 0);
            res->kv("Linked username", l.first, ACCENT, "omnisight://username/" + l.first, i == 0);
        }
        std::vector<std::pair<std::string, int>> nv(cnames.begin(), cnames.end());
        std::sort(nv.begin(), nv.end(), [](auto& a, auto& b) { return a.second > b.second; });
        for (size_t i = 0; i < nv.size() && i < 4; i++) res->kv("Name on commits", nv[i].first, i == 0 ? OK : TEXT, "", i == 0);
        if (total) res->kv("Commits found", str::fmt_int(total) + (first.empty() ? "" : "  ·  sampled " + first + (last != first ? " to " + last : "")));
        if (total || !logins.empty()) res->note("Anyone can write any address into a commit, so famous addresses show up in forged repositories. Trust the account with the most commits, and check it.", WARN);
        int k = 0;
        for (auto& r : repos) if (k++ < 6) res->kv("Repository", r, TEXT, "https://github.com/" + r);

        res->section("PGP keys");
        if (vks.status == 200) res->kv("Verified key", "published on keys.openpgp.org (the owner proved they control this address)", OK, "https://keys.openpgp.org/search?q=" + q(addr), true);
        else res->kv("Verified key", vks.status == 404 ? "none on keys.openpgp.org" : "keys.openpgp.org did not answer", vks.status == 404 ? TEXT : WARN);
        std::vector<std::pair<long long, std::string>> keys;
        if (hkp.status == 200)
            for (auto& line : str::split(hkp.body, '\n')) {
                auto f = str::split(str::trim(line), ':');
                if (f.size() >= 5 && f[0] == "pub" && str::is_digits(f[4]) && !f[4].empty()) keys.push_back({std::stoll(f[4]), f[1]});
            }
        std::sort(keys.begin(), keys.end(), [](auto& a, auto& b) { return a.first > b.first; });
        std::map<std::string, int> per_day;
        auto day = [](long long t0) { std::time_t t = (std::time_t)t0; char b[16]; std::strftime(b, sizeof b, "%Y-%m-%d", std::gmtime(&t)); return std::string(b); };
        for (auto& k2 : keys) per_day[day(k2.first)]++;
        int flood = 0;
        for (auto& d : per_day) if (d.second >= 5) flood += d.second;
        if (!keys.empty()) {
            res->kv("Unverified keys", std::to_string(keys.size()) + " on keyserver.ubuntu.com (anyone can upload a key with any address)", keys.size() - flood > 0 ? TEXT : DIM);
            if (flood) res->kv("  spam", std::to_string(flood) + " were uploaded in bulk on the same day, a known key-server spam flood: ignore them", WARN);
            int shown = 0;
            for (auto& k2 : keys) {
                if (per_day[day(k2.first)] >= 5 || shown >= 4) continue;
                shown++;
                res->kv("  key", k2.second.substr(k2.second.size() > 16 ? k2.second.size() - 16 : 0) + "  ·  created " + day(k2.first), TEXT,
                        "https://keyserver.ubuntu.com/pks/lookup?op=vindex&search=0x" + k2.second);
            }
        } else if (hkp.status != 200 && hkp.status != 404) res->note("keyserver.ubuntu.com did not answer.");
    }
    res->section("Registered on (Consensus e-mail checks)");
    std::vector<lookup::Row> regs;
    {
        Spinner sp("checking account registrations");
        regs = lookup::search_email(addr, [&](int d, int t, int f, const std::string&) {
            sp.update("checking account registrations · " + std::to_string(d) + "/" + std::to_string(t) + " · " + std::to_string(f) + " found");
        });
    }
    std::vector<const lookup::Row*> hits;
    int none = 0, inc = 0;
    for (auto& r : regs) {
        if (r.status == lookup::FOUND) hits.push_back(&r);
        else if (r.status == lookup::NOT_FOUND) none++;
        else inc++;
    }
    std::sort(hits.begin(), hits.end(), [](auto* a, auto* b) { return str::lower(a->name) < str::lower(b->name); });
    for (auto* x : hits) {
        res->kv(x->name, "account exists", OK, x->url, true);
        for (auto& e : x->extra) {
            std::string k = str::lower(e.first);
            res->kv("  " + e.first, e.second, TEXT, "", k == "name" || k == "login" || k == "username");
            if ((k == "login" || k == "username") && rx(R"(^[A-Za-z0-9._\-]{3,40}$)", e.second)) res->kv("Linked username", e.second, OK, "", true);
        }
    }
    res->note(std::to_string(hits.size()) + " registered · " + std::to_string(none) + " not registered · " + std::to_string(inc) +
                  " inconclusive (of " + std::to_string(regs.size()) + " services)",
              ACCENT);
    res->kv("MD5 hash", md5);
    res->kv("SHA256 hash", hashing::sha256(addr));
    res->pivots({{"Have I Been Pwned", "https://haveibeenpwned.com/account/" + q(addr)},
                 {"Epieos (Google/accounts)", "https://epieos.com/?q=" + q(addr) + "&t=email"},
                 {"IntelligenceX", "https://intelx.io/?s=" + q(addr)},
                 {"Hunter verifier", "https://hunter.io/email-verifier/" + q(addr)},
                 {"Google exact match", "https://www.google.com/search?q=%22" + q(addr) + "%22"},
                 {"GitHub commits", "https://github.com/search?q=" + q(addr) + "&type=commits"},
                 {"→ Username module", "omnisight://username/" + local.substr(0, local.find('+'))},
                 {"→ Dark web module", "omnisight://darkweb/" + addr}});
    return res;
}

// ── 3. PHONE ─────────────────────────────────────────────────────────────────
void hitta_number(ResultPtr& res, const std::string& n0, const Opt& opt);   // further down, with the hitta.se helpers

ResultPtr phone(const std::string& in, const Opt& opt) {
    std::string raw = str::trim(in);
    std::string digits;
    for (char ch : raw) if (isdigit((unsigned char)ch)) digits += ch;
    if (str::starts(raw, "00")) digits = digits.substr(2);
    auto res = std::make_shared<Result>("phone", raw);
    banner("Phone number lookup", raw);
    res->section("Number");
    std::string cc, country;
    if (raw[0] == '+' || str::starts(raw, "00"))
        for (int n : {4, 3, 2, 1}) {
            auto it = tables::CALLING_CODES.find(digits.substr(0, n));
            if ((int)digits.size() >= n && it != tables::CALLING_CODES.end()) { cc = it->first; country = it->second; break; }
        }
    std::string e164 = cc.empty() ? digits : "+" + digits;
    std::string se_area, se_rest;   // filled for Swedish numbers: 08 / 405 10 00
    res->kv("Digits", digits);
    res->kv("E.164", cc.empty() ? "unknown — add +countrycode" : e164, cc.empty() ? WARN : TEXT);
    if (!cc.empty()) {
        std::string national = digits.substr(cc.size());
        res->kv("Calling code", "+" + cc);
        res->kv("Country / region", country, ACCENT);
        res->kv("National number", national);
        bool ok = national.size() >= 6 && national.size() <= 12;
        res->kv("Length check", ok ? "plausible" : "unusual length", ok ? OK : WARN);
        // NANP: area code hints
        if (cc == "1" && national.size() == 10) {
            res->kv("Area code", national.substr(0, 3));
            res->kv("Format", "(" + national.substr(0, 3) + ") " + national.substr(3, 3) + "-" + national.substr(6));
        }
        if (cc == "44" && !national.empty()) {
            char k = national[0];
            res->kv("Type", k == '7' ? "mobile" : k == '1' || k == '2' ? "geographic landline" : k == '3' ? "non-geographic (03)" :
                            k == '8' ? "freephone / special rate (08)" : k == '9' ? "premium rate (09)" : "other", k == '9' ? WARN : TEXT);
        }
        if (cc == "46" && national.size() >= 7) {   // Sweden: type, area and the directory owner
            std::string n0 = "0" + national;
            static const std::vector<std::pair<const char*, const char*>> AREA = {
                {"0920", "Luleå"}, {"0980", "Kiruna"}, {"0910", "Skellefteå"}, {"0660", "Örnsköldsvik"}, {"0470", "Växjö"}, {"0480", "Kalmar"},
                {"0455", "Karlskrona"}, {"0498", "Visby (Gotland)"}, {"0300", "Kungsbacka"}, {"0520", "Trollhättan"}, {"0522", "Uddevalla"},
                {"0500", "Skövde"}, {"0510", "Lidköping"}, {"0150", "Katrineholm"}, {"0155", "Nyköping"}, {"0171", "Enköping"}, {"0240", "Ludvika"},
                {"0250", "Mora"}, {"0270", "Söderhamn"}, {"0771", "nationwide service number"}, {"0900", "premium rate"}, {"0939", "premium rate"},
                {"0944", "premium rate"}, {"020", "freephone"}, {"010", "nationwide (often companies and IP phones)"}, {"011", "Norrköping"},
                {"013", "Linköping"}, {"016", "Eskilstuna"}, {"018", "Uppsala"}, {"019", "Örebro"}, {"021", "Västerås"}, {"023", "Falun"},
                {"026", "Gävle"}, {"031", "Göteborg"}, {"033", "Borås"}, {"035", "Halmstad"}, {"036", "Jönköping"}, {"040", "Malmö"},
                {"042", "Helsingborg"}, {"044", "Kristianstad"}, {"046", "Lund"}, {"054", "Karlstad"}, {"060", "Sundsvall"}, {"063", "Östersund"},
                {"090", "Umeå"}, {"08", "Stockholm"}};
            std::string area, where;
            bool mobile = n0.size() >= 3 && n0[1] == '7' && std::string("02369").find(n0[2]) != std::string::npos;
            if (mobile) { area = n0.substr(0, 3); where = "mobile"; }
            else
                for (auto& a : AREA)
                    if (str::starts(n0, a.first)) { area = a.first; where = a.second; break; }
            if (area.empty() && n0.size() > 3) area = n0.substr(0, 3);
            std::string rest = n0.substr(area.size()), grouped;   // 08-405 10 00 style: odd lengths start with three digits
            size_t p0 = rest.size() % 2 == 1 && rest.size() > 3 ? 3 : 2;
            grouped = rest.substr(0, std::min(p0, rest.size()));
            for (size_t i = p0; i < rest.size(); i += 2) grouped += " " + rest.substr(i, 2);
            res->kv("Swedish format", area + "-" + grouped, ACCENT);
            se_area = area; se_rest = grouped;
            res->kv("Type", mobile ? "mobile (07x)" : where.empty() ? "landline" : str::contains(where, "premium") ? "premium rate — costs money to call" : where == "freephone" ? "freephone" :
                                                                                   str::contains(where, "nationwide") ? where : "landline", mobile ? TEXT : str::contains(where, "premium") ? WARN : TEXT);
            if (!mobile && !where.empty() && !str::contains(where, "premium") && where != "freephone" && !str::contains(where, "nationwide")) res->kv("Area", where + "  (area code " + area + ")");
            if (mobile) res->note("Swedish mobile numbers keep their prefix when moved between operators, so 07x says nothing reliable about the operator.");
            // who is listed with this number, or at least the operator and the reports (hitta.se)
            hitta_number(res, n0, opt);
        }
    }
    std::string iso = tables::ISO2.count(country) ? tables::ISO2.at(country) : "us";

    // v5: every way the number is written, then where it has been published (PhoneInfoga's footprint scan).
    // Only public pages: search engines, directories and reputation sites. No account-recovery tricks.
    std::vector<std::string> fmts;
    auto addf = [&](const std::string& s) { if (!s.empty() && std::find(fmts.begin(), fmts.end(), s) == fmts.end()) fmts.push_back(s); };
    if (!cc.empty()) {
        std::string nat = digits.substr(cc.size());
        addf(e164);
        if (!se_area.empty()) { addf("+46 " + se_area.substr(1) + " " + se_rest); addf(se_area + "-" + se_rest); addf("0" + nat); addf(se_area + " " + se_rest); }
        else if (cc != "1") { addf("+" + cc + " " + nat); addf("0" + nat); }
        addf(digits); addf("00" + digits);
        if (cc != "1") {} else if (nat.size() == 10) { addf(nat); addf(nat.substr(0, 3) + "-" + nat.substr(3, 3) + "-" + nat.substr(6)); addf("(" + nat.substr(0, 3) + ") " + nat.substr(3, 3) + "-" + nat.substr(6)); }
        res->section("Ways it is written");
        for (auto& f : fmts) res->kv("Format", f);
    } else addf(digits);
    std::string anyfmt;
    for (size_t i = 0; i < fmts.size() && i < 5; i++) anyfmt += (i ? "+OR+" : "") + std::string("%22") + q(fmts[i]) + "%22";
    auto g = [&](const std::string& extra) { return "https://www.google.com/search?q=(" + anyfmt + ")" + extra; };
    res->section("Where it is published (footprint searches)");
    res->link("Anywhere on the web", g(""), "every format at once");
    res->link("Social networks", g("+(site%3Afacebook.com+OR+site%3Ainstagram.com+OR+site%3Alinkedin.com+OR+site%3Ax.com+OR+site%3Atwitter.com+OR+site%3Atiktok.com+OR+site%3Avk.com)"), "profiles and posts that show it");
    res->link("Ads and marketplaces", g("+(site%3Ablocket.se+OR+site%3Atradera.com+OR+site%3Afacebook.com%2Fmarketplace+OR+site%3Aebay.com+OR+site%3Acraigslist.org+OR+site%3Afinn.no+OR+site%3Ados.dk)"), "people often publish their number in ads");
    res->link("Spam and reputation reports", g("+(site%3Atellows.com+OR+site%3A800notes.com+OR+site%3Ashouldianswer.com+OR+site%3Awhocalld.com+OR+site%3Ahitta.se+OR+site%3Aspamnummer.se+OR+site%3Avemringde.se)"), "is it a known scam or telemarketer");
    res->link("Temporary / disposable number sites", g("+(site%3Areceive-smss.com+OR+site%3Areceivesms.org+OR+site%3Asms-online.co+OR+site%3Atemp-number.com+OR+site%3Afreephonenum.com+OR+site%3Aquackr.io)"), "a public SMS inbox means anyone can read its texts");
    res->link("Business listings", g("+(site%3Aallabolag.se+OR+site%3Aeniro.se+OR+site%3Ayelp.com+OR+site%3Ayellowpages.com+OR+site%3Agoogle.com%2Fmaps)"), "companies that list it");
    res->link("Documents (PDF, Word, Excel)", g("+(filetype%3Apdf+OR+filetype%3Adoc+OR+filetype%3Adocx+OR+filetype%3Axls+OR+filetype%3Axlsx)"), "lists, CVs and minutes that mention it");
    res->link("Bing (finds different pages)", "https://www.bing.com/search?q=" + anyfmt);
    res->pivots({{"WhatsApp chat", "https://wa.me/" + digits},
                 {"Telegram", "https://t.me/+" + digits},
                 {"Truecaller", "https://www.truecaller.com/search/" + iso + "/" + digits.substr(cc.size())},
                 {"Sync.me", "https://sync.me/search/?number=" + digits},
                 {"Epieos (phone)", "https://epieos.com/?q=" + digits + "&t=phone"},
                 {"Tellows", "https://www.tellows.com/num/" + (cc.empty() ? digits : "%2B" + digits)}});
    return res;
}

// ── 4. DOMAIN ────────────────────────────────────────────────────────────────
static std::string vcard_name(const json& ent) {
    if (ent.contains("vcardArray") && ent["vcardArray"].is_array() && ent["vcardArray"].size() > 1 && ent["vcardArray"][1].is_array())
        for (auto& item : ent["vcardArray"][1])
            if (item.is_array() && item.size() > 3 && item[0].is_string() && (item[0] == "fn" || item[0] == "org") && item[3].is_string())
                return item[3].get<std::string>();
    return ent.value("handle", "");
}

static std::string roles_of(const json& ent) {
    std::vector<std::string> r;
    if (ent.contains("roles") && ent["roles"].is_array())
        for (auto& x : ent["roles"]) if (x.is_string()) r.push_back(x.get<std::string>());
    std::string s = str::join(r, ",");
    if (!s.empty()) s[0] = (char)toupper((unsigned char)s[0]);
    return s.substr(0, 16);
}

static int days_since(const std::string& iso) {
    if (iso.size() < 10) return -1;
    std::tm tm{};
    try {
        tm.tm_year = std::stoi(iso.substr(0, 4)) - 1900;
        tm.tm_mon = std::stoi(iso.substr(5, 2)) - 1;
        tm.tm_mday = std::stoi(iso.substr(8, 2));
    } catch (...) { return -1; }
    std::time_t t = mktime(&tm);
    return t < 0 ? -1 : int(difftime(std::time(nullptr), t) / 86400);
}

static std::vector<std::string> tracking_ids(const std::string& body);   // with the URL module, below

ResultPtr domain(const std::string& in, const Opt&) {
    std::string dom = str::lower(str::trim(in));
    dom = str::replace_all(str::replace_all(dom, "https://", ""), "http://", "");
    dom = dom.substr(0, dom.find('/'));
    if (str::starts(dom, "www.")) dom = dom.substr(4);
    auto res = std::make_shared<Result>("domain", dom);
    banner("Domain intelligence", dom);
    json rd, crt, wb, cspot;
    std::map<std::string, std::vector<std::string>> R;
    std::pair<std::vector<http::Hop>, http::Resp> hc;
    {
        Spinner sp("WHOIS/RDAP · DNS · certificates · archive · HTTP");
        Pool p(12);
        std::mutex mx;
        p.submit([&] { rd = rdap_domain(dom); });
        for (const char* t : {"A", "AAAA", "MX", "NS", "TXT", "CNAME", "CAA"})
            p.submit([&, t] { auto v = http::dns(dom, t); std::lock_guard<std::mutex> g(mx); R[t] = v; });
        p.submit([&] { auto v = http::dns("_dmarc." + dom, "TXT"); std::lock_guard<std::mutex> g(mx); R["dmarc"] = v; });
        p.submit([&] { crt = http::get_json("https://crt.sh/?q=%25." + dom + "&output=json", 12); });
        p.submit([&] { cspot = http::get_json("https://api.certspotter.com/v1/issuances?domain=" + dom + "&include_subdomains=true&expand=dns_names", 12); });
        p.submit([&] { wb = http::get_json("https://web.archive.org/cdx/search/cdx?url=" + dom + "&limit=1&output=json&fl=timestamp,original", 15); });
        p.submit([&] { hc = http::redirect_chain("https://" + dom); });
        p.wait();
    }
    res->section("Registration (RDAP/WHOIS)");
    if (rd.is_object()) {
        std::map<std::string, std::string> ev;
        if (rd.contains("events") && rd["events"].is_array())
            for (auto& e : rd["events"]) ev[e.value("eventAction", "")] = e.value("eventDate", "").substr(0, 10);
        res->kv("Created", ev["registration"], ACCENT);
        int age = days_since(ev["registration"]);
        if (age >= 0) res->kv("Age", std::to_string(age / 365) + " years, " + std::to_string(age % 365) + " days", age < 180 ? WARN : TEXT);
        res->kv("Updated", ev["last changed"]);
        res->kv("Expires", ev["expiration"]);
        if (rd.contains("entities") && rd["entities"].is_array())
            for (auto& ent : rd["entities"]) {
                std::string nm = vcard_name(ent);
                if (!nm.empty()) {
                    std::string role = roles_of(ent);
                    res->kv(role.empty() ? "Entity" : role, nm);
                }
            }
        std::vector<std::string> stt, ns;
        if (rd.contains("status") && rd["status"].is_array())
            for (auto& s : rd["status"]) if (s.is_string() && stt.size() < 4) stt.push_back(s.get<std::string>());
        if (rd.contains("nameservers") && rd["nameservers"].is_array())
            for (auto& n : rd["nameservers"]) ns.push_back(str::lower(n.value("ldhName", "")));
        res->kv("Status", str::join(stt, ", "));
        res->kv("Nameservers", str::join(ns, ", "));
    } else
        res->note("RDAP unavailable for this TLD — use the whois pivot below.");

    res->section("DNS records");
    for (const char* t : {"A", "AAAA", "CNAME", "MX", "NS", "CAA"})
        for (size_t i = 0; i < R[t].size() && i < 6; i++) {
            const std::string& v = R[t][i];
            if (std::string(t) == "MX" && (v == "0 ." || v == "0 " || v == "0")) res->kv(t, "none (null MX: this domain accepts no mail)", WARN);
            else res->kv(t, v);
        }
    auto unq = [](std::string s) { s.erase(std::remove(s.begin(), s.end(), '"'), s.end()); return s; };
    for (size_t i = 0; i < R["TXT"].size() && i < 8; i++) res->kv("TXT", trunc(unq(R["TXT"][i]), 95));
    res->kv("DMARC", R["dmarc"].empty() ? "missing" : trunc(unq(R["dmarc"][0]), 95), R["dmarc"].empty() ? WARN : TEXT);
    if (R["A"].empty() && R["AAAA"].empty() && R["CNAME"].empty()) res->note("No address records — domain may be parked or unused.", WARN);

    res->section("Website");
    auto& hops = hc.first;
    auto& r = hc.second;
    if (r.status) {
        if (hops.size() > 1) {
            std::vector<std::string> s;
            for (auto& h : hops) s.push_back(std::to_string(h.status));
            res->kv("Redirects", str::join(s, " → "));
        }
        res->kv("Final URL", hops.back().url, TEXT, hops.back().url);
        res->kv("Status", std::to_string(r.status), r.status < 400 ? OK : WARN);
        res->kv("Title", trunc(tag_text(r.body, "title"), 100));
        res->kv("Server", r.header("server"));
        auto tech = fingerprint(r.headers, r.body);
        res->kv("Technologies", tech.empty() ? "none detected" : str::join(tech, ", "), ACCENT);
        {   // 5.8: what is publicly known to be broken in that software (offline CVE catalogue)
            std::vector<std::string> sw = tech;
            if (!r.header("server").empty()) sw.push_back(r.header("server"));
            if (!r.header("x-powered-by").empty()) sw.push_back(r.header("x-powered-by"));
            std::set<std::string> done;
            for (auto& t : sw) {
                json v = intel::vuln_brief(t);
                if (v.empty() || !done.insert(v.value("cpe", "")).second) continue;
                long long tot = v.value("total", 0LL), cr = v.value("critical", 0LL), ex = v.value("exploited", 0LL);
                std::string prod = v.value("cpe", "");
                prod = prod.substr(prod.find(':') + 1);
                res->kv("  Known CVEs in " + t, str::fmt_int(tot) + " published" + (cr ? " \xc2\xb7 " + str::fmt_int(cr) + " critical" : "") +
                        (ex ? " \xc2\xb7 " + str::fmt_int(ex) + " exploited in the wild" : "") + " \xc2\xb7 newest " + v.value("newest", ""),
                        ex ? WARN : TEXT, "omnisight://cve/" + http::q(str::replace_all(prod, "_", " ")), ex > 0);
            }
            if (!done.empty()) res->note("CVE counts are for the product in general: the version this site runs may already be patched.", DIM);
        }

        // v5: security headers, graded like securityheaders.com (only for a real page, not an error)
        if (r.status < 400) {
        static const std::vector<std::pair<const char*, const char*>> SH = {
            {"strict-transport-security", "HSTS"}, {"content-security-policy", "CSP"}, {"x-frame-options", "X-Frame-Options"},
            {"x-content-type-options", "X-Content-Type-Options"}, {"referrer-policy", "Referrer-Policy"}, {"permissions-policy", "Permissions-Policy"}};
        std::vector<std::string> have, miss;
        for (auto& h : SH) (r.header(h.first).empty() ? miss : have).push_back(h.second);
        if (!r.header("content-security-policy").empty() && r.header("x-frame-options").empty() && str::contains(r.header("content-security-policy"), "frame-ancestors"))
            { miss.erase(std::remove(miss.begin(), miss.end(), "X-Frame-Options"), miss.end()); have.push_back("X-Frame-Options (via CSP)"); }
        const char* grade = have.size() >= 6 ? "A+" : have.size() == 5 ? "A" : have.size() == 4 ? "B" : have.size() == 3 ? "C" : have.size() == 2 ? "D" : "F";
        res->kv("Security headers", std::string(grade) + "  ·  " + std::to_string(have.size()) + " of 6" + (miss.empty() ? "" : "  ·  missing " + str::join(miss, ", ")),
                have.size() >= 4 ? OK : have.size() >= 2 ? WARN : BAD);
        }

        // v5: what the site publishes about its owner (theHarvester-style): addresses, phone, accounts, analytics IDs
        res->section("Contacts and accounts on the site");
        const std::string& b = r.body;
        std::string ownb = v5::host_of("https://" + dom);
        std::set<std::string> mails, socials, phones;
        size_t lim = std::min<size_t>(b.size(), 500'000);
        for (size_t p = b.find('@'); p != std::string::npos && p < lim && mails.size() < 12; p = b.find('@', p + 1)) {
            size_t s = p, e = p + 1;
            while (s > 0 && (isalnum((unsigned char)b[s - 1]) || std::string("._%+-").find(b[s - 1]) != std::string::npos)) s--;
            while (e < b.size() && (isalnum((unsigned char)b[e]) || b[e] == '.' || b[e] == '-')) e++;
            std::string m = str::lower(b.substr(s, e - s));
            while (!m.empty() && m.back() == '.') m.pop_back();
            static const std::regex IMG(R"(\.(png|jpe?g|gif|svg|webp|css|js)$)");
            if (is_email(m) && !std::regex_search(m, IMG) && !str::contains(m, "example.") && !str::contains(m, "sentry") && !str::contains(m, "wixpress")) mails.insert(m);
        }
        for (size_t p = b.find("tel:"); p != std::string::npos && p < lim && phones.size() < 5; p = b.find("tel:", p + 4)) {
            size_t e = b.find_first_of("\"'>", p);
            std::string t = e == std::string::npos ? "" : str::trim(str::urldec(b.substr(p + 4, e - p - 4)));
            int dg = (int)std::count_if(t.begin(), t.end(), [](char c) { return isdigit((unsigned char)c); });
            if (dg >= 6 && dg <= 15) phones.insert(t);
        }
        for (size_t p = b.find("href="); p != std::string::npos && p < lim && socials.size() < 16; p = b.find("href=", p + 5)) {
            char qc = p + 5 < b.size() ? b[p + 5] : 0;
            if (qc != '"' && qc != '\'') continue;
            size_t e = b.find(qc, p + 6);
            if (e == std::string::npos || e - p > 300) continue;
            std::string u = str::html_unesc(b.substr(p + 6, e - p - 6));
            if (!str::starts(u, "http")) continue;
            std::string hh = v5::host_of(u);
            if (hh == ownb || v5::social_name(hh).empty() || v5::handle_of(u).empty()) continue;
            while (!u.empty() && u.back() == '/') u.pop_back();
            socials.insert(u);
        }
        for (auto& m : mails) res->kv("Email", m, OK, "omnisight://email/" + m, true);
        for (auto& t : phones) res->kv("Phone", t, OK, "omnisight://phone/" + str::replace_all(t, " ", ""), true);
        for (auto& s : socials) res->kv(v5::social_name(v5::host_of(s)), s, OK, s, true);
        auto ids = tracking_ids(b);
        for (auto& id : ids)
            res->kv(str::starts(id, "ca-pub") ? "AdSense ID" : str::starts(id, "GTM") ? "Tag Manager ID" : "Analytics ID", id + "  ·  other sites with it", ACCENT,
                    "https://builtwith.com/relationships/tag/" + id, true);
        if (r.status >= 400) res->note("The home page answered " + std::to_string(r.status) + ", so there was nothing to read.", WARN);
        else if (mails.empty() && phones.empty() && socials.empty() && ids.empty()) res->note("The home page publishes no addresses, phone numbers, accounts or analytics IDs.");
        else if (!ids.empty()) res->note("Sites that share an analytics or AdSense ID are usually run by the same owner.", ACCENT);
    } else
        res->kv("HTTPS", "unreachable (" + r.error + ")", WARN);

    res->section("Subdomains (certificate transparency)");
    if (crt.is_array() || cspot.is_array()) {
        std::set<std::string> subs;
        auto add = [&](const std::string& n) {
            std::string s = str::lower(str::trim(n));
            while (str::starts(s, "*.")) s = s.substr(2);
            if (str::ends(s, dom)) subs.insert(s);
        };
        if (crt.is_array())
            for (auto& row : crt)
                for (auto& n : str::split(row.value("name_value", ""), '\n')) add(n);
        if (cspot.is_array())   // CertSpotter answers in a second when crt.sh is busy
            for (auto& row : cspot)
                for (auto& n : row.value("dns_names", json::array())) if (n.is_string()) add(n.get<std::string>());
        if (!crt.is_array()) res->note("crt.sh was busy, so these names come from CertSpotter (recent certificates). The Subdomains module (→ below) reads seven sources.", DIM);
        res->kv("Unique names", std::to_string(subs.size()), ACCENT, "", !subs.empty());
        int k = 0;
        for (auto& s : subs) {
            if (k++ < 40) res->kv("sub", s);
            else res->findings.push_back({res->sec, "sub", s, "", false});
        }
        if (subs.size() > 40) res->note("… " + std::to_string(subs.size() - 40) + " more — saved in report");
    } else
        res->note("crt.sh did not answer in time (it is often slow) — try theHarvester (A) for more sources.", WARN);

    res->section("History");
    if (wb.is_array() && wb.size() > 1 && wb[1].is_array() && wb[1].size() > 1) {
        std::string ts = wb[1][0].get<std::string>();
        res->kv("First archived", ts.substr(0, 4) + "-" + ts.substr(4, 2) + "-" + ts.substr(6, 2), ACCENT,
                "https://web.archive.org/web/" + ts + "/" + wb[1][1].get<std::string>());
    } else
        res->note("No Wayback Machine snapshots found (or archive.org unreachable).");

    res->pivots({{"VirusTotal", "https://www.virustotal.com/gui/domain/" + dom},
                 {"urlscan.io", "https://urlscan.io/search/#domain:" + dom},
                 {"Shodan", "https://www.shodan.io/search?query=hostname%3A" + dom},
                 {"SecurityTrails", "https://securitytrails.com/domain/" + dom + "/dns"},
                 {"DNSDumpster", "https://dnsdumpster.com/"},
                 {"→ Subdomains (7 sources, live check)", "omnisight://subdomains/" + dom}, {"crt.sh", "https://crt.sh/?q=%25." + dom},
                 {"Wayback Machine", "https://web.archive.org/web/*/" + dom + "/*"},
                 {"whois (who.is)", "https://who.is/whois/" + dom},
                 {"BuiltWith", "https://builtwith.com/" + dom},
                 {"→ theHarvester", "omnisight://harvester/" + dom},
                 {"→ Dark web exposure", "omnisight://darkweb/" + dom}});
    return res;
}

// ── 5. IP ────────────────────────────────────────────────────────────────────
static std::string reverse_pointer(const std::string& a) {
    if (is_ipv4(a)) {
        auto p = str::split(a, '.');
        return p[3] + "." + p[2] + "." + p[1] + "." + p[0] + ".in-addr.arpa";
    }
    unsigned char b[16];
    if (!is_ipv6(a, b)) return "";
    static const char* hex = "0123456789abcdef";
    std::string o;
    for (int i = 15; i >= 0; i--) {
        o += hex[b[i] & 15];
        o += '.';
        o += hex[b[i] >> 4];
        o += '.';
    }
    return o + "ip6.arpa";
}

static std::string ip_scope(const std::string& a) {
    if (is_ipv4(a)) {
        auto p = str::split(a, '.');
        int x = std::stoi(p[0]), y = std::stoi(p[1]);
        if (x == 127) return "loopback";
        if (x == 10 || (x == 172 && y >= 16 && y <= 31) || (x == 192 && y == 168) || (x == 169 && y == 254) || (x == 100 && y >= 64 && y <= 127)) return "private";
        if (x == 0 || x >= 224) return "reserved";
        return "public";
    }
    unsigned char b[16];
    if (!is_ipv6(a, b)) return "invalid";
    bool zero = true;
    for (int i = 0; i < 15; i++) if (b[i]) zero = false;
    if (zero && b[15] == 1) return "loopback";
    if ((b[0] & 0xFE) == 0xFC || (b[0] == 0xFE && (b[1] & 0xC0) == 0x80)) return "private";
    return "public";
}

ResultPtr ip(const std::string& in, const Opt&) {
    std::string addr = str::trim(in);
    auto res = std::make_shared<Result>("ip", addr);
    banner("IP address intelligence", addr);
    if (!is_ip(addr)) {
        res->note("Not a valid IP address.", BAD);
        return res;
    }
    res->section("Address");
    res->kv("Version", is_ipv4(addr) ? "IPv4" : "IPv6");
    std::string scope = ip_scope(addr);
    res->kv("Scope", scope, scope == "public" ? OK : WARN);
    if (scope != "public") {
        res->note("Non-public address — nothing to look up on the internet.", WARN);
        return res;
    }
    json g, rd;
    std::vector<std::string> ptr;
    {
        Spinner sp("geolocation · ASN · reverse DNS · RDAP");
        auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://ipwho.is/" + addr); });
        auto f2 = std::async(std::launch::async, [&] { return http::dns(reverse_pointer(addr), "PTR"); });
        auto f3 = std::async(std::launch::async, [&] { return rdap_ip(addr); });
        g = f1.get(); ptr = f2.get(); rd = f3.get();
    }
    res->section("Network");
    for (auto& p : ptr) while (!p.empty() && p.back() == '.') p.pop_back();
    res->kv("Reverse DNS", ptr.empty() ? "none" : str::join(ptr, ", "));
    bool gok = g.is_object() && g.value("success", true);
    if (gok && g.contains("connection") && g["connection"].is_object()) {
        auto& con = g["connection"];
        if (con.contains("asn") && con["asn"].is_number()) res->kv("ASN", "AS" + std::to_string(con["asn"].get<long long>()), ACCENT);
        res->kv("Organisation", con.value("org", ""));
        res->kv("ISP", con.value("isp", ""));
        res->kv("Domain", con.value("domain", ""));
    }
    if (rd.is_object()) {
        res->kv("Net range", rd.value("startAddress", "") + " – " + rd.value("endAddress", ""));
        res->kv("Net name", rd.value("name", ""));
        if (rd.contains("entities") && rd["entities"].is_array()) {
            int n = 0;
            for (auto& ent : rd["entities"]) {
                if (n++ >= 3) break;
                std::string nm = vcard_name(ent);
                std::string role = roles_of(ent);
                if (!nm.empty()) res->kv(role.empty() ? "Entity" : role, nm);
            }
        }
    }
    res->section("Geolocation (approximate)");
    if (gok) {
        std::string flag = g.contains("flag") && g["flag"].is_object() ? g["flag"].value("emoji", "") : "";
        res->kv("Country", g.value("country", "") + " " + flag, ACCENT);
        res->kv("Region", g.value("region", ""));
        res->kv("City", g.value("city", ""));
        res->kv("Postal", g.value("postal", ""));
        if (g.contains("latitude") && g["latitude"].is_number()) {
            char b[64];
            snprintf(b, sizeof b, "%.4f, %.4f", g["latitude"].get<double>(), g["longitude"].get<double>());
            res->kv("Coordinates", b, TEXT, std::string("https://www.google.com/maps?q=") + str::replace_all(b, " ", ""), true);
        }
        if (g.contains("timezone") && g["timezone"].is_object()) res->kv("Time zone", g["timezone"].value("id", ""));
    } else
        res->note("Geolocation service unavailable.", WARN);

    // v5: what this address exposes to the internet (Shodan InternetDB: free, no key, updated weekly)
    if (is_ipv4(addr)) {
        json idb;
        { Spinner sp("open ports and known vulnerabilities (Shodan InternetDB)");
          auto r = http::get("https://internetdb.shodan.io/" + addr, 12);
          idb = r.status == 404 ? json::object({{"detail", "none"}}) : r.status == 200 ? r.js() : json(); }
        res->section("Exposure (Shodan InternetDB)");
        auto arr = [&](const char* k) { std::vector<std::string> v; if (idb.is_object() && idb.contains(k) && idb[k].is_array()) for (auto& x : idb[k]) v.push_back(x.is_string() ? x.get<std::string>() : x.dump()); return v; };
        if (!idb.is_object() || (idb.contains("detail") && !idb.contains("ports"))) {
            res->note(idb.is_object() ? "Shodan has not seen anything open on this address." : "Shodan InternetDB did not answer.", idb.is_object() ? OK : WARN);
        } else {
            static const std::map<std::string, std::pair<const char*, bool>> PORTS = {
                {"21", {"FTP", true}}, {"22", {"SSH", false}}, {"23", {"Telnet", true}}, {"25", {"SMTP mail", false}}, {"53", {"DNS", false}},
                {"80", {"HTTP web", false}}, {"110", {"POP3 mail", false}}, {"111", {"RPC", true}}, {"135", {"Windows RPC", true}}, {"139", {"NetBIOS", true}},
                {"143", {"IMAP mail", false}}, {"161", {"SNMP", true}}, {"443", {"HTTPS web", false}}, {"445", {"SMB file sharing", true}},
                {"465", {"SMTPS mail", false}}, {"587", {"mail submission", false}}, {"993", {"IMAPS mail", false}}, {"995", {"POP3S mail", false}},
                {"1433", {"SQL Server", true}}, {"1723", {"PPTP VPN", false}}, {"1883", {"MQTT (IoT)", true}}, {"2375", {"Docker API", true}},
                {"3306", {"MySQL", true}}, {"3389", {"Remote Desktop", true}}, {"5060", {"SIP phone", false}}, {"5432", {"PostgreSQL", true}},
                {"5900", {"VNC remote screen", true}}, {"6379", {"Redis", true}}, {"8080", {"HTTP alt", false}}, {"8443", {"HTTPS alt", false}},
                {"9100", {"printer", true}}, {"9200", {"Elasticsearch", true}}, {"11211", {"Memcached", true}}, {"27017", {"MongoDB", true}},
                {"51820", {"WireGuard VPN", false}}, {"1194", {"OpenVPN", false}}, {"554", {"RTSP camera stream", true}}, {"37777", {"Dahua camera/DVR", true}}};
            auto ports = arr("ports"), vulns = arr("vulns"), cpes = arr("cpes"), tags = arr("tags"), hosts = arr("hostnames");
            int risky = 0;
            std::vector<std::string> pl;
            for (auto& p : ports) {
                auto it = PORTS.find(p);
                bool bad = it != PORTS.end() && it->second.second;
                risky += bad;
                pl.push_back(p + (it != PORTS.end() ? " " + std::string(it->second.first) : ""));
            }
            std::string level = !vulns.empty() ? "high: " + std::to_string(vulns.size()) + " known vulnerabilities" : risky ? "elevated: " + std::to_string(risky) + " sensitive services open"
                              : ports.empty() ? "nothing open seen" : "low: ordinary services only";
            res->kv("Exposure", level, !vulns.empty() ? BAD : risky ? WARN : OK, "", !ports.empty());
            res->kv("Open ports" + (ports.empty() ? std::string() : " (" + std::to_string(ports.size()) + ")"), ports.empty() ? "none seen" : str::join(pl, ", "), ports.empty() ? TEXT : ACCENT);
            for (auto& p : ports) { auto it = PORTS.find(p); if (it != PORTS.end() && it->second.second) res->kv("  sensitive", p + " " + it->second.first + " is reachable from the internet", WARN); }
            if (!tags.empty()) res->kv("Shodan tags", str::join(tags, ", "), ACCENT);
            for (size_t i = 0; i < hosts.size() && i < 8; i++) res->kv("Hostname", hosts[i], TEXT, "omnisight://domain/" + hosts[i]);
            for (size_t i = 0; i < cpes.size() && i < 10; i++) {
                std::string c = cpes[i];   // cpe:/a:nginx:nginx:1.18.0 → nginx 1.18.0
                auto f = str::split(c, ':');
                std::string nice = f.size() >= 4 ? f[3] + (f.size() >= 5 && !f[4].empty() ? " " + f[4] : "") : c;
                res->kv("Software", str::replace_all(nice, "_", " "), TEXT);
            }
            std::sort(vulns.begin(), vulns.end(), [](const std::string& a, const std::string& b) { return a > b; });
            for (size_t i = 0; i < vulns.size() && i < 15; i++) res->kv("Vulnerability", vulns[i], BAD, "omnisight://cve/" + vulns[i], true);
            if (vulns.size() > 15) res->note("… and " + std::to_string(vulns.size() - 15) + " more known vulnerabilities.", WARN);
            res->note("Seen by Shodan's scanners in the last weeks. Vulnerabilities are matched on software versions, so they are likely, not confirmed.");
            res->data["exposure"] = {{"ports", ports}, {"vulns", vulns}, {"tags", tags}, {"cpes", cpes}, {"hostnames", hosts}, {"risky", risky}};
        }
    }
    res->pivots({{"Shodan", "https://www.shodan.io/host/" + addr},
                 {"Censys", "https://search.censys.io/hosts/" + addr},
                 {"AbuseIPDB", "https://www.abuseipdb.com/check/" + addr},
                 {"GreyNoise", "https://viz.greynoise.io/ip/" + addr},
                 {"VirusTotal", "https://www.virustotal.com/gui/ip-address/" + addr},
                 {"IPinfo", "https://ipinfo.io/" + addr},
                 {"BGP.he.net", "https://bgp.he.net/ip/" + addr},
                 {"→ Shodan module", "omnisight://shodan/" + addr}});
    return res;
}

// ── 6. URL / WEBSITE ─────────────────────────────────────────────────────────
static std::vector<std::string> tracking_ids(const std::string& body) {
    std::set<std::string> out;
    auto scan = [&](const std::string& pre, auto valid) {
        for (size_t p = body.find(pre); p != std::string::npos; p = body.find(pre, p + 1)) {
            if (p > 0 && isalnum((unsigned char)body[p - 1])) continue;
            size_t e = p + pre.size();
            while (e < body.size() && (isalnum((unsigned char)body[e]) || body[e] == '-')) e++;
            std::string id = body.substr(p, e - p);
            if (valid(id.substr(pre.size()))) out.insert(id);
        }
    };
    auto up = [](const std::string& s, size_t a, size_t b) {
        return s.size() >= a && s.size() <= b && std::all_of(s.begin(), s.end(), [](char c) { return isupper((unsigned char)c) || isdigit((unsigned char)c); });
    };
    scan("UA-", [](const std::string& s) {
        size_t d = s.find('-');
        return d != std::string::npos && d >= 4 && d <= 10 && str::is_digits(s.substr(0, d)) && str::is_digits(s.substr(d + 1)) && s.size() - d - 1 <= 4;
    });
    scan("G-", [&](const std::string& s) { return up(s, 6, 12) && std::any_of(s.begin(), s.end(), [](char c) { return isdigit((unsigned char)c); }); });
    scan("GTM-", [&](const std::string& s) { return up(s, 4, 9); });
    scan("ca-pub-", [](const std::string& s) { return s.size() >= 10 && s.size() <= 20 && str::is_digits(s); });
    return {out.begin(), out.end()};
}

static const std::set<std::string> SOCIAL_HOSTS = {"twitter.com", "x.com", "facebook.com", "instagram.com", "linkedin.com", "youtube.com",
                                                   "tiktok.com", "github.com", "t.me", "telegram.me", "discord.gg", "discord.com",
                                                   "mastodon.social", "bsky.app", "threads.net", "reddit.com", "pinterest.com", "twitch.tv"};

ResultPtr url(const std::string& in, const Opt&) {
    std::string u = str::trim(in);
    std::string lu = str::lower(u);
    if (!str::starts(lu, "http://") && !str::starts(lu, "https://")) u = "https://" + u;
    // 5.2: unwrap tracking and "leaving this site" links first, so the real destination is what gets checked
    std::vector<std::pair<std::string, std::string>> unwrapped;
    for (int round = 0; round < 4; round++) {
        static const std::vector<std::pair<std::string, std::vector<std::string>>> WRAP = {
            {"google.com/url", {"q", "url"}}, {"l.facebook.com/l.php", {"u"}}, {"lm.facebook.com/l.php", {"u"}}, {"l.instagram.com", {"u"}},
            {"safelinks.protection.outlook.com", {"url"}}, {"youtube.com/redirect", {"q"}}, {"steamcommunity.com/linkfilter", {"u", "url"}},
            {"vk.com/away.php", {"to"}}, {"href.li", {"url", ""}}, {"slack-redir.net/link", {"url"}}, {"t.umblr.com/redirect", {"z"}},
            {"out.reddit.com", {"url"}}, {"away.vk.com", {"to"}}, {"linkedin.com/redir/redirect", {"url"}}, {"urldefense.proofpoint.com", {"u"}},
            {"duckduckgo.com/l/", {"uddg"}}, {"bing.com/ck/a", {"u"}}, {"discord.com/ra/", {""}}};
        std::string lu2 = str::lower(u), from;
        std::string got;
        for (auto& [pat, keys] : WRAP) {
            if (lu2.find(pat) == std::string::npos) continue;
            size_t qm = u.find('?');
            for (auto& k : keys) {
                if (k.empty()) { if (qm != std::string::npos && str::starts(str::lower(u.substr(qm + 1)), "http")) got = str::urldec(u.substr(qm + 1)); }
                else if (qm != std::string::npos)
                    for (auto& kvp : str::split(u.substr(qm + 1), '&')) {
                        size_t eq = kvp.find('=');
                        if (eq != std::string::npos && kvp.substr(0, eq) == k) got = str::urldec(kvp.substr(eq + 1));
                    }
                if (!got.empty()) break;
            }
            if (got.size() > 2 && got[0] == 'a' && got[1] == '1' && pat == "bing.com/ck/a") got = hashing::b64url_decode(got.substr(2));   // Bing wraps it in base64
            if (!got.empty()) { from = pat.substr(0, pat.find('/')); break; }
        }
        if (got.empty() || !str::starts(str::lower(got), "http")) break;
        unwrapped.push_back({from, got});
        u = got;
    }
    auto res = std::make_shared<Result>("url", u);
    banner("Website analysis", u);
    if (!unwrapped.empty()) {
        res->section("Unwrapped link");
        res->kv("Original", in, DIM);
        for (auto& w : unwrapped) res->kv("Unwrapped from " + w.first, w.second, OK, w.second, true);
        res->note("This was a tracking or redirect wrapper: ReconX checked the real destination below.", DIM);
    }
    std::string host = str::host_of(u);
    std::pair<std::vector<http::Hop>, http::Resp> hc;
    http::Resp robots;
    json wb, hostinfo;
    std::string final_url, base, host_ip;
    std::vector<std::pair<std::string, std::string>> exposed;
    {
        Spinner sp("following redirects · fingerprinting · robots.txt");
        hc = http::redirect_chain(u);
        // 5.2: pages that redirect with a meta refresh or a script, which a plain redirect check does not follow
        for (int hop = 0; hop < 3 && hc.second.ok() && !hc.first.empty() && hc.second.body.size() < 400'000; hop++) {
            static const std::regex MR(R"RX(<meta[^>]+http-equiv=["']?refresh["']?[^>]+content=["']?\s*\d+\s*;\s*url=['"]?([^"'>\s]+))RX", std::regex::icase);
            static const std::regex JR(R"RX(location(?:\.href)?\s*=\s*["'](https?://[^"']+)["']|location\.replace\(\s*["'](https?://[^"']+)["'])RX");
            std::string head = hc.second.body.substr(0, 60'000), next, how;
            std::smatch m;
            if (std::regex_search(head, m, MR)) { next = str::html_unesc(m[1].str()); how = "META"; }
            else if (hc.second.body.size() < 20'000 && std::regex_search(head, m, JR)) { next = m[1].matched ? m[1].str() : m[2].str(); how = "JS"; }
            if (next.empty()) break;
            next = http::urljoin(hc.first.back().url, next);
            if (next == hc.first.back().url) break;
            auto more = http::redirect_chain(next);
            if (more.first.empty()) break;
            more.first.front().status = how == "META" ? -1 : -2;   // shown as META / JS in the chain
            for (auto& h : more.first) hc.first.push_back(h);
            hc.second = more.second;
        }
        final_url = hc.first.back().url;
        size_t s = final_url.find("://");
        size_t e = final_url.find('/', s + 3);
        base = e == std::string::npos ? final_url : final_url.substr(0, e);
        auto f1 = std::async(std::launch::async, [&] { return http::get(base + "/robots.txt", 8); });
        auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://archive.org/wayback/available?url=" + q(final_url), 10); });
        auto f3 = std::async(std::launch::async, [&] {   // where it is hosted
            auto a = http::dns(str::host_of(final_url), "A");
            for (auto& x : a) if (is_ipv4(x)) { host_ip = x; return http::get_json("https://ipwho.is/" + x, 8); }
            return json();
        });
        auto f4 = std::async(std::launch::async, [&] {   // files that should never be public
            std::vector<std::pair<std::string, std::string>> found;
            const char* probes[][2] = {{"/.git/HEAD", "ref:"}, {"/.env", "="}, {"/.well-known/security.txt", "contact:"}, {"/.DS_Store", "\x00\x00\x00\x01" "Bud1"}};
            for (auto& pr : probes) {
                auto rr = http::get(base + pr[0], 6, 200'000);
                if (rr.status == 200 && str::host_of(rr.url) == str::host_of(base) && str::icontains(rr.body.substr(0, 4000), pr[1]) &&
                    !str::icontains(rr.body.substr(0, 400), "<html"))
                    found.push_back({pr[0], rr.body.substr(0, 120)});
            }
            return found;
        });
        robots = f1.get();
        wb = f2.get();
        hostinfo = f3.get();
        exposed = f4.get();
    }
    res->section("Redirect chain");
    for (auto& h : hc.first)
        res->kv(h.status == -1 ? "META" : h.status == -2 ? "JS" : h.status ? std::to_string(h.status) : "ERR", h.url, (h.status < 0 || (h.status >= 300 && h.status < 400)) ? WARN : TEXT);
    if (hc.first.size() > 1 || !unwrapped.empty()) res->kv("Final destination", final_url, ACCENT, final_url, true);
    auto& r = hc.second;
    if (r.status == 0) {
        res->note("Could not connect: " + r.error, BAD);
        return res;
    }
    const std::string& body = r.body;
    res->section("Page");
    res->kv("Title", trunc(tag_text(body, "title"), 110));
    res->kv("Description", trunc(meta_content(body, "description"), 110));
    res->kv("Generator", meta_content(body, "generator"));
    res->kv("Size", str::fmt_int(body.size()) + " bytes");
    auto tech = fingerprint(r.headers, body);
    res->kv("Technologies", tech.empty() ? "none detected" : str::join(tech, ", "), ACCENT);
    if (!host_ip.empty()) {
        res->section("Hosting");
        res->kv("Server IP", host_ip, TEXT, "omnisight://ip/" + host_ip);
        if (hostinfo.is_object() && hostinfo.value("success", true)) {
            if (hostinfo.contains("connection") && hostinfo["connection"].is_object()) {
                auto& con = hostinfo["connection"];
                std::string org = con.value("org", ""), isp = con.value("isp", "");
                res->kv("Hosted by", org.empty() ? isp : org + (isp.empty() || isp == org ? "" : "  (" + isp + ")"), ACCENT);
                if (con.contains("asn") && con["asn"].is_number()) res->kv("ASN", "AS" + std::to_string(con["asn"].get<long long>()));
            }
            res->kv("Server location", hostinfo.value("city", "") + (hostinfo.value("city", "").empty() ? "" : ", ") + hostinfo.value("country", ""));
        }
        std::string cdn = str::lower(r.header("Server") + " " + r.header("Via") + " " + r.header("CF-RAY") + " " + r.header("X-Served-By"));
        if (str::contains(cdn, "cloudflare") || !r.header("CF-RAY").empty()) res->note("Behind Cloudflare: the IP above is Cloudflare's, not the real server's.", DIM);
        else if (str::contains(cdn, "varnish") || str::contains(cdn, "fastly") || str::contains(cdn, "cloudfront") || str::contains(cdn, "akamai"))
            res->note("Served through a CDN: the IP above belongs to the CDN.", DIM);
    }
    if (!exposed.empty()) {
        res->section("Exposed files");
        for (auto& e : exposed) {
            bool bad = e.first != "/.well-known/security.txt";
            res->kv(e.first, bad ? "publicly readable — should not be" : "present (how to report security issues)", bad ? BAD : OK, base + e.first, bad);
        }
    }
    res->section("Headers");
    for (const char* k : {"Server", "X-Powered-By", "Content-Type", "Set-Cookie", "Via"}) res->kv(k, trunc(r.header(k), 90));
    std::vector<std::string> missing;
    for (auto& h : tables::SECURITY_HEADERS) if (!r.headers.count(h)) missing.push_back(h);
    size_t total = tables::SECURITY_HEADERS.size();
    res->kv("Security hdrs", std::to_string(total - missing.size()) + "/" + std::to_string(total) + " present", missing.size() <= 1 ? OK : WARN);
    if (!missing.empty()) res->kv("Missing", str::join(missing, ", "), WARN);
    res->section("Extracted from page");
    std::string extra;
    {
        Spinner sp("crawling contact / about pages");
        std::vector<http::Resp> pages(5);
        const char* paths[] = {"/contact", "/contact-us", "/about", "/impressum", "/imprint"};
        parallel_for(5, 5, [&](int i) { pages[i] = http::get(base + paths[i], 8, 400'000); });
        for (int i = 0; i < 5; i++)
            if (pages[i].ok() && str::host_of(pages[i].url) == str::host_of(base)) {
                extra += pages[i].body;
                res->findings.push_back({res->sec, "Crawled", base + paths[i], "", false});
            }
    }
    std::string all = body + extra;
    auto emails = find_emails(all, 15);
    for (auto& e : emails) res->kv("Email", e, OK, "", true);
    std::vector<std::string> socials;
    for (auto& link : find_urls(all)) {
        std::string h = str::host_of(link);
        if (str::starts(h, "www.")) h = h.substr(4);
        if (SOCIAL_HOSTS.count(h) && link.find('/', link.find(h) + h.size()) != std::string::npos && socials.size() < 20 &&
            std::find(socials.begin(), socials.end(), link) == socials.end())
            socials.push_back(link);
    }
    for (auto& s : socials) res->kv("Social", s, OK, s, true);
    std::set<std::string> phones;
    for (size_t p = all.find("tel:"); p != std::string::npos && phones.size() < 6; p = all.find("tel:", p + 4)) {
        if (p < 6 || (all[p - 1] != '"' && all[p - 1] != '\'')) continue;
        size_t e = all.find_first_of("\"'", p + 4);
        if (e != std::string::npos && e - p < 30) phones.insert(all.substr(p + 4, e - p - 4));
    }
    for (auto& p : phones) res->kv("Phone", p, OK, "", true);
    auto ga = tracking_ids(body);
    for (auto& g : ga) res->kv("Tracking ID", g, WHITE, "", true);
    if (!ga.empty()) res->note("Shared tracking IDs link sites run by the same owner — search them below.");
    if (emails.empty() && socials.empty() && phones.empty() && ga.empty()) res->note("Nothing extracted.");
    if (robots.status == 200 && str::icontains(robots.body, "user-agent")) {
        res->section("robots.txt");
        int n = 0;
        for (auto& line : str::split(robots.body, '\n')) {
            std::string l = str::trim(line), ll = str::lower(l);
            if ((str::starts(ll, "disallow") || str::starts(ll, "sitemap")) && n++ < 12) {
                size_t c = l.find(':');
                if (c != std::string::npos) res->kv(l.substr(0, c), str::trim(l.substr(c + 1)));
            }
        }
    }
    if (wb.is_object() && wb.contains("archived_snapshots") && wb["archived_snapshots"].is_object() && wb["archived_snapshots"].contains("closest")) {
        auto& cl = wb["archived_snapshots"]["closest"];
        res->section("Archive");
        res->kv("Wayback", cl.value("timestamp", "").substr(0, 8), TEXT, cl.value("url", ""));
    }
    std::vector<std::pair<std::string, std::string>> pv = {{"urlscan.io", "https://urlscan.io/search/#" + q(host)},
                                                           {"VirusTotal", "https://www.virustotal.com/gui/search/" + q(final_url)},
                                                           {"archive.today", "https://archive.ph/" + final_url},
                                                           {"Wayback all", "https://web.archive.org/web/*/" + final_url},
                                                           {"→ Domain module", "omnisight://domain/" + host}};
    for (size_t i = 0; i < ga.size() && i < 3; i++) pv.push_back({"Sites sharing " + ga[i], "https://www.google.com/search?q=%22" + ga[i] + "%22"});
    res->pivots(pv);
    return res;
}

// ── 7. IMAGE / FILE ──────────────────────────────────────────────────────────
std::vector<std::pair<std::string, std::string>> exif(const std::string& data) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t i = data.find(std::string("Exif\0\0", 6));
    std::string tiff;
    if (i != std::string::npos) tiff = data.substr(i + 6, 4'000'000);
    else if (data.compare(0, 4, std::string("II*\0", 4)) == 0 || data.compare(0, 4, std::string("MM\0*", 4)) == 0) tiff = data.substr(0, 4'000'000);
    else return out;
    if (tiff.size() < 8) return out;
    bool le = tiff[0] == 'I';
    auto u16 = [&](size_t o) -> unsigned { if (o + 2 > tiff.size()) return 0; unsigned char a = tiff[o], b = tiff[o + 1]; return le ? a | (b << 8) : (a << 8) | b; };
    auto u32 = [&](size_t o) -> unsigned { if (o + 4 > tiff.size()) return 0; unsigned char a = tiff[o], b = tiff[o + 1], c = tiff[o + 2], d = tiff[o + 3]; return le ? a | (b << 8) | (c << 16) | ((unsigned)d << 24) : ((unsigned)a << 24) | (b << 16) | (c << 8) | d; };
    struct Val { int type = 0; unsigned count = 0; size_t off = 0; };
    auto ifd = [&](size_t off) {
        std::map<unsigned, Val> m;
        if (off + 2 > tiff.size()) return m;
        unsigned n = std::min(u16(off), 300u);
        static const int sz[] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8};
        for (unsigned k = 0; k < n; k++) {
            size_t p = off + 2 + k * 12;
            if (p + 12 > tiff.size()) break;
            Val v;
            v.type = (int)u16(p + 2);
            v.count = u32(p + 4);
            int s = v.type > 0 && v.type < 13 ? sz[v.type] : 1;
            v.off = (unsigned long long)s * v.count <= 4 ? p + 8 : u32(p + 8);
            m[u16(p)] = v;
        }
        return m;
    };
    auto as_str = [&](const Val& v) {
        if (v.type != 2 || v.off >= tiff.size()) return std::string();
        std::string s = tiff.substr(v.off, std::min<size_t>(v.count, 300));
        s = s.substr(0, s.find('\0'));
        return str::trim(s);
    };
    auto rat = [&](const Val& v, unsigned idx) -> double {
        size_t o = v.off + idx * 8;
        if (o + 8 > tiff.size()) return 0;
        unsigned a = u32(o), b = u32(o + 4);
        if (v.type == 10) return b ? double(int(a)) / double(int(b)) : 0;
        return b ? double(a) / b : 0;
    };
    auto num = [&](const Val& v) -> double {
        if (v.type == 3) return u16(v.off);
        if (v.type == 4) return u32(v.off);
        if (v.type == 5 || v.type == 10) return rat(v, 0);
        return 0;
    };
    static const std::vector<std::pair<unsigned, const char*>> TAGS = {
        {0x010F, "Make"}, {0x0110, "Model"}, {0x0131, "Software"}, {0x0132, "Modified"}, {0x013B, "Artist"}, {0x8298, "Copyright"},
        {0x010E, "Description"}, {0x9003, "Taken"}, {0x9004, "Digitized"}, {0xA434, "Lens"}, {0xA430, "Owner"}, {0xA431, "Body serial"},
        {0xA002, "Width"}, {0xA003, "Height"}, {0x8827, "ISO"}, {0x829A, "Exposure"}, {0x829D, "F-number"}, {0x920A, "Focal length"},
        {0x9010, "UTC offset"}};
    auto ifd0 = ifd(u32(4));
    auto tags = ifd0;
    if (ifd0.count(0x8769)) for (auto& kv : ifd(u32(ifd0[0x8769].off))) tags[kv.first] = kv.second;
    for (auto& t : TAGS) {
        if (!tags.count(t.first)) continue;
        const Val& v = tags[t.first];
        std::string s;
        if (v.type == 2) s = as_str(v);
        else {
            double d = num(v);
            if (std::string(t.second) == "Exposure" && d > 0 && d < 1) s = "1/" + std::to_string((int)std::lround(1 / d)) + " s";
            else {
                char b[32];
                snprintf(b, sizeof b, d == std::floor(d) ? "%.0f" : "%.2f", d);
                s = b;
            }
            if (d == 0) s.clear();
        }
        if (!s.empty()) out.push_back({t.second, s});
    }
    if (ifd0.count(0x8825)) {
        auto gps = ifd(u32(ifd0[0x8825].off));
        if (gps.count(2) && gps.count(4)) {
            auto dms = [&](const Val& v) { return rat(v, 0) + rat(v, 1) / 60 + rat(v, 2) / 3600; };
            double lat = dms(gps[2]), lon = dms(gps[4]);
            std::string lr = gps.count(1) ? std::string(1, tiff[gps[1].off]) : "N";
            std::string lo = gps.count(3) ? std::string(1, tiff[gps[3].off]) : "E";
            if (lr == "S") lat = -lat;
            if (lo == "W") lon = -lon;
            if (lat != 0 || lon != 0) {
                char b[64];
                snprintf(b, sizeof b, "%.6f, %.6f", lat, lon);
                out.push_back({"GPS", b});
                if (gps.count(6)) {
                    snprintf(b, sizeof b, "%.1f m", rat(gps[6], 0));
                    out.push_back({"Altitude", b});
                }
            }
        }
    }
    return out;
}

static std::string magic(const std::string& d) {
    static const std::vector<std::pair<std::string, const char*>> M = {
        {"\xff\xd8\xff", "JPEG image"}, {"\x89PNG", "PNG image"}, {"GIF8", "GIF image"}, {"%PDF", "PDF document"},
        {std::string("PK\x03\x04", 4), "ZIP / Office (docx, xlsx…) / APK"}, {"RIFF", "RIFF (WEBP/WAV/AVI)"},
        {std::string("II*\0", 4), "TIFF image"}, {std::string("MM\0*", 4), "TIFF image"}, {"MZ", "Windows executable"},
        {"\x7f" "ELF", "ELF executable"}, {"ID3", "MP3 audio"}, {"7z\xbc\xaf", "7-Zip archive"}, {"Rar!", "RAR archive"},
        {"\xd0\xcf\x11\xe0", "Legacy Office (doc/xls)"},
        {std::string("\xd4\xc3\xb2\xa1", 4), "pcap capture"}, {std::string("\xa1\xb2\xc3\xd4", 4), "pcap capture"},
        {std::string("\x0a\x0d\x0d\x0a", 4), "pcapng capture"}};
    if (d.size() >= 12 && d.compare(4, 4, "ftyp") == 0) return "ISO media (" + str::trim(d.substr(8, 4)) + ")";
    for (auto& m : M) if (d.compare(0, m.first.size(), m.first) == 0) return m.second;
    size_t n = std::min<size_t>(d.size(), 4096), bin = 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)d[i] < 9) bin++;
    return bin ? "unknown binary" : "text / source";
}

// What was typed or dropped: Windows Terminal turns a drag-and-drop into paths, each quoted when
// it holds a space, several separated by spaces. A folder means the pictures in it.
#ifdef _WIN32
static std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
#endif
static std::vector<std::string> dropped_items(const std::string& in) {
    std::string t = str::trim(in);
#ifdef _WIN32
    auto is_dir = [](const std::string& d) {
        DWORD a = GetFileAttributesW(wide(d).c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
    };
    auto pictures_in = [](const std::string& dir) {
        std::vector<std::string> out;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(wide(dir + "\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return out;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            int n = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nullptr, 0, nullptr, nullptr);
            std::string name(n > 0 ? n - 1 : 0, '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, &name[0], n, nullptr, nullptr);
            std::string l = str::lower(name);
            for (const char* e : {".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", ".tif", ".tiff", ".heic"})
                if (str::ends(l, e)) { out.push_back(dir + "\\" + name); break; }
        } while (FindNextFileW(h, &fd) && out.size() < 25);
        FindClose(h);
        return out;
    };
#else
    auto is_dir = [](const std::string& d) {
        struct stat st{};
        return stat(d.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    };
    auto pictures_in = [](const std::string& dir) {
        std::vector<std::string> out;
        for (const std::string& name : plat::list_dir(dir)) {
            std::string full = fsx::join(dir, name), l = str::lower(name);
            if (!fsx::is_file(full)) continue;
            for (const char* e : {".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", ".tif", ".tiff", ".heic"})
                if (str::ends(l, e)) { out.push_back(full); break; }
            if (out.size() >= 25) break;
        }
        return out;
    };
    // terminals hand over dropped files as file:// URIs, or as paths with shell quoting
    if (str::starts(t, "file://")) t = str::urldec(t.substr(7));
    if (t.size() > 1 && t.front() == '\'' && t.back() == '\'' && t.find('\'', 1) == t.size() - 1) t = t.substr(1, t.size() - 2);
#endif
    std::vector<std::string> items;
    std::string whole = t.size() > 1 && t.front() == '"' && t.back() == '"' && t.find('"', 1) == t.size() - 1 ? t.substr(1, t.size() - 2) : t;
    if (fsx::is_file(whole) || str::starts(str::lower(whole), "http")) return {whole};   // one path, spaces and all
    if (is_dir(whole)) return pictures_in(whole);
    std::string cur;
    bool quoted = false;
    auto flush = [&] {
        if (cur.empty()) return;
        if (is_dir(cur)) for (auto& f : pictures_in(cur)) items.push_back(f);
        else items.push_back(cur);
        cur.clear();
    };
    for (char ch : t) {
        if (ch == '"') { quoted = !quoted; continue; }
        if (!quoted && (ch == ' ' || ch == '\t')) { flush(); continue; }
        cur += ch;
    }
    flush();
    return items;
}

static void image_one(ResultPtr& res, const std::string& target, bool many);

// A local picture needs a public address before Google Lens can look at it: Litterbox keeps an
// upload for one hour and then deletes it. Only ever after the person says yes.
static std::string temp_upload(const std::string& data, const std::string& name) {
    std::string b = "----omnisight" + std::to_string(GetTickCount64());
    auto field = [&](const std::string& k, const std::string& v) { return "--" + b + "\r\nContent-Disposition: form-data; name=\"" + k + "\"\r\n\r\n" + v + "\r\n"; };
    std::string body = field("reqtype", "fileupload") + field("time", "1h");
    body += "--" + b + "\r\nContent-Disposition: form-data; name=\"fileToUpload\"; filename=\"" + (name.empty() ? "image.jpg" : name) +
            "\"\r\nContent-Type: application/octet-stream\r\n\r\n" + data + "\r\n--" + b + "--\r\n";
    http::Resp r = http::post("https://litterbox.catbox.moe/resources/internals/api.php", body, "multipart/form-data; boundary=" + b, 60);
    std::string u = str::trim(r.body);
    return r.ok() && str::starts(u, "https://") && u.size() < 200 ? u : "";
}

// Google Lens through SerpApi: what the picture shows, where it appears, and identical copies,
// drawn right in the console at the best size the terminal allows.
static void lens(ResultPtr& res, const std::string& url_in, const std::string& data, const std::string& name, bool many) {
    res->section("Google Lens");
    if (CONF.serpapi_key.empty()) {
        res->note("Add a free SerpApi key to see Google Lens matches right here: Tool status (I) → g5 has a step-by-step guide.", ACCENT);
        return;
    }
    std::string url = url_in;
    if (url.empty()) {
        if (QUIET || (!console_input() && !in_app())) { res->note("Google Lens runs on local pictures when you open them yourself (7 on the home screen).", DIM); return; }
        if (!confirm(wht("Search Google Lens for this picture?") + dim(" It is uploaded to litterbox.catbox.moe for 1 hour so Google can see it, then deleted.")))
            return;
        Spinner sp("uploading for 1 hour");
        url = temp_upload(data, name);
        if (url.empty()) { res->note("The temporary upload failed — try again, or use the Google Lens link below.", WARN); return; }
    }
    json all, exact;
    {
        Spinner sp("Google Lens is looking at the picture");
        std::string base = "https://serpapi.com/search.json?engine=google_lens&hl=en&api_key=" + q(CONF.serpapi_key) + "&url=" + q(url);
        auto fa = std::async(std::launch::async, [&] { return http::get_json(base + "&type=all", 60); });
        auto fe = std::async(std::launch::async, [&] { return http::get_json(base + "&type=exact_matches", 60); });
        all = fa.get();
        exact = fe.get();
    }
    if (all.is_object() && all.contains("error") && all["error"].is_string()) {
        res->note("SerpApi: " + all["error"].get<std::string>(), BAD);
        return;
    }
    auto js = [](const json& o, const char* k) { return o.is_object() && o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
    auto num = [](const json& o, const char* k) { return o.is_object() && o.contains(k) && o[k].is_number() ? o[k].get<long long>() : 0LL; };
    if (all.contains("knowledge_graph") && all["knowledge_graph"].is_array() && !all["knowledge_graph"].empty()) {
        auto& kg = all["knowledge_graph"][0];
        res->kv("Looks like", js(kg, "title"), OK, js(kg, "link"), true);
        res->kv("About", js(kg, "subtitle"));
    }
    // the picture itself and its full-size copies: download the original, fall back to the thumbnail
    auto picture = [&](const json& m, int cols, int rows) {
        if (QUIET) return;
        for (const char* k : {"image", "original", "thumbnail"}) {
            std::string u = js(m, k);
            if (u.empty() || !str::starts(u, "http")) continue;
            http::Resp r = http::get(u, 15, 25'000'000);
            if (r.ok() && show_picture(r.body, cols, rows)) return;
        }
    };
    const json* ex = exact.is_object() && exact.contains("exact_matches") && exact["exact_matches"].is_array() ? &exact["exact_matches"] : nullptr;
    if (ex && !ex->empty()) {
        res->section("Identical pictures (" + std::to_string(ex->size()) + ")");
        size_t shown = 0;
        for (auto& m : *ex) {
            std::string size;
            long long w = num(m, "actual_image_width") ? num(m, "actual_image_width") : num(m, "image_width");
            long long h = num(m, "actual_image_height") ? num(m, "actual_image_height") : num(m, "image_height");
            if (w && h) size = "  " + std::to_string(w) + "\xc3\x97" + std::to_string(h);
            res->kv(trunc(js(m, "source").empty() ? "match" : js(m, "source"), 16), trunc(js(m, "title"), 70) + size, ACCENT, js(m, "link"), true);
            if (shown++ < (many ? 2u : 6u)) picture(m, 48, 12);
            if (shown >= 25) break;
        }
    } else
        res->note("No identical copies found on the web.", DIM);
    if (all.contains("visual_matches") && all["visual_matches"].is_array() && !all["visual_matches"].empty()) {
        auto& vm = all["visual_matches"];
        res->section("Similar pictures (" + std::to_string(vm.size()) + ")");
        size_t i = 0;
        for (auto& m : vm) {
            long long w = num(m, "image_width"), h = num(m, "image_height");
            res->kv(trunc(js(m, "source").empty() ? "match" : js(m, "source"), 16),
                    trunc(js(m, "title"), 70) + (w && h ? "  " + std::to_string(w) + "\xc3\x97" + std::to_string(h) : ""), TEXT, js(m, "link"), i < 3);
            if (i < (many ? 1u : 3u)) picture(m, 36, 9);
            if (++i >= 20) break;
        }
    }
    if (all.contains("related_content") && all["related_content"].is_array())
        for (auto& r : all["related_content"]) res->kv("Related", js(r, "query"), DIM, js(r, "link"));
    res->note("Google Lens results via SerpApi. Matches are leads, not proof: check each source.", FAINT);
}

ResultPtr image(const std::string& in, const Opt&) {
    auto items = dropped_items(in);
    std::string label = items.size() == 1 ? items[0] : std::to_string(items.size()) + " files";
    auto res = std::make_shared<Result>("image", items.empty() ? str::trim(in) : label);
    banner("Image & file analysis", label);
    if (items.empty()) {
        res->note("Drag a picture or file onto this window, or give a path or image URL.", BAD);
        return res;
    }
    for (size_t i = 0; i < items.size(); i++) {
        if (items.size() > 1) res->section("File " + std::to_string(i + 1) + " of " + std::to_string(items.size()) + ": " + fsx::basename(items[i]));
        image_one(res, items[i], items.size() > 1);
    }
    return res;
}

static void image_one(ResultPtr& res, const std::string& target, bool many) {
    std::string data, img_url;
    std::string lt = str::lower(target);
    if (str::starts(lt, "http://") || str::starts(lt, "https://")) {
        img_url = target;
        http::Resp r;
        {
            Spinner sp("downloading file for analysis");
            r = http::get(target, 20, 25'000'000);
        }
        if (r.ok()) data = r.body;
        else res->note("Download failed (" + (r.status ? std::to_string(r.status) : r.error) + ").", WARN);
    } else if (fsx::is_file(target)) {
        data = fsx::read(target, 60'000'000);
        if (!many) res->section("File");
        res->kv("Name", fsx::basename(target));
        res->kv("Size on disk", str::fmt_int(data.size()) + " bytes");
    } else {
        res->note("Not a file or URL: " + target, BAD);
        return;
    }
    if (!data.empty() && !QUIET) show_picture(data, many ? 40 : 60, many ? 10 : 16);   // the picture itself, right here
    if (!data.empty()) {
        res->section("Content");
        res->kv("Type", magic(data), ACCENT);
        res->kv("Size", str::fmt_int(data.size()) + " bytes");
        res->kv("MD5", hashing::md5(data));
        res->kv("SHA1", hashing::sha1(data));
        std::string sha = hashing::sha256(data);
        res->kv("SHA256", sha, TEXT, "https://www.virustotal.com/gui/file/" + sha);
        auto ex = exif(data);
        res->section("EXIF metadata");
        if (!ex.empty()) {
            for (auto& kv : ex) {
                if (kv.first == "GPS")
                    res->kv("GPS", kv.second, OK, "https://www.google.com/maps?q=" + str::replace_all(kv.second, " ", ""), true);
                else {
                    bool strong = kv.first == "Owner" || kv.first == "Body serial" || kv.first == "Artist";
                    bool okc = strong || kv.first == "Make" || kv.first == "Model" || kv.first == "Taken";
                    res->kv(kv.first, kv.second, okc ? OK : TEXT, "", strong);
                }
            }
        } else
            res->note("No EXIF found (stripped — common for social-media images).");
        doc_fields(res, data);   // PDF / Office / ODF: authors, software, local paths
        auto m = magic(data);
        if (m.find("pcap") != std::string::npos) res->note("Packet capture — open it with the Wireshark module (W).", ACCENT);
        if (str::lower(m).find("image") != std::string::npos) lens(res, img_url, data, fsx::basename(target), many);   // pictures: Google Lens
    }
    if (!img_url.empty()) {
        std::string e = q(img_url);
        res->pivots({{"Google Lens", "https://lens.google.com/uploadbyurl?url=" + e},
                     {"Yandex Images", "https://yandex.com/images/search?rpt=imageview&url=" + e},
                     {"Bing Visual", "https://www.bing.com/images/search?view=detailv2&iss=sbi&q=imgurl:" + e},
                     {"TinEye", "https://tineye.com/search?url=" + e},
                     {"FotoForensics", "https://fotoforensics.com/?url=" + e},
                     {"→ Geolocate (Netryx)", "omnisight://geolocate/" + img_url}});
    } else
        res->pivots({{"Google Lens (upload)", "https://lens.google.com/"}, {"Yandex (upload)", "https://yandex.com/images/"},
                     {"TinEye (upload)", "https://tineye.com/"}, {"FotoForensics (ELA)", "https://fotoforensics.com/"},
                     {"PimEyes (faces)", "https://pimeyes.com/en"}, {"→ Geolocate (Netryx)", "omnisight://geolocate/" + target}});
}

// ── 8. CRYPTO ────────────────────────────────────────────────────────────────
namespace {
// amounts in a coin's smallest unit → "0.0123 BTC"
std::string coin_str(double units, int dec, const std::string& unit, int keep = 8) {
    char b[64];
    snprintf(b, sizeof b, "%.*f", keep, units / std::pow(10.0, dec));
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    size_t dot = s.find('.');
    if (dot == std::string::npos) dot = s.size();
    for (int i = (int)dot - 3; i > (s[0] == '-' ? 1 : 0); i -= 3) s.insert((size_t)i, ",");
    return s + " " + unit;
}
std::string money(double v, const std::string& cur) {
    char b[64];
    if (v >= 1e12) snprintf(b, sizeof b, "%.2fT", v / 1e12);
    else if (v >= 1e9) snprintf(b, sizeof b, "%.2fB", v / 1e9);
    else if (v >= 1e6) snprintf(b, sizeof b, "%.2fM", v / 1e6);
    else snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    if (v < 1e6) {   // thousands separators
        size_t dot = s.find('.');
        for (int i = (int)dot - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    }
    return (cur == "USD" ? "$" : cur == "EUR" ? "€" : cur + " ") + s;
}
double dnum(const json& j, const char* k) {
    if (!j.is_object() || !j.contains(k)) return 0;
    const json& v = j[k];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) return std::strtod(v.get<std::string>().c_str(), nullptr);
    return 0;
}
std::string sget(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : ""; }
std::string day_of(long long t) {
    if (t <= 0) return "";
    time_t tt = (time_t)t;
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%d", gmtime(&tt));
    return b;
}
long long iso_secs(const std::string& iso) {   // 2026-12-14T21:50:11Z → seconds (UTC)
    if (iso.size() < 19) return 0;
    struct tm tmv{};
    tmv.tm_year = std::atoi(iso.substr(0, 4).c_str()) - 1900;
    tmv.tm_mon = std::atoi(iso.substr(5, 2).c_str()) - 1;
    tmv.tm_mday = std::atoi(iso.substr(8, 2).c_str());
    tmv.tm_hour = std::atoi(iso.substr(11, 2).c_str());
    tmv.tm_min = std::atoi(iso.substr(14, 2).c_str());
    tmv.tm_sec = std::atoi(iso.substr(17, 2).c_str());
#ifdef _WIN32
    return (long long)_mkgmtime(&tmv);
#else
    return (long long)timegm(&tmv);
#endif
}
std::string short_addr(const std::string& a) { return a.size() > 18 ? a.substr(0, 10) + "…" + a.substr(a.size() - 6) : a; }

// what an address's own history says about who uses it
void activity_block(Result& r, const std::vector<long long>& times, json& data, bool service = false) {
    if (times.empty()) return;
    int hours[24] = {0}, wd[7] = {0};
    for (long long t : times) {
        time_t tt = (time_t)t;
        struct tm* g = gmtime(&tt);
        hours[g->tm_hour]++;
        wd[g->tm_wday]++;
    }
    json h = json::array();
    for (int i = 0; i < 24; i++) h.push_back(hours[i]);
    data["hours"] = h;
    if (times.size() < 8) return;
    // the quietest 6-hour window is usually night where the owner lives
    int best = 0, bestsum = 1 << 30;
    for (int s = 0; s < 24; s++) {
        int sum = 0;
        for (int k = 0; k < 6; k++) sum += hours[(s + k) % 24];
        if (sum < bestsum) { bestsum = sum; best = s; }
    }
    int mid = (best + 3) % 24;   // middle of the quiet window ≈ 03:00 local time
    int off = ((3 - mid) % 24 + 24) % 24;
    if (off > 12) off -= 24;
    static const char* REG[] = {"Hawaii", "Alaska", "US Pacific", "US Mountain", "US Central", "US Eastern", "Atlantic / South America", "Brazil / Argentina", "South Atlantic", "Cape Verde",
                                "UK / West Africa", "Central Europe", "Eastern Europe / Middle East", "Moscow / East Africa", "Gulf", "Pakistan", "Bangladesh", "Indochina",
                                "China / Singapore", "Japan / Korea", "Eastern Australia", "Pacific islands", "New Zealand"};
    int idx = off + 10;
    std::string region = idx >= 0 && idx < 23 ? REG[idx] : "";
    char z[16];
    snprintf(z, sizeof z, "UTC%+d", off);
    int busy = (int)(std::max_element(hours, hours + 24) - hours);
    r.section("When it is used");
    r.kv("Quietest hours (UTC)", std::to_string(best) + ":00–" + std::to_string((best + 6) % 24) + ":00 · " + std::to_string(bestsum) + " of " + std::to_string(times.size()) + " transactions");
    if (!service) r.kv("Likely time zone", std::string(z) + (region.empty() ? "" : " (" + region + ")") + " — if the quiet hours are the owner's night", ACCENT);
    r.kv("Busiest hour (UTC)", std::to_string(busy) + ":00");
    int weekend = wd[0] + wd[6];
    r.kv("Weekends", std::to_string(weekend * 100 / (int)times.size()) + "% of transactions");
    if (times.size() > 40 && bestsum * 24 >= (int)times.size() * 5) r.note("Activity is spread over every hour: typical of a bot, an exchange or a busy service, not one person.", DIM);
}

void btc_deep(Result& r, const std::string& addr, json& data) {
    const std::string B = "https://mempool.space/api";
    json info, prices, txs = json::array();
    {
        Spinner sp("asking mempool.space about " + short_addr(addr));
        Pool p(3);
        p.submit([&] { info = http::get_json(B + "/address/" + addr, 15); });
        p.submit([&] { prices = http::get_json(B + "/v1/prices", 10); });
        p.submit([&] { txs = http::get_json(B + "/address/" + addr + "/txs", 20); });
    }
    if (!info.is_object() || !info.contains("chain_stats")) {
        r.note("mempool.space did not answer — use the explorers below.", WARN);
        return;
    }
    const json &cs = info["chain_stats"], &ms = info.value("mempool_stats", json::object());
    double funded = dnum(cs, "funded_txo_sum") + dnum(ms, "funded_txo_sum"), spent = dnum(cs, "spent_txo_sum") + dnum(ms, "spent_txo_sum");
    long long ntx = (long long)(dnum(cs, "tx_count") + dnum(ms, "tx_count"));
    double bal = funded - spent, usd = dnum(prices, "USD"), eur = dnum(prices, "EUR");
    // more history: 25 confirmed transactions per page
    if (txs.is_array() && ntx > (long long)txs.size()) {
        Spinner sp("reading older transactions");
        for (int page = 0; page < 3 && txs.size() < (size_t)ntx; page++) {
            std::string last;
            for (auto it = txs.rbegin(); it != txs.rend(); ++it)
                if ((*it).value("status", json::object()).value("confirmed", false)) { last = sget(*it, "txid"); break; }
            if (last.empty()) break;
            json more = http::get_json(B + "/address/" + addr + "/txs/chain/" + last, 15);
            if (!more.is_array() || more.empty()) break;
            for (auto& t : more) txs.push_back(t);
        }
    }
    std::string type = str::starts(addr, "bc1p") ? "Taproot (bc1p…)" : str::starts(addr, "bc1q") ? "native SegWit (bc1q…)" : addr[0] == '3' ? "P2SH (3…): multisig or wrapped SegWit" : "legacy P2PKH (1…)";
    r.section("Address");
    r.kv("Chain", "Bitcoin", ACCENT);
    r.kv("Type", type);
    r.section("Balance");
    r.kv("Balance", coin_str(bal, 8, "BTC") + (usd > 0 ? " · " + money(bal / 1e8 * usd, "USD") + (eur > 0 ? " · " + money(bal / 1e8 * eur, "EUR") : "") : ""), bal > 0 ? OK : TEXT, "", bal > 0);
    r.kv("Total received", coin_str(funded, 8, "BTC") + (usd > 0 ? " · " + money(funded / 1e8 * usd, "USD") + " today" : ""));
    r.kv("Total sent", coin_str(spent, 8, "BTC"));
    r.kv("Transactions", std::to_string(ntx), ACCENT, "", ntx > 0);
    if (dnum(ms, "tx_count") > 0) r.kv("Unconfirmed now", std::to_string((long long)dnum(ms, "tx_count")), WARN);
    data["balance"] = bal / 1e8; data["usd"] = usd > 0 ? bal / 1e8 * usd : 0; data["received"] = funded / 1e8; data["sent"] = spent / 1e8; data["txs"] = ntx;
    if (!txs.is_array() || txs.empty()) return;
    // per transaction: what this address gained or lost, and with whom
    std::map<std::string, double> to, from;
    std::vector<long long> times;
    long long first = 0, last = 0;
    bool coinbase = false;
    json flow = json::array();
    struct Row { long long t; double net; std::string id; };
    std::vector<Row> rows;
    for (auto& t : txs) {
        double in = 0, out = 0;
        std::set<std::string> ins, outs;
        for (auto& v : t.value("vin", json::array())) {
            if (v.value("is_coinbase", false)) coinbase = true;
            const json& po = v.value("prevout", json::object());
            std::string a = sget(po, "scriptpubkey_address");
            if (a == addr) in += dnum(po, "value");
            else if (!a.empty()) ins.insert(a);
        }
        for (auto& v : t.value("vout", json::array())) {
            std::string a = sget(v, "scriptpubkey_address");
            if (a == addr) out += dnum(v, "value");
            else if (!a.empty()) outs.insert(a);
        }
        double net = out - in;
        long long bt = (long long)dnum(t.value("status", json::object()), "block_time");
        if (bt > 0) {
            times.push_back(bt);
            if (!first || bt < first) first = bt;
            if (bt > last) last = bt;
        }
        rows.push_back({bt, net, sget(t, "txid")});
        flow.push_back({{"t", bt}, {"v", net / 1e8}});
        if (net < 0) for (auto& a : outs) to[a] += 1;
        else for (auto& a : ins) from[a] += 1;
    }
    data["flow"] = flow;
    bool all = (long long)txs.size() >= ntx;
    r.section("History");
    r.kv(all ? "First activity" : "Oldest of the " + std::to_string(txs.size()) + " newest", day_of(first), TEXT, "", false);
    r.kv("Last activity", day_of(last), OK, "", true);
    if (first && last) r.kv("Active for", std::to_string((last - first) / 86400) + " days");
    if (coinbase) r.kv("Mining", "received a block reward directly (a miner or mining pool)", ACCENT, "", true);
    if (ntx > 1000) r.note("Thousands of transactions: typical of an exchange, payment processor or other service, not a personal wallet.", DIM);
    else if (ntx <= 2 && bal == 0) r.note("Used once and emptied: careful wallets do this, so the address alone says little.", DIM);
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.t > b.t; });
    r.section("Recent transactions");
    for (size_t i = 0; i < rows.size() && i < 12; i++)
        r.kv(rows[i].t ? day_of(rows[i].t) : "unconfirmed", std::string(rows[i].net >= 0 ? "In " : "Out ") + coin_str(std::fabs(rows[i].net), 8, "BTC") +
             (usd > 0 ? " · " + money(std::fabs(rows[i].net) / 1e8 * usd, "USD") + " today" : ""), rows[i].net >= 0 ? OK : TEXT, "https://mempool.space/tx/" + rows[i].id);
    auto top = [&](std::map<std::string, double>& m, const std::string& title, const std::string& what) {
        if (m.empty()) return;
        std::vector<std::pair<std::string, double>> v(m.begin(), m.end());
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
        r.section(title);
        for (size_t i = 0; i < v.size() && i < 8; i++)
            r.kv(short_addr(v[i].first), std::to_string((int)v[i].second) + " transaction" + (v[i].second == 1 ? "" : "s") + " · " + what, v[i].second > 1 ? ACCENT : TEXT,
                 "omnisight://crypto/" + v[i].first, v[i].second > 1);
    };
    top(to, "Sends money to", "click to look it up");
    top(from, "Gets money from", "click to look it up");
    activity_block(r, times, data, ntx > 1000);
}

void evm_deep(Result& r, const std::string& addr, json& data) {
    const std::string B = "https://eth.blockscout.com/api/v2/addresses/" + addr;
    json a, counters, txs, tokens;
    std::vector<std::pair<std::string, long long>> chains;
    std::mutex mx;
    {
        Spinner sp("asking Blockscout about " + short_addr(addr) + " on Ethereum and 5 other chains");
        Pool p(9);
        p.submit([&] { a = http::get_json(B, 15); });
        p.submit([&] { counters = http::get_json(B + "/counters", 15); });
        p.submit([&] { txs = http::get_json(B + "/transactions", 20); });
        p.submit([&] { tokens = http::get_json(B + "/token-balances", 12); });
        for (const char* c : {"base", "optimism", "arbitrum", "polygon", "gnosis"})
            p.submit([&, c] {
                json j = http::get_json("https://" + std::string(c) + ".blockscout.com/api/v2/addresses/" + addr + "/counters", 10);
                long long n = (long long)dnum(j, "transactions_count") + (long long)dnum(j, "token_transfers_count");
                if (n > 0) { std::lock_guard<std::mutex> g(mx); chains.push_back({c, n}); }
            });
    }
    if (!a.is_object() || !a.contains("hash")) {
        r.note("Blockscout did not answer — use the explorers below.", WARN);
        return;
    }
    double bal = dnum(a, "coin_balance"), rate = dnum(a, "exchange_rate");
    r.section("Address");
    r.kv("Chain", "Ethereum (the same address works on every EVM chain)", ACCENT);
    std::string ens = sget(a, "ens_domain_name");
    if (!ens.empty()) r.kv("ENS name", ens, OK, "https://app.ens.domains/" + ens, true);
    std::vector<std::string> names;
    if (!sget(a, "name").empty()) names.push_back(sget(a, "name"));
    for (auto& t : a.value("public_tags", json::array())) if (!sget(t, "display_name").empty()) names.push_back(sget(t, "display_name"));
    auto tags_of = [&](const json& o) {
        if (o.is_object() && o.contains("metadata") && o["metadata"].is_object())
            for (auto& t : o["metadata"].value("tags", json::array()))
                if (!sget(t, "name").empty() && (sget(t, "tagType") == "name" || sget(t, "tagType") == "generic" || sget(t, "tagType").empty())) names.push_back(sget(t, "name"));
        for (auto& t : o.value("public_tags", json::array())) if (!sget(t, "display_name").empty()) names.push_back(sget(t, "display_name"));
    };
    tags_of(a);
    if (txs.is_object() && txs.contains("items"))   // labels often travel with the address inside its transactions
        for (auto& t : txs["items"])
            for (const char* side : {"from", "to"})
                if (t.contains(side) && t[side].is_object() && str::lower(sget(t[side], "hash")) == str::lower(addr)) tags_of(t[side]);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (!names.empty()) r.kv("Public labels", str::join(names, " · "), OK, "", true);
    bool contract = a.value("is_contract", false);
    std::string impl;
    for (auto& i : a.value("implementations", json::array())) if (!sget(i, "name").empty()) impl = sget(i, "name");
    r.kv("Kind", contract ? (sget(a, "proxy_type") == "eip7702" ? "wallet with smart-account code (EIP-7702" + (impl.empty() ? std::string(")") : ": " + impl + ")")
                                                                 : "smart contract" + (impl.empty() ? std::string() : " (" + impl + ")"))
                          : "ordinary wallet (EOA): controlled by one private key");
    if (a.value("is_scam", false)) r.kv("Warning", "Blockscout marks this address as a SCAM", BAD, "", true);
    if (!sget(a, "creator_address_hash").empty()) r.kv("Created by", sget(a, "creator_address_hash"), ACCENT, "omnisight://crypto/" + sget(a, "creator_address_hash"), true);
    r.section("Balance");
    r.kv("Balance", coin_str(bal, 18, "ETH", 6) + (rate > 0 ? " · " + money(bal / 1e18 * rate, "USD") : ""), bal > 0 ? OK : TEXT, "", bal > 0);
    long long ntx = (long long)dnum(counters, "transactions_count"), ntt = (long long)dnum(counters, "token_transfers_count");
    if (counters.is_object()) {
        r.kv("Transactions", std::to_string(ntx), ACCENT, "", ntx > 0);
        r.kv("Token transfers", std::to_string(ntt));
    }
    data["balance"] = bal / 1e18; data["usd"] = rate > 0 ? bal / 1e18 * rate : 0; data["txs"] = ntx;
    if (tokens.is_array() && !tokens.empty()) {
        struct Tk { std::string name; double amt, usd; std::string addr; };
        std::vector<Tk> tk;
        for (auto& t : tokens) {
            const json& tok = t.value("token", json::object());
            if (sget(tok, "type") != "ERC-20" && !sget(tok, "type").empty()) continue;
            double dec = dnum(tok, "decimals"), amt = dnum(t, "value") / std::pow(10.0, dec), er = dnum(tok, "exchange_rate");
            if (amt <= 0 || er <= 0) continue;   // unpriced tokens are mostly spam airdrops
            tk.push_back({sget(tok, "symbol") + (sget(tok, "name").empty() ? "" : " (" + sget(tok, "name") + ")"), amt, amt * er, sget(tok, "address_hash")});
        }
        std::sort(tk.begin(), tk.end(), [](const Tk& x, const Tk& y) { return x.usd > y.usd; });
        if (!tk.empty()) {
            r.section("Tokens held (priced)");
            for (size_t i = 0; i < tk.size() && i < 10; i++) {
                char b[64];
                snprintf(b, sizeof b, "%.4g", tk[i].amt);
                r.kv(tk[i].name, std::string(b) + " · " + money(tk[i].usd, "USD"), tk[i].usd > 1000 ? OK : TEXT, "https://eth.blockscout.com/token/" + tk[i].addr);
            }
        }
    }
    if (!chains.empty()) {
        std::sort(chains.begin(), chains.end(), [](auto& x, auto& y) { return x.second > y.second; });
        r.section("Also used on");
        for (auto& c : chains)
            r.kv(std::string(1, (char)toupper(c.first[0])) + c.first.substr(1), std::to_string(c.second) + " transactions and token transfers", ACCENT,
                 "https://" + c.first + ".blockscout.com/address/" + addr, true);
    }
    if (!txs.is_object() || !txs.contains("items")) return;
    std::map<std::string, int> to, from;
    std::map<std::string, std::string> label;
    std::vector<long long> times;
    json flow = json::array();
    std::string me = str::lower(addr);
    r.section("Recent transactions");
    int shown = 0;
    long long first = 0, last = 0;
    for (auto& t : txs["items"]) {
        const json &f = t.value("from", json::object()), &tt = t.value("to", json::object());
        std::string fa = sget(f, "hash"), ta = sget(tt, "hash");
        bool out = str::lower(fa) == me;
        const json& other = out ? tt : f;
        std::string oa = sget(other, "hash");
        std::string on = !sget(other, "ens_domain_name").empty() ? sget(other, "ens_domain_name") : sget(other, "name");
        if (other.is_object() && other.contains("metadata") && other["metadata"].is_object())
            for (auto& tg : other["metadata"].value("tags", json::array())) if (sget(tg, "tagType") == "name" && on.empty()) on = sget(tg, "name");
        if (!oa.empty() && !on.empty()) label[oa] = on;
        if (!oa.empty()) (out ? to : from)[oa]++;
        long long ts = iso_secs(sget(t, "timestamp"));
        if (ts) { times.push_back(ts); if (!first || ts < first) first = ts; if (ts > last) last = ts; }
        double v = dnum(t, "value") / 1e18;
        flow.push_back({{"t", ts}, {"v", out ? -v : v}});
        if (shown++ < 12)
            r.kv(day_of(ts), std::string(out ? "sent " : "received ") + coin_str(v * 1e18, 18, "ETH", 6) + (out ? " to " : " from ") + (on.empty() ? short_addr(oa) : on) +
                 (sget(t, "method").empty() || str::starts(sget(t, "method"), "0x") ? "" : " · " + sget(t, "method")),
                 out ? TEXT : OK, "https://eth.blockscout.com/tx/" + sget(t, "hash"));
    }
    data["flow"] = flow;
    r.section("History");
    r.kv("Oldest of the newest " + std::to_string(txs["items"].size()), day_of(first));
    r.kv("Last activity", day_of(last), OK, "", true);
    auto top = [&](std::map<std::string, int>& m, const std::string& title) {
        if (m.empty()) return;
        std::vector<std::pair<std::string, int>> v(m.begin(), m.end());
        std::sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.second > y.second; });
        r.section(title);
        for (size_t i = 0; i < v.size() && i < 8; i++)
            r.kv(label.count(v[i].first) ? label[v[i].first] : short_addr(v[i].first), std::to_string(v[i].second) + " transaction" + (v[i].second == 1 ? "" : "s") + " · " + short_addr(v[i].first),
                 label.count(v[i].first) ? OK : TEXT, "omnisight://crypto/" + v[i].first, v[i].second > 1 || label.count(v[i].first));
    };
    top(to, "Sends to");
    top(from, "Gets from");
    activity_block(r, times, data, ntx > 5000);
}
}   // namespace

ResultPtr crypto(const std::string& in, const Opt&) {
    std::string addr = str::trim(in);
    if (addr.size() > 2 && addr[0] == '"' && addr.back() == '"') addr = addr.substr(1, addr.size() - 2);
    auto res = std::make_shared<Result>("crypto", addr);
    banner("Crypto wallet", addr, "balance · history · counterparties · time zone · labels · sanctions");
    std::string coin, unit;
    if (rx(ETH, addr)) { coin = "eth"; unit = "ETH"; }
    else if (rx(BTC, addr)) { coin = "btc"; unit = "BTC"; }
    else if (rx(LTC, addr)) { coin = "ltc"; unit = "LTC"; }
    else if (rx(DOGE, addr)) { coin = "doge"; unit = "DOGE"; }
    else if (rx(R"(^T[1-9A-HJ-NP-Za-km-z]{33}$)", addr)) { coin = "trx"; unit = "TRX"; }
    else if (rx(R"(^[48][0-9AB][1-9A-HJ-NP-Za-km-z]{93}$)", addr)) { coin = "xmr"; unit = "XMR"; }
    json data = {{"view", "crypto"}, {"chain", unit}, {"address", addr}};
    if (coin == "btc") btc_deep(*res, addr, data);
    else if (coin == "eth") evm_deep(*res, addr, data);
    else if (coin == "ltc" || coin == "doge") {
        int dec = 8;
        json j;
        {
            Spinner sp("querying blockchain");
            j = http::get_json("https://api.blockcypher.com/v1/" + coin + "/main/addrs/" + addr + "/balance", 15);
        }
        res->section("Address");
        res->kv("Chain", coin == "ltc" ? "Litecoin" : "Dogecoin", ACCENT);
        if (j.is_object() && !j.contains("error")) {
            res->section("Balance");
            res->kv("Balance", coin_str(dnum(j, "final_balance"), dec, unit), OK, "", dnum(j, "final_balance") > 0);
            res->kv("Total received", coin_str(dnum(j, "total_received"), dec, unit));
            res->kv("Total sent", coin_str(dnum(j, "total_sent"), dec, unit));
            long long ntx = (long long)dnum(j, "final_n_tx");
            res->kv("Transactions", std::to_string(ntx), ACCENT, "", ntx > 0);
            data["balance"] = dnum(j, "final_balance") / 1e8; data["txs"] = ntx;
        } else
            res->note("Blockchain API unavailable or rate-limited — use the explorers below.", WARN);
    } else if (coin == "trx") {
        res->section("Address");
        res->kv("Chain", "TRON (USDT on TRON is common in scams and OTC trades)", ACCENT);
        res->note("TRON's free explorers need a key now: open Tronscan below.", DIM);
    } else if (coin == "xmr") {
        res->section("Address");
        res->kv("Chain", "Monero", ACCENT);
        res->note("Monero hides balances and transactions by design: nothing can be read from the address itself. Search where it was published instead.", WARN);
    } else {
        res->section("Address");
        res->kv("Chain", "not recognised", BAD);
        res->note("Supported: Bitcoin (1…, 3…, bc1…), Ethereum and EVM chains (0x…), Litecoin, Dogecoin, TRON (T…), Monero.", DIM);
    }
    if (!coin.empty()) res->data = data;
    std::string chain = coin == "eth" ? "ethereum" : coin == "ltc" ? "litecoin" : coin == "doge" ? "dogecoin" : "bitcoin";
    std::vector<std::pair<std::string, std::string>> p;
    if (coin == "eth") p = {{"Etherscan", "https://etherscan.io/address/" + addr}, {"Blockscout", "https://eth.blockscout.com/address/" + addr},
                            {"Arkham (entity graph)", "https://intel.arkm.com/explorer/address/" + addr}, {"DeBank (portfolio)", "https://debank.com/profile/" + addr}};
    else if (coin == "btc") p = {{"Mempool.space", "https://mempool.space/address/" + addr}, {"Blockchair", "https://blockchair.com/bitcoin/address/" + addr},
                                 {"WalletExplorer (clusters)", "https://www.walletexplorer.com/address/" + addr}, {"Arkham (entity graph)", "https://intel.arkm.com/explorer/address/" + addr}};
    else if (coin == "trx") p = {{"Tronscan", "https://tronscan.org/#/address/" + addr}};
    else if (coin == "xmr") p = {};
    else p = {{"Blockchair", "https://blockchair.com/" + chain + "/address/" + addr}};
    if (coin != "xmr") {
        p.push_back({"Breadcrumbs (graph)", "https://www.breadcrumbs.app/reports/" + addr});
        p.push_back({"Chainabuse (scam reports)", "https://www.chainabuse.com/address/" + addr});
    }
    p.push_back({"Google search", "https://www.google.com/search?q=%22" + addr + "%22"});
    res->pivots(p);
    return res;
}

// ── 9. DORKS ─────────────────────────────────────────────────────────────────
ResultPtr dorks(const std::string& in, const Opt&) {
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("dorks", t);
    banner("Dork builder", t, "Google · GitHub · Shodan · paste sites");
    bool isd = is_domain(t);
    auto g = [](const std::string& qq) { return "https://www.google.com/search?q=" + http::q(qq); };
    std::vector<std::pair<std::string, std::string>> sets;
    std::string Q = "\"" + t + "\"";
    if (isd) {
        sets = {{"Indexed pages", "site:" + t}, {"Subdomains", "site:*." + t + " -www"},
                {"Documents", "site:" + t + " ext:pdf OR ext:doc OR ext:docx OR ext:xls OR ext:xlsx OR ext:ppt"},
                {"Config / env files", "site:" + t + " ext:env OR ext:ini OR ext:conf OR ext:cfg OR ext:yml"},
                {"Logs / backups / SQL", "site:" + t + " ext:log OR ext:bak OR ext:sql OR ext:old"},
                {"Login pages", "site:" + t + " inurl:login OR inurl:signin OR intitle:login"},
                {"Open directories", "site:" + t + " intitle:\"index of\""},
                {"Admin panels", "site:" + t + " inurl:admin OR inurl:dashboard OR inurl:cpanel"},
                {"Exposed errors", "site:" + t + " \"sql syntax\" OR \"warning: mysql\" OR \"stack trace\""},
                {"Mentions elsewhere", Q + " -site:" + t},
                {"Paste sites", Q + " site:pastebin.com OR site:ghostbin.com OR site:justpaste.it"},
                {"Code & docs", Q + " site:github.com OR site:gitlab.com OR site:trello.com"},
                {"Employees (LinkedIn)", "site:linkedin.com/in \"" + t.substr(0, t.find('.')) + "\""},
                {"Email addresses", "\"@" + t + "\""}};
    } else {
        sets = {{"Exact phrase", Q},
                {"Social profiles", Q + " site:twitter.com OR site:x.com OR site:instagram.com OR site:facebook.com OR site:tiktok.com"},
                {"LinkedIn", "site:linkedin.com " + Q}, {"Documents", Q + " ext:pdf OR ext:docx OR ext:xlsx"},
                {"Forums", Q + " inurl:forum OR inurl:thread OR site:reddit.com"},
                {"Paste sites", Q + " site:pastebin.com OR site:justpaste.it OR site:rentry.co"},
                {"Images", Q + " filetype:jpg OR filetype:png"}, {"CV / resume", Q + " resume OR cv OR curriculum"},
                {"Contact info", Q + " email OR phone OR contact"}, {"Code", Q + " site:github.com OR site:gitlab.com"}};
    }
    res->section("Google dorks");
    for (auto& s : sets) res->link(s.first, g(s.second), s.second);
    res->section("Other engines");
    res->link("GitHub code search", "https://github.com/search?q=" + q(Q) + "&type=code");
    res->link("Bing", "https://www.bing.com/search?q=" + q(Q));
    res->link("DuckDuckGo", "https://duckduckgo.com/?q=" + q(Q));
    res->link("Yandex", "https://yandex.com/search/?text=" + q(Q));
    if (isd) {
        res->link("Shodan", "https://www.shodan.io/search?query=" + q("hostname:" + t));
        res->link("Censys", "https://search.censys.io/search?resource=hosts&q=" + q(t));
        res->link("Grep.app (code)", "https://grep.app/search?q=" + q(t));
        res->link("Public buckets", "https://buckets.grayhatwarfare.com/files?keywords=" + q(t.substr(0, t.find('.'))));
    }
    return res;
}

// ── 11. HITTA.SE (Swedish public directory) ──────────────────────────────────
// hitta.se renders every page from a Next.js data blob, so the structured records are read
// straight out of the page instead of scraping hashed CSS classes that change on every deploy.
// One search can land on three different pages, and all three are handled:
//   many matches  → /lista/person   props.pageProps.result.persons
//   one match     → /detalj/person  props.pageProps.person   (hitta.se redirects straight to it)
//   no match      → /nolltraff      no data at all
static json next_data(const std::string& html) {
    size_t a = html.find("id=\"__NEXT_DATA__\"");
    if (a == std::string::npos) return json();
    a = html.find('>', a);
    size_t b = html.find("</script>", a);
    if (a == std::string::npos || b == std::string::npos) return json();
    return json::parse(html.substr(a + 1, b - a - 1), nullptr, false);
}

static std::string jstr(const json& j, const char* key) {
    if (!j.is_object() || !j.contains(key)) return "";
    const json& v = j[key];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    if (v.is_number()) return std::to_string(v.get<double>());
    return "";
}

// attributes come as an object on a detail page and as [{name,value}] in a result list
static std::string hitta_attr(const json& p, const std::string& name) {
    if (p.contains("attributes") && p["attributes"].is_object()) {
        auto it = p["attributes"].find(name);
        if (it != p["attributes"].end()) return it->is_string() ? it->get<std::string>() : it->dump();
    }
    for (const char* k : {"attribute", "attributes"})
        if (p.contains(k) && p[k].is_array())
            for (auto& a : p[k])
                if (jstr(a, "name") == name) return jstr(a, "value");
    return "";
}

// "Anna Svensson, Malmö" and "Anna Svensson Malmö" are the same query to hitta.se
static std::string hitta_query(const std::string& in) {
    return str::squash(str::replace_all(str::trim(in), ",", " "));
}

static std::string hitta_city(const json& p) {
    std::string zc = jstr(p, "zipCity");
    if (!zc.empty()) {
        size_t sp = zc.find(' ');
        return sp == std::string::npos ? zc : zc.substr(sp + 1);
    }
    for (const char* k : {"addresses", "address"})
        if (p.contains(k) && p[k].is_array() && !p[k].empty()) return jstr(p[k][0], "city");
    return "";
}

static std::string hitta_profile(const json& p, const std::string& city) {
    std::string id = jstr(p, "id");
    if (id.empty()) return "";
    std::string slug;
    for (char ch : str::lower(jstr(p, "displayName"))) slug += ch == ' ' ? '+' : ch;
    std::string area = str::lower(city.empty() ? std::string("sverige") : city);
    return "https://www.hitta.se/" + str::urlenc(slug, "-_.~+") + "/" + str::urlenc(area, "-_.~") + "/person/" + id;
}

static std::string hitta_phones(const json& p) {
    std::vector<std::string> out;
    for (const char* field : {"allPhones", "phone"}) {
        if (!p.contains(field) || !p[field].is_array()) continue;
        for (auto& ph : p[field]) {
            std::string shown = jstr(ph, "displayAs"), e164 = jstr(ph, "callTo"), label = jstr(ph, "label");
            if (shown.empty()) shown = e164;
            if (shown.empty()) continue;
            std::string s = shown;
            if (!e164.empty() && e164 != shown) s += " (" + e164 + ")";
            if (!label.empty()) s += " · " + label;
            if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
        }
        if (!out.empty()) break;   // allPhones is the fuller list; only fall back when it is absent
    }
    return str::join(out, "   ");
}

static std::string hitta_employers(const json& p) {
    std::vector<std::string> out;
    if (p.contains("employers") && p["employers"].is_array())
        for (auto& e : p["employers"]) {
            std::string n = jstr(e, "name");
            if (!n.empty()) out.push_back(n);
        }
    return str::join(out, ", ");
}

// hitta.se is behind a CDN that occasionally throttles; retry briefly rather than giving up
static http::Resp hitta_get(const std::string& url) {
    http::Resp r;
    for (int attempt = 0; attempt < 3; attempt++) {
        r = http::get(url, 0, 2'000'000,
                      {{"Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"},
                       {"Accept-Language", "sv-SE,sv;q=0.9,en-US;q=0.8,en;q=0.7"},
                       {"Referer", "https://www.hitta.se/"},
                       {"Upgrade-Insecure-Requests", "1"},
                       {"Sec-Fetch-Dest", "document"},
                       {"Sec-Fetch-Mode", "navigate"},
                       {"Sec-Fetch-Site", "same-origin"},
                       {"Sec-Fetch-User", "?1"}});
        bool retryable = r.status == 0 || r.status == 403 || r.status == 429 || r.status >= 500;
        if (!retryable || ui::CANCEL) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(700 * (attempt + 1)));
    }
    return r;
}

// 1 234 567 kr, the way Swedish money is written
static std::string kr(double v) {
    if (v <= 0) return "";
    char buf[32];
    snprintf(buf, sizeof buf, "%.0f", v);
    std::string d = buf, out;
    for (size_t i = 0; i < d.size(); i++) {
        if (i && (d.size() - i) % 3 == 0) out += ' ';
        out += d[i];
    }
    return out + " kr";
}

static double jnum(const json& j, const char* key) {
    if (!j.is_object() || !j.contains(key)) return 0;
    const json& v = j[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {   // hitta.se pre-formats some numbers as "2 100 000"
        std::string s;
        for (char ch : v.get<std::string>())
            if (isdigit((unsigned char)ch) || ch == '.') s += ch;
        return s.empty() ? 0 : atof(s.c_str());
    }
    return 0;
}

// walk a dotted path, e.g. dig(pp, "serviceAggregator.hemnet_statistics.values")
static const json* dig(const json& root, const std::string& path) {
    const json* cur = &root;
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t dot = path.find('.', pos);
        std::string part = path.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
        if (!cur->is_object() || !cur->contains(part)) return nullptr;
        cur = &(*cur)[part];
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    return cur;
}

// who else is registered at the same address — hitta.se publishes these names on the page
static void hitta_household(ResultPtr& res, const json* addr, const std::string& self_id) {
    if (!addr || !addr->contains("apartmentResidents") || !(*addr)["apartmentResidents"].is_object()) return;
    const json& ar = (*addr)["apartmentResidents"];
    std::vector<std::string> people;
    if (ar.contains("persons") && ar["persons"].is_array())
        for (auto& p : ar["persons"]) {
            if (jstr(p, "id") == self_id) continue;   // the person we looked up
            std::string n = jstr(p, "displayName"), b = jstr(p, "birthday");
            if (n.empty()) continue;
            if (b.size() >= 4) {
                int yr = atoi(b.substr(0, 4).c_str());
                std::time_t now = std::time(nullptr);
                std::tm tm{};
                localtime_s(&tm, &now);
                if (yr > 1900) n += ", " + std::to_string(tm.tm_year + 1900 - yr);
            }
            people.push_back(n);
        }
    std::vector<std::string> firms;
    if (ar.contains("companies") && ar["companies"].is_array())
        for (auto& c : ar["companies"]) {
            std::string n = jstr(c, "displayName");
            if (!n.empty() && std::find(firms.begin(), firms.end(), n) == firms.end()) firms.push_back(n);
        }
    if (people.empty() && firms.empty()) return;

    res->section("Lives with");
    if (people.empty()) res->note("Nobody else is registered at this address.", DIM);
    for (size_t i = 0; i < people.size(); i++) res->kv(i ? "" : "Household", people[i], WHITE, "", true);
    for (size_t i = 0; i < firms.size(); i++) res->kv(i ? "" : "Companies here", firms[i]);
    res->note("Registered at the same address — housemates, family, or just the same stairwell.", DIM);
}

// what the home is and what it is worth (estimates: hitta.se publishes no purchase price)
static void hitta_home(ResultPtr& res, const json& pp) {
    const json* obj = dig(pp, "serviceAggregator.floor_area.values.object");
    if (!obj) obj = dig(pp, "serviceAggregator.floorArea.object");
    const json* hv = dig(pp, "serviceAggregator.hemnet_statistics.values.hemnetValuation");
    const json* ra = dig(pp, "serviceAggregator.realai_evaluation.values");
    const json* hs = dig(pp, "serviceAggregator.hemnet_statistics.values.hemnetStatistics");
    if (!obj && !hv && !ra) return;

    res->section("The home");
    if (obj) {
        std::string own = str::lower(jstr(*obj, "owning_type"));
        std::string kind = own == "bostadsrätt"  ? "Condominium (bostadsrätt)"
                           : own == "hyresrätt"  ? "Rental flat (hyresrätt)"
                           : own == "äganderätt" ? "Owned house (äganderätt)"
                                                 : own;
        res->kv("Type", kind);
        double size = jnum(*obj, "size");
        int rooms = (int)jnum(*obj, "no_rooms");
        std::string sz;
        if (size > 0) sz = std::to_string((int)size) + " m²";
        if (rooms > 0) sz += (sz.empty() ? "" : ", ") + std::to_string(rooms) + " room" + (rooms == 1 ? "" : "s");
        res->kv("Size", sz);
        res->kv("Built", jstr(*obj, "building_year"));
    }
    if (hv) {
        double point = jnum(*hv, "output_point"), lo = jnum(*hv, "output_lower"), hi = jnum(*hv, "output_upper");
        std::string conf = str::lower(jstr(*hv, "output_confidence"));
        std::string v = kr(point);
        if (!v.empty() && lo > 0 && hi > 0) v += "   (" + kr(lo) + " – " + kr(hi) + (conf.empty() ? "" : ", " + conf + " confidence") + ")";
        res->kv("Valued at", v, OK, "", !v.empty());
        if (!v.empty()) res->note("Hemnet's estimate of this home today — not what they paid for it.", DIM);
    }
    if (ra) {
        double p = jnum(*ra, "predictedPrice"), sq = jnum(*ra, "sqmPrice");
        std::string v = kr(p);
        if (!v.empty() && sq > 0) v += "   (" + kr(sq) + "/m²)";
        res->kv("Second estimate", v, TEXT);
    }
    if (hs) {
        const json* dl = dig(*hs, "districtLevel");
        if (dl) {
            std::string area = jstr(*dl, "area");
            const json* ap = dig(*dl, "apartments");
            if (ap && jnum(*ap, "medianPrice") > 0)
                res->kv("Area median", kr(jnum(*ap, "medianPrice")) + " for flats" + (area.empty() ? "" : " in " + area) + "   (" +
                                           kr(jnum(*ap, "averagePricePerSqm")) + "/m²)");
            const json* ho = dig(*dl, "houses");
            if (ho && jnum(*ho, "medianPrice") > 0) res->kv("Houses nearby", kr(jnum(*ho, "medianPrice")) + " median");
        }
    }
    const json* nb = dig(pp, "neighbourhood");
    if (nb) res->kv("Neighbourhood", jstr(*nb, "ingress"));
}

// where they lived before
static void hitta_history(ResultPtr& res, const json& pp) {
    const json* ah = dig(pp, "addressHistory");
    if (!ah || !ah->is_array() || ah->empty()) return;
    res->section("Previous addresses");
    size_t n = 0;
    for (auto& a : *ah) {
        std::string st = jstr(a, "streetname");
        if (st.empty()) st = jstr(a, "street");
        std::string no = jstr(a, "streetno");
        if (no.empty()) no = jstr(a, "number");
        std::string town = jstr(a, "postort");
        if (st.empty()) continue;
        std::string when;
        if (a.contains("date") && a["date"].is_number()) {   // epoch milliseconds
            std::time_t t = (std::time_t)(a["date"].get<double>() / 1000.0);
            std::tm tm{};
            localtime_s(&tm, &t);
            char b[16];
            strftime(b, sizeof b, "%b %Y", &tm);
            when = b;
        }
        res->kv(when.empty() ? "Earlier" : when, str::trim(st + " " + no) + (town.empty() ? "" : ", " + town));
        if (++n >= 8) break;
    }
    res->note("Registered addresses in date order, newest first.", DIM);
}

// ── merinfo.se: the cars registered to the same person ───────────────────────
// merinfo.se lists the vehicles a person owns on their profile page. The profile is
// only trusted when it shows the same street and postal town as the hitta.se record.
static http::Resp merinfo_get(const std::string& url) {
    http::Resp r;
    for (int attempt = 0; attempt < 2; attempt++) {
        r = http::get(url, 15, 2'000'000,
                      {{"Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"},
                       {"Accept-Language", "sv-SE,sv;q=0.9,en-US;q=0.8,en;q=0.7"},
                       {"Referer", "https://www.merinfo.se/"},
                       {"Upgrade-Insecure-Requests", "1"},
                       {"Sec-Fetch-Dest", "document"},
                       {"Sec-Fetch-Mode", "navigate"},
                       {"Sec-Fetch-Site", "same-origin"}});
        bool retryable = r.status == 0 || r.status == 429 || r.status >= 500;
        if (!retryable || ui::CANCEL) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(800 * (attempt + 1)));
    }
    return r;
}

// the page as lines of visible text
static std::vector<std::string> merinfo_lines(const std::string& html) {
    // drop scripts and styles (plain finds: std::regex overflows the stack on big pages)
    std::string s, lo = str::lower(html);
    for (size_t pos = 0;;) {
        size_t a = std::min(lo.find("<script", pos), lo.find("<style", pos));
        if (a == std::string::npos) { s += html.substr(pos); break; }
        s += html.substr(pos, a - pos) + "\n";
        bool scr = lo.compare(a, 7, "<script") == 0;
        size_t b = lo.find(scr ? "</script>" : "</style>", a);
        if (b == std::string::npos) break;
        pos = b + (scr ? 9 : 8);
    }
    std::string o;
    bool in = false;
    for (char ch : s) {
        if (ch == '<') { in = true; o += '\n'; }
        else if (ch == '>') in = false;
        else if (!in) o += ch;
    }
    std::vector<std::string> out;
    for (auto& l : str::split(str::html_unesc(o), '\n')) {
        std::string t = str::trim(str::replace_all(l, "\t", " "));
        if (!t.empty()) out.push_back(t);
    }
    return out;
}

static bool plate_like(const std::string& t) {
    static const std::regex P(R"(^[A-HJ-PR-UW-Z]{3} ?[0-9]{2}[A-HJ-PR-UW-Z0-9]$)");
    return std::regex_match(t, P);
}

static bool car_word(const std::string& l) {
    static const std::regex YEAR(R"(\b(19[5-9][0-9]|20[0-3][0-9])\b)");
    static const char* MAKES[] = {"volvo", "saab", "volkswagen", "vw ", "audi", "bmw", "mercedes", "toyota", "ford", "kia", "hyundai", "skoda",
        "škoda", "renault", "peugeot", "citro", "opel", "nissan", "mazda", "honda", "tesla", "seat", "cupra", "fiat", "dacia", "suzuki", "mitsubishi",
        "subaru", "lexus", "porsche", "jeep", "land rover", "range rover", "jaguar", "mini", "polestar", "mg ", "byd", "chevrolet", "dodge", "chrysler",
        "cadillac", "alfa romeo", "smart", "ds ", "iveco", "scania", "man ", "yamaha", "kawasaki", "harley", "ktm", "husqvarna", "ducati", "triumph",
        "personbil", "lastbil", "motorcykel", "släpvagn", "husvagn", "husbil", "moped", "traktor", "snöskoter", "fyrhjuling", "buss"};
    std::string lo = str::lower(l) + " ";
    for (auto m : MAKES) if (str::contains(lo, m)) return true;
    return std::regex_search(l, YEAR) && l.size() < 40;
}

static void merinfo_cars(ResultPtr& res, const std::string& name, const std::string& street, const std::string& zipcity) {
    if (name.empty() || ui::CANCEL) return;
    std::string town;
    for (auto& w : str::split(zipcity, ' ')) if (!w.empty() && !std::isdigit((unsigned char)w[0])) town += (town.empty() ? "" : " ") + w;
    std::string street_name;   // "Storgatan 12 B" → "storgatan"
    for (auto& w : str::split(street, ' ')) { if (!w.empty() && std::isdigit((unsigned char)w[0])) break; street_name += (street_name.empty() ? "" : " ") + w; }
    street_name = str::lower(street_name);
    std::string zip;
    for (char ch : zipcity) if (std::isdigit((unsigned char)ch)) zip += ch;

    res->section("Cars (merinfo.se)");
    std::string query = str::trim(name + " " + town);
    std::string search = "https://www.merinfo.se/search?q=" + q(query);

    // the people merinfo.se finds for the name, best first
    std::vector<std::string> cands;
    http::Resp r;
    {
        Spinner sp("merinfo.se · cars for " + name);
        r = merinfo_get(search);
        if (r.ok() && str::contains(r.url, "/person/")) cands.push_back(r.url);
        else if (r.ok()) {
            static const std::regex LINK(R"re(href="((?:https://www\.merinfo\.se)?/person/[^"#?]+)")re");
            for (auto it = std::sregex_iterator(r.body.begin(), r.body.end(), LINK); it != std::sregex_iterator() && cands.size() < 6; ++it) {
                std::string u = (*it)[1];
                if (str::starts(u, "/")) u = "https://www.merinfo.se" + u;
                if (std::find(cands.begin(), cands.end(), u) == cands.end()) cands.push_back(u);
            }
        }
    }
    if (!r.ok()) {
        res->kv("merinfo.se", "could not be reached (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ")", DIM, search);
        return;
    }
    if (cands.empty()) { res->kv("merinfo.se", "no one by that name there", DIM, search); return; }

    // the one whose page shows the same address as hitta.se
    std::string profile;
    std::vector<std::string> lines;
    std::string html;
    for (auto& u : cands) {
        if (ui::CANCEL) return;
        http::Resp p;
        { Spinner sp("merinfo.se · checking the address"); p = merinfo_get(u); }
        if (!p.ok()) continue;
        auto ls = merinfo_lines(p.body);
        std::string all = str::lower(str::join(ls, " "));
        std::string all_nospace = str::replace_all(all, " ", "");
        bool same_street = !street_name.empty() && str::contains(all, street_name);
        bool same_town = (!zip.empty() && str::contains(all_nospace, zip)) || (!town.empty() && str::contains(all, str::lower(town)));
        if (same_street && same_town) { profile = u; lines = ls; html = p.body; break; }
    }
    if (profile.empty()) {
        res->kv("merinfo.se", "no profile there with the same address", DIM, search);
        res->note("merinfo.se has people with that name, but none at " + street + " — so no cars are shown, to avoid mixing people up.", DIM);
        return;
    }

    // the vehicles: every plate on the page, with the make/model/year lines around it
    struct Car { std::string plate, what; };
    std::vector<Car> cars;
    for (size_t i = 0; i < lines.size(); i++) {
        std::string t = str::upper(lines[i]);
        if (!plate_like(t)) continue;
        std::string pl = str::replace_all(t, " ", "");
        bool dup = false;
        for (auto& c : cars) dup |= c.plate == pl;
        if (dup) continue;
        // the lines between this plate and its neighbours: before it first, after it only if nothing came before
        std::vector<std::string> what;
        auto take = [&](size_t j) {
            if (lines[j].size() <= 60 && car_word(lines[j]) && std::find(what.begin(), what.end(), lines[j]) == what.end()) what.push_back(lines[j]);
        };
        for (size_t j = i, n = 0; j > 0 && n < 3; n++) { --j; if (plate_like(str::upper(lines[j]))) break; take(j); }
        std::reverse(what.begin(), what.end());
        if (what.empty())
            for (size_t j = i + 1, n = 0; j < lines.size() && n < 3; j++, n++) { if (plate_like(str::upper(lines[j]))) break; take(j); }
        cars.push_back({pl, str::join(what, " · ")});
        if (cars.size() >= 10) break;
    }
    // plates that only appear inside links (…/fordon/ABC123)
    static const std::regex FLINK(R"(/fordon/([A-Za-z]{3}[0-9]{2}[A-Za-z0-9]))");
    for (auto it = std::sregex_iterator(html.begin(), html.end(), FLINK); it != std::sregex_iterator() && cars.size() < 10; ++it) {
        std::string pl = str::upper((*it)[1]);
        bool dup = false;
        for (auto& c : cars) dup |= c.plate == pl;
        if (!dup) cars.push_back({pl, ""});
    }

    if (cars.empty()) {
        res->kv("Cars", "none listed for this person", DIM, profile);
    } else {
        for (auto& c : cars) res->kv(c.plate, c.what.empty() ? "vehicle" : c.what, OK, "omnisight://plate/" + c.plate, true);
        res->note("Click a plate to look it up. Vehicle data: merinfo.se, from the public vehicle register.", DIM);
    }
    res->link("merinfo.se profile", profile, "the same person on merinfo.se (address matched)");
}

// one person, from either page shape: `det` is the detail record, `lst` the search-list record
static std::string hitta_person(ResultPtr& res, const json& det, const json& lst, const json& pp) {
    const json& best = det.is_object() && !det.empty() ? det : lst;
    res->kv("Name", jstr(best, "displayName"), WHITE, "", true);

    std::string age = jstr(best, "age");
    if (age.empty() || age == "null") age = jstr(lst, "age");
    if (!age.empty() && age != "null") res->kv("Age", age + " years");
    std::string bday = hitta_attr(best, "birthday");
    if (bday.empty()) bday = hitta_attr(lst, "birthday");
    res->kv("Born", bday);
    std::string g = hitta_attr(best, "gender");
    if (g.empty()) g = hitta_attr(lst, "gender");
    res->kv("Gender", g == "M" ? "Male" : g == "K" || g == "F" ? "Female" : "");

    const json* addr = nullptr;
    for (const json* src : {&best, &lst})
        for (const char* k : {"addresses", "address"})
            if (!addr && src->contains(k) && (*src)[k].is_array() && !(*src)[k].empty()) addr = &(*src)[k][0];

    std::string street = jstr(best, "addressLine");
    if (street.empty()) street = jstr(lst, "addressLine");
    if (street.empty() && addr) street = str::trim(jstr(*addr, "street") + " " + jstr(*addr, "number"));
    if (addr) {
        std::string ent = jstr(*addr, "entrance"), apt = jstr(*addr, "apartmentNo");
        if (!ent.empty() && !str::ends(street, " " + ent)) street += " " + ent;   // addressLine often has it already
        if (!apt.empty() && apt != "0") street += ", apt " + apt;
    }
    res->kv("Street", street, ACCENT, "", !street.empty());

    std::string zipcity = jstr(lst, "zipCity");
    if (zipcity.empty() && addr) zipcity = str::trim(jstr(*addr, "formattedZipCode").empty() ? jstr(*addr, "zipcode") : jstr(*addr, "formattedZipCode")) +
                                           " " + jstr(*addr, "city");
    res->kv("Postal town", str::trim(zipcity), ACCENT);
    if (addr) {
        res->kv("Municipality", jstr(*addr, "community"));
        res->kv("County", jstr(*addr, "county"));
        res->kv("District", jstr(*addr, "district"));
    }

    std::string phones = hitta_phones(best);
    if (phones.empty()) phones = hitta_phones(lst);
    res->kv("Phone", phones, phones.empty() ? DIM : OK, "", !phones.empty());
    if (phones.empty()) res->note("No number published (hitta.se lists only numbers that are public).", DIM);

    std::string emp = hitta_employers(best);
    if (emp.empty()) emp = hitta_employers(lst);
    res->kv("Employer", emp);

    // hitta.se links vehicle records for some people
    std::string veh = hitta_attr(best, "biluppgifter.vehicles");
    if (!veh.empty()) {
        std::vector<std::string> cars;
        for (auto& v : str::split(veh, ';')) if (!v.empty()) cars.push_back(v);
        res->kv("Vehicle", str::join(cars, " "), TEXT, hitta_attr(best, "biluppgifter.link"));
    }
    std::string zc = jstr(lst, "zipCity");
    if (zc.empty() && addr) zc = jstr(*addr, "zipcode") + " " + jstr(*addr, "city");
    // street and town are read further down too; merinfo.se only needs them to match the person
    std::string st0 = jstr(best, "addressLine");
    if (st0.empty()) st0 = jstr(lst, "addressLine");
    if (st0.empty() && addr) st0 = jstr(*addr, "street") + " " + jstr(*addr, "number");

    std::string lat, lng;
    for (const json* src : {&best, &lst})
        if (lat.empty() && src->contains("coordinate") && (*src)["coordinate"].is_object())
            { lat = jstr((*src)["coordinate"], "lat"); lng = jstr((*src)["coordinate"], "lng"); }
    if (lat.empty() && addr && addr->contains("coordinate")) { lat = jstr((*addr)["coordinate"], "lat"); lng = jstr((*addr)["coordinate"], "lng"); }
    if (!lat.empty() && !lng.empty()) {
        res->kv("Coordinates", lat + ", " + lng);
        std::string ll = lat + "," + lng;
        res->places.insert(res->places.begin(), {str::trim(jstr(best, "displayName") + ", " + street), ll});
        if (!QUIET) out("    " + c("Press e at the prompt below to see the neighbourhood from above, right here.", ACCENT));   // console only, not in reports
        res->link("Google Earth", "https://earth.google.com/web/search/" + ll, "see the neighbourhood from above, right here (g inside opens Google Earth)");
        res->link("Google Maps", "https://www.google.com/maps/search/?api=1&query=" + ll, "the address on the map");
        res->link("Street View", "https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=" + ll, "the street outside");
    }

    if (addr && jstr(*addr, "isWorkAddress") == "true")
        res->note("Registered as a work address, so it may not be where they live.", DIM);

    std::string self_id = jstr(det, "id");
    if (self_id.empty()) self_id = jstr(lst, "id");
    hitta_household(res, addr, self_id);
    hitta_home(res, pp);
    hitta_history(res, pp);
    merinfo_cars(res, jstr(best, "displayName"), str::trim(st0), str::trim(zc));
    return lat.empty() || lng.empty() ? "" : lat + "," + lng;
}

static void hitta_pivots(ResultPtr& res, const std::string& query, const std::string& url, const std::string& profile, const std::string& latlng) {
    std::vector<std::pair<std::string, std::string>> pv = {{"This search on hitta.se", url}};
    if (!profile.empty()) pv.push_back({"hitta.se profile", profile});
    if (!latlng.empty()) pv.push_back({"Google Earth", "https://earth.google.com/web/search/" + latlng});
    if (!latlng.empty()) pv.push_back({"Map", "https://www.google.com/maps/search/?api=1&query=" + q(latlng)});
    pv.push_back({"Eniro", "https://www.eniro.se/" + q(query) + "/personer"});
    pv.push_back({"Ratsit", "https://www.ratsit.se/sok/person?who=" + q(query)});
    pv.push_back({"Merinfo", "https://www.merinfo.se/search?who=" + q(query)});
    pv.push_back({"Birthday.se", "https://www.birthday.se/soek/?s=" + q(query)});
    pv.push_back({"Google", "https://www.google.com/search?q=%22" + q(query) + "%22"});
    res->pivots(pv);
}

static void hitta_notes(ResultPtr& res) {
    res->section("Notes");
    res->note("Swedish directory data: Sweden only, and it lags reality — people move and numbers change.", DIM);
    res->note("This is personal data. Use it lawfully (GDPR) and only for a purpose you can justify.", WARN);
}

// A Swedish number on hitta.se: if someone public has it, their directory page; otherwise the "Vem ringde?"
// page, which still knows the operator, how many people looked the number up, from where, and spam reports.
// (That page also carries the visitor's own IP address; it is never shown.)
void hitta_number(ResultPtr& res, const std::string& n0, const Opt& opt) {
    http::Resp r;
    {
        Spinner sp("hitta.se · who has " + n0);
        r = hitta_get("https://www.hitta.se/s%C3%B6k?vad=" + q(n0));
    }
    if (!r.ok()) { res->note("hitta.se could not be reached (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").", DIM); return; }
    if (!str::contains(r.url, "vem-ringde")) {   // listed: the person / company page
        auto h = hitta(n0, opt);
        if (h) {
            for (auto& f : h->findings) res->findings.push_back(f);
            res->hits += h->hits;
            for (auto& pl : h->places) res->places.push_back(pl);
        }
        return;
    }
    // the page data comes as JavaScript string pieces: join them, then find the statistics object
    std::string all;
    for (size_t p = r.body.find("self.__next_f.push([1,\""); p != std::string::npos; p = r.body.find("self.__next_f.push([1,\"", p + 10)) {
        size_t s = p + 23, e = s;   // just after the opening quote
        while (e < r.body.size() && !(r.body[e] == '"' && r.body[e - 1] != '\\')) e++;
        json piece = json::parse(r.body.substr(s - 1, e - s + 2), nullptr, false);
        if (piece.is_string()) all += piece.get<std::string>();
    }
    json st;
    size_t k = all.find("\"statistics\":{");
    if (k != std::string::npos) {
        size_t s = k + 13, depth = 0, e = s;
        bool in_str = false;
        for (; e < all.size(); e++) {
            char ch = all[e];
            if (in_str) { if (ch == '\\') e++; else if (ch == '"') in_str = false; continue; }
            if (ch == '"') in_str = true;
            else if (ch == '{') depth++;
            else if (ch == '}' && --depth == 0) break;
        }
        st = json::parse(all.substr(s, e - s + 1), nullptr, false);
    }
    res->section("hitta.se · who has this number");
    res->kv("Listed to", "nobody public — the number is not in the directory", DIM);
    if (!st.is_object()) { res->link("Vem ringde? on hitta.se", r.url); return; }
    std::string prov = jstr(st, "provider");
    if (!prov.empty()) res->kv("Operator", prov, ACCENT, "", true);
    if (st.contains("region") && st["region"].is_object()) {
        std::string rn = jstr(st["region"], "name"), rr = jstr(st["region"], "region");
        if (!rn.empty()) res->kv("Region", rn + (rr.empty() || rr == rn ? "" : "  (" + rr + ")"));
    }
    if (st.contains("searches") && st["searches"].is_number()) res->kv("Looked up", str::fmt_int(st["searches"].get<long long>()) + " times on hitta.se", TEXT);
    if (st.contains("searchedInRegions") && st["searchedInRegions"].is_array() && !st["searchedInRegions"].empty()) {
        std::vector<std::string> v;
        for (auto& x : st["searchedInRegions"]) if (x.is_string()) v.push_back(x.get<std::string>());
        res->kv("Searched from", str::join(v, ", "));
    }
    if (st.contains("spamReports") && st["spamReports"].is_object()) {
        auto& sr = st["spamReports"];
        int up = sr.value("upVotes", 0), down = sr.value("downVotes", 0);
        bool spam = sr.value("isSpam", false);
        res->kv("Spam reports", spam ? "marked as SPAM  (" + std::to_string(up) + " reports)" : up + down ? std::to_string(up) + " say spam · " + std::to_string(down) + " say not" : "none",
                spam ? BAD : up > down ? WARN : OK, "", spam);
    }
    if (st.contains("lastSearched") && st["lastSearched"].is_number()) {
        time_t t = (time_t)(st["lastSearched"].get<double>() / 1000);
        tm lt{};
        localtime_s(&lt, &t);
        char b[32];
        strftime(b, sizeof b, "%Y-%m-%d", &lt);
        res->kv("Last looked up", b);
    }
    res->link("Comments and reports on hitta.se", r.url);
    (void)opt;
}

ResultPtr hitta(const std::string& in, const Opt& opt) {
    std::string query = hitta_query(in);
    auto res = std::make_shared<Result>("hitta", query);
    banner("hitta.se person search", query, "Swedish public directory · name → address, phone, age");
    if (query.size() < 2) {
        res->note("Type a name, optionally with a town: \"Anna Svensson, Malmö\".", WARN);
        return res;
    }

    std::string url = "https://www.hitta.se/s%C3%B6k?vad=" + q(query) + "&typ=person";
    http::Resp r;
    {
        Spinner sp("hitta.se · searching " + query);
        r = hitta_get(url);
    }
    if (!r.ok()) {
        res->section("Search");
        res->kv("Query", query, ACCENT);
        res->kv("Status", r.status ? "HTTP " + std::to_string(r.status) : "no response: " + r.error, BAD);
        res->note("hitta.se could not be reached after 3 tries. It serves Sweden only and blocks some VPN exits.", DIM);
        hitta_pivots(res, query, url, "", "");
        return res;
    }

    // no match at all: hitta.se redirects the search to its "zero hits" page
    if (str::icontains(r.url, "nolltraff")) {
        res->section("Search");
        res->kv("Query", query, ACCENT);
        res->kv("Matches", "none", WARN);
        res->note("hitta.se has nobody by that name. Try the surname alone, or check the spelling.", DIM);
        hitta_pivots(res, query, url, "", "");
        return res;
    }

    json d = next_data(r.body);
    const json* pp = nullptr;
    if (d.is_object() && d.contains("props") && d["props"].is_object() && d["props"].contains("pageProps") && d["props"]["pageProps"].is_object())
        pp = &d["props"]["pageProps"];

    // exactly one match: hitta.se jumps straight to that person's own page
    if (pp && pp->contains("person") && (*pp)["person"].is_object() && !(*pp)["person"].empty()) {
        const json& person = (*pp)["person"];
        res->section("Search");
        res->kv("Query", query, ACCENT);
        res->kv("Matches", "1 — hitta.se opened the person directly", OK, "", true);
        res->section("Best match");
        std::string latlng = hitta_person(res, person, json::object(), *pp);
        hitta_pivots(res, query, url, r.url, latlng);
        hitta_notes(res);
        return res;
    }

    const json* result = pp && pp->contains("result") && (*pp)["result"].is_object() ? &(*pp)["result"] : nullptr;
    if (!result || !result->contains("persons") || !(*result)["persons"].is_array()) {
        res->section("Search");
        res->kv("Query", query, ACCENT);
        res->kv("Status", "hitta.se answered with a page this module does not recognise", WARN);
        res->note("Open the link below — the search itself still works in a browser.", DIM);
        hitta_pivots(res, query, url, "", "");
        return res;
    }
    const json& persons = (*result)["persons"];

    std::string total;
    if (result->contains("personsAttributes") && (*result)["personsAttributes"].is_array())
        for (auto& a : (*result)["personsAttributes"])
            if (jstr(a, "name") == "result.totalhits") total = jstr(a, "value");

    res->section("Search");
    res->kv("Query", query, ACCENT);
    res->kv("Matches", total.empty() ? std::to_string(persons.size()) : total + " total, " + std::to_string(persons.size()) + " on page 1",
            persons.empty() ? WARN : OK, "", !persons.empty());
    if (persons.empty()) {
        res->note("No person by that name. Try a surname only, or add the town.", DIM);
        hitta_pivots(res, query, url, "", "");
        return res;
    }

    // best match, enriched from its own page (all numbers, county, household, vehicles)
    const json& top = persons[0];
    std::string profile = hitta_profile(top, hitta_city(top));
    json det = json::object(), dpp = json::object();
    if (!profile.empty()) {
        Spinner sp("hitta.se · reading the top match");
        http::Resp dr = hitta_get(profile);
        if (dr.ok()) {
            json dj = next_data(dr.body);
            if (dj.is_object() && dj.contains("props") && dj["props"].is_object() && dj["props"].contains("pageProps") &&
                dj["props"]["pageProps"].is_object()) {
                dpp = dj["props"]["pageProps"];
                if (dpp.contains("person")) det = dpp["person"];
            }
        }
    }
    res->section("Best match");
    std::string latlng = hitta_person(res, det, top, dpp);

    if (persons.size() > 1) {
        res->section("Other matches");
        size_t shown = std::min<size_t>(persons.size(), opt.interactive ? 12 : 6);
        for (size_t i = 1; i < shown; i++) {
            const json& p = persons[i];
            std::string a = jstr(p, "age"), ph = hitta_phones(p);
            std::string line = jstr(p, "displayName");   // the name goes in the wide column so it is never cut
            if (!a.empty() && a != "null") line += ", " + a;
            std::string addr2 = jstr(p, "addressLine");
            if (!jstr(p, "zipCity").empty()) addr2 += (addr2.empty() ? "" : ", ") + jstr(p, "zipCity");
            if (!addr2.empty()) line += "  ·  " + addr2;
            if (!ph.empty()) line += "  ·  " + ph;
            res->kv("#" + std::to_string(i + 1), line, TEXT, hitta_profile(p, hitta_city(p)));
            if (p.contains("coordinate") && p["coordinate"].is_object()) {
                std::string la = jstr(p["coordinate"], "lat"), lo = jstr(p["coordinate"], "lng");
                if (!la.empty() && !lo.empty()) res->places.push_back({"#" + std::to_string(i + 1) + " " + str::trim(jstr(p, "displayName") + ", " + jstr(p, "addressLine")), la + "," + lo});
            }
        }
        if (res->places.size() > 1 && !QUIET) out("    " + c("e then a match number (e 3) shows that match's neighbourhood from above.", DIM));
        if (persons.size() > shown) res->note("… and " + std::to_string(persons.size() - shown) + " more on page 1.", DIM);
    }

    hitta_pivots(res, query, url, profile, latlng);
    hitta_notes(res);
    return res;
}

// ── registry ─────────────────────────────────────────────────────────────────
// Modules that a local Intel lookup can add to get it after they finish: an "Offline intel" section.
static std::vector<Module> with_intel(std::vector<Module> v) {
    for (auto& m : v) {
        if (!::intel::enriches(m.key)) continue;
        auto f = m.fn;
        std::string k = m.key;
        m.fn = [f, k](const std::string& t, const Opt& o) {
            ResultPtr r = f(t, o);
            if (r) ::intel::enrich(k, t, *r);
            return r;
        };
    }
    return v;
}

const std::vector<Module>& all() {
    static const std::vector<Module> M = with_intel({
        {"web", "Web search", "DuckDuckGo / Bing results", web, {"search engines", "universal search"}},
        {"username", "Username", "Sherlock + Maigret + Consensus", username, {"nicknames", "universal contact"}},
        {"email", "Email", "MX, Gravatar, registrations", email, {"emails", "gravatar", "universal contact"}},
        {"phone", "Phone", "Country, messengers", phone, {"phone numbers", "whatsapp", "telegram"}},
        {"domain", "Domain", "WHOIS, DNS, subdomains", domain, {"domain/ip", "subdomains", "databases of domains"}},
        {"ip", "IP address", "Geo, ASN, reverse DNS", ip, {"domain/ip", "iot"}},
        {"url", "Website / URL", "Redirects, tech, leaks", url, {"website analyze", "website technology", "redirect", "url unshorteners"}},
        {"image", "Image / File", "EXIF, GPS, hashes", image, {"exif", "image search", "image analyze", "face"}},
        {"crypto", "Crypto wallet", "Balance & activity", crypto, {"cryptocurrencies"}},
        {"dorks", "Dork builder", "Google/GitHub/Shodan", dorks, {"dorks", "tools for google"}},
        {"hitta", "hitta.se", "Swedish name → address, phone", hitta, {"people search", "phone numbers", "universal contact"}},
        {"hibp", "Have I Been Pwned", "Breaches, pastes, passwords", hibp, {"passwords", "emails", "leaks"}},
        {"holehe", "holehe", "Email → 120+ site accounts", holehe, {"emails", "universal contact"}},
        {"eyes", "Eyes", "Email → accounts & profiles", eyes, {"emails"}},
        {"phunter", "Phunter", "Phone: operator, spam, Amazon", phunter, {"phone numbers"}},
        {"ghosttrack", "GhostTrack", "IP, phone, username tracker", ghosttrack, {"domain/ip", "phone numbers", "nicknames"}},
        {"harvester", "theHarvester", "Subdomains, hosts, emails", harvester, {"subdomains", "emails", "domain/ip"}},
        {"spiderfoot", "SpiderFoot", "200+ module passive scan", spiderfoot, {"tools collections", "command line toolkits"}},
        {"nmap", "Nmap", "Ports, services, OS", nmap, {"iot", "domain/ip"}},
        {"wireshark", "Wireshark", "PCAP / live capture", wireshark, {"communications, internet"}},
        {"shodan", "Shodan", "Exposed services & CVEs", shodan, {"iot", "domain/ip"}},
        {"censys", "Censys", "Hosts, services, certificates", censys, {"iot", "domain/ip", "certificates"}},
        {"holmes", "Mr.Holmes", "Interactive OSINT console", holmes, {"tools collections", "nicknames", "phone numbers"}},
        {"osintgram", "Osintgram", "Instagram OSINT web app", osintgram, {"instagram"}},
        {"amass", "OWASP Amass", "Attack-surface mapping", amass, {"subdomains", "domain/ip"}},
        {"reconng", "recon-ng", "Recon framework, workspaces", reconng, {"tools collections", "subdomains", "domain/ip"}},
        {"livemap", "Live map", "Flights, ships, satellites, quakes", livemap, {"maps, geolocation", "transport", "flights"}},
        {"satview", "Satellite view", "Real aerial imagery in the console", satview, {"maps, geolocation"}},
        {"godseye", "God's Eye View", "Live 3D globe of public signals", godseye, {"maps, geolocation", "flights"}},
        {"darkweb", "Dark web", "Stealer logs, leaks, ransom", darkweb, {"darknet", "tor technical", "passwords", "pastebin"}},
        {"geolocate", "Geolocate", "Netryx · EXIF · AI pivots", geolocate, {"ai geolocation", "maps, geolocation", "exif"}},
        {"wayback", "Wayback history", "Old snapshots, archived files", wayback, {"web archives", "archives", "website analyze"}},
        {"company", "Company", "Owners, people, HQ, registers", company, {"companies", "business", "registries"}},
        {"sanctions", "Sanctions & PEP", "OFAC, UN, public office", sanctions, {"sanctions", "companies", "people search"}},
        {"mailheader", "Email headers", "Route, origin IP, spoofing", mailheader, {"emails"}},
        {"docmeta", "Document metadata", "PDF/Office authors, paths", docmeta, {"exif", "documents", "files"}},
        {"threat", "Threat intel", "OTX, urlscan, AbuseIPDB, VT", threat, {"threat intelligence", "malware", "domain/ip"}},
        {"activity", "Activity profile", "Reddit/GitHub/Bluesky, time zone", activity, {"reddit", "nicknames", "social networks"}},
        {"aircraft", "Aircraft", "Owner, route, live position", aircraft, {"flights", "transport"}},
        {"ship", "Ship", "MMSI → flag, live AIS", ship, {"maritime", "transport"}},
        {"plate", "Swedish plate", "Plate → vehicle, registers", plate, {"vehicles", "transport"}},
        {"multi", "MultiSearch", "One query → every module that fits", multi, {"universal search", "universal contact", "nicknames", "emails"}},
        {"vin", "VIN decoder", "VIN → make, model, plant, recalls", vin, {"vehicles", "transport"}},
        {"trace", "Identity trace", "Recursive: identifier → linked identifiers → theirs", trace, {"universal search", "nicknames", "emails"}},
        {"name", "Name search", "Full name → notable people, devs, researchers", name, {"people search", "name"}},
        {"wigle", "WiGLE Wi-Fi", "SSID/BSSID → where seen", wigle, {"wifi", "maps, geolocation"}},
        {"asn", "ASN & BGP", "Network owner, prefixes, peers", asn, {"domain/ip", "ip address"}},
        {"pgp", "PGP keys", "Email/name → public keys", pgp, {"emails", "pgp"}},
        {"typo", "Lookalike domains", "Typosquats that are registered", typo, {"domain/ip", "phishing"}},
        {"hash", "Hash lookup", "Hash/file → known software", hashlookup, {"malware", "files"}},
        {"cve", "CVE lookup", "Severity, exploited?, PoCs", cve, {"vulnerabilities", "exploits", "threat intelligence"}},
        {"favicon", "Favicon hash", "Icon → same site elsewhere", favicon, {"domain/ip", "website analyze", "iot"}},
        {"tor", "Tor relays", "IP/name → Tor relay, exit node", tor, {"tor technical", "darknet", "domain/ip"}},
        {"breaches", "Breaches", "Email, site or password → known breaches", breaches, {"leaks", "passwords", "emails"}},
        {"discord", "Discord ID", "User ID → created, profile, badges", discord, {"discord", "social networks"}},
        {"minecraft", "Minecraft", "Player → UUID, skin, names", minecraft, {"gaming", "nicknames"}},
        {"mcserver", "Minecraft server", "MOTD, logo, players, anticheat", mcserver, {"gaming", "domain/ip"}},
        {"platforms", "Platforms", "Discord, Roblox, Minecraft, TikTok, Steam, FiveM, Facebook", platforms, {"gaming", "social networks", "nicknames"}},
        {"tiktok", "TikTok", "Username → followers, likes, created, ID", tiktok, {"social networks", "nicknames"}},
        {"roblox", "Roblox", "Username → created, friends, groups, old names", roblox, {"gaming", "nicknames"}},
        {"steam", "Steam", "Profile → SteamIDs, bans, games", steam, {"gaming", "nicknames"}},
        {"fivem", "FiveM", "Cfx.re user or server code", fivem, {"gaming"}},
        {"facebook", "Facebook", "Profile link and searches", facebook, {"social networks"}},
        {"intel", "Intel database", "Offline: IPs, domains, CVEs, sanctions, people, places", intel, {"universal search", "domain/ip", "threat intelligence", "sanctions"}},
        {"subdomains", "Subdomains", "Domain → every subdomain from certificate logs, live check, hosting, takeover hints", subdomains, {"domain/ip", "subdomains", "certificate transparency"}},
        {"github", "GitHub investigation", "Username/email → commit identities, time zone, keys, orgs, linked accounts", github_deep, {"code", "github", "emails"}},
        {"fedi", "Fediverse & Bluesky", "Handle → Bluesky DID history, Mastodon verified links, posting pattern, network", fediverse, {"social networks", "mastodon", "bluesky"}},
    });
    return M;
}

const Module* get(const std::string& key) {
    for (auto& m : all()) if (m.key == key) return &m;
    return nullptr;
}

std::string title_of(const std::string& key) {
    auto* m = get(key);
    return m ? m->name : key;
}

}  // namespace mod
