// ReconX.2 — eleven more modules: Wayback history, company lookup, sanctions & PEP screening,
// e-mail header analysis, document metadata, threat intel, activity profile, aircraft, ships,
// Swedish number plates, WiGLE Wi-Fi, ASN & BGP, PGP keys, lookalike domains and file hash lookup.
#include "modules.hpp"
#include "pool.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <future>
#include <map>
#include <mutex>
#include <regex>
#include <set>

#include "vendor/stb_image.h"   // declarations only: its zlib inflater does PDF streams and zip parts

using namespace ui;

namespace mod {
namespace {

using http::q;
const auto npos = std::string::npos;

// ── small helpers ────────────────────────────────────────────────────────────
bool same(const RGB& a, const RGB& b) { return std::memcmp(&a, &b, sizeof(RGB)) == 0; }
std::string js(const json& j, const char* k) {
    if (j.is_object() && j.contains(k)) {
        if (j[k].is_string()) return j[k].get<std::string>();
        if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
        if (j[k].is_number()) { char b[32]; snprintf(b, sizeof b, "%g", j[k].get<double>()); return b; }
        if (j[k].is_boolean()) return j[k].get<bool>() ? "yes" : "no";
    }
    return "";
}
long long ji(const json& j, const char* k, long long d = 0) {
    if (j.is_object() && j.contains(k) && j[k].is_number()) return (long long)j[k].get<double>();
    if (j.is_object() && j.contains(k) && j[k].is_string()) { try { return std::stoll(j[k].get<std::string>()); } catch (...) {} }
    return d;
}
const json& jo(const json& j, const char* k) {
    static const json NUL;
    return j.is_object() && j.contains(k) ? j[k] : NUL;
}

time_t parse_iso(const std::string& s) {
    int Y = 0, M = 0, D = 0, h = 0, m = 0, sec = 0;
    if (sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &sec) < 3 &&
        sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &sec) < 3) return 0;
    struct tm t {};
    t.tm_year = Y - 1900; t.tm_mon = M - 1; t.tm_mday = D; t.tm_hour = h; t.tm_min = m; t.tm_sec = sec;
    time_t r = _mkgmtime(&t);
    size_t p = s.find('T');
    if (p == npos) p = s.find(' ');
    if (p != npos) {
        size_t z = s.find_first_of("+-", p);
        if (z != npos && s.size() >= z + 3) {
            int oh = atoi(s.substr(z + 1, 2).c_str());
            int om = s.size() >= z + 6 ? atoi(s.substr(z + (s[z + 3] == ':' ? 4 : 3), 2).c_str()) : 0;
            r -= (oh * 3600 + om * 60) * (s[z] == '+' ? 1 : -1);
        }
    }
    return r < 0 ? 0 : r;
}
std::string tfmt(time_t t, const char* f = "%Y-%m-%d") {
    if (t <= 0) return "";
    struct tm g;
    gmtime_s(&g, &t);
    char b[48];
    strftime(b, sizeof b, f, &g);
    return b;
}
std::string bar(long long v, long long mx, int w) {
    if (mx <= 0) return "";
    int n = (int)std::lround((double)v * w / (double)mx);
    if (v > 0 && n == 0) n = 1;
    std::string o;
    for (int i = 0; i < n; i++) o += "\xe2\x96\x88";
    return o;
}
std::string spark(const std::vector<int>& v) {
    int mx = 0;
    for (int x : v) mx = std::max(mx, x);
    std::string o;
    for (int x : v) {
        if (!x || !mx) { o += "\xc2\xb7"; continue; }
        int i = std::min(7, (int)((x * 8LL - 1) / mx));
        o += std::string("\xe2\x96") + (char)(0x81 + i);
    }
    return o;
}
std::string one_line(std::string s, size_t w) {
    s = str::squash(s);
    if (s.size() > w) {
        size_t c = w;
        while (c > 0 && ((unsigned char)s[c] & 0xC0) == 0x80) c--;
        s = s.substr(0, c) + "\xe2\x80\xa6";
    }
    return s;
}
bool public_v4(const std::string& a) {
    unsigned b[4];
    if (sscanf(a.c_str(), "%u.%u.%u.%u", &b[0], &b[1], &b[2], &b[3]) != 4) return false;
    if (b[0] == 10 || b[0] == 127 || b[0] == 0 || b[0] >= 224) return false;
    if (b[0] == 192 && b[1] == 168) return false;
    if (b[0] == 172 && b[1] >= 16 && b[1] <= 31) return false;
    if (b[0] == 169 && b[1] == 254) return false;
    if (b[0] == 100 && b[1] >= 64 && b[1] <= 127) return false;
    return true;
}
#ifdef _WIN32
std::string w2u(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
[[maybe_unused]] std::wstring u2w(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
std::string clipboard() {
    std::wstring w;
    if (!OpenClipboard(nullptr)) return "";
    if (HANDLE d = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = (const wchar_t*)GlobalLock(d)) { w = p; GlobalUnlock(d); }
    }
    CloseClipboard();
    return w2u(w);
}
double file_age_days(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(u2w(p).c_str(), GetFileExInfoStandard, &a)) return -1;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER x, y;
    x.LowPart = a.ftLastWriteTime.dwLowDateTime; x.HighPart = a.ftLastWriteTime.dwHighDateTime;
    y.LowPart = now.dwLowDateTime; y.HighPart = now.dwHighDateTime;
    return (double)(y.QuadPart - x.QuadPart) / 1e7 / 86400.0;
}
#else
// wchar_t holds UTF-16 code units here too (the PDF reader builds them), so pairs are joined.
std::string w2u(const std::wstring& w) {
    std::string o;
    for (size_t i = 0; i < w.size(); i++) {
        unsigned cp = (unsigned)w[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < w.size() && (unsigned)w[i + 1] >= 0xDC00 && (unsigned)w[i + 1] <= 0xDFFF)
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned)w[++i] - 0xDC00);
        else if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}
[[maybe_unused]] std::wstring u2w(const std::string& s) {
    std::wstring w;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (i + n > s.size()) n = 1;
        unsigned cp = n == 1 ? c : n == 2 ? ((c & 0x1F) << 6) | (s[i + 1] & 0x3F)
                         : n == 3 ? ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F)
                                  : ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
        w += (wchar_t)cp;
        i += n;
    }
    return w;
}
std::string clipboard() { return plat::clipboard_get(); }
double file_age_days(const std::string& p) {
    long long a = plat::file_age_seconds(fsx::join("", p));
    return a < 0 ? -1 : a / 86400.0;
}
#endif
std::string unquote(std::string s) {
    s = str::trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return s;
}
// latin-1 bytes → UTF-8 (PDFDocEncoding is close enough)
std::string latin1(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c < 0x80) o += (char)c;
        else { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
    }
    return o;
}
std::string utf16be(const std::string& s, size_t from) {
    std::wstring w;
    for (size_t i = from; i + 1 < s.size(); i += 2) w += (wchar_t)(((unsigned char)s[i] << 8) | (unsigned char)s[i + 1]);
    return w2u(w);
}
bool valid_utf8(const std::string& s) {
#ifdef _WIN32
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0) > 0 || s.empty();
#else
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (!n || i + n > s.size() || (n == 2 && c < 0xC2)) return false;
        for (size_t k = 1; k < n; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
#endif
}

// ── Wikidata ─────────────────────────────────────────────────────────────────
// Wikimedia throttles browser-looking clients on its API: say who we are.
const std::vector<std::pair<std::string, std::string>> WD_UA = {{"User-Agent", "ReconX/3.2 (OSINT console; https://github.com/mtbsam150817-coder/omnisight)"}};
json wd_search(const std::string& term, int n = 6) {
    return http::get_json("https://www.wikidata.org/w/api.php?action=wbsearchentities&format=json&language=en&type=item&limit=" + std::to_string(n) + "&search=" + q(term), 20, WD_UA);
}
json wd_get(const std::vector<std::string>& ids, const std::string& props) {
    if (ids.empty()) return json();
    return http::get_json("https://www.wikidata.org/w/api.php?action=wbgetentities&format=json&languages=en&props=" + props + "&ids=" + str::join(ids, "%7C"), 25, WD_UA);
}
std::vector<std::string> wd_vals(const json& ent, const char* P) {
    std::vector<std::string> out;
    if (!ent.is_object() || !ent.contains("claims") || !ent["claims"].contains(P)) return out;
    for (auto& c : ent["claims"][P]) {
        if (c.value("rank", "") == "deprecated") continue;
        if (!c.contains("mainsnak") || !c["mainsnak"].contains("datavalue")) continue;
        auto& v = c["mainsnak"]["datavalue"]["value"];
        if (v.is_string()) out.push_back(v.get<std::string>());
        else if (v.is_object()) {
            if (v.contains("id")) out.push_back(v["id"].get<std::string>());
            else if (v.contains("time")) {
                std::string t = v["time"].get<std::string>();
                if (!t.empty() && (t[0] == '+' || t[0] == '-')) t = t.substr(1);
                t = t.substr(0, 10);
                if (str::ends(t, "-00-00")) t = t.substr(0, 4);
                else if (str::ends(t, "-00")) t = t.substr(0, 7);
                out.push_back(t);
            } else if (v.contains("amount")) {
                std::string a = v["amount"].get<std::string>();
                if (!a.empty() && a[0] == '+') a = a.substr(1);
                out.push_back(a);
            } else if (v.contains("text")) out.push_back(v["text"].get<std::string>());
        }
    }
    return out;
}
std::map<std::string, std::string> wd_labels(const std::vector<std::string>& in) {
    std::set<std::string> s(in.begin(), in.end());
    std::vector<std::string> ids(s.begin(), s.end());
    std::map<std::string, std::string> m;
    for (size_t i = 0; i < ids.size(); i += 50) {
        std::vector<std::string> b(ids.begin() + i, ids.begin() + std::min(ids.size(), i + 50));
        json j = wd_get(b, "labels");
        if (!j.contains("entities")) continue;
        for (auto& [id, e] : j["entities"].items())
            if (e.contains("labels") && e["labels"].contains("en")) m[id] = e["labels"]["en"].value("value", id);
    }
    return m;
}
std::string wd_label(const json& ent) {
    if (ent.contains("labels") && ent["labels"].contains("en")) return ent["labels"]["en"].value("value", "");
    return "";
}
std::string wd_desc(const json& ent) {
    if (ent.contains("descriptions") && ent["descriptions"].contains("en")) return ent["descriptions"]["en"].value("value", "");
    return "";
}
bool is_human(const json& ent) {
    for (auto& v : wd_vals(ent, "P31")) if (v == "Q5") return true;
    return false;
}

}  // namespace

// ═════════════════════════════════════════════════════════════════════════════
// 1. WAYBACK MACHINE
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr wayback(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    std::string lt = str::lower(t);
    for (const char* p : {"https://", "http://"})
        if (str::starts(lt, p)) { t = t.substr(strlen(p)); break; }
    if (str::starts(str::lower(t), "www.")) t = t.substr(4);
    while (!t.empty() && t.back() == '/') t.pop_back();
    auto res = std::make_shared<Result>("wayback", t);
    banner("Wayback Machine history", t, "archive.org snapshots, old pages and files");
    if (t.empty() || t.find(' ') != npos || t.find('.') == npos) {
        res->note("Give a domain or URL, e.g. example.com or example.com/about.", BAD);
        return res;
    }
    std::string host = str::lower(t.substr(0, t.find('/')));
    bool whole = t.find('/') == npos;
    http::Resp snaps, pages;
    json avail;
    {
        Spinner sp("asking the Wayback Machine (it can take a while)");
        auto f1 = std::async(std::launch::async, [&] {
            return http::get("https://web.archive.org/cdx/search/cdx?url=" + q(t) + "&output=json&fl=timestamp,original,statuscode,mimetype&collapse=timestamp:6&limit=3000", 90, 3'000'000);
        });
        auto f2 = std::async(std::launch::async, [&] {
            if (!whole) return http::Resp{};
            return http::get("https://web.archive.org/cdx/search/cdx?url=" + q(host) + "&matchType=domain&output=json&fl=original,timestamp,mimetype&collapse=urlkey&filter=statuscode:200&limit=4000", 150, 6'000'000);
        });
        auto f3 = std::async(std::launch::async, [&] { return http::get_json("https://archive.org/wayback/available?url=" + q(t), 30); });
        snaps = f1.get(); pages = f2.get(); avail = f3.get();
    }
    json S = snaps.js();
    res->section("Snapshots");
    if (!S.is_array() || S.size() < 2) {
        res->note(snaps.status ? "The Wayback Machine has no snapshots of this address." : "The Wayback Machine did not answer (" + snaps.error + "). Try again in a minute.", snaps.status ? WARN : BAD);
    } else {
        std::map<std::string, int> years;
        int ok200 = 0, redir = 0, gone = 0;
        std::string last200;
        for (size_t i = 1; i < S.size(); i++) {
            auto& r = S[i];
            if (!r.is_array() || r.size() < 4) continue;
            std::string ts = r[0].get<std::string>(), st = r[2].get<std::string>();
            years[ts.substr(0, 4)]++;
            if (st == "200") { ok200++; last200 = ts; }
            else if (!st.empty() && st[0] == '3') redir++;
            else if (!st.empty() && (st[0] == '4' || st[0] == '5')) gone++;
        }
        auto stamp = [](const std::string& ts) { return ts.size() >= 8 ? ts.substr(0, 4) + "-" + ts.substr(4, 2) + "-" + ts.substr(6, 2) : ts; };
        auto& first = S[1];
        std::string fts = first[0].get<std::string>(), forig = first[1].get<std::string>();
        res->kv("First seen", stamp(fts), OK, "https://web.archive.org/web/" + fts + "/" + forig, true);
        std::string lts = S.back()[0].get<std::string>(), lorig = S.back()[1].get<std::string>();
        if (avail.contains("archived_snapshots") && avail["archived_snapshots"].contains("closest")) {
            auto& c = avail["archived_snapshots"]["closest"];
            res->kv("Latest snapshot", stamp(js(c, "timestamp")), ACCENT, js(c, "url"));
        } else
            res->kv("Latest snapshot", stamp(lts), ACCENT, "https://web.archive.org/web/" + lts + "/" + lorig);
        res->kv("Months archived", std::to_string(S.size() - 1) + " months with at least one snapshot");
        if (!last200.empty()) res->kv("Last good copy", stamp(last200) + " (status 200)", OK, "https://web.archive.org/web/" + last200 + "/" + t);
        if (redir + gone > 0) res->kv("Status mix", std::to_string(ok200) + " ok · " + std::to_string(redir) + " redirects · " + std::to_string(gone) + " errors");
        if (gone > 0 && S.back()[2].get<std::string>() != "200") res->note("The newest snapshots are errors or redirects: the site may be gone or moved.", WARN);
        res->section("Snapshots per year");
        int mx = 0;
        for (auto& y : years) mx = std::max(mx, y.second);
        for (auto& y : years) res->kv(y.first, bar(y.second, 12, 24) + " " + std::to_string(y.second) + (y.second == 1 ? " month" : " months"), y.second >= mx ? ACCENT : TEXT,
                                       "https://web.archive.org/web/" + y.first + "0101000000*/" + t);
    }
    if (whole) {
        json P = pages.js();
        if (P.is_array() && P.size() > 1) {
            static const std::set<std::string> FILES = {"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "sql", "zip", "rar", "7z", "gz", "tar",
                                                        "bak", "old", "env", "log", "conf", "cfg", "ini", "yml", "yaml", "json", "xml", "db", "sqlite", "key", "pem", "odt", "ods"};
            static const char* PATHS[] = {"admin", "login", "wp-admin", "backup", "config", "/.git", "staff", "private", "internal", "/dev", "/test", "intranet", "phpmyadmin", "dashboard", "upload", "cpanel", "secret", "passw"};
            std::map<std::string, int> subs, mimes;
            std::vector<std::pair<std::string, std::string>> files, paths;   // (original, ts)
            for (size_t i = 1; i < P.size(); i++) {
                auto& r = P[i];
                if (!r.is_array() || r.size() < 3) continue;
                std::string orig = r[0].get<std::string>(), ts = r[1].get<std::string>(), mt = r[2].get<std::string>();
                mimes[mt]++;
                std::string h = str::lower(str::host_of(orig.find("://") == npos ? "http://" + orig : orig));
                size_t colon = h.find(':');
                if (colon != npos) h = h.substr(0, colon);
                if (str::starts(h, "www.")) h = h.substr(4);
                if (!h.empty() && h != host && str::ends(h, "." + host)) subs[h]++;
                std::string path = orig;
                size_t qm = path.find_first_of("?#");
                std::string bare = str::lower(qm == npos ? path : path.substr(0, qm));
                size_t dot = bare.rfind('.'), sl = bare.rfind('/');
                std::string ext = dot != npos && (sl == npos || dot > sl) ? bare.substr(dot + 1) : "";
                if (FILES.count(ext) && files.size() < 400) files.push_back({orig, ts});
                else if (paths.size() < 400)
                    for (auto* k : PATHS)
                        if (bare.find(k) != npos && bare.find(k) > bare.find(host)) { paths.push_back({orig, ts}); break; }
            }
            res->section("Archived pages");
            res->kv("Unique URLs", str::fmt_int((long long)P.size() - 1) + (P.size() > 4000 ? "+ (first 4,000)" : "") + " across " + host + " and its subdomains", ACCENT);
            std::vector<std::pair<int, std::string>> mv;
            for (auto& m : mimes) mv.push_back({m.second, m.first});
            std::sort(mv.rbegin(), mv.rend());
            std::vector<std::string> ms;
            for (size_t i = 0; i < mv.size() && i < 6; i++) ms.push_back(mv[i].second + " " + std::to_string(mv[i].first));
            res->kv("Content types", str::join(ms, " · "));
            if (!subs.empty()) {
                res->section("Subdomains seen in the archive");
                std::vector<std::pair<int, std::string>> sv;
                for (auto& s : subs) sv.push_back({s.second, s.first});
                std::sort(sv.rbegin(), sv.rend());
                for (size_t i = 0; i < sv.size() && i < 25; i++) res->kv("Subdomain", sv[i].second + "  (" + std::to_string(sv[i].first) + " pages)", TEXT, "https://web.archive.org/web/*/" + sv[i].second + "*");
                if (sv.size() > 25) res->note("+" + std::to_string(sv.size() - 25) + " more subdomains.");
            }
            if (!files.empty()) {
                res->section("Archived files (" + std::to_string(files.size()) + ")");
                for (size_t i = 0; i < files.size() && i < 30; i++) {
                    std::string ext = files[i].first.substr(files[i].first.rfind('.') + 1);
                    bool hot = ext == "sql" || ext == "env" || ext == "bak" || ext == "key" || ext == "pem" || ext == "db" || ext == "log" || ext == "conf";
                    res->kv(hot ? "Sensitive?" : "File", one_line(files[i].first, 110), hot ? WARN : TEXT, "https://web.archive.org/web/" + files[i].second + "/" + files[i].first, hot);
                }
                if (files.size() > 30) res->note("+" + std::to_string(files.size() - 30) + " more files: open the CDX link below for the full list.");
            }
            if (!paths.empty()) {
                res->section("Interesting paths");
                for (size_t i = 0; i < paths.size() && i < 20; i++) res->kv("Path", one_line(paths[i].first, 110), TEXT, "https://web.archive.org/web/" + paths[i].second + "/" + paths[i].first);
            }
        } else
            res->note("The page list did not come back in time (the archive is slow for big sites). The snapshot history above is complete.", WARN);
    }
    res->pivots({{"Wayback calendar", "https://web.archive.org/web/*/" + t + "*"},
                 {"All archived URLs (CDX)", "https://web.archive.org/cdx/search/cdx?url=" + q(host) + "&matchType=domain&collapse=urlkey&fl=original,timestamp"},
                 {"archive.today", "https://archive.ph/" + t},
                 {"Google cache / search", "https://www.google.com/search?q=site:" + q(host)},
                 {"\xe2\x86\x92 Domain", "omnisight://domain/" + host},
                 {"\xe2\x86\x92 Website / URL", "omnisight://url/https://" + t}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 2. COMPANY
// ═════════════════════════════════════════════════════════════════════════════
namespace {
std::string gleif_addr(const json& a) {
    if (!a.is_object()) return "";
    std::vector<std::string> parts;
    if (a.contains("addressLines") && a["addressLines"].is_array())
        for (auto& l : a["addressLines"]) if (l.is_string() && !l.get<std::string>().empty()) parts.push_back(l.get<std::string>());
    std::string pc = js(a, "postalCode"), city = js(a, "city");
    if (!pc.empty() || !city.empty()) parts.push_back(str::trim(pc + " " + city));
    if (!js(a, "country").empty()) parts.push_back(js(a, "country"));
    return str::join(parts, ", ");
}
std::string gleif_name(const json& rec) {
    return js(jo(jo(jo(rec, "attributes"), "entity"), "legalName"), "name");
}
bool is_lei(const std::string& s) {
    if (s.size() != 20) return false;
    for (char c : s) if (!isalnum((unsigned char)c)) return false;
    return isdigit((unsigned char)s[18]) && isdigit((unsigned char)s[19]);
}
}  // namespace

ResultPtr company(const std::string& in, const Opt&) {
    std::string name = unquote(in);
    auto res = std::make_shared<Result>("company", name);
    banner("Company lookup", name, "GLEIF legal entities \xc2\xb7 Wikidata \xc2\xb7 registers");
    if (name.size() < 2) {
        res->note("Give a company name, an organisation number or an LEI code.", BAD);
        return res;
    }
    std::string up = str::upper(name);
    json G, W;
    {
        Spinner sp("GLEIF legal-entity index \xc2\xb7 Wikidata");
        auto f1 = std::async(std::launch::async, [&] {
            if (is_lei(up)) return http::get_json("https://api.gleif.org/api/v1/lei-records/" + up, 20);
            std::string digits;
            for (char c : name) if (isdigit((unsigned char)c)) digits += c;
            bool regno = digits.size() >= 6 && digits.size() + 2 >= name.size();   // looks like an organisation number
            if (regno) {
                json j = http::get_json("https://api.gleif.org/api/v1/lei-records?page%5Bsize%5D=5&filter%5Bentity.registeredAs%5D=" + q(name), 20);
                if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) return j;
                if (name.find('-') == npos && digits.size() == 10)   // Swedish style 5560000000 → 556000-0000
                    return http::get_json("https://api.gleif.org/api/v1/lei-records?page%5Bsize%5D=5&filter%5Bentity.registeredAs%5D=" + q(digits.substr(0, 6) + "-" + digits.substr(6)), 20);
                return j;
            }
            return http::get_json("https://api.gleif.org/api/v1/lei-records?page%5Bsize%5D=6&filter%5Bfulltext%5D=" + q(name), 20);
        });
        auto f2 = std::async(std::launch::async, [&] { return wd_search(name, 8); });
        G = f1.get(); W = f2.get();
    }
    // GLEIF
    std::vector<json> recs;
    if (G.contains("data")) {
        if (G["data"].is_array()) for (auto& d : G["data"]) recs.push_back(d);
        else if (G["data"].is_object()) recs.push_back(G["data"]);
    }
    std::string lei, jur, website_dom;
    if (!recs.empty()) {
        auto& r = recs[0];
        auto& a = jo(r, "attributes");
        auto& e = jo(a, "entity");
        lei = js(a, "lei");
        jur = js(e, "jurisdiction");
        res->section("Legal entity (GLEIF)");
        res->kv("Legal name", gleif_name(r), ACCENT, "https://search.gleif.org/#/record/" + lei, true);
        if (e.contains("otherNames") && e["otherNames"].is_array())
            for (auto& o : e["otherNames"]) res->kv("Also known as", js(o, "name"));
        res->kv("LEI", lei);
        res->kv("Registration no.", js(e, "registeredAs"), OK);
        res->kv("Jurisdiction", jur);
        res->kv("Status", js(e, "status"), js(e, "status") == "ACTIVE" ? OK : WARN);
        res->kv("Founded", js(e, "creationDate").substr(0, 10));
        res->kv("Legal address", gleif_addr(jo(e, "legalAddress")));
        std::string hq = gleif_addr(jo(e, "headquartersAddress"));
        res->kv("Headquarters", hq);
        res->kv("LEI registered", js(jo(a, "registration"), "initialRegistrationDate").substr(0, 10));
        json dp, up2, ch;
        {
            Spinner sp("ownership chain");
            auto p1 = std::async(std::launch::async, [&] { return http::get_json("https://api.gleif.org/api/v1/lei-records/" + lei + "/direct-parent", 15); });
            auto p2 = std::async(std::launch::async, [&] { return http::get_json("https://api.gleif.org/api/v1/lei-records/" + lei + "/ultimate-parent", 15); });
            auto p3 = std::async(std::launch::async, [&] { return http::get_json("https://api.gleif.org/api/v1/lei-records/" + lei + "/direct-children?page%5Bsize%5D=15", 15); });
            dp = p1.get(); up2 = p2.get(); ch = p3.get();
        }
        bool owners = false;
        if (dp.contains("data") && dp["data"].is_object()) {
            res->section("Ownership");
            owners = true;
            res->kv("Parent", gleif_name(dp["data"]), OK, "https://search.gleif.org/#/record/" + js(jo(dp["data"], "attributes"), "lei"), true);
        }
        if (up2.contains("data") && up2["data"].is_object() && gleif_name(up2["data"]) != gleif_name(jo(dp, "data"))) {
            if (!owners) res->section("Ownership");
            owners = true;
            res->kv("Ultimate parent", gleif_name(up2["data"]), OK, "https://search.gleif.org/#/record/" + js(jo(up2["data"], "attributes"), "lei"));
        }
        if (ch.contains("data") && ch["data"].is_array() && !ch["data"].empty()) {
            if (!owners) res->section("Ownership");
            long long total = ji(jo(jo(ch, "meta"), "pagination"), "total", (long long)ch["data"].size());
            for (auto& c : ch["data"]) res->kv("Subsidiary", gleif_name(c), TEXT, "https://search.gleif.org/#/record/" + js(jo(c, "attributes"), "lei"));
            if (total > (long long)ch["data"].size()) res->note(str::fmt_int(total) + " direct subsidiaries in all (first " + std::to_string(ch["data"].size()) + " shown).");
        }
        if (recs.size() > 1) {
            res->section("Other matches");
            for (size_t i = 1; i < recs.size(); i++) {
                auto& e2 = jo(jo(recs[i], "attributes"), "entity");
                res->kv("Match", gleif_name(recs[i]) + "  \xc2\xb7 " + js(e2, "jurisdiction") + " \xc2\xb7 " + js(e2, "registeredAs"), TEXT,
                        "https://search.gleif.org/#/record/" + js(jo(recs[i], "attributes"), "lei"));
            }
        }
    } else
        res->note("Not in the GLEIF index (only companies that trade or borrow need an LEI).", DIM);
    // Wikidata: pick the first result that reads like a company
    static const char* BIZ[] = {"company", "corporation", "business", "manufacturer", "enterprise", "conglomerate", "bank", "airline", "retailer", "brand",
                                "organization", "organisation", "firm", "group", "subsidiary", "publisher", "developer", "operator", "chain", "maker",
                                "provider", "startup", "agency", "holding", "producer", "foundation", "studio", "carrier", "insurer", "aktiebolag",
                                "service", "platform", "software", "network", "media", "streaming", "website", "store", "automaker", "telecom"};
    std::string qid, qdesc;
    if (!lei.empty()) {   // the item that carries this LEI is the right one
        json s = http::get_json("https://www.wikidata.org/w/api.php?action=query&list=search&format=json&srlimit=1&srsearch=haswbstatement:P1278=" + lei, 15, WD_UA);
        auto& hits = jo(jo(s, "query"), "search");
        if (hits.is_array() && !hits.empty()) qid = js(hits[0], "title");
    }
    if (qid.empty() && W.contains("search") && W["search"].is_array())
        for (auto& s : W["search"]) {
            std::string d = str::lower(js(s, "description"));
            for (auto* k : BIZ)
                if (d.find(k) != npos) { qid = js(s, "id"); qdesc = js(s, "description"); break; }
            if (!qid.empty()) break;
        }
    if (!qid.empty()) {
        json E;
        {
            Spinner sp("Wikidata: people, places, owners");
            E = wd_get({qid}, "claims|labels|descriptions|sitelinks");
        }
        if (E.contains("entities") && E["entities"].contains(qid)) {
            auto& e = E["entities"][qid];
            struct Row { const char* p; const char* key; bool item; int max; };
            static const Row ROWS[] = {{"P571", "Founded", false, 1}, {"P112", "Founder", true, 6}, {"P169", "CEO", true, 3}, {"P488", "Chairperson", true, 2},
                                       {"P1037", "Director", true, 3}, {"P159", "Headquarters", true, 2}, {"P17", "Country", true, 1}, {"P452", "Industry", true, 4},
                                       {"P1056", "Products", true, 6}, {"P1128", "Employees", false, 1}, {"P2139", "Revenue", false, 1}, {"P414", "Stock exchange", true, 3},
                                       {"P127", "Owned by", true, 5}, {"P749", "Parent", true, 3}, {"P355", "Subsidiary", true, 12}, {"P856", "Website", false, 2},
                                       {"P1278", "LEI", false, 1}, {"P576", "Dissolved", false, 1}};
            std::vector<std::string> need;
            for (auto& r : ROWS)
                if (r.item) { auto v = wd_vals(e, r.p); for (int i = 0; i < (int)v.size() && i < r.max; i++) need.push_back(v[i]); }
            std::map<std::string, std::string> L;
            {
                Spinner sp("Wikidata labels");
                L = wd_labels(need);
            }
            res->section("Profile (Wikidata)");
            res->kv("Name", wd_label(e), ACCENT, "https://www.wikidata.org/wiki/" + qid, recs.empty());
            res->kv("Described as", wd_desc(e).empty() ? qdesc : wd_desc(e));
            for (auto& r : ROWS) {
                auto v = wd_vals(e, r.p);
                for (int i = 0; i < (int)v.size() && i < r.max; i++) {
                    std::string val = r.item ? (L.count(v[i]) ? L[v[i]] : v[i]) : v[i];
                    if (std::string(r.key) == "LEI" && val == lei) continue;
                    std::string url;
                    if (std::string(r.key) == "Website") { url = val; if (website_dom.empty()) website_dom = str::host_of(val); }
                    else if (r.item) url = "https://www.wikidata.org/wiki/" + v[i];
                    if ((std::string(r.key) == "Employees" || std::string(r.key) == "Revenue") && str::is_digits(val)) val = str::fmt_int(std::stoll(val));
                    bool people = std::string(r.key) == "CEO" || std::string(r.key) == "Founder" || std::string(r.key) == "Chairperson" || std::string(r.key) == "Director";
                    res->kv(r.key, val, people ? OK : TEXT, url, people);
                }
                if ((int)v.size() > r.max) res->note(std::string(r.key) + ": +" + std::to_string(v.size() - r.max) + " more on Wikidata.");
            }
            if (e.contains("sitelinks") && e["sitelinks"].contains("enwiki"))
                res->kv("Wikipedia", e["sitelinks"]["enwiki"].value("title", ""), TEXT, "https://en.wikipedia.org/wiki/" + str::replace_all(e["sitelinks"]["enwiki"].value("title", ""), " ", "_"));
        }
    }
    if (recs.empty() && qid.empty()) res->note("Nothing found in GLEIF or Wikidata. Try the registers below (small companies are only there).", WARN);
    if (str::starts(website_dom, "www.")) website_dom = website_dom.substr(4);
    std::string e = q(name);
    std::vector<std::pair<std::string, std::string>> pv = {
        {"OpenCorporates", "https://opencorporates.com/companies?q=" + e},
        {"allabolag.se (SE)", "https://www.allabolag.se/what/" + e},
        {"Bolagsverket (SE)", "https://foretagsinfo.bolagsverket.se/sok-foretagsinformation-web/foretag"},
        {"Companies House (UK)", "https://find-and-update.company-information.service.gov.uk/search?q=" + e},
        {"SEC EDGAR (US)", "https://efts.sec.gov/LATEST/search-index?q=%22" + e + "%22"},
        {"North Data (EU)", "https://www.northdata.com/" + e},
        {"LinkedIn", "https://www.linkedin.com/search/results/companies/?keywords=" + e},
        {"\xe2\x86\x92 Sanctions & PEP", "omnisight://sanctions/" + name}};
    if (!website_dom.empty()) pv.push_back({"\xe2\x86\x92 Domain " + website_dom, "omnisight://domain/" + website_dom});
    res->pivots(pv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 3. SANCTIONS & PEP
// ═════════════════════════════════════════════════════════════════════════════
namespace {
struct SEntry {
    std::string src, id, name, type, program, info, dob, nat;
    std::vector<std::string> names;                 // name + aliases
    std::vector<std::vector<std::string>> toks;     // tokens of each
};
std::vector<SEntry> SANC;
std::mutex SANC_MX;
std::string SANC_STATE;

const char FOLD[] = "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty";
std::vector<std::string> name_tokens(const std::string& s) {
    static const std::set<std::string> STOP = {"the", "of", "and", "llc", "ltd", "limited", "inc", "co", "corp", "corporation", "company", "plc", "gmbh", "sa", "ab", "as", "oy", "bv", "nv", "jsc", "ojsc", "pjsc", "ooo", "zao"};
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty() && !STOP.count(cur)) out.push_back(cur);
        cur.clear();
    };
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            if (isalnum(c)) cur += (char)tolower(c);
            else if (c != '\'') flush();
        } else if ((c == 0xC3) && i + 1 < s.size()) {
            int cp = ((c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F);
            i++;
            char f = cp >= 0xC0 && cp <= 0xFF ? FOLD[cp - 0xC0] : ' ';
            if (f == ' ') flush(); else cur += f;
        } else {
            flush();
            while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) i++;
        }
    }
    flush();
    return out;
}
int lev(const std::string& a, const std::string& b) {
    std::vector<int> p(b.size() + 1), c(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) p[j] = (int)j;
    for (size_t i = 1; i <= a.size(); i++) {
        c[0] = (int)i;
        for (size_t j = 1; j <= b.size(); j++) c[j] = std::min({p[j] + 1, c[j - 1] + 1, p[j - 1] + (a[i - 1] != b[j - 1])});
        std::swap(p, c);
    }
    return p[b.size()];
}
bool tok_eq(const std::string& a, const std::string& b) {
    if (a == b) return true;
    size_t la = a.size(), lb = b.size();
    if (std::min(la, lb) < 5 || (la > lb ? la - lb : lb - la) > 2) return false;
    int d = lev(a, b);
    return d <= 1 || (d <= 2 && std::min(la, lb) >= 8);
}
double name_score(const std::vector<std::string>& Q, const std::vector<std::string>& N) {
    if (Q.empty() || N.empty()) return 0;
    int m = 0;
    std::vector<bool> used(N.size());
    for (auto& t : Q)
        for (size_t j = 0; j < N.size(); j++)
            if (!used[j] && tok_eq(t, N[j])) { used[j] = true; m++; break; }
    double cov = (double)m / Q.size();
    return cov * (0.7 + 0.3 * std::min(1.0, (double)m / N.size()));
}
std::vector<std::vector<std::string>> csv_rows(const std::string& d) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string f;
    bool inq = false;
    for (size_t i = 0; i < d.size(); i++) {
        char c = d[i];
        if (inq) {
            if (c == '"') { if (i + 1 < d.size() && d[i + 1] == '"') { f += '"'; i++; } else inq = false; }
            else f += c;
        } else if (c == '"') inq = true;
        else if (c == ',') { row.push_back(f); f.clear(); }
        else if (c == '\n') { row.push_back(f); rows.push_back(std::move(row)); row.clear(); f.clear(); }
        else if (c != '\r') f += c;
    }
    if (!f.empty() || !row.empty()) { row.push_back(f); rows.push_back(row); }
    return rows;
}
std::string ofac(const std::string& s) {
    std::string t = str::trim(s);
    return t == "-0-" ? "" : t;
}
std::string xtag(const std::string& b, const std::string& tag, size_t from = 0, size_t* at = nullptr) {
    size_t p = b.find("<" + tag + ">", from);
    if (p == npos) return "";
    size_t s = p + tag.size() + 2, e = b.find("</" + tag + ">", s);
    if (e == npos) return "";
    if (at) *at = e;
    return str::trim(str::html_unesc(b.substr(s, e - s)));
}

std::string sanc_dir() { return fsx::join(fsx::app_dir(), "data\\sanctions"); }

// Downloads (weekly) and parses OFAC SDN + alternate names and the UN consolidated list.
void load_sanctions() {
    std::lock_guard<std::mutex> g(SANC_MX);
    std::string dir = sanc_dir();
    fsx::mkdirs(dir);
    struct Src { const char* file; const char* url; };
    static const Src SRC[] = {{"sdn.csv", "https://www.treasury.gov/ofac/downloads/sdn.csv"},
                              {"alt.csv", "https://www.treasury.gov/ofac/downloads/alt.csv"},
                              {"un.xml", "https://scsanctions.un.org/resources/xml/en/consolidated.xml"}};
    bool changed = SANC.empty();
    std::vector<std::string> stale;
    for (auto& s : SRC) {
        std::string p = fsx::join(dir, s.file);
        double age = file_age_days(p);
        if (age >= 0 && age < 7) continue;
        stale.push_back(s.file);
    }
    if (!stale.empty()) {
        Spinner sp(std::string(SANC.empty() && file_age_days(fsx::join(dir, "sdn.csv")) < 0 ? "downloading" : "refreshing") + " the OFAC and UN sanctions lists (about 9 MB, once a week)");
        std::vector<std::future<void>> fs;
        for (auto& s : SRC) {
            std::string p = fsx::join(dir, s.file);
            if (std::find(stale.begin(), stale.end(), s.file) == stale.end()) continue;
            fs.push_back(std::async(std::launch::async, [p, s] {
                auto r = http::get(s.url, 120, 30'000'000);
                if (r.ok() && r.body.size() > 100'000) fsx::write(p, r.body);
            }));
        }
        for (auto& f : fs) f.get();
        changed = true;
    }
    if (!changed) return;
    SANC.clear();
    std::map<std::string, size_t> by_ent;
    std::string sdn = fsx::read(fsx::join(dir, "sdn.csv"));
    for (auto& r : csv_rows(sdn)) {
        if (r.size() < 12 || ofac(r[1]).empty()) continue;
        SEntry e;
        e.src = "OFAC SDN";
        e.id = str::trim(r[0]);
        e.name = ofac(r[1]);
        e.type = ofac(r[2]).empty() ? "entity" : ofac(r[2]);
        e.program = ofac(r[3]);
        e.info = ofac(r[11]);
        std::smatch m;
        static const std::regex DOB("DOB ([^;]+)"), NAT("[Nn]ationality ([^;.]+)");
        if (std::regex_search(e.info, m, DOB)) e.dob = str::trim(m[1]);
        if (std::regex_search(e.info, m, NAT)) e.nat = str::trim(m[1]);
        e.names.push_back(e.name);
        by_ent[e.id] = SANC.size();
        SANC.push_back(std::move(e));
    }
    for (auto& r : csv_rows(fsx::read(fsx::join(dir, "alt.csv")))) {
        if (r.size() < 4) continue;
        auto it = by_ent.find(str::trim(r[0]));
        if (it != by_ent.end() && !ofac(r[3]).empty()) SANC[it->second].names.push_back(ofac(r[3]));
    }
    std::string un = fsx::read(fsx::join(dir, "un.xml"));
    for (const char* kind : {"INDIVIDUAL", "ENTITY"}) {
        std::string open = std::string("<") + kind + ">", close = std::string("</") + kind + ">";
        size_t p = 0;
        while ((p = un.find(open, p)) != npos) {
            size_t e2 = un.find(close, p);
            if (e2 == npos) break;
            std::string b = un.substr(p, e2 - p);
            p = e2;
            SEntry e;
            e.src = "UN Security Council";
            e.type = kind == std::string("INDIVIDUAL") ? "individual" : "entity";
            std::vector<std::string> nm;
            for (const char* t : {"FIRST_NAME", "SECOND_NAME", "THIRD_NAME", "FOURTH_NAME"}) {
                std::string v = xtag(b, t);
                if (!v.empty()) nm.push_back(v);
            }
            e.name = str::join(nm, " ");
            if (e.name.empty()) continue;
            e.id = xtag(b, "REFERENCE_NUMBER");
            e.program = xtag(b, "UN_LIST_TYPE") + " (listed " + xtag(b, "LISTED_ON") + ")";
            e.info = xtag(b, "COMMENTS1");
            size_t np = b.find("<NATIONALITY>");
            if (np != npos) e.nat = xtag(b, "VALUE", np);
            size_t dp = b.find("<INDIVIDUAL_DATE_OF_BIRTH>");
            if (dp != npos) { e.dob = xtag(b, "DATE", dp); if (e.dob.empty()) e.dob = xtag(b, "YEAR", dp); }
            e.names.push_back(e.name);
            size_t ap = 0, at = 0;
            for (;;) {
                std::string a = xtag(b, "ALIAS_NAME", ap, &at);
                if (at == 0 || at <= ap) break;
                if (!a.empty()) e.names.push_back(a);
                ap = at;
            }
            SANC.push_back(std::move(e));
        }
    }
    for (auto& e : SANC)
        for (auto& n : e.names) e.toks.push_back(name_tokens(n));
    double a1 = file_age_days(fsx::join(dir, "sdn.csv"));
    SANC_STATE = str::fmt_int((long long)SANC.size()) + " listed people, companies, vessels and aircraft" + (a1 >= 0 ? " \xc2\xb7 lists " + std::to_string((int)a1) + " days old" : "");
}
}  // namespace

ResultPtr sanctions(const std::string& in, const Opt& opt) {
    std::string name = unquote(in);
    auto res = std::make_shared<Result>("sanctions", name);
    banner("Sanctions & PEP screening", name, "OFAC SDN \xc2\xb7 UN Security Council \xc2\xb7 Wikidata public office");
    auto Q = name_tokens(name);
    if (Q.empty()) {
        res->note("Give a person's or a company's name.", BAD);
        return res;
    }
    // PEP lookup runs while the lists load
    auto pep = std::async(std::launch::async, [name] { return wd_search(name, 6); });
    auto os = std::async(std::launch::async, [name] {
        if (CONF.opensanctions_key.empty()) return json();
        return http::get_json("https://api.opensanctions.org/search/default?limit=10&q=" + q(name), 25, {{"Authorization", "ApiKey " + CONF.opensanctions_key}});
    });
    load_sanctions();
    struct Hit { double score; size_t idx; size_t alias; };
    std::vector<Hit> hits;
    {
        std::lock_guard<std::mutex> g(SANC_MX);
        for (size_t i = 0; i < SANC.size(); i++) {
            double best = 0;
            size_t ba = 0;
            for (size_t a = 0; a < SANC[i].toks.size(); a++) {
                double s = name_score(Q, SANC[i].toks[a]);
                if (s > best) { best = s; ba = a; }
            }
            if (best >= 0.8) hits.push_back({best, i, ba});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
    res->section("Sanctions lists");
    if (SANC.empty()) res->note("The sanctions lists could not be downloaded. Check the connection and try again.", BAD);
    else res->kv("Screened against", SANC_STATE, DIM);
    if (!SANC.empty() && hits.empty()) res->kv("Result", "No match on the OFAC or UN lists", OK);
    if (Q.size() == 1 && hits.size() > 5) res->note("Only one name given: matches are loose. Add a first and last name for a real screening.", WARN);
    {
        std::lock_guard<std::mutex> g(SANC_MX);
        for (size_t k = 0; k < hits.size() && k < 15; k++) {
            auto& e = SANC[hits[k].idx];
            bool strong = hits[k].score >= 0.97;
            std::string url = e.src == "OFAC SDN" ? "https://sanctionssearch.ofac.treas.gov/Details.aspx?id=" + e.id
                                                   : "https://main.un.org/securitycouncil/en/content/un-sc-consolidated-list";
            char pct[16];
            snprintf(pct, sizeof pct, "%d%%", (int)std::lround(hits[k].score * 100));
            res->kv(strong ? "MATCH" : "Possible match", e.name + "  \xc2\xb7 " + pct + " \xc2\xb7 " + e.src + " \xc2\xb7 " + e.type, strong ? BAD : WARN, url, strong);
            std::vector<std::string> d;
            if (hits[k].alias > 0) d.push_back("matched alias \"" + e.names[hits[k].alias] + "\"");
            if (!e.program.empty()) d.push_back("program " + e.program);
            if (!e.dob.empty()) d.push_back("born " + e.dob);
            if (!e.nat.empty()) d.push_back(e.nat);
            if (!d.empty()) res->note(one_line(str::join(d, " \xc2\xb7 "), 200));
        }
        if (hits.size() > 15) res->note("+" + std::to_string(hits.size() - 15) + " weaker matches not shown.");
    }
    if (!hits.empty()) res->note("A name match is not an identity match: compare date of birth, nationality and addresses before drawing conclusions.", WARN);
    json O = os.get();
    if (!CONF.opensanctions_key.empty()) {
        res->section("OpenSanctions (EU, UK, 200+ lists)");
        if (O.contains("results") && O["results"].is_array()) {
            if (O["results"].empty()) res->kv("Result", "No match", OK);
            for (auto& r : O["results"]) {
                std::vector<std::string> ds;
                if (r.contains("datasets")) for (auto& d : r["datasets"]) if (ds.size() < 4) ds.push_back(d.get<std::string>());
                std::string topics;
                if (r.contains("properties") && r["properties"].contains("topics")) for (auto& t : r["properties"]["topics"]) topics += t.get<std::string>() + " ";
                bool sanc = topics.find("sanction") != npos;
                res->kv(sanc ? "Sanctioned" : (topics.find("role.pep") != npos ? "PEP" : js(r, "schema")), js(r, "caption") + "  \xc2\xb7 " + str::join(ds, ", "),
                        sanc ? BAD : WARN, "https://www.opensanctions.org/entities/" + js(r, "id") + "/", sanc);
            }
        } else
            res->note("OpenSanctions did not answer (check the key in Tool status, I).", WARN);
    }
    // PEP: people on Wikidata who held a public office
    json W = pep.get();
    std::vector<std::string> ids;
    if (W.contains("search")) for (auto& s : W["search"]) ids.push_back(js(s, "id"));
    json E;
    if (!ids.empty()) {
        Spinner sp("public office (Wikidata)");
        E = wd_get(ids, "claims|labels|descriptions");
    }
    std::vector<std::string> need;
    std::vector<const json*> people;
    if (E.contains("entities"))
        for (auto& id : ids) {
            if (!E["entities"].contains(id)) continue;
            auto& e = E["entities"][id];
            if (!is_human(e) || name_score(Q, name_tokens(wd_label(e))) < 0.8) continue;
            people.push_back(&e);
            for (auto& v : wd_vals(e, "P39")) need.push_back(v);
            for (auto& v : wd_vals(e, "P27")) need.push_back(v);
            for (auto& v : wd_vals(e, "P102")) need.push_back(v);
        }
    res->section("Politically exposed (public office)");
    if (people.empty()) res->kv("Wikidata", "No public figure by this name", DIM);
    std::map<std::string, std::string> L = wd_labels(need);
    int shown = 0;
    for (auto* e : people) {
        if (shown++ >= 3) break;
        auto pos = wd_vals(*e, "P39");
        std::string id = (*e).value("id", "");
        std::vector<std::string> born = wd_vals(*e, "P569");
        std::string who = wd_label(*e) + (wd_desc(*e).empty() ? "" : " \xe2\x80\x94 " + wd_desc(*e)) + (born.empty() ? "" : " (b. " + born[0] + ")");
        res->kv(pos.empty() ? "Person" : "PEP", who, pos.empty() ? TEXT : WARN, "https://www.wikidata.org/wiki/" + id, !pos.empty());
        std::set<std::string> seen;
        int n = 0;
        for (auto& p : pos)
            if (seen.insert(p).second && n++ < 8) res->kv("Position held", L.count(p) ? L[p] : p);
        for (auto& p : wd_vals(*e, "P102")) res->kv("Party", L.count(p) ? L[p] : p);
        std::vector<std::string> cz;
        for (auto& p : wd_vals(*e, "P27")) if (cz.size() < 3) cz.push_back(L.count(p) ? L[p] : p);
        res->kv("Citizenship", str::join(cz, ", "));
    }
    (void)opt;
    std::string e = q(name);
    std::vector<std::pair<std::string, std::string>> pv = {
        {"OpenSanctions", "https://www.opensanctions.org/search/?q=" + e},
        {"OFAC search", "https://sanctionssearch.ofac.treas.gov/"},
        {"EU sanctions map", "https://www.sanctionsmap.eu/#/main"},
        {"UK sanctions list", "https://search-uk-sanctions-list.service.gov.uk/"},
        {"Interpol red notices", "https://www.interpol.int/How-we-work/Notices/Red-Notices/View-Red-Notices"},
        {"\xe2\x86\x92 Company lookup", "omnisight://company/" + name}};
    if (CONF.opensanctions_key.empty()) pv.push_back({"OpenSanctions API key (free for non-commercial)", "https://www.opensanctions.org/api/"});
    res->pivots(pv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 4. E-MAIL HEADERS
// ═════════════════════════════════════════════════════════════════════════════
namespace {
time_t parse_rfc2822(std::string s) {
    static const char* MON[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    size_t c = s.find(',');
    if (c != npos && c < 5) s = s.substr(c + 1);
    int d, Y, h, m, sec = 0;
    char mon[8] = {0}, zone[16] = {0};
    int n = sscanf(s.c_str(), " %d %3s %d %d:%d:%d %15s", &d, mon, &Y, &h, &m, &sec, zone);
    if (n < 6) {
        n = sscanf(s.c_str(), " %d %3s %d %d:%d %15s", &d, mon, &Y, &h, &m, zone);
        if (n < 5) return 0;
        sec = 0;
    }
    int mi = -1;
    for (int i = 0; i < 12; i++) if (str::lower(mon) == MON[i]) mi = i;
    if (mi < 0) return 0;
    if (Y < 100) Y += 2000;
    struct tm t {};
    t.tm_year = Y - 1900; t.tm_mon = mi; t.tm_mday = d; t.tm_hour = h; t.tm_min = m; t.tm_sec = sec;
    time_t r = _mkgmtime(&t);
    if ((zone[0] == '+' || zone[0] == '-') && strlen(zone) >= 5) {
        int off = atoi(std::string(zone + 1, 2).c_str()) * 3600 + atoi(std::string(zone + 3, 2).c_str()) * 60;
        r -= zone[0] == '+' ? off : -off;
    }
    return r;
}
std::string addr_of(const std::string& v) {
    size_t a = v.rfind('<'), b = v.rfind('>');
    std::string s = a != npos && b != npos && b > a ? v.substr(a + 1, b - a - 1) : v;
    static const std::regex EM(R"([A-Za-z0-9._%+\-=]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,})");
    std::smatch m;
    if (std::regex_search(s, m, EM)) return str::lower(m[0]);
    return "";
}
std::string dom_of(const std::string& addr) {
    size_t at = addr.rfind('@');
    return at == npos ? "" : str::lower(addr.substr(at + 1));
}
}  // namespace

ResultPtr mailheader(const std::string& in, const Opt& opt) {
    std::string src = unquote(in), text, from_where;
    if (!src.empty() && fsx::is_file(src)) { text = fsx::read(src, 20'000'000); from_where = fsx::basename(src); }
    else if (src.find("Received:") != npos || src.find("received:") != npos) { text = src; from_where = "typed text"; }
    else if (src.empty() || str::lower(src) == "clip" || str::lower(src) == "clipboard") {
        text = opt.interactive ? clipboard() : "";
        from_where = "clipboard";
    }
    auto res = std::make_shared<Result>("mailheader", from_where.empty() ? src : from_where);
    banner("E-mail header analysis", from_where.empty() ? src : from_where, "hops \xc2\xb7 origin IP \xc2\xb7 SPF/DKIM/DMARC \xc2\xb7 spoofing signs");
    if (text.empty()) {
        res->note(from_where == "clipboard" ? "The clipboard is empty. Copy the full headers first (Gmail: \xe2\x8b\xae \xe2\x86\x92 Show original \xe2\x86\x92 Copy to clipboard; Outlook: File \xe2\x86\x92 Properties \xe2\x86\x92 Internet headers), then run this again with  clipboard  as the target."
                              : "Not a file: " + src + ". Give a .eml/.txt file, or leave the target empty to read the headers from the clipboard.", BAD);
        return res;
    }
    // unfold headers
    std::vector<std::pair<std::string, std::string>> H;
    {
        size_t p = 0;
        bool started = false;
        while (p <= text.size()) {
            size_t e = text.find('\n', p);
            std::string line = text.substr(p, e == npos ? npos : e - p);
            p = e == npos ? text.size() + 1 : e + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (str::trim(line).empty()) { if (started) break; continue; }
            if ((line[0] == ' ' || line[0] == '\t') && started) { H.back().second += " " + str::trim(line); continue; }
            size_t c = line.find(':');
            bool hdr = c != npos && c > 0 && line.substr(0, c).find_first_of(" \t") == npos;
            if (hdr) { H.push_back({str::lower(line.substr(0, c)), str::trim(line.substr(c + 1))}); started = true; }
            else if (started) break;
        }
    }
    auto get = [&](const std::string& n) { for (auto& h : H) if (h.first == n) return h.second; return std::string(); };
    auto all = [&](const std::string& n) { std::vector<std::string> v; for (auto& h : H) if (h.first == n) v.push_back(h.second); return v; };
    if (H.empty() || (all("received").empty() && get("from").empty())) {
        res->note("No e-mail headers found in the " + std::string(from_where == "clipboard" ? "clipboard" : "text") + ". Copy the full original message source.", BAD);
        return res;
    }
    std::string from = get("from"), reply = get("reply-to"), rpath = get("return-path"), sender = get("sender");
    std::string fa = addr_of(from), ra = addr_of(reply), pa = addr_of(rpath);
    res->section("Message");
    res->kv("From", from, ACCENT, "", true);
    res->kv("Sender", sender);
    res->kv("Reply-To", reply, !ra.empty() && registrable(dom_of(ra)) != registrable(dom_of(fa)) ? WARN : TEXT);
    res->kv("Return-Path", rpath);
    res->kv("To", one_line(get("to"), 120));
    res->kv("Subject", get("subject"));
    res->kv("Date", get("date"));
    res->kv("Message-ID", get("message-id"));
    for (const char* k : {"x-mailer", "user-agent"}) res->kv("Mail program", get(k));
    for (const char* k : {"x-originating-ip", "x-sender-ip", "x-forwarded-for"}) res->kv(k, get(k), WARN);
    res->kv("List", get("list-unsubscribe").empty() ? "" : "bulk / newsletter (List-Unsubscribe present)");
    // hops, oldest first
    auto rec = all("received");
    std::reverse(rec.begin(), rec.end());
    static const std::regex IP4(R"((?:\[|\(|\s)(\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3})(?:\]|\)|\s|$))"), IP6(R"(\[(?:IPv6:)?([0-9a-fA-F:]{6,})\])");
    std::string origin_ip;
    time_t prev = 0, first_t = 0, last_t = 0;
    if (!rec.empty()) res->section("Route (" + std::to_string(rec.size()) + " hops, oldest first)");
    for (size_t i = 0; i < rec.size(); i++) {
        std::string r = rec[i], lr = str::lower(r);
        auto part = [&](const std::string& k, std::initializer_list<const char*> ends) {
            size_t p = lr.find(k);
            if (p == npos) return std::string();
            p += k.size();
            size_t e = npos;
            for (auto* x : ends) { size_t f = lr.find(x, p); if (f != npos && f < e) e = f; }
            return str::trim(r.substr(p, e == npos ? npos : e - p));
        };
        std::string fr = part("from ", {" by ", ";"}), by = part(" by ", {" with ", " id ", " for ", ";", " ("}), with = part(" with ", {" id ", " for ", ";", " ("});
        if (str::starts(lr, "by ")) by = part("by ", {" with ", " id ", " for ", ";", " ("});
        size_t sc = r.rfind(';');
        time_t t = sc != npos ? parse_rfc2822(r.substr(sc + 1)) : 0;
        std::smatch m;
        std::string ip;
        for (std::sregex_iterator it(fr.begin(), fr.end(), IP4), end; it != end; ++it) {   // the public one beats a LAN address
            std::string a = (*it)[1];
            if (ip.empty() || (!public_v4(ip) && public_v4(a))) ip = a;
        }
        if (ip.empty() && std::regex_search(fr, m, IP6)) ip = m[1];
        if (origin_ip.empty() && !ip.empty() && is_ipv4(ip) && public_v4(ip)) origin_ip = ip;
        std::string delay;
        if (t && prev) {
            long long d = (long long)(t - prev);
            delay = d < 0 ? " \xc2\xb7 clock skew " + std::to_string(d) + "s" : d >= 3600 ? " \xc2\xb7 +" + std::to_string(d / 3600) + "h " + std::to_string(d % 3600 / 60) + "m" : " \xc2\xb7 +" + std::to_string(d) + "s";
        }
        if (t) { if (!first_t) first_t = t; last_t = t; prev = t; }
        std::string line = (fr.empty() ? "(local)" : one_line(fr, 60)) + "  \xe2\x86\x92  " + one_line(by, 50) + (with.empty() ? "" : "  [" + with + "]");
        res->kv("Hop " + std::to_string(i + 1), line, ip.empty() ? TEXT : ACCENT);
        if (t) res->note(tfmt(t, "%Y-%m-%d %H:%M:%S UTC") + delay + (ip.empty() ? "" : " \xc2\xb7 IP " + ip), DIM);
    }
    if (first_t && last_t && last_t - first_t > 0) res->kv("Total transit", std::to_string((long long)(last_t - first_t)) + " s", (last_t - first_t) > 3600 ? WARN : TEXT);
    for (const char* k : {"x-originating-ip", "x-sender-ip"}) {
        std::string v = get(k);
        std::smatch m;
        static const std::regex ANY4(R"((\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}))");
        if (std::regex_search(v, m, ANY4) && public_v4(m[1])) { origin_ip = m[1]; break; }
    }
    // authentication
    res->section("Authentication");
    std::string ar = str::join(all("authentication-results"), " ; ") + " " + str::join(all("arc-authentication-results"), " ; ");
    static const std::regex AUTH(R"(\b(spf|dkim|dmarc|arc)=([a-z]+))", std::regex::icase);
    std::map<std::string, std::string> verdict;
    for (std::sregex_iterator it(ar.begin(), ar.end(), AUTH), end; it != end; ++it) {
        std::string k = str::lower((*it)[1]), v = str::lower((*it)[2]);
        if (!verdict.count(k)) verdict[k] = v;
    }
    std::string rspf = get("received-spf");
    if (!verdict.count("spf") && !rspf.empty()) verdict["spf"] = str::lower(rspf.substr(0, rspf.find(' ')));
    bool failed = false;
    for (const char* k : {"spf", "dkim", "dmarc"}) {
        std::string v = verdict.count(k) ? verdict[k] : "";
        bool good = v == "pass", bad = v == "fail" || v == "softfail" || v == "permerror" || v == "none";
        if (bad) failed = true;
        res->kv(str::upper(k), v.empty() ? "not reported" : v, good ? OK : bad ? BAD : DIM, "", bad);
    }
    static const std::regex DKD(R"(\bd=([^;\s]+))"), DKS(R"(\bs=([^;\s]+))");
    std::string dkd, dks;
    for (auto& d : all("dkim-signature")) {
        std::smatch m;
        if (std::regex_search(d, m, DKD)) { dkd = str::lower(m[1]); if (std::regex_search(d, m, DKS)) dks = m[1]; break; }
    }
    res->kv("DKIM signed by", dkd.empty() ? "" : dkd + (dks.empty() ? "" : "  (selector " + dks + ")"));
    // spoofing signs
    std::vector<std::pair<std::string, RGB>> warn;
    std::string fd = dom_of(fa);
    if (!ra.empty() && registrable(dom_of(ra)) != registrable(fd)) warn.push_back({"Replies go to another domain: " + dom_of(ra) + " (From is " + fd + ")", BAD});
    if (!pa.empty() && registrable(dom_of(pa)) != registrable(fd)) warn.push_back({"Return-Path domain " + dom_of(pa) + " differs from From (normal for mailing services, odd for a person)", WARN});
    if (!dkd.empty() && !fd.empty() && registrable(dkd) != registrable(fd)) warn.push_back({"DKIM signature is for " + dkd + ", not the From domain " + fd, WARN});
    {
        std::string disp = from.substr(0, from.find('<'));
        std::string da = addr_of(disp);
        if (!da.empty() && da != fa) warn.push_back({"The display name shows a different address (" + da + ") than the real sender (" + fa + ")", BAD});
    }
    std::string mid = addr_of(get("message-id"));
    if (!mid.empty() && !fd.empty() && registrable(dom_of(mid)) != registrable(fd)) warn.push_back({"Message-ID was made by " + dom_of(mid) + " (sending service)", DIM});
    time_t dt = parse_rfc2822(get("date"));
    if (dt && first_t && std::llabs((long long)(first_t - dt)) > 86400) warn.push_back({"The Date header is more than a day off the first hop: forged or delayed", WARN});
    if (failed) warn.push_back({"Authentication failed: treat the sender as unverified", BAD});
    res->section("Spoofing signs");
    if (warn.empty()) res->kv("Checks", "Nothing suspicious in the headers", OK);
    for (auto& w : warn) res->kv(same(w.second, DIM) ? "Note" : "Warning", w.first, w.second, "", same(w.second, BAD));
    // origin
    if (!origin_ip.empty()) {
        json g;
        {
            Spinner sp("locating the sending IP");
            g = http::get_json("https://ipwho.is/" + origin_ip, 12);
        }
        res->section("Origin");
        res->kv("Sender IP", origin_ip, ACCENT, "", true);
        if (g.is_object() && g.value("success", false)) {
            res->kv("Location", str::join(std::vector<std::string>{js(g, "city"), js(g, "region"), js(g, "country")}, ", "));
            res->kv("Network", js(jo(g, "connection"), "isp") + " \xc2\xb7 " + js(jo(g, "connection"), "org"));
            if (g.contains("latitude") && g["latitude"].is_number()) {
                char ll[64];
                snprintf(ll, sizeof ll, "%.4f,%.4f", g["latitude"].get<double>(), g["longitude"].get<double>());
                res->places.push_back({"Sender IP " + origin_ip, ll});
            }
        }
        res->note("Big providers (Gmail, Outlook) hide the person's own IP: this is then the provider's server.", DIM);
    }
    std::vector<std::pair<std::string, std::string>> pv = {{"Google header analyzer", "https://toolbox.googleapps.com/apps/messageheader/"},
                                                            {"MXToolbox header analyzer", "https://mxtoolbox.com/EmailHeaders.aspx"}};
    if (!origin_ip.empty()) { pv.push_back({"\xe2\x86\x92 IP " + origin_ip, "omnisight://ip/" + origin_ip}); pv.push_back({"\xe2\x86\x92 Threat intel " + origin_ip, "omnisight://threat/" + origin_ip}); }
    if (!fa.empty()) pv.push_back({"\xe2\x86\x92 Email " + fa, "omnisight://email/" + fa});
    if (!fd.empty()) pv.push_back({"\xe2\x86\x92 Domain " + fd, "omnisight://domain/" + fd});
    if (!ra.empty() && ra != fa) pv.push_back({"\xe2\x86\x92 Email " + ra, "omnisight://email/" + ra});
    res->pivots(pv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 5. DOCUMENT METADATA
// ═════════════════════════════════════════════════════════════════════════════
namespace {
unsigned u16(const std::string& d, size_t p) { return p + 2 <= d.size() ? (unsigned char)d[p] | ((unsigned char)d[p + 1] << 8) : 0; }
unsigned u32(const std::string& d, size_t p) { return p + 4 <= d.size() ? u16(d, p) | (u16(d, p + 2) << 16) : 0; }
struct ZipEntry { std::string name; unsigned method, csize, usize, off; };
std::vector<ZipEntry> zip_list(const std::string& d) {
    std::vector<ZipEntry> out;
    if (d.size() < 22) return out;
    size_t lo = d.size() > 70'000 ? d.size() - 70'000 : 0, eocd = npos;
    for (size_t p = d.size() - 22 + 1; p-- > lo;)
        if (d.compare(p, 4, "PK\x05\x06", 4) == 0) { eocd = p; break; }
    if (eocd == npos) return out;
    unsigned n = u16(d, eocd + 10);
    size_t p = u32(d, eocd + 16);
    for (unsigned i = 0; i < n && p + 46 <= d.size(); i++) {
        if (d.compare(p, 4, "PK\x01\x02", 4) != 0) break;
        ZipEntry e;
        e.method = u16(d, p + 10);
        e.csize = u32(d, p + 20);
        e.usize = u32(d, p + 24);
        unsigned nl = u16(d, p + 28), xl = u16(d, p + 30), cl = u16(d, p + 32);
        e.off = u32(d, p + 42);
        e.name = d.substr(p + 46, nl);
        out.push_back(e);
        p += 46 + nl + xl + cl;
    }
    return out;
}
std::string zip_read(const std::string& d, const ZipEntry& e) {
    size_t p = e.off;
    if (p + 30 > d.size() || d.compare(p, 4, "PK\x03\x04", 4) != 0) return "";
    size_t s = p + 30 + u16(d, p + 26) + u16(d, p + 28);
    if (s + e.csize > d.size() || e.usize > 80'000'000) return "";
    if (e.method == 0) return d.substr(s, e.csize);
    if (e.method != 8) return "";
    int n = 0;
    char* out = stbi_zlib_decode_noheader_malloc(d.data() + s, (int)e.csize, &n);
    if (!out) return "";
    std::string r(out, (size_t)n);
    free(out);
    return r;
}
// value of an XML element <tag>…</tag> (tags inside stripped) or attribute tag="…"
std::string xml_val(const std::string& x, const std::string& tag) {
    size_t p = x.find("<" + tag);
    while (p != npos) {
        char nx = p + 1 + tag.size() < x.size() ? x[p + 1 + tag.size()] : 0;
        if (nx == '>' || nx == ' ' || nx == '/') break;
        p = x.find("<" + tag, p + 1);
    }
    if (p != npos) {
        size_t gt = x.find('>', p);
        if (gt != npos && x[gt - 1] != '/') {
            size_t e = x.find("</" + tag + ">", gt);
            if (e != npos) {
                std::string inner = x.substr(gt + 1, e - gt - 1);
                // lists (rdf:li) → comma separated
                inner = str::replace_all(inner, "</rdf:li>", ", ");
                std::string v = str::trim(str::html_unesc(str::squash(str::strip_tags(inner))));
                while (!v.empty() && (v.back() == ',' || v.back() == ' ')) v.pop_back();
                if (!v.empty()) return v;
            }
        }
    }
    size_t a = x.find(tag + "=\"");
    if (a != npos && (a == 0 || x[a - 1] == ' ' || x[a - 1] == '\n' || x[a - 1] == '\t')) {
        size_t s = a + tag.size() + 2, e = x.find('"', s);
        if (e != npos) return str::trim(str::html_unesc(x.substr(s, e - s)));
    }
    return "";
}
std::string pdf_string(const std::string& d, size_t p) {
    while (p < d.size() && (d[p] == ' ' || d[p] == '\r' || d[p] == '\n' || d[p] == '\t')) p++;
    if (p >= d.size()) return "";
    std::string raw;
    if (d[p] == '(') {
        int depth = 0;
        for (size_t i = p; i < d.size() && raw.size() < 4000; i++) {
            char c = d[i];
            if (c == '\\' && i + 1 < d.size()) {
                char n = d[++i];
                switch (n) {
                    case 'n': raw += '\n'; break; case 'r': raw += '\r'; break; case 't': raw += '\t'; break;
                    case 'b': raw += '\b'; break; case 'f': raw += '\f'; break;
                    case '\r': if (i + 1 < d.size() && d[i + 1] == '\n') i++; break;
                    case '\n': break;
                    default:
                        if (n >= '0' && n <= '7') {
                            int v = n - '0';
                            for (int k = 0; k < 2 && i + 1 < d.size() && d[i + 1] >= '0' && d[i + 1] <= '7'; k++) v = v * 8 + (d[++i] - '0');
                            raw += (char)v;
                        } else raw += n;
                }
                continue;
            }
            if (c == '(') { if (depth++ == 0) continue; }
            else if (c == ')') { if (--depth == 0) break; }
            raw += c;
        }
    } else if (d[p] == '<' && p + 1 < d.size() && d[p + 1] != '<') {
        size_t e = d.find('>', p);
        if (e == npos || e - p > 8000) return "";
        std::string hex;
        for (size_t i = p + 1; i < e; i++) if (isxdigit((unsigned char)d[i])) hex += d[i];
        if (hex.size() % 2) hex += '0';
        for (size_t i = 0; i + 1 < hex.size(); i += 2) raw += (char)std::stoi(hex.substr(i, 2), nullptr, 16);
    } else
        return "";
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFE && (unsigned char)raw[1] == 0xFF) return str::trim(utf16be(raw, 2));
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB) return str::trim(raw.substr(3));
    return str::trim(valid_utf8(raw) ? raw : latin1(raw));
}
std::string pdf_date(const std::string& s) {
    std::string d = s;
    if (str::starts(d, "D:")) d = d.substr(2);
    if (d.size() < 8 || !isdigit((unsigned char)d[0])) return s;
    std::string o = d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2);
    if (d.size() >= 12) o += " " + d.substr(8, 2) + ":" + d.substr(10, 2);
    if (d.size() >= 14) o += ":" + d.substr(12, 2);
    if (d.size() > 14) {
        std::string z = d.substr(14);
        if (z[0] == 'Z') o += " UTC";
        else if ((z[0] == '+' || z[0] == '-') && z.size() >= 3) o += " " + z.substr(0, 3) + (z.size() >= 6 ? ":" + z.substr(4, 2) : "");
    }
    return o;
}
std::string iso_nice(const std::string& s) {
    if (s.size() >= 16 && s[10] == 'T') return s.substr(0, 10) + " " + s.substr(11, 8) + (s.back() == 'Z' ? " UTC" : s.size() > 19 ? " " + s.substr(19) : "");
    return s;
}
void paths_in(const std::string& x, std::set<std::string>& paths, std::set<std::string>& users) {
    static const std::regex WIN(R"(([A-Za-z]:(?:\\|/)(?:Users|Documents and Settings|home)(?:\\|/)([^\\/"<>|:*?\r\n]{1,40})(?:[\\/][^"<>|*?\r\n]{0,140})?))", std::regex::icase);
    static const std::regex UNC(R"((\\\\[A-Za-z0-9._\-]{2,40}\\[^"<>|*?\r\n]{1,140}))");
    static const std::regex MAC(R"((/(?:Users|home)/([A-Za-z0-9._\-]{1,40})/[^"<>|*?\r\n]{0,140}))");
    for (auto* re : {&WIN, &MAC})
        for (std::sregex_iterator it(x.begin(), x.end(), *re), end; it != end && paths.size() < 20; ++it) {
            paths.insert(str::trim((*it)[1]));
            std::string u = (*it)[2];
            if (str::lower(u) != "public" && str::lower(u) != "default" && str::lower(u) != "all users") users.insert(u);
        }
    for (std::sregex_iterator it(x.begin(), x.end(), UNC), end; it != end && paths.size() < 20; ++it) paths.insert(str::trim((*it)[1]));
}
}  // namespace

// Fills `res` with whatever a PDF or office document says about who made it. False when `data` is neither.
bool doc_fields(ResultPtr& res, const std::string& data) {
    std::set<std::string> paths, users;
    std::vector<std::pair<std::string, std::string>> rows;   // key, value (shown in order)
    auto add = [&](const std::string& k, const std::string& v) {
        std::string t = str::trim(v);
        if (t.empty()) return;
        for (auto& r : rows) if (r.first == k && r.second == t) return;
        rows.push_back({k, t});
    };
    std::string kind;
    if (str::starts(data, "%PDF")) {
        kind = "PDF " + data.substr(5, 3);
        // the file itself plus the compressed object and metadata streams
        std::string text = data;
        size_t p = 0, budget = 40'000'000;
        int nstreams = 0;
        while ((p = data.find("stream", p)) != npos && nstreams < 400) {
            size_t at = p;
            p += 6;
            if (at >= 3 && data.compare(at - 3, 3, "end") == 0) continue;
            size_t ds = data.rfind("obj", at);
            if (ds == npos || at - ds > 3000) continue;
            std::string dict = data.substr(ds, at - ds);
            if (dict.find("/FlateDecode") == npos || (dict.find("/ObjStm") == npos && dict.find("/Metadata") == npos)) continue;
            size_t s = p;
            if (s < data.size() && data[s] == '\r') s++;
            if (s < data.size() && data[s] == '\n') s++;
            size_t e = data.find("endstream", s);
            if (e == npos) break;
            int n = 0;
            char* out = stbi_zlib_decode_malloc(data.data() + s, (int)(e - s), &n);
            if (out) {
                if ((size_t)n < budget) { text.append("\n", 1); text.append(out, (size_t)n); budget -= (size_t)n; }
                free(out);
            }
            nstreams++;
            p = e + 9;
        }
        static const char* KEYS[][2] = {{"Title", "Title"}, {"Author", "Author"}, {"Subject", "Subject"}, {"Keywords", "Keywords"}, {"Creator", "Made with"},
                                        {"Producer", "PDF producer"}, {"CreationDate", "Created"}, {"ModDate", "Modified"}, {"Company", "Company"}, {"SourceModified", "Source modified"}};
        for (auto& k : KEYS) {
            std::string needle = std::string("/") + k[0], last;
            size_t q2 = 0;
            while ((q2 = text.find(needle, q2)) != npos) {
                q2 += needle.size();
                if (q2 < text.size() && isalnum((unsigned char)text[q2])) continue;
                std::string v = pdf_string(text, q2);
                if (!v.empty()) last = v;
            }
            if (k[0] == std::string("CreationDate") || k[0] == std::string("ModDate") || k[0] == std::string("SourceModified")) last = last.empty() ? "" : pdf_date(last);
            add(k[1], last);
        }
        size_t xm = text.find("<x:xmpmeta");
        if (xm == npos) xm = text.find("<rdf:RDF");
        if (xm != npos) {
            size_t xe = text.find("</x:xmpmeta>", xm);
            std::string x = text.substr(xm, xe == npos ? 200'000 : xe - xm);
            add("Author", xml_val(x, "dc:creator"));
            add("Title", xml_val(x, "dc:title"));
            add("Made with", xml_val(x, "xmp:CreatorTool"));
            add("PDF producer", xml_val(x, "pdf:Producer"));
            add("Created", iso_nice(xml_val(x, "xmp:CreateDate")));
            add("Modified", iso_nice(xml_val(x, "xmp:ModifyDate")));
            add("Document ID", xml_val(x, "xmpMM:DocumentID"));
            add("Original document ID", xml_val(x, "xmpMM:OriginalDocumentID"));
            std::set<std::string> agents;
            static const std::regex AG(R"(stEvt:softwareAgent(?:="|>)([^"<]+))");
            for (std::sregex_iterator it(x.begin(), x.end(), AG), end; it != end; ++it) agents.insert(str::trim((*it)[1]));
            if (!agents.empty()) add("Edited with", str::join(std::vector<std::string>(agents.begin(), agents.end()), " \xc2\xb7 "));
        }
        int pages = 0;
        for (size_t q3 = 0; (q3 = text.find("/Type", q3)) != npos; q3 += 5) {
            size_t v = q3 + 5;
            while (v < text.size() && text[v] == ' ') v++;
            if (text.compare(v, 5, "/Page") == 0 && (v + 5 >= text.size() || !isalpha((unsigned char)text[v + 5]))) pages++;
        }
        if (pages) add("Pages", std::to_string(pages));
        if (data.find("/Encrypt") != npos) add("Encrypted", "yes (some metadata may be unreadable)");
        if (text.find("/JavaScript") != npos || text.find("/JS ") != npos) add("JavaScript", "yes: the PDF carries scripts");
        if (text.find("/EmbeddedFile") != npos) add("Attachments", "yes: files are embedded");
        if (text.find("/URI") != npos) {
            static const std::regex URI(R"(/URI\s*\(([^)]{4,300})\))");
            std::set<std::string> u;
            for (std::sregex_iterator it(text.begin(), text.end(), URI), end; it != end && u.size() < 15; ++it) u.insert((*it)[1]);
            for (auto& x : u) add("Link in document", x);
        }
        paths_in(text, paths, users);
    } else if (str::starts(data, std::string("PK\x03\x04", 4))) {
        auto entries = zip_list(data);
        auto find = [&](const std::string& n) -> const ZipEntry* { for (auto& e : entries) if (e.name == n) return &e; return nullptr; };
        bool ooxml = find("[Content_Types].xml") != nullptr, odf = find("meta.xml") != nullptr;
        if (!ooxml && !odf) return false;
        if (ooxml) {
            kind = find("word/document.xml") ? "Word document" : find("xl/workbook.xml") ? "Excel workbook" : find("ppt/presentation.xml") ? "PowerPoint deck" : "Office Open XML";
            if (auto* e = find("docProps/core.xml")) {
                std::string x = zip_read(data, *e);
                add("Title", xml_val(x, "dc:title"));
                add("Subject", xml_val(x, "dc:subject"));
                add("Author", xml_val(x, "dc:creator"));
                add("Last modified by", xml_val(x, "cp:lastModifiedBy"));
                add("Created", iso_nice(xml_val(x, "dcterms:created")));
                add("Modified", iso_nice(xml_val(x, "dcterms:modified")));
                add("Last printed", iso_nice(xml_val(x, "cp:lastPrinted")));
                add("Revision", xml_val(x, "cp:revision"));
                add("Keywords", xml_val(x, "cp:keywords"));
                add("Description", xml_val(x, "dc:description"));
                add("Category", xml_val(x, "cp:category"));
            }
            if (auto* e = find("docProps/app.xml")) {
                std::string x = zip_read(data, *e);
                std::string app = xml_val(x, "Application"), ver = xml_val(x, "AppVersion");
                add("Made with", app + (ver.empty() ? "" : " " + ver));
                add("Company", xml_val(x, "Company"));
                add("Manager", xml_val(x, "Manager"));
                add("Template", xml_val(x, "Template"));
                std::string tt = xml_val(x, "TotalTime");
                if (!tt.empty() && tt != "0") add("Editing time", tt + " minutes");
                add("Pages", xml_val(x, "Pages"));
                add("Words", xml_val(x, "Words"));
                add("Slides", xml_val(x, "Slides"));
            }
            if (auto* e = find("docProps/custom.xml")) {
                std::string x = zip_read(data, *e);
                static const std::regex CP(R"re(<property[^>]*name="([^"]+)"[^>]*>\s*<vt:[a-z0-9]+>([^<]*)<)re");
                int n = 0;
                for (std::sregex_iterator it(x.begin(), x.end(), CP), end; it != end && n < 12; ++it, n++) add("Custom: " + std::string((*it)[1]), str::html_unesc((*it)[2]));
            }
        } else {
            std::string mt = find("mimetype") ? zip_read(data, *find("mimetype")) : "";
            kind = mt.find("text") != npos ? "OpenDocument text" : mt.find("spreadsheet") != npos ? "OpenDocument spreadsheet" : mt.find("presentation") != npos ? "OpenDocument presentation" : "OpenDocument";
            std::string x = zip_read(data, *find("meta.xml"));
            add("Title", xml_val(x, "dc:title"));
            add("Author", xml_val(x, "meta:initial-creator"));
            add("Last modified by", xml_val(x, "dc:creator"));
            add("Created", iso_nice(xml_val(x, "meta:creation-date")));
            add("Modified", iso_nice(xml_val(x, "dc:date")));
            add("Made with", xml_val(x, "meta:generator"));
            add("Printed by", xml_val(x, "meta:printed-by"));
            add("Last printed", iso_nice(xml_val(x, "meta:print-date")));
            add("Revision", xml_val(x, "meta:editing-cycles"));
            add("Editing time", xml_val(x, "meta:editing-duration"));
        }
        // everyone who commented or tracked changes, and local paths anywhere in the package
        std::set<std::string> authors;
        static const std::regex WA(R"re((?:w:author|w15:author|dc:creator|author)="([^"]{1,80})")re"), AE(R"(<author>([^<]{1,80})</author>)"), CA(R"(<p:cmAuthor[^>]*name="([^"]{1,80})\")");
        std::set<std::string> ext;
        size_t budget = 60'000'000;
        int media = 0;
        for (auto& e : entries) {
            std::string ln = str::lower(e.name);
            if (ln.find("/media/") != npos) media++;
            bool xmlish = str::ends(ln, ".xml") || str::ends(ln, ".rels");
            if (!xmlish || e.usize > budget) continue;
            std::string x = zip_read(data, e);
            budget -= std::min(budget, x.size());
            for (auto* re : {&WA, &AE, &CA})
                for (std::sregex_iterator it(x.begin(), x.end(), *re), end; it != end && authors.size() < 30; ++it) authors.insert(str::html_unesc((*it)[1]));
            paths_in(x, paths, users);
            if (str::ends(ln, ".rels")) {
                static const std::regex EXT(R"re(Target="([^"]+)"\s+TargetMode="External")re");
                for (std::sregex_iterator it(x.begin(), x.end(), EXT), end; it != end && ext.size() < 20; ++it) ext.insert(str::html_unesc((*it)[1]));
            }
        }
        for (auto& r : rows) if (r.first == "Author" || r.first == "Last modified by") authors.erase(r.second);
        for (auto& a : authors) add("Edited by", a);
        if (media) add("Embedded media", std::to_string(media) + (media == 1 ? " file" : " files") + " (pictures can carry their own EXIF)");
        for (auto& x : ext) add(str::starts(str::lower(x), "file:") ? "Linked file" : "Link in document", x);
    } else
        return false;
    for (auto& u : users) add("Windows user", u);
    for (auto& pth : paths) add("Local path", pth);
    res->section("Document metadata");
    res->kv("Document type", kind, ACCENT);
    if (rows.empty()) res->note("No author or software metadata left in this file (it was cleaned, or never had any).");
    for (auto& r : rows) {
        const std::string& k = r.first;
        bool who = k == "Author" || k == "Last modified by" || k == "Windows user" || k == "Edited by" || k == "Printed by" || k == "Manager";
        bool warm = k == "Company" || k == "Local path" || k == "Linked file" || k == "Made with" || k == "Created" || k == "Modified";
        RGB col = who ? OK : k == "JavaScript" || k == "Attachments" ? WARN : warm ? ACCENT : TEXT;
        std::string url = (k == "Link in document" && str::starts(str::lower(r.second), "http")) ? r.second : "";
        res->kv(k, one_line(r.second, 160), col, url, who || k == "Local path");
    }
    return true;
}

ResultPtr docmeta(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    auto res = std::make_shared<Result>("docmeta", t);
    banner("Document metadata", fsx::basename(t), "PDF \xc2\xb7 Word \xc2\xb7 Excel \xc2\xb7 PowerPoint \xc2\xb7 OpenDocument");
    if (t.empty()) {
        res->note("Drag a PDF or Office file onto this window, or give its path or URL.", BAD);
        return res;
    }
    std::string data;
    if (str::starts(str::lower(t), "http://") || str::starts(str::lower(t), "https://")) {
        http::Resp r;
        {
            Spinner sp("downloading the document");
            r = http::get(t, 40, 60'000'000);
        }
        if (!r.ok()) { res->note("Download failed (" + (r.status ? std::to_string(r.status) : r.error) + ").", BAD); return res; }
        data = r.body;
    } else if (fsx::is_file(t))
        data = fsx::read(t, 120'000'000);
    else {
        res->note("Not a file or URL: " + t, BAD);
        return res;
    }
    res->section("File");
    res->kv("Name", fsx::basename(t));
    res->kv("Size", str::fmt_int((long long)data.size()) + " bytes");
    std::string sha = hashing::sha256(data);
    res->kv("SHA256", sha, TEXT, "https://www.virustotal.com/gui/file/" + sha);
    bool doc = doc_fields(res, data);
    if (!doc) {
        auto ex = exif(data);
        if (!ex.empty()) {
            res->section("EXIF metadata");
            for (auto& kv : ex) res->kv(kv.first, kv.second, kv.first == "GPS" ? OK : TEXT, kv.first == "GPS" ? "https://www.google.com/maps?q=" + str::replace_all(kv.second, " ", "") : "", kv.first == "GPS");
            res->note("This is a picture: the Image module (F) also runs reverse image search.", ACCENT);
        } else
            res->note("Not a PDF, Office or OpenDocument file, and no EXIF either.", WARN);
    }
    std::vector<std::pair<std::string, std::string>> pv = {{"VirusTotal (hash)", "https://www.virustotal.com/gui/file/" + sha}, {"\xe2\x86\x92 Threat intel (hash)", "omnisight://threat/" + sha}};
    for (auto& f : res->findings)
        if (f.key == "Author" || f.key == "Last modified by") { pv.push_back({"\xe2\x86\x92 Search " + f.value, "omnisight://web/\"" + f.value + "\""}); break; }
    res->pivots(pv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 6. THREAT INTEL
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr threat(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    std::string lt = str::lower(t);
    std::string type;   // ip domain url hash
    bool hex = !t.empty();
    for (char c : t) if (!isxdigit((unsigned char)c)) hex = false;
    if (is_ip(t)) type = "ip";
    else if (hex && (t.size() == 32 || t.size() == 40 || t.size() == 64)) type = "hash";
    else if (str::starts(lt, "http://") || str::starts(lt, "https://")) type = "url";
    else if (is_domain(lt)) type = "domain";
    auto res = std::make_shared<Result>("threat", t);
    banner("Threat intelligence", t, "AlienVault OTX \xc2\xb7 urlscan.io \xc2\xb7 AbuseIPDB \xc2\xb7 VirusTotal");
    if (type.empty()) {
        res->note("Give an IP address, a domain, a URL or a file hash (MD5, SHA1, SHA256).", BAD);
        return res;
    }
    std::string host = type == "url" ? str::lower(str::host_of(t)) : type == "domain" ? lt : "";
    std::string otx_type = type == "ip" ? (is_ipv4(t) ? "IPv4" : "IPv6") : type == "hash" ? "file" : type == "url" ? "url" : (registrable(lt) == lt ? "domain" : "hostname");
    std::string otx_val = type == "url" ? q(t) : t;
    json gen, pdns, us, ab, vt;
    {
        Spinner sp("OTX pulses \xc2\xb7 passive DNS \xc2\xb7 urlscan" + std::string(CONF.abuseipdb_key.empty() ? "" : " \xc2\xb7 AbuseIPDB") + (CONF.virustotal_key.empty() ? "" : " \xc2\xb7 VirusTotal"));
        auto f1 = std::async(std::launch::async, [&] { return http::get("https://otx.alienvault.com/api/v1/indicators/" + otx_type + "/" + otx_val + "/general", 25, 3'000'000).js(); });
        auto f2 = std::async(std::launch::async, [&] {
            if (type != "ip" && type != "domain") return json();
            return http::get("https://otx.alienvault.com/api/v1/indicators/" + otx_type + "/" + t + "/passive_dns", 25, 3'000'000).js();
        });
        auto f3 = std::async(std::launch::async, [&] {
            std::string qq = type == "ip" ? "ip:" + t : type == "hash" ? "hash:" + t : "domain:" + host;
            return http::get_json("https://urlscan.io/api/v1/search/?size=12&q=" + q(qq), 20);
        });
        auto f4 = std::async(std::launch::async, [&] {
            if (type != "ip" || CONF.abuseipdb_key.empty()) return json();
            return http::get_json("https://api.abuseipdb.com/api/v2/check?maxAgeInDays=90&ipAddress=" + q(t), 20, {{"Key", CONF.abuseipdb_key}, {"Accept", "application/json"}});
        });
        auto f5 = std::async(std::launch::async, [&] {
            if (CONF.virustotal_key.empty()) return json();
            std::string path;
            if (type == "ip") path = "ip_addresses/" + t;
            else if (type == "hash") path = "files/" + t;
            else if (type == "domain") path = "domains/" + lt;
            else {
                std::string b = hashing::b64_encode(t);
                for (auto& c : b) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
                while (!b.empty() && b.back() == '=') b.pop_back();
                path = "urls/" + b;
            }
            return http::get_json("https://www.virustotal.com/api/v3/" + path, 25, {{"x-apikey", CONF.virustotal_key}});
        });
        gen = f1.get(); pdns = f2.get(); us = f3.get(); ab = f4.get(); vt = f5.get();
    }
    std::vector<std::pair<std::string, RGB>> verdict;
    // VirusTotal
    if (!CONF.virustotal_key.empty()) {
        res->section("VirusTotal");
        auto& a = jo(jo(vt, "data"), "attributes");
        if (a.is_object()) {
            auto& st = jo(a, "last_analysis_stats");
            long long mal = ji(st, "malicious"), sus = ji(st, "suspicious"), harm = ji(st, "harmless"), und = ji(st, "undetected");
            long long tot = mal + sus + harm + und;
            res->kv("Detections", std::to_string(mal) + " malicious \xc2\xb7 " + std::to_string(sus) + " suspicious of " + std::to_string(tot) + " engines", mal ? BAD : sus ? WARN : OK, "", mal > 0);
            if (mal) verdict.push_back({std::to_string(mal) + " VirusTotal engines call it malicious", BAD});
            res->kv("Reputation", js(a, "reputation"));
            if (a.contains("last_analysis_date") && a["last_analysis_date"].is_number()) res->kv("Last scanned", tfmt((time_t)a["last_analysis_date"].get<long long>()));
            if (a.contains("categories") && a["categories"].is_object()) {
                std::set<std::string> c;
                for (auto& [k, v] : a["categories"].items()) if (v.is_string()) c.insert(v.get<std::string>());
                res->kv("Categories", str::join(std::vector<std::string>(c.begin(), c.end()), ", "));
            }
            res->kv("File type", js(a, "type_description"));
            res->kv("Names", a.contains("names") && a["names"].is_array() && !a["names"].empty() ? a["names"][0].get<std::string>() : "");
            res->kv("Popular label", js(jo(a, "popular_threat_classification"), "suggested_threat_label"), BAD);
            res->kv("Owner (AS)", js(a, "as_owner"));
        } else
            res->note(vt.contains("error") ? "VirusTotal: " + js(jo(vt, "error"), "message") : "VirusTotal has no record of this.", vt.contains("error") ? WARN : DIM);
    }
    // AbuseIPDB
    if (type == "ip" && !CONF.abuseipdb_key.empty()) {
        res->section("AbuseIPDB");
        auto& d = jo(ab, "data");
        if (d.is_object()) {
            long long sc = ji(d, "abuseConfidenceScore"), rep = ji(d, "totalReports");
            res->kv("Abuse confidence", std::to_string(sc) + "%", sc >= 50 ? BAD : sc >= 10 ? WARN : OK, "https://www.abuseipdb.com/check/" + t, sc >= 50);
            if (sc >= 25) verdict.push_back({"AbuseIPDB confidence " + std::to_string(sc) + "% from " + std::to_string(rep) + " reports", sc >= 50 ? BAD : WARN});
            res->kv("Reports (90 days)", std::to_string(rep) + " from " + js(d, "numDistinctUsers") + " users");
            res->kv("Last reported", js(d, "lastReportedAt").substr(0, 10));
            res->kv("Usage", js(d, "usageType"));
            res->kv("ISP", js(d, "isp"));
            res->kv("Domain", js(d, "domain"));
            if (d.value("isTor", false)) { res->kv("Tor exit node", "yes", WARN, "", true); verdict.push_back({"Tor exit node", WARN}); }
        } else
            res->note("AbuseIPDB did not answer (check the key in Tool status, I).", WARN);
    }
    // OTX
    res->section("AlienVault OTX");
    auto& pi = jo(gen, "pulse_info");
    long long pc = ji(pi, "count");
    if (gen.is_object() && !gen.contains("detail")) {
        res->kv("Threat pulses", pc ? std::to_string(pc) + " community reports mention this" : "none", pc ? WARN : OK, "https://otx.alienvault.com/indicator/" + otx_type + "/" + otx_val, pc > 0);
        if (pc) verdict.push_back({"in " + std::to_string(pc) + " OTX threat pulses", WARN});
        std::set<std::string> fam, tags, adv;
        int n = 0;
        if (pi.contains("pulses") && pi["pulses"].is_array())
            for (auto& p : pi["pulses"]) {
                if (n++ < 6) res->kv("Pulse", one_line(js(p, "name"), 110) + "  \xc2\xb7 " + js(p, "created").substr(0, 10), TEXT, "https://otx.alienvault.com/pulse/" + js(p, "id"));
                if (p.contains("malware_families"))
                    for (auto& m : p["malware_families"]) {
                        if (m.is_object()) fam.insert(js(m, "display_name"));
                        else if (m.is_string()) fam.insert(m.get<std::string>());
                    }
                if (p.contains("tags")) for (auto& tg : p["tags"]) if (tg.is_string() && tags.size() < 15) tags.insert(str::lower(tg.get<std::string>()));
                if (!js(p, "adversary").empty()) adv.insert(js(p, "adversary"));
            }
        fam.erase("");
        if (!fam.empty()) { res->kv("Malware families", str::join(std::vector<std::string>(fam.begin(), fam.end()), ", "), BAD, "", true); verdict.push_back({"linked to " + *fam.begin(), BAD}); }
        if (!adv.empty()) res->kv("Adversary", str::join(std::vector<std::string>(adv.begin(), adv.end()), ", "), BAD, "", true);
        if (!tags.empty()) res->kv("Tags", str::join(std::vector<std::string>(tags.begin(), tags.end()), ", "));
        if (type == "ip") {
            res->kv("Country", js(gen, "country_name"));
            res->kv("ASN", js(gen, "asn"));
        }
        if (pdns.contains("passive_dns") && pdns["passive_dns"].is_array() && !pdns["passive_dns"].empty()) {
            res->section("Passive DNS (" + str::fmt_int(ji(pdns, "count", (long long)pdns["passive_dns"].size())) + " records)");
            std::set<std::string> seen;
            int k = 0;
            for (auto& r : pdns["passive_dns"]) {
                std::string other = type == "ip" ? js(r, "hostname") : js(r, "address");
                if (other.empty() || !seen.insert(other).second) continue;
                if (k++ >= 18) break;
                std::string span = js(r, "first").substr(0, 10) + " \xe2\x86\x92 " + js(r, "last").substr(0, 10);
                res->kv(type == "ip" ? "Hostname" : (js(r, "record_type") == "AAAA" ? "IPv6" : js(r, "record_type") == "A" ? "IP" : js(r, "record_type")), other + "  \xc2\xb7 " + span);
            }
        }
    } else
        res->note("OTX has nothing on this.", DIM);
    // urlscan
    if (us.contains("results") && us["results"].is_array()) {
        res->section("urlscan.io (" + str::fmt_int(ji(us, "total", (long long)us["results"].size())) + " scans)");
        if (us["results"].empty()) res->kv("Scans", "none public");
        int k = 0;
        for (auto& r : us["results"]) {
            if (k++ >= 10) break;
            auto& pg = jo(r, "page");
            auto& tk = jo(r, "task");
            std::string line = one_line(js(pg, "url").empty() ? js(tk, "url") : js(pg, "url"), 80) + "  \xc2\xb7 " + js(tk, "time").substr(0, 10) +
                               (js(pg, "ip").empty() ? "" : " \xc2\xb7 " + js(pg, "ip")) + (js(pg, "country").empty() ? "" : " " + js(pg, "country"));
            res->kv("Scan", line, TEXT, "https://urlscan.io/result/" + js(r, "_id") + "/");
        }
    }
    res->section("Verdict");
    if (verdict.empty()) res->kv("Summary", "No threat signals" + std::string(CONF.virustotal_key.empty() && CONF.abuseipdb_key.empty() ? " in the free sources (add VirusTotal/AbuseIPDB keys in Tool status (I) for more)" : ""), OK);
    for (auto& v : verdict) res->kv("Signal", v.first, v.second, "", same(v.second, BAD));
    std::string e = q(t);
    std::vector<std::pair<std::string, std::string>> pv;
    if (type == "ip") pv = {{"AbuseIPDB", "https://www.abuseipdb.com/check/" + t}, {"GreyNoise", "https://viz.greynoise.io/ip/" + t}, {"VirusTotal", "https://www.virustotal.com/gui/ip-address/" + t},
                            {"Shodan", "https://www.shodan.io/host/" + t}, {"\xe2\x86\x92 IP intelligence", "omnisight://ip/" + t}};
    else if (type == "hash") pv = {{"VirusTotal", "https://www.virustotal.com/gui/file/" + t}, {"MalwareBazaar", "https://bazaar.abuse.ch/browse.php?search=sha256%3A" + t},
                                   {"Hybrid Analysis", "https://www.hybrid-analysis.com/search?query=" + t}};
    else pv = {{"VirusTotal", "https://www.virustotal.com/gui/domain/" + host}, {"urlscan.io", "https://urlscan.io/search/#domain:" + host}, {"URLhaus", "https://urlhaus.abuse.ch/browse.php?search=" + q(host)},
               {"Google Safe Browsing", "https://transparencyreport.google.com/safe-browsing/search?url=" + e}, {"\xe2\x86\x92 Domain", "omnisight://domain/" + host}, {"\xe2\x86\x92 Wayback history", "omnisight://wayback/" + host}};
    res->pivots(pv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 7. ACTIVITY PROFILE
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr activity(const std::string& in, const Opt&) {
    std::string u = unquote(in);
    if (!u.empty() && u[0] == '@') u = u.substr(1);
    if (str::starts(str::lower(u), "u/")) u = u.substr(2);
    auto res = std::make_shared<Result>("activity", u);
    banner("Activity profile", u, "Reddit \xc2\xb7 GitHub \xc2\xb7 Bluesky \xc2\xb7 when this person is online");
    if (u.empty() || u.find(' ') != npos) {
        res->note("Give a username (Reddit, GitHub or Bluesky handle).", BAD);
        return res;
    }
    struct Ev { time_t t; std::string src, where, text, url; };
    std::vector<Ev> ev;
    json rc, rp, gh, bp, bf;
    std::string bactor = u.find('.') != npos ? u : u + ".bsky.social";
    {
        Spinner sp("Reddit archive \xc2\xb7 GitHub events \xc2\xb7 Bluesky feed");
        auto f1 = std::async(std::launch::async, [&] {
            json j = http::get_json("https://arctic-shift.photon-reddit.com/api/comments/search?limit=100&author=" + q(u), 30);
            if (!j.contains("data") || !j["data"].is_array()) j = http::get_json("https://api.pullpush.io/reddit/search/comment/?size=100&author=" + q(u), 30);
            return j;
        });
        auto f2 = std::async(std::launch::async, [&] {
            json j = http::get_json("https://arctic-shift.photon-reddit.com/api/posts/search?limit=100&author=" + q(u), 30);
            if (!j.contains("data") || !j["data"].is_array()) j = http::get_json("https://api.pullpush.io/reddit/search/submission/?size=100&author=" + q(u), 30);
            return j;
        });
        auto f3 = std::async(std::launch::async, [&] { return http::get_json("https://api.github.com/users/" + q(u) + "/events/public?per_page=100", 20, {{"Accept", "application/vnd.github+json"}}); });
        auto f4 = std::async(std::launch::async, [&] { return http::get_json("https://public.api.bsky.app/xrpc/app.bsky.actor.getProfile?actor=" + q(bactor), 15); });
        auto f5 = std::async(std::launch::async, [&] { return http::get_json("https://public.api.bsky.app/xrpc/app.bsky.feed.getAuthorFeed?limit=100&filter=posts_with_replies&actor=" + q(bactor), 20); });
        rc = f1.get(); rp = f2.get(); gh = f3.get(); bp = f4.get(); bf = f5.get();
    }
    std::map<std::string, int> subs, repos, gtypes;
    int nrc = 0, nrp = 0, ngh = 0, nbs = 0;
    auto rt = [](const json& x) -> time_t { return x.contains("created_utc") ? (time_t)ji(x, "created_utc") : 0; };
    if (rc.contains("data") && rc["data"].is_array())
        for (auto& c : rc["data"]) {
            if (js(c, "author") != "" && str::lower(js(c, "author")) != str::lower(u)) continue;
            time_t t = rt(c);
            if (!t) continue;
            nrc++;
            std::string sr = js(c, "subreddit");
            subs[sr]++;
            std::string pl = js(c, "permalink");
            if (pl.empty() && !js(c, "link_id").empty()) pl = "/r/" + sr + "/comments/" + js(c, "link_id").substr(3) + "/_/" + js(c, "id") + "/";
            ev.push_back({t, "Reddit", "r/" + sr, js(c, "body"), pl.empty() ? "" : "https://www.reddit.com" + pl});
        }
    if (rp.contains("data") && rp["data"].is_array())
        for (auto& p : rp["data"]) {
            if (js(p, "author") != "" && str::lower(js(p, "author")) != str::lower(u)) continue;
            time_t t = rt(p);
            if (!t) continue;
            nrp++;
            std::string sr = js(p, "subreddit");
            subs[sr]++;
            ev.push_back({t, "Reddit post", "r/" + sr, js(p, "title"), js(p, "permalink").empty() ? "" : "https://www.reddit.com" + js(p, "permalink")});
        }
    if (gh.is_array())
        for (auto& e : gh) {
            time_t t = parse_iso(js(e, "created_at"));
            if (!t) continue;
            ngh++;
            std::string repo = js(jo(e, "repo"), "name"), ty = js(e, "type");
            repos[repo]++;
            if (str::ends(ty, "Event")) ty = ty.substr(0, ty.size() - 5);
            gtypes[ty]++;
            ev.push_back({t, "GitHub", repo, ty, "https://github.com/" + repo});
        }
    if (bf.contains("feed") && bf["feed"].is_array())
        for (auto& f : bf["feed"]) {
            if (f.contains("reason")) continue;   // reposts
            auto& p = jo(f, "post");
            time_t t = parse_iso(js(jo(p, "record"), "createdAt"));
            if (!t) continue;
            nbs++;
            std::string uri = js(p, "uri");
            std::string rk = uri.substr(uri.rfind('/') + 1);
            ev.push_back({t, "Bluesky", "", js(jo(p, "record"), "text"), "https://bsky.app/profile/" + bactor + "/post/" + rk});
        }
    std::sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.t > b.t; });
    res->section("Sources");
    res->kv("Reddit", nrc + nrp ? std::to_string(nrc) + " comments \xc2\xb7 " + std::to_string(nrp) + " posts (newest 100 of each)" : "nothing archived", nrc + nrp ? OK : DIM,
            nrc + nrp ? "https://www.reddit.com/user/" + u : "", nrc + nrp > 0);
    res->kv("GitHub", ngh ? std::to_string(ngh) + " public events (last 90 days)" : "no public activity", ngh ? OK : DIM, ngh ? "https://github.com/" + u : "", ngh > 0);
    if (bp.is_object() && bp.contains("handle")) {
        res->kv("Bluesky", js(bp, "displayName") + " @" + js(bp, "handle") + " \xc2\xb7 " + str::fmt_int(ji(bp, "followersCount")) + " followers \xc2\xb7 " + str::fmt_int(ji(bp, "postsCount")) + " posts", OK,
                "https://bsky.app/profile/" + js(bp, "handle"), true);
        res->kv("Bluesky since", js(bp, "createdAt").substr(0, 10));
        if (!js(bp, "description").empty()) res->kv("Bluesky bio", one_line(js(bp, "description"), 140));
    } else
        res->kv("Bluesky", "no account " + bactor, DIM);
    if (ev.empty()) {
        res->note("No public activity found under this name.", WARN);
        res->pivots({{"\xe2\x86\x92 Username search", "omnisight://username/" + u}});
        return res;
    }
    res->kv("Span", tfmt(ev.back().t) + " \xe2\x86\x92 " + tfmt(ev.front().t) + "  (" + std::to_string(ev.size()) + " items)");
    if ((nrc + nrp > 0) + (ngh > 0) + (nbs > 0) >= 2)
        res->note("The same username on different sites can be different people: check the profiles before trusting the combined timeline.", WARN);
    // when are they online
    std::vector<int> hrs(24), wd(7);
    for (auto& e : ev) {
        struct tm g;
        gmtime_s(&g, &e.t);
        hrs[g.tm_hour]++;
        wd[g.tm_wday]++;
    }
    res->section("When (UTC)");
    res->kv("By hour", spark(hrs) + "   00\xe2\x80\xa6" "23 UTC", ACCENT);
    int peak = (int)(std::max_element(hrs.begin(), hrs.end()) - hrs.begin());
    res->kv("Busiest hour", std::to_string(peak) + ":00\xe2\x80\x93" + std::to_string(peak) + ":59 UTC");
    if (ev.size() >= 30) {
        int best = 0, bsum = 1 << 30;
        for (int s = 0; s < 24; s++) {
            int sum = 0;
            for (int k = 0; k < 6; k++) sum += hrs[(s + k) % 24];
            if (sum < bsum) { bsum = sum; best = s; }
        }
        int off = 1 - best;   // assume they sleep roughly 01:00–07:00 local time
        while (off > 12) off -= 24;
        while (off < -11) off += 24;
        char z[16];
        snprintf(z, sizeof z, "UTC%+d", off);
        res->kv("Quietest 6 hours", std::to_string(best) + ":00\xe2\x80\x93" + std::to_string((best + 6) % 24) + ":00 UTC (" + std::to_string(bsum) + " items)");
        res->kv("Likely time zone", std::string(z) + "  (\xc2\xb1" "2 h, assuming they sleep at night)", OK, "", true);
        std::string hint = off == 0 ? "UK, Portugal, Iceland, West Africa" : off == 1 ? "Central Europe (winter), West/Central Africa" : off == 2 ? "Central Europe (summer), Eastern Europe, South Africa"
                         : off == 3 ? "Eastern Europe (summer), Turkey, Moscow, Gulf" : off == 4 ? "Gulf, Caucasus" : off == 5 ? "Pakistan, Central Asia" : off == 6 ? "Bangladesh, Kazakhstan"
                         : off == 7 ? "Thailand, Vietnam, Western Indonesia" : off == 8 ? "China, Singapore, Philippines, Western Australia" : off == 9 ? "Japan, Korea" : off == 10 ? "Eastern Australia"
                         : off == 11 || off == 12 ? "New Zealand, Pacific" : off == -3 ? "Brazil, Argentina" : off == -4 ? "US East (summer), Atlantic Canada, Chile" : off == -5 ? "US East (winter), Colombia, Peru"
                         : off == -6 ? "US Central (winter), Mexico" : off == -7 ? "US Mountain, US Pacific (summer)" : off == -8 ? "US Pacific (winter)" : off == -10 ? "Hawaii" : "";
        res->kv("That fits", hint);
    } else
        res->note("Too little activity to guess a time zone (needs 30+ items).");
    static const char* DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    std::vector<int> wv;
    std::string wl;
    for (int i = 1; i <= 7; i++) { wv.push_back(wd[i % 7]); wl += std::string(i > 1 ? " \xc2\xb7 " : "") + DAYS[i % 7] + " " + std::to_string(wd[i % 7]); }
    res->kv("By weekday", spark(wv) + "   " + wl);
    int we = wd[0] + wd[6], wk = (int)ev.size() - we;
    res->kv("Weekend share", std::to_string(we * 100 / (int)ev.size()) + "% (a 9-to-5 worker is usually under 20%)", we * 100 / (int)ev.size() < 15 ? ACCENT : TEXT);
    (void)wk;
    if (!subs.empty()) {
        res->section("Top subreddits");
        std::vector<std::pair<int, std::string>> sv;
        for (auto& s : subs) sv.push_back({s.second, s.first});
        std::sort(sv.rbegin(), sv.rend());
        for (size_t i = 0; i < sv.size() && i < 12; i++) res->kv("r/" + sv[i].second, bar(sv[i].first, sv[0].first, 20) + " " + std::to_string(sv[i].first), i < 3 ? ACCENT : TEXT, "https://www.reddit.com/r/" + sv[i].second);
    }
    if (!repos.empty()) {
        res->section("GitHub repositories");
        std::vector<std::pair<int, std::string>> rv;
        for (auto& s : repos) rv.push_back({s.second, s.first});
        std::sort(rv.rbegin(), rv.rend());
        for (size_t i = 0; i < rv.size() && i < 8; i++) res->kv("Repo", rv[i].second + "  \xc2\xb7 " + std::to_string(rv[i].first) + " events", TEXT, "https://github.com/" + rv[i].second);
        std::vector<std::string> ts;
        for (auto& g : gtypes) ts.push_back(g.first + " " + std::to_string(g.second));
        res->kv("Event types", str::join(ts, " \xc2\xb7 "));
    }
    res->section("Latest activity");
    for (size_t i = 0; i < ev.size() && i < 12; i++) {
        auto& e = ev[i];
        res->kv(e.src, tfmt(e.t, "%Y-%m-%d %H:%M") + "  " + (e.where.empty() ? "" : e.where + ": ") + one_line(e.text, 90), TEXT, e.url);
    }
    res->pivots({{"Reddit profile", "https://www.reddit.com/user/" + u},
                 {"Arctic Shift (full archive)", "https://arctic-shift.photon-reddit.com/search?fun=comments_search&author=" + q(u)},
                 {"GitHub", "https://github.com/" + u},
                 {"Bluesky", "https://bsky.app/profile/" + bactor},
                 {"\xe2\x86\x92 Username search", "omnisight://username/" + u}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 8. AIRCRAFT  ·  9. SHIPS
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr aircraft(const std::string& in, const Opt&) {
    std::string t = str::upper(str::trim(unquote(in)));
    t = str::replace_all(t, " ", "");
    auto res = std::make_shared<Result>("aircraft", t);
    banner("Aircraft lookup", t, "registration \xc2\xb7 Mode S hex \xc2\xb7 callsign \xe2\x86\x92 owner, route, live position");
    if (t.size() < 3 || t.size() > 10) {
        res->note("Give a registration (SE-RSE, N12345), a Mode S hex code (4A9C42) or a callsign (SAS1427).", BAD);
        return res;
    }
    json A, R;
    {
        Spinner sp("adsbdb aircraft \xc2\xb7 flight routes");
        auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://api.adsbdb.com/v0/aircraft/" + q(t), 15); });
        auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://api.adsbdb.com/v0/callsign/" + q(t), 15); });
        A = f1.get(); R = f2.get();
    }
    auto& ac = jo(jo(A, "response"), "aircraft");
    auto& fr = jo(jo(R, "response"), "flightroute");
    std::string hex, reg;
    if (ac.is_object()) {
        hex = str::lower(js(ac, "mode_s"));
        reg = js(ac, "registration");
        res->section("Aircraft");
        res->kv("Registration", reg, ACCENT, "", true);
        res->kv("Type", js(ac, "manufacturer") + " " + js(ac, "type") + (js(ac, "icao_type").empty() ? "" : "  (" + js(ac, "icao_type") + ")"));
        res->kv("Mode S hex", str::upper(hex));
        res->kv("Registered owner", js(ac, "registered_owner"), OK, "", true);
        res->kv("Owner country", js(ac, "registered_owner_country_name"));
        res->kv("Operator code", js(ac, "registered_owner_operator_flag_code"));
        res->kv("Photo", js(ac, "url_photo"), TEXT, js(ac, "url_photo"));
    }
    if (fr.is_object()) {
        res->section("Flight route (" + js(fr, "callsign") + ")");
        auto& al = jo(fr, "airline");
        if (al.is_object()) res->kv("Airline", js(al, "name") + (js(al, "country").empty() ? "" : " \xc2\xb7 " + js(al, "country")), OK, "", true);
        for (const char* k : {"origin", "midpoint", "destination"}) {
            auto& a = jo(fr, k);
            if (!a.is_object()) continue;
            std::string label = k == std::string("origin") ? "From" : k == std::string("destination") ? "To" : "Via";
            res->kv(label, js(a, "name") + " (" + js(a, "iata_code") + "/" + js(a, "icao_code") + ") \xc2\xb7 " + js(a, "municipality") + ", " + js(a, "country_name"));
            if (a.contains("latitude") && a["latitude"].is_number()) {
                char ll[64];
                snprintf(ll, sizeof ll, "%.4f,%.4f", a["latitude"].get<double>(), a["longitude"].get<double>());
                res->places.push_back({label + " " + js(a, "iata_code"), ll});
            }
        }
    }
    if (!ac.is_object() && !fr.is_object()) res->note("adsbdb does not know this registration, hex code or callsign.", WARN);
    // live position
    json L;
    {
        Spinner sp("live position (adsb.lol)");
        if (!hex.empty()) L = http::get_json("https://api.adsb.lol/v2/hex/" + hex, 15);
        else if (fr.is_object()) L = http::get_json("https://api.adsb.lol/v2/callsign/" + q(js(fr, "callsign_icao").empty() ? t : js(fr, "callsign_icao")), 15);
        else {
            L = http::get_json("https://api.adsb.lol/v2/reg/" + q(t), 15);
            if (!L.contains("ac") || L["ac"].empty()) L = http::get_json("https://api.adsb.lol/v2/callsign/" + q(t), 15);
            if ((!L.contains("ac") || L["ac"].empty()) && t.size() == 6 && std::all_of(t.begin(), t.end(), [](char c) { return isxdigit((unsigned char)c); }))
                L = http::get_json("https://api.adsb.lol/v2/hex/" + str::lower(t), 15);
        }
    }
    res->section("Live");
    if (L.contains("ac") && L["ac"].is_array() && !L["ac"].empty()) {
        for (auto& a : L["ac"]) {
            if (!a.contains("lat") || !a["lat"].is_number()) continue;
            if (hex.empty()) hex = js(a, "hex");
            if (reg.empty()) reg = js(a, "r");
            std::string alt = a.contains("alt_baro") && a["alt_baro"].is_number() ? str::fmt_int(ji(a, "alt_baro")) + " ft" : js(a, "alt_baro");
            res->kv("In the air", str::trim(js(a, "flight")) + " " + js(a, "r") + " " + js(a, "t") + "  \xc2\xb7 " + alt + " \xc2\xb7 " + std::to_string(ji(a, "gs")) + " kt \xc2\xb7 heading " + std::to_string(ji(a, "track")) + "\xc2\xb0", OK, "", true);
            char ll[64];
            snprintf(ll, sizeof ll, "%.4f,%.4f", a["lat"].get<double>(), a["lon"].get<double>());
            res->kv("Position", ll, ACCENT, "https://globe.adsb.lol/?icao=" + js(a, "hex"));
            res->places.push_back({"Live " + (reg.empty() ? t : reg), ll});
            std::string sq = js(a, "squawk");
            bool emerg = sq == "7500" || sq == "7600" || sq == "7700";
            res->kv("Squawk", sq + (sq == "7500" ? " HIJACK" : sq == "7600" ? " RADIO FAILURE" : sq == "7700" ? " EMERGENCY" : ""), emerg ? BAD : TEXT, "", emerg);
            break;
        }
    } else
        res->kv("Status", "not transmitting right now (on the ground or out of receiver range)", DIM);
    std::string r = reg.empty() ? t : reg;
    std::vector<std::pair<std::string, std::string>> pv = {{"Flightradar24", "https://www.flightradar24.com/data/aircraft/" + str::lower(r)},
                                                            {"ADS-B Exchange", "https://globe.adsbexchange.com/?" + (hex.empty() ? "reg=" + r : "icao=" + hex)},
                                                            {"Planespotters", "https://www.planespotters.net/search?q=" + q(r)},
                                                            {"JetPhotos", "https://www.jetphotos.com/registration/" + q(r)}};
    if (!hex.empty()) pv.push_back({"adsb.lol history", "https://globe.adsb.lol/?icao=" + hex + "&showTrace=" + str::today()});
    pv.push_back({"\xe2\x86\x92 Live map", "omnisight://livemap/"});
    res->pivots(pv);
    return res;
}

namespace {
std::string mid_country(int mid) {
    static const std::map<int, const char*> M = {
        {201, "Albania"}, {205, "Belgium"}, {209, "Cyprus"}, {210, "Cyprus"}, {211, "Germany"}, {212, "Cyprus"}, {215, "Malta"}, {218, "Germany"}, {219, "Denmark"}, {220, "Denmark"},
        {224, "Spain"}, {225, "Spain"}, {226, "France"}, {227, "France"}, {228, "France"}, {229, "Malta"}, {230, "Finland"}, {231, "Faroe Islands"}, {232, "United Kingdom"},
        {233, "United Kingdom"}, {234, "United Kingdom"}, {235, "United Kingdom"}, {236, "Gibraltar"}, {237, "Greece"}, {238, "Croatia"}, {239, "Greece"}, {240, "Greece"},
        {241, "Greece"}, {244, "Netherlands"}, {245, "Netherlands"}, {246, "Netherlands"}, {247, "Italy"}, {248, "Malta"}, {249, "Malta"}, {250, "Ireland"}, {251, "Iceland"},
        {255, "Portugal (Madeira)"}, {256, "Malta"}, {257, "Norway"}, {258, "Norway"}, {259, "Norway"}, {261, "Poland"}, {263, "Portugal"}, {265, "Sweden"}, {266, "Sweden"},
        {269, "Switzerland"}, {271, "Turkey"}, {272, "Ukraine"}, {273, "Russia"}, {275, "Latvia"}, {276, "Estonia"}, {277, "Lithuania"}, {303, "USA (Alaska)"}, {305, "Antigua and Barbuda"},
        {308, "Bahamas"}, {309, "Bahamas"}, {310, "Bermuda"}, {311, "Bahamas"}, {316, "Canada"}, {319, "Cayman Islands"}, {338, "USA"}, {341, "St Kitts and Nevis"}, {345, "Mexico"},
        {351, "Panama"}, {352, "Panama"}, {353, "Panama"}, {354, "Panama"}, {355, "Panama"}, {356, "Panama"}, {357, "Panama"}, {366, "USA"}, {367, "USA"}, {368, "USA"}, {369, "USA"},
        {370, "Panama"}, {371, "Panama"}, {372, "Panama"}, {373, "Panama"}, {374, "Panama"}, {375, "St Vincent"}, {376, "St Vincent"}, {377, "St Vincent"}, {403, "Saudi Arabia"},
        {412, "China"}, {413, "China"}, {414, "China"}, {416, "Taiwan"}, {419, "India"}, {422, "Iran"}, {431, "Japan"}, {432, "Japan"}, {440, "South Korea"}, {441, "South Korea"},
        {470, "UAE"}, {471, "UAE"}, {477, "Hong Kong"}, {503, "Australia"}, {512, "New Zealand"}, {525, "Indonesia"}, {533, "Malaysia"}, {538, "Marshall Islands"}, {548, "Philippines"},
        {563, "Singapore"}, {564, "Singapore"}, {565, "Singapore"}, {566, "Singapore"}, {572, "Tuvalu"}, {574, "Vietnam"}, {577, "Vanuatu"}, {620, "Comoros"}, {622, "Egypt"},
        {636, "Liberia"}, {637, "Liberia"}, {667, "Sierra Leone"}, {671, "Togo"}, {701, "Argentina"}, {710, "Brazil"}, {725, "Chile"}};
    auto it = M.find(mid);
    return it == M.end() ? "" : it->second;
}
std::string ship_type(int t) {
    if (t == 30) return "fishing";
    if (t == 31 || t == 32) return "towing";
    if (t == 33) return "dredging";
    if (t == 35) return "military";
    if (t == 36) return "sailing";
    if (t == 37) return "pleasure craft";
    if (t >= 40 && t <= 49) return "high-speed craft";
    if (t == 50) return "pilot";
    if (t == 51) return "search and rescue";
    if (t == 52) return "tug";
    if (t == 55) return "law enforcement";
    if (t >= 60 && t <= 69) return "passenger";
    if (t >= 70 && t <= 79) return "cargo";
    if (t >= 80 && t <= 89) return "tanker";
    return t ? "type " + std::to_string(t) : "";
}
const char* nav_status(int s) {
    static const char* N[] = {"under way (engine)", "at anchor", "not under command", "restricted manoeuvrability", "constrained by draught", "moored", "aground",
                              "fishing", "under way (sailing)", "", "", "", "", "", "AIS-SART active", "undefined"};
    return s >= 0 && s < 16 ? N[s] : "";
}
}  // namespace

ResultPtr ship(const std::string& in, const Opt&) {
    std::string t = str::upper(str::trim(unquote(in)));
    std::string digits;
    for (char c : t) if (isdigit((unsigned char)c)) digits += c;
    bool imo = str::starts(t, "IMO") || digits.size() == 7;
    auto res = std::make_shared<Result>("ship", t);
    banner("Ship lookup", t, "MMSI \xc2\xb7 IMO \xe2\x86\x92 vessel, flag, live AIS position");
    if (digits.size() != 9 && digits.size() != 7) {
        res->note("Give a 9-digit MMSI (265547250) or an IMO number (IMO 9321483).", BAD);
        return res;
    }
    if (imo) {
        res->section("Vessel");
        res->kv("IMO", digits, ACCENT, "", true);
        res->note("Free AIS feeds key ships by MMSI. Open a link below to get the MMSI, then search that.", DIM);
        res->pivots({{"VesselFinder", "https://www.vesselfinder.com/vessels/details/" + digits},
                     {"MarineTraffic", "https://www.marinetraffic.com/en/ais/details/ships/imo:" + digits},
                     {"Equasis (owner, manager)", "https://www.equasis.org/"},
                     {"Balticshipping", "https://www.balticshipping.com/vessels/imo/" + digits}});
        return res;
    }
    int mid = std::stoi(digits.substr(0, 3));
    res->section("Vessel");
    res->kv("MMSI", digits, ACCENT, "", true);
    std::string flag = mid_country(mid);
    res->kv("Flag (from MMSI)", flag.empty() ? "MID " + std::to_string(mid) : flag + "  (MID " + std::to_string(mid) + ")", OK);
    json V, P;
    {
        Spinner sp("Digitraffic AIS (Baltic & Nordic waters)");
        auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://meri.digitraffic.fi/api/ais/v1/vessels/" + digits, 15, {{"Accept-Encoding", "gzip"}, {"Digitraffic-User", "omnisight"}}); });
        auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://meri.digitraffic.fi/api/ais/v1/locations?mmsi=" + digits, 15, {{"Accept-Encoding", "gzip"}, {"Digitraffic-User", "omnisight"}}); });
        V = f1.get(); P = f2.get();
    }
    std::string name;
    if (V.is_object() && V.contains("name")) {
        name = js(V, "name");
        res->kv("Name", name, OK, "", true);
        res->kv("Call sign", js(V, "callSign"));
        res->kv("IMO", ji(V, "imo") ? js(V, "imo") : "");
        res->kv("Ship type", ship_type((int)ji(V, "shipType")));
        if (ji(V, "draught")) { char b[16]; snprintf(b, sizeof b, "%.1f m", ji(V, "draught") / 10.0); res->kv("Draught", b); }
        res->kv("Destination", js(V, "destination"), ACCENT);
        long long eta = ji(V, "eta");
        if (eta) {   // packed AIS ETA: month<<16 | day<<11 | hour<<6 | minute
            char b[32];
            snprintf(b, sizeof b, "%02lld-%02lld %02lld:%02lld UTC", (eta >> 16) & 15, (eta >> 11) & 31, (eta >> 6) & 31, eta & 63);
            res->kv("ETA", b);
        }
    }
    res->section("Live AIS");
    bool live = false;
    if (P.contains("features") && P["features"].is_array())
        for (auto& f : P["features"]) {
            auto& c = jo(jo(f, "geometry"), "coordinates");
            auto& pr = jo(f, "properties");
            if (!c.is_array() || c.size() < 2) continue;
            char ll[64];
            snprintf(ll, sizeof ll, "%.5f,%.5f", c[1].get<double>(), c[0].get<double>());
            res->kv("Position", ll, ACCENT, "https://www.google.com/maps?q=" + std::string(ll), true);
            res->places.push_back({name.empty() ? "MMSI " + digits : name, ll});
            res->kv("Status", nav_status((int)ji(pr, "navStat", 15)));
            res->kv("Speed / course", js(pr, "sog") + " kn \xc2\xb7 " + js(pr, "cog") + "\xc2\xb0");
            long long ts = ji(pr, "timestampExternal");
            if (ts) res->kv("Last report", tfmt((time_t)(ts / 1000), "%Y-%m-%d %H:%M UTC"));
            live = true;
            break;
        }
    if (!live) res->kv("Status", "not in the free Baltic/Nordic AIS feed: use the links for worldwide tracking", DIM);
    res->pivots({{"MarineTraffic", "https://www.marinetraffic.com/en/ais/details/ships/mmsi:" + digits},
                 {"VesselFinder", "https://www.vesselfinder.com/vessels/details/" + digits},
                 {"MyShipTracking", "https://www.myshiptracking.com/vessels/mmsi-" + digits},
                 {"Equasis (owner, manager)", "https://www.equasis.org/"},
                 {"\xe2\x86\x92 Live map", "omnisight://livemap/"}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 10. SWEDISH NUMBER PLATES
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr plate(const std::string& in, const Opt&) {
    std::string raw = unquote(in), p;
    for (size_t i = 0; i < raw.size(); i++) {
        unsigned char c = (unsigned char)raw[i];
        if (c == ' ' || c == '-') continue;
        if (c == 0xC3 && i + 1 < raw.size()) {   // å ä ö → Å Ä Ö
            unsigned char d = (unsigned char)raw[i + 1];
            if (d == 0xA5 || d == 0xA4 || d == 0xB6) d -= 0x20;
            p += (char)c; p += (char)d; i++;
            continue;
        }
        p += (char)toupper(c);
    }
    auto res = std::make_shared<Result>("plate", p);
    banner("Swedish number plate", p, "format check \xc2\xb7 vehicle \xc2\xb7 public registers (no owner data)");
    auto letter_ok = [](char c) { return c >= 'A' && c <= 'Z' && c != 'I' && c != 'Q' && c != 'V'; };
    bool std_old = p.size() == 6 && letter_ok(p[0]) && letter_ok(p[1]) && letter_ok(p[2]) && isdigit((unsigned char)p[3]) && isdigit((unsigned char)p[4]) && isdigit((unsigned char)p[5]);
    bool std_new = p.size() == 6 && letter_ok(p[0]) && letter_ok(p[1]) && letter_ok(p[2]) && isdigit((unsigned char)p[3]) && isdigit((unsigned char)p[4]) && letter_ok(p[5]) && p[5] != 'O';
    bool personal = false;
    {
        size_t chars = 0;
        bool okc = true;
        for (size_t i = 0; i < p.size(); i++) {
            unsigned char c = (unsigned char)p[i];
            if (c == 0xC3) { i++; chars++; continue; }
            if (!isalnum(c)) okc = false;
            chars++;
        }
        personal = okc && chars >= 2 && chars <= 7 && !std_old && !std_new;
    }
    res->section("Plate");
    if (std_old) res->kv("Format", "Standard plate (ABC 123)", OK);
    else if (std_new) res->kv("Format", "Standard plate, 2019+ series (ABC 12D)", OK);
    else if (personal) res->kv("Format", "Not a standard series: could be a personalised plate (2\xe2\x80\x93" "7 characters)", WARN);
    else {
        res->note("Not a Swedish plate. Standard plates are three letters and three digits (ABC123), or three letters, two digits and a letter (ABC12D). I, Q and V are never used.", BAD);
        return res;
    }
    if (std_old || std_new) res->kv("Letters", std::string(p.substr(0, 3)) + " (the letters say nothing about region or year in Sweden)");
    // car.info sometimes serves the model on its public plate page
    http::Resp r;
    {
        Spinner sp("public vehicle page");
        r = http::get("https://www.car.info/sv-se/license-plate/S/" + q(p), 15, 1'500'000, {{"Accept-Language", "sv-SE,sv;q=0.9,en;q=0.5"}});
    }
    res->section("Vehicle");
    bool got = false;
    if (r.ok()) {
        std::smatch m;
        static const std::regex TITLE(R"(<title>([^<]{3,200})</title>)"), OGD(R"re(<meta[^>]+(?:property|name)="(?:og:)?description"[^>]+content="([^"]{3,400})")re");
        std::string title, desc;
        if (std::regex_search(r.body, m, TITLE)) title = str::trim(str::html_unesc(m[1]));
        if (std::regex_search(r.body, m, OGD)) desc = str::trim(str::html_unesc(m[1]));
        if (!title.empty() && str::icontains(title, p) && !str::icontains(title, "hittades inte") && !str::icontains(title, "not found")) {
            std::string v = title;
            for (const char* cut : {" | car.info", " - car.info", " | Car.info"}) { size_t c = v.find(cut); if (c != npos) v = v.substr(0, c); }
            res->kv("Vehicle", v, OK, "https://www.car.info/sv-se/license-plate/S/" + p, true);
            res->kv("Details", one_line(desc, 200));
            got = true;
        }
    }
    if (!got) res->kv("Vehicle", "no public page answered (open a register below)", DIM);
    res->note("Owner names and addresses come from Transportstyrelsen, which only answers by SMS/e-service. ReconX does not look them up.", DIM);
    res->pivots({{"biluppgifter.se", "https://biluppgifter.se/fordon/" + p + "/"},
                 {"car.info", "https://www.car.info/sv-se/license-plate/S/" + p},
                 {"Transportstyrelsen (vehicle data)", "https://fu-regnr.transportstyrelsen.se/extweb/UppgifterAnnatFordon"},
                 {"Google", "https://www.google.com/search?q=%22" + p + "%22"}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 11. WiGLE Wi-Fi
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr wigle(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    static const std::regex MACRE(R"(^([0-9A-Fa-f]{2}[:\-]){5}[0-9A-Fa-f]{2}$)");
    bool mac = std::regex_match(t, MACRE);
    if (mac) t = str::upper(str::replace_all(t, "-", ":"));
    auto res = std::make_shared<Result>("wigle", t);
    banner("WiGLE Wi-Fi locator", t, "network name (SSID) or MAC (BSSID) \xe2\x86\x92 where it has been seen");
    if (t.empty()) {
        res->note("Give a Wi-Fi network name (SSID) or a router MAC address (BSSID, AA:BB:CC:DD:EE:FF).", BAD);
        return res;
    }
    std::string vendor;
    json W;
    {
        Spinner sp(std::string(mac ? "MAC vendor \xc2\xb7 " : "") + (CONF.wigle_key.empty() ? "WiGLE (no key)" : "WiGLE network database"));
        auto f1 = std::async(std::launch::async, [&] {
            if (!mac) return std::string();
            auto r = http::get("https://api.macvendors.com/" + q(t.substr(0, 8)), 10);
            return r.ok() && r.body.size() < 200 ? str::trim(r.body) : std::string();
        });
        auto f2 = std::async(std::launch::async, [&] {
            if (CONF.wigle_key.empty()) return json();
            return http::get_json("https://api.wigle.net/api/v2/network/search?resultsPerPage=50&" + std::string(mac ? "netid=" : "ssid=") + q(t), 30,
                                  {{"Authorization", "Basic " + (CONF.wigle_key.find(':') != npos ? hashing::b64_encode(CONF.wigle_key) : str::trim(CONF.wigle_key))}});
        });
        vendor = f1.get(); W = f2.get();
    }
    res->section("Network");
    res->kv(mac ? "BSSID" : "SSID", t, ACCENT, "", true);
    if (mac) res->kv("Vendor", vendor.empty() ? "unknown (or randomised MAC)" : vendor, vendor.empty() ? DIM : OK);
    if (CONF.wigle_key.empty()) {
        res->note("WiGLE needs a free API key: sign up at wigle.net, open Account \xe2\x86\x92 Show my token, then add it in Tool status (I) \xe2\x86\x92 API keys.", WARN);
    } else if (W.contains("results") && W["results"].is_array()) {
        long long total = ji(W, "totalResults", (long long)W["results"].size());
        res->section("Sightings (" + str::fmt_int(total) + ")");
        if (W["results"].empty()) res->kv("Result", "WiGLE has never seen this network", DIM);
        std::map<std::string, int> where;
        int k = 0;
        for (auto& r : W["results"]) {
            std::string place = str::join(std::vector<std::string>{js(r, "road") + (js(r, "housenumber").empty() ? "" : " " + js(r, "housenumber")), js(r, "city"), js(r, "region"), js(r, "country")}, ", ");
            while (str::starts(place, ", ")) place = place.substr(2);
            place = str::replace_all(place, ", , ", ", ");
            where[js(r, "country") + (js(r, "city").empty() ? "" : " \xc2\xb7 " + js(r, "city"))]++;
            if (!r.contains("trilat") || !r["trilat"].is_number()) continue;
            char ll[64];
            snprintf(ll, sizeof ll, "%.5f,%.5f", r["trilat"].get<double>(), r["trilong"].get<double>());
            if (k < 50) res->places.push_back({js(r, "ssid") + " " + js(r, "netid"), ll});
            if (k++ < 15)
                res->kv(js(r, "netid"), js(r, "ssid") + "  \xc2\xb7 " + (place.empty() ? std::string(ll) : place) + " \xc2\xb7 seen " + js(r, "lasttime").substr(0, 10) + " \xc2\xb7 " + js(r, "encryption"),
                        mac ? OK : TEXT, "https://www.google.com/maps?q=" + std::string(ll), mac);
        }
        if (k > 15) res->note("+" + std::to_string(k - 15) + " more on the map ([e]).");
        if (where.size() > 1) {
            std::vector<std::pair<int, std::string>> wv;
            for (auto& w : where) wv.push_back({w.second, w.first});
            std::sort(wv.rbegin(), wv.rend());
            std::vector<std::string> ws;
            for (size_t i = 0; i < wv.size() && i < 8; i++) ws.push_back(wv[i].second + " " + std::to_string(wv[i].first));
            res->kv("Spread", str::join(ws, "  \xc2\xb7 "));
        }
        if (!mac && total > 50) res->note("Common network names are everywhere: a MAC address (BSSID) pins one router.", DIM);
    } else
        res->note(W.contains("message") ? "WiGLE: " + js(W, "message") : "WiGLE did not answer (check the key, or the daily query limit).", WARN);
    res->pivots({{"WiGLE map", mac ? "https://wigle.net/search?netid=" + q(t) : "https://wigle.net/search?ssid=" + q(t)},
                 {"WiGLE API key", "https://wigle.net/account"},
                 {"MAC vendor lookup", "https://maclookup.app/search/result?mac=" + q(t)}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 12. ASN & BGP (RIPEstat, no key)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr asn(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    std::string asnum, ip;
    {
        std::string u = str::upper(t);
        if (str::starts(u, "AS")) u = u.substr(2);
        if (!u.empty() && str::is_digits(u)) asnum = u;
        else if (is_ip(t)) ip = t;
        else if (is_domain(t)) {
            auto a = http::dns(t, "A");
            for (auto& x : a) if (is_ipv4(x)) { ip = x; break; }
        }
    }
    auto res = std::make_shared<Result>("asn", asnum.empty() ? t : "AS" + asnum);
    banner("ASN & BGP", asnum.empty() ? t : "AS" + asnum, "network owner \xc2\xb7 announced prefixes \xc2\xb7 BGP neighbours (RIPEstat)");
    if (asnum.empty() && ip.empty()) {
        res->note("Give an AS number (AS13335 or 13335), an IP address or a domain.", BAD);
        return res;
    }
    const std::string R = "https://stat.ripe.net/data/";
    std::string prefix;
    if (asnum.empty()) {
        json N;
        { Spinner sp("routing table for " + ip); N = http::get_json(R + "network-info/data.json?resource=" + q(ip), 20); }
        auto& d = jo(N, "data");
        prefix = js(d, "prefix");
        auto& as = jo(d, "asns");
        if (as.is_array() && !as.empty()) asnum = as[0].is_string() ? as[0].get<std::string>() : std::to_string(as[0].get<long long>());
        res->section("Address");
        res->kv("IP", ip, ACCENT, "", true);
        res->kv("Routed prefix", prefix.empty() ? "not announced in BGP" : prefix, prefix.empty() ? DIM : TEXT);
        if (asnum.empty()) {
            res->note("No network announces this address (private, reserved or unrouted).", WARN);
            return res;
        }
    }
    json O, P, Nb, C;
    {
        Spinner sp("AS" + asnum + " \xc2\xb7 overview, prefixes, neighbours");
        auto f1 = std::async(std::launch::async, [&] { return http::get_json(R + "as-overview/data.json?resource=AS" + asnum, 20); });
        auto f2 = std::async(std::launch::async, [&] { return http::get_json(R + "announced-prefixes/data.json?resource=AS" + asnum, 30); });
        auto f3 = std::async(std::launch::async, [&] { return http::get_json(R + "asn-neighbours/data.json?resource=AS" + asnum, 40); });
        auto f4 = std::async(std::launch::async, [&] { return http::get_json(R + "rir-stats-country/data.json?resource=AS" + asnum, 20); });
        O = f1.get(); P = f2.get(); Nb = f3.get(); C = f4.get();
    }
    auto& od = jo(O, "data");
    res->section("Autonomous system");
    res->kv("ASN", "AS" + asnum, ACCENT, "https://bgp.he.net/AS" + asnum, true);
    std::string holder = js(od, "holder");
    res->kv("Holder", holder.empty() ? "unknown" : holder, holder.empty() ? DIM : OK);
    auto& lr = jo(jo(C, "data"), "located_resources");
    if (lr.is_array() && !lr.empty()) res->kv("Country", js(lr[0], "location"));
    std::string reg = js(jo(od, "block"), "desc");
    if (!reg.empty()) res->kv("Registry", reg);
    res->kv("Announcing", js(od, "announced") == "yes" ? "yes, routes are live" : "no live routes", js(od, "announced") == "yes" ? OK : WARN);

    auto& pl = jo(jo(P, "data"), "prefixes");
    if (pl.is_array()) {
        std::vector<std::string> v4, v6;
        for (auto& p : pl) { std::string s = js(p, "prefix"); (s.find(':') != npos ? v6 : v4).push_back(s); }
        for (auto* lst : {&v4, &v6}) {
            auto it = std::find(lst->begin(), lst->end(), prefix);
            if (it != lst->end()) std::rotate(lst->begin(), it, it + 1);
        }
        long long addrs = 0;
        for (auto& s : v4) { size_t sl = s.find('/'); if (sl != npos) { int b = atoi(s.c_str() + sl + 1); if (b >= 8 && b <= 32) addrs += 1LL << (32 - b); } }
        res->section("Announced prefixes (" + str::fmt_int((long long)v4.size()) + " IPv4 \xc2\xb7 " + str::fmt_int((long long)v6.size()) + " IPv6)");
        if (addrs) res->kv("IPv4 space", str::fmt_int(addrs) + " addresses");
        int k = 0;
        for (auto* lst : {&v4, &v6})
            for (auto& s : *lst) {
                if (k++ >= 20) break;
                res->kv(s == prefix ? "\xe2\x96\xb8 prefix" : "prefix", s, s == prefix ? OK : TEXT, "https://bgp.he.net/net/" + s);
            }
        if ((int)(v4.size() + v6.size()) > 20) res->note("+" + str::fmt_int((long long)(v4.size() + v6.size() - 20)) + " more on bgp.he.net.");
    }
    auto& nb = jo(jo(Nb, "data"), "neighbours");
    if (nb.is_array() && !nb.empty()) {
        std::vector<std::pair<long long, std::string>> up, down;
        for (auto& n : nb) {
            std::string ty = js(n, "type");
            if (ty == "left") up.push_back({ji(n, "power"), js(n, "asn")});
            else if (ty == "right") down.push_back({ji(n, "power"), js(n, "asn")});
        }
        std::sort(up.rbegin(), up.rend());
        std::sort(down.rbegin(), down.rend());
        res->section("BGP neighbours (" + str::fmt_int((long long)nb.size()) + ")");
        auto names = [&](std::vector<std::pair<long long, std::string>>& v, size_t n) {
            std::vector<std::string> o;
            for (size_t i = 0; i < v.size() && i < n; i++) o.push_back("AS" + v[i].second);
            return str::join(o, "  ");
        };
        if (!up.empty()) res->kv("Upstreams", str::fmt_int((long long)up.size()) + "  \xc2\xb7 top: " + names(up, 8));
        if (!down.empty()) res->kv("Downstreams", str::fmt_int((long long)down.size()) + "  \xc2\xb7 top: " + names(down, 8));
        // name the biggest upstreams
        std::vector<std::string> top;
        for (size_t i = 0; i < up.size() && i < 5; i++) top.push_back(up[i].second);
        std::vector<std::string> hn(top.size());
        parallel_for((int)top.size(), 5, [&](int i) { hn[i] = js(jo(http::get_json(R + "as-overview/data.json?resource=AS" + top[i], 15), "data"), "holder"); });
        for (size_t i = 0; i < top.size(); i++)
            if (!hn[i].empty()) res->kv("  AS" + top[i], hn[i], TEXT, "https://bgp.he.net/AS" + top[i]);
    }
    res->pivots({{"bgp.he.net", "https://bgp.he.net/AS" + asnum},
                 {"RIPEstat", "https://stat.ripe.net/app/launchpad/AS" + asnum},
                 {"PeeringDB", "https://www.peeringdb.com/asn/" + asnum},
                 {"BGPView", "https://bgpview.io/asn/" + asnum}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 13. PGP keys (Ubuntu keyserver index + keys.openpgp.org, no key)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr pgp(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    auto res = std::make_shared<Result>("pgp", t);
    banner("PGP keys", t, "public keyservers \xc2\xb7 names, emails, key dates");
    if (t.size() < 3) {
        res->note("Give an email address, a name, or a key ID / fingerprint (0x\xe2\x80\xa6).", BAD);
        return res;
    }
    std::string s = t;
    if (str::starts(str::lower(s), "0x")) s = s.substr(2);
    bool hexid = s.size() >= 8 && s.find_first_not_of("0123456789abcdefABCDEF ") == npos;
    if (hexid) s = "0x" + str::replace_all(s, " ", "");
    http::Resp idx;
    int vks = 0;
    {
        Spinner sp("keyserver.ubuntu.com" + std::string(is_email(t) ? " \xc2\xb7 keys.openpgp.org" : ""));
        auto f1 = std::async(std::launch::async, [&] { return http::get("https://keyserver.ubuntu.com/pks/lookup?op=index&options=mr&fingerprint=on&search=" + q(s), 25); });
        auto f2 = std::async(std::launch::async, [&] {
            if (!is_email(t)) return 0;
            return http::get("https://keys.openpgp.org/vks/v1/by-email/" + q(t), 20).status;
        });
        idx = f1.get(); vks = f2.get();
    }
    struct Key { std::string fpr, algo, created, expires, flags; int bits = 0; std::vector<std::string> uids; };
    std::vector<Key> keys;
    if (idx.ok()) {
        for (auto& line : str::split(idx.body, '\n')) {
            auto f = str::split(str::trim(line), ':');
            if (f.empty()) continue;
            auto ts = [](const std::string& x) { return x.empty() ? std::string() : tfmt((time_t)atoll(x.c_str())); };
            if (f[0] == "pub" && f.size() >= 5) {
                Key k;
                k.fpr = f[1];
                static const std::map<std::string, std::string> AL = {{"1", "RSA"}, {"16", "ElGamal"}, {"17", "DSA"}, {"18", "ECDH"}, {"19", "ECDSA"}, {"22", "EdDSA"}, {"27", "Ed448"}};
                k.algo = AL.count(f[2]) ? AL.at(f[2]) : "algo " + f[2];
                k.bits = atoi(f[3].c_str());
                k.created = ts(f[4]);
                if (f.size() > 5) k.expires = ts(f[5]);
                if (f.size() > 6) k.flags = f[6];
                keys.push_back(k);
            } else if (f[0] == "uid" && f.size() >= 2 && !keys.empty()) {
                keys.back().uids.push_back(str::urldec(f[1]));
            }
        }
    }
    res->section("Keys (" + std::to_string(keys.size()) + ")");
    if (keys.empty()) res->kv("Result", idx.status == 404 || idx.ok() ? "no public key found" : "keyserver did not answer", DIM);
    std::set<std::string> emails, names;
    time_t now = time(nullptr);
    for (size_t i = 0; i < keys.size() && i < 25; i++) {
        auto& k = keys[i];
        std::string state = k.flags.find('r') != npos ? "revoked" : (!k.expires.empty() && parse_iso(k.expires) < now ? "expired" : "valid");
        std::string sz = k.algo + (k.bits > 0 && k.algo == "RSA" ? " " + std::to_string(k.bits) : "");
        std::string fp = k.fpr.size() > 16 ? k.fpr.substr(k.fpr.size() - 16) : k.fpr;
        res->kv(fp, sz + " \xc2\xb7 created " + k.created + (k.expires.empty() ? "" : " \xc2\xb7 expires " + k.expires) + " \xc2\xb7 " + state,
                state == "valid" ? OK : DIM, "https://keyserver.ubuntu.com/pks/lookup?op=get&search=0x" + k.fpr, state == "valid");
        for (auto& u : k.uids) {
            res->kv("  user ID", u);
            for (auto& e : find_emails(u)) emails.insert(str::lower(e));
            size_t lt = u.find('<');
            std::string nm = str::trim(lt == npos ? (find_emails(u).empty() ? u : "") : u.substr(0, lt));
            size_t par = nm.find(" (");
            if (par != npos) nm = str::trim(nm.substr(0, par));
            if (nm.size() > 2 && nm.find('@') == npos) names.insert(nm);
        }
    }
    if (keys.size() > 25) res->note("+" + std::to_string(keys.size() - 25) + " more keys on the keyserver.");
    if (is_email(t)) {
        res->section("keys.openpgp.org");
        res->kv("Verified key", vks == 200 ? "yes: the owner confirmed this address by email" : vks == 404 ? "none (the address was never confirmed there)" : "no answer",
                vks == 200 ? OK : DIM, vks == 200 ? "https://keys.openpgp.org/search?q=" + q(t) : "", vks == 200);
    }
    if (!emails.empty() || !names.empty()) {
        res->section("Identities in the keys");
        for (auto& e : emails) res->kv("Email", e, ACCENT, "", true);
        for (auto& n : names) res->kv("Name", n, ACCENT, "", true);
        res->note("Anyone can upload a key with any name on the Ubuntu keyserver: only keys.openpgp.org checks the address.", DIM);
    }
    res->pivots({{"Ubuntu keyserver", "https://keyserver.ubuntu.com/pks/lookup?op=index&fingerprint=on&search=" + q(s)},
                 {"keys.openpgp.org", "https://keys.openpgp.org/search?q=" + q(t)},
                 {"Keybase", "https://keybase.io/_/api/1.0/user/lookup.json?" + std::string(is_email(t) ? "email=" : "usernames=") + q(t)}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 14. Lookalike domains (typosquatting, DNS only)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr typo(const std::string& in, const Opt&) {
    std::string t = str::lower(str::trim(unquote(in)));
    if (str::starts(t, "http://") || str::starts(t, "https://")) { t = t.substr(t.find("://") + 3); t = t.substr(0, t.find('/')); }
    if (str::starts(t, "www.")) t = t.substr(4);
    auto res = std::make_shared<Result>("typo", t);
    banner("Lookalike domains", t, "typos, swapped letters, look-alike characters, other TLDs \xe2\x86\x92 which are registered");
    std::string base = registrable(t);
    if (!is_domain(t) || base.empty()) {
        res->note("Give a domain, e.g. example.com.", BAD);
        return res;
    }
    size_t dot = base.find('.');
    std::string name = base.substr(0, dot), tld = base.substr(dot);
    std::vector<std::pair<std::string, std::string>> cand;   // {domain, kind}
    std::set<std::string> seen{base};
    auto add = [&](const std::string& n, const std::string& kind, const std::string& tl) {
        if (n.empty() || n.size() > 63 || n.front() == '-' || n.back() == '-' || n.find("--") != npos) return;
        if (n.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != npos) return;
        std::string d = n + tl;
        if (seen.insert(d).second) cand.push_back({d, kind});
    };
    static const char* KB[] = {"1qaz", "2wsxq", "3edcw", "4rfve", "5tgbr", "6yhnt", "7ujmy", "8ikmu", "9olki", "0plo", "qwas", "wqeasd", "ewrsdf", "rtedfg", "tryfgh",
                               "ytughj", "uyihjk", "iuojkl", "oipkl", "pol", "aqwszx", "swedazx", "derfsxc", "frtgdcv", "gtyhfvb", "hyujgbn", "jukihnm", "kiolj", "lopk",
                               "zasx", "xsdzc", "cdfxv", "vfgcb", "bghvn", "nhjbm", "mjkn"};
    auto nearby = [&](char c) { for (auto* k : KB) if (k[0] == c) return std::string(k + 1); return std::string(); };
    static const std::vector<std::pair<std::string, std::string>> GLYPH = {{"o", "0"}, {"l", "1"}, {"i", "1"}, {"i", "l"}, {"l", "i"}, {"m", "rn"}, {"rn", "m"}, {"w", "vv"},
                                                                          {"vv", "w"}, {"e", "3"}, {"a", "4"}, {"s", "5"}, {"b", "8"}, {"g", "9"}, {"g", "q"}, {"d", "cl"},
                                                                          {"cl", "d"}, {"nn", "m"}, {"u", "v"}, {"0", "o"}, {"1", "l"}};
    // ordered roughly by how often each kind is used for phishing
    for (auto& g : GLYPH)
        for (size_t p = name.find(g.first); p != npos; p = name.find(g.first, p + 1)) add(name.substr(0, p) + g.second + name.substr(p + g.first.size()), "look-alike", tld);
    for (size_t i = 0; i < name.size(); i++) add(name.substr(0, i) + name.substr(i + 1), "missing letter", tld);
    for (size_t i = 0; i + 1 < name.size(); i++) { std::string s = name; std::swap(s[i], s[i + 1]); add(s, "swapped letters", tld); }
    for (size_t i = 0; i < name.size(); i++) add(name.substr(0, i + 1) + name[i] + name.substr(i + 1), "double letter", tld);
    for (size_t i = 0; i < name.size(); i++) for (char c : nearby(name[i])) add(name.substr(0, i) + c + name.substr(i + 1), "wrong key", tld);
    static const std::string V = "aeiou";
    for (size_t i = 0; i < name.size(); i++) if (V.find(name[i]) != npos) for (char c : V) if (c != name[i]) add(name.substr(0, i) + c + name.substr(i + 1), "vowel swap", tld);
    for (size_t i = 1; i < name.size(); i++) add(name.substr(0, i) + "-" + name.substr(i), "hyphen", tld);
    for (const char* w : {"login", "secure", "account", "support", "verify", "my", "app", "online", "help", "official"}) {
        add(name + "-" + w, "added word", tld); add(std::string(w) + "-" + name, "added word", tld); add(name + w, "added word", tld);
    }
    for (const char* tl : {".com", ".net", ".org", ".co", ".io", ".info", ".app", ".xyz", ".online", ".site", ".shop", ".se", ".eu", ".de", ".uk", ".us", ".me", ".top", ".live", ".support"})
        if (tld != tl) add(name, "other TLD", tl);
    if (tld != ".com" && tld.find('.', 1) != npos) add(name, "other TLD", ".com");
    for (size_t i = 0; i < name.size(); i++) for (char c = 'a'; c <= 'z'; c++) add(name.substr(0, i) + c + name.substr(i), "extra letter", tld);
    const size_t CAP = 600;
    if (cand.size() > CAP) cand.resize(CAP);
    struct Hit { std::string d, kind; std::vector<std::string> ns, a, mx; };
    std::vector<Hit> hits(cand.size());
    std::atomic<int> done{0}, failed{0};
    {
        Spinner sp("checking " + str::fmt_int((long long)cand.size()) + " look-alikes in DNS");
        parallel_for((int)cand.size(), 32, [&](int i) {
            bool ok = true;
            auto ns = http::dns(cand[i].first, "NS", &ok);
            if (!ok) failed++;
            if (!ns.empty()) {
                hits[i].ns = ns;
                hits[i].a = http::dns(cand[i].first, "A");
                hits[i].mx = http::dns(cand[i].first, "MX");
            }
            hits[i].d = cand[i].first; hits[i].kind = cand[i].second;
            int n = ++done;
            if (n % 25 == 0) sp.update("checked " + std::to_string(n) + " of " + std::to_string(cand.size()));
        });
    }
    std::vector<Hit*> reg;
    for (auto& h : hits) if (!h.ns.empty()) reg.push_back(&h);
    // ones that can send or receive mail and resolve come first: those are the ones phishing uses
    std::stable_sort(reg.begin(), reg.end(), [](Hit* x, Hit* y) { return (!x->mx.empty()) * 2 + !x->a.empty() > (!y->mx.empty()) * 2 + !y->a.empty(); });
    res->section("Summary");
    res->kv("Original", base, ACCENT, "https://" + base);
    res->kv("Checked", str::fmt_int((long long)cand.size()) + " look-alikes");
    res->kv("Registered", str::fmt_int((long long)reg.size()), reg.empty() ? OK : WARN);
    int withmx = 0;
    for (auto* h : reg) withmx += !h->mx.empty();
    if (withmx) res->kv("With mail servers", std::to_string(withmx) + "  (can send or receive email as the look-alike)", BAD);
    if (failed > (int)cand.size() / 4) res->note("Many DNS lookups failed: the list may be incomplete. Try again later.", WARN);
    res->section("Registered look-alikes");
    if (reg.empty()) res->kv("Result", "none of the checked look-alikes is registered", OK);
    for (size_t i = 0; i < reg.size() && i < 80; i++) {
        auto* h = reg[i];
        std::string ns = h->ns[0];
        if (!ns.empty() && ns.back() == '.') ns.pop_back();
        std::string mx = h->mx.empty() ? "" : h->mx[0].substr(h->mx[0].find(' ') == npos ? 0 : h->mx[0].find(' ') + 1);
        if (!mx.empty() && mx.back() == '.') mx.pop_back();
        bool parked = str::icontains(ns, "park") || str::icontains(ns, "sedo") || str::icontains(ns, "bodis") || str::icontains(ns, "above.com") || str::icontains(ns, "dan.com") || str::icontains(ns, "abovedomains") || str::icontains(ns, "afternic");
        res->kv(h->d, pad(h->kind, 16) + (h->a.empty() ? "no website" : h->a[0]) + (mx.empty() ? "" : " \xc2\xb7 mail " + mx) + " \xc2\xb7 NS " + ns + (parked ? " (parked)" : ""),
                !h->mx.empty() ? BAD : (!h->a.empty() ? WARN : DIM), "https://" + h->d, !h->a.empty() || !h->mx.empty());
    }
    if (reg.size() > 80) res->note("+" + std::to_string(reg.size() - 80) + " more.");
    if (!reg.empty()) res->note("Registered does not mean malicious: many are owned by the brand itself, parked, or for sale. Open the Domain module on any of them for WHOIS and certificates.", DIM);
    res->pivots({{"dnstwist (web)", "https://dnstwist.it/"}, {"crt.sh look-alike certs", "https://crt.sh/?q=%25" + q(name) + "%25"},
                 {"urlscan.io", "https://urlscan.io/search/#" + q(name)}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 15. File hash lookup (CIRCL hashlookup, no key)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr hashlookup(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    std::string fname, h;
    if (t.size() > 3 && fsx::is_file(t)) {
        fname = t;
        std::string data;
        { Spinner sp("hashing " + fsx::basename(t)); data = fsx::read(t); }
        h = str::upper(hashing::sha1(data));
    } else {
        h = str::upper(str::replace_all(t, " ", ""));
    }
    auto res = std::make_shared<Result>("hash", fname.empty() ? h : fsx::basename(fname));
    banner("File hash lookup", fname.empty() ? h : fsx::basename(fname), "known software (NSRL & distros) \xc2\xb7 malware databases");
    std::string type = h.size() == 32 ? "md5" : h.size() == 40 ? "sha1" : h.size() == 64 ? "sha256" : "";
    if (type.empty() || h.find_first_not_of("0123456789ABCDEF") != npos) {
        res->note("Give an MD5, SHA-1 or SHA-256 hash, or drag a file here.", BAD);
        return res;
    }
    json J;
    int st = 0;
    {
        Spinner sp("CIRCL hashlookup");
        auto r = http::get("https://hashlookup.circl.lu/lookup/" + type + "/" + h, 20, 200'000, {{"Accept", "application/json"}});
        st = r.status;
        try { J = json::parse(r.body); } catch (...) {}
    }
    res->section("Hash");
    res->kv(str::upper(type), h, ACCENT, "", true);
    if (!fname.empty()) res->kv("File", fname);
    res->section("Known-file database (CIRCL)");
    if (st == 200 && J.is_object()) {
        res->kv("Status", "KNOWN: listed in a database of published software", OK, "https://hashlookup.circl.lu/lookup/" + type + "/" + h, true);
        if (!js(J, "FileName").empty()) res->kv("File name", js(J, "FileName"));
        if (!js(J, "FileSize").empty()) res->kv("Size", str::fmt_int(atoll(js(J, "FileSize").c_str())) + " bytes");
        auto& pc = jo(J, "ProductCode");
        if (pc.is_object()) {
            std::string p = js(pc, "ProductName") + (js(pc, "ProductVersion").empty() ? "" : " " + js(pc, "ProductVersion"));
            if (!str::trim(p).empty()) res->kv("Product", p);
            if (!js(pc, "MfgCode").empty() && !js(pc, "ApplicationType").empty()) res->kv("Type", js(pc, "ApplicationType"));
        }
        if (!js(J, "PackageName").empty()) res->kv("Package", js(J, "PackageName") + " " + js(J, "PackageVersion"));
        if (!js(J, "source").empty()) res->kv("Source", js(J, "source"));
        if (!js(J, "hashlookup:trust").empty()) res->kv("Trust", js(J, "hashlookup:trust") + " / 100 (50 = neutral, higher = seen in more trusted sources)");
        for (const char* k : {"MD5", "SHA-1", "SHA-256"}) if (!js(J, k).empty() && str::upper(js(J, k)) != h) res->kv(k, js(J, k), TEXT, "", true);
        auto& parents = jo(J, "parents");
        if (parents.is_array() && !parents.empty()) {
            res->kv("Found in", std::to_string(parents.size()) + " package(s)");
            for (size_t i = 0; i < parents.size() && i < 5; i++) res->kv("  package", js(parents[i], "FileName") + " " + js(parents[i], "PackageName"));
        }
    } else if (st == 404) {
        res->kv("Status", "unknown: not in the known-software set (normal for documents, photos and new or custom files)", DIM);
    } else {
        res->kv("Status", "no answer from CIRCL", WARN);
    }
    res->note("Known files are good for ruling things out. For malware verdicts, open Threat intel (TI) with this hash, or the links below.", DIM);
    res->pivots({{"VirusTotal", "https://www.virustotal.com/gui/search/" + h}, {"MalwareBazaar", "https://bazaar.abuse.ch/browse.php?search=" + std::string(type == "sha256" ? "sha256%3A" : type == "md5" ? "md5%3A" : "sha1%3A") + h},
                 {"Hybrid Analysis", "https://www.hybrid-analysis.com/search?query=" + h}, {"CIRCL hashlookup", "https://hashlookup.circl.lu/lookup/" + type + "/" + h}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 16. CVE lookup (MITRE CVE record, FIRST EPSS, CISA KEV; no key)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr cve(const std::string& in, const Opt&) {
    std::string id = str::upper(str::trim(unquote(in)));
    if (str::starts(id, "CVE ") || str::starts(id, "CVE_")) id[3] = '-';
    if (!str::starts(id, "CVE-") && id.size() >= 6 && isdigit((unsigned char)id[0])) id = "CVE-" + id;
    auto res = std::make_shared<Result>("cve", id);
    banner("CVE lookup", id, "MITRE CVE record \xc2\xb7 EPSS exploit odds \xc2\xb7 CISA known-exploited list");
    int y = 0; long n = 0;
    if (sscanf(id.c_str(), "CVE-%d-%ld", &y, &n) != 2 || y < 1999 || n <= 0) {
        // 5.8: a product name instead of an ID: every known vulnerability in it, from the offline NVD catalogue
        std::string prod = str::trim(unquote(in));
        bool word = prod.size() >= 2 && prod.size() <= 60 && std::any_of(prod.begin(), prod.end(), [](char c) { return isalpha((unsigned char)c); });
        if (!word) { res->note("Give a CVE ID like CVE-2021-44228, or a product like nginx, fortios or exchange server.", BAD); return res; }
        res = std::make_shared<Result>("cve", prod);
        res->section("Product");
        res->kv("Product", prod, ACCENT);
        res->note("Vulnerabilities come from the offline CVE catalogue in the Intel database (NIST NVD), exploited ones first. "
                  "Give a CVE ID for the full record with live exploit odds.", DIM);
        res->pivots({{"NVD search", "https://nvd.nist.gov/vuln/search/results?query=" + http::q(prod)},
                     {"CISA known-exploited list", "https://www.cisa.gov/known-exploited-vulnerabilities-catalog?search_api_fulltext=" + http::q(prod)},
                     {"Exploit-DB", "https://www.exploit-db.com/search?q=" + http::q(prod)},
                     {"\xe2\x86\x92 Intel database", "omnisight://intel/" + http::q(prod)}});
        return res;
    }
    json J, E, K;
    {
        Spinner sp("CVE record, EPSS and CISA KEV");
        auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://cveawg.mitre.org/api/cve/" + id, 20); });
        auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://api.first.org/data/v1/epss?cve=" + id, 15); });
        auto f3 = std::async(std::launch::async, [&] {
            auto r = http::get("https://www.cisa.gov/sites/default/files/feeds/known_exploited_vulnerabilities.json", 30, 8'000'000);
            try { return json::parse(r.body); } catch (...) { return json(); }
        });
        J = f1.get(); E = f2.get(); K = f3.get();
    }
    auto& cna = jo(jo(J, "containers"), "cna");
    res->section("Vulnerability");
    if (J.is_null()) {   // no answer at all: say so, rather than calling a real CVE unknown
        res->kv("Status", "could not reach the CVE list (cve.org) right now; try again, or open the links below", WARN);
    } else if (!cna.is_object()) {
        res->kv("Status", "not found in the CVE list (wrong ID, reserved, or not published yet)", WARN);
    } else {
        auto& meta = jo(J, "cveMetadata");
        res->kv("ID", id, ACCENT, "https://www.cve.org/CVERecord?id=" + id, true);
        if (!js(cna, "title").empty()) res->kv("Title", js(cna, "title"));
        if (js(meta, "state") == "REJECTED") res->kv("State", "REJECTED: this ID was withdrawn", BAD);
        std::string desc;
        for (auto& d : jo(cna, "descriptions")) if (str::starts(js(d, "lang"), "en")) { desc = js(d, "value"); break; }
        if (!desc.empty()) res->kv("Description", one_line(desc, 600));
        if (!js(meta, "datePublished").empty()) res->kv("Published", tfmt(parse_iso(js(meta, "datePublished"))));
        if (!js(meta, "dateUpdated").empty()) res->kv("Updated", tfmt(parse_iso(js(meta, "dateUpdated"))));
        if (!js(meta, "assignerShortName").empty()) res->kv("Assigned by", js(meta, "assignerShortName"));
        // CVSS: the CNA's own score first, then CISA's ADP score
        auto score = [&](const json& c) -> bool {
            for (auto& m : jo(c, "metrics")) for (const char* v : {"cvssV4_0", "cvssV3_1", "cvssV3_0", "cvssV2_0"}) {
                auto& s = jo(m, v);
                if (!s.is_object() || js(s, "baseScore").empty()) continue;
                double b = atof(js(s, "baseScore").c_str());
                std::string sev = js(s, "baseSeverity");
                res->kv("CVSS " + std::string(v + 5).replace(1, 1, "."), js(s, "baseScore") + (sev.empty() ? "" : "  " + sev) + "  " + js(s, "vectorString"), b >= 9 ? BAD : b >= 7 ? WARN : b >= 4 ? ACCENT : DIM);
                return true;
            }
            return false;
        };
        bool scored = score(cna);
        if (!scored) for (auto& a : jo(jo(J, "containers"), "adp")) if (score(a)) { scored = true; break; }
        if (!scored) res->kv("CVSS", "no score in the record yet", DIM);
        for (auto& pt : jo(cna, "problemTypes")) for (auto& d : jo(pt, "descriptions"))
            if (!js(d, "cweId").empty() || !js(d, "description").empty()) res->kv("Weakness", str::starts(js(d, "description"), js(d, "cweId")) ? js(d, "description") : js(d, "cweId") + (js(d, "cweId").empty() ? "" : "  ") + js(d, "description"), TEXT,
                                                                                 js(d, "cweId").empty() ? "" : "https://cwe.mitre.org/data/definitions/" + js(d, "cweId").substr(4) + ".html");
        auto& aff = jo(cna, "affected");
        if (aff.is_array() && !aff.empty()) {
            res->section("Affected products");
            for (size_t i = 0; i < aff.size() && i < 12; i++) {
                std::string vers;
                auto& vs = jo(aff[i], "versions");
                for (size_t k = 0; k < vs.size() && k < 4; k++) {
                    std::string v = js(vs[k], "version");
                    if (!js(vs[k], "lessThan").empty()) v += " to <" + js(vs[k], "lessThan");
                    else if (!js(vs[k], "lessThanOrEqual").empty()) v += " to " + js(vs[k], "lessThanOrEqual");
                    if (js(vs[k], "status") == "unaffected") v += " (fixed)";
                    vers += (vers.empty() ? "" : ", ") + v;
                }
                if (vs.size() > 4) vers += ", \xe2\x80\xa6";
                std::string name = str::trim(js(aff[i], "vendor") + " " + js(aff[i], "product"));
                if (name.empty() || name == "n/a n/a") name = js(aff[i], "packageName");
                if (name.empty()) name = js(aff[i], "collectionURL");
                res->kv(name.empty() ? "(unnamed)" : name, vers.empty() ? "see record" : vers);
            }
            if (aff.size() > 12) res->note("+" + std::to_string(aff.size() - 12) + " more products in the record.");
        }
    }
    res->section("Is it being exploited?");
    bool kev = false;
    for (auto& v : jo(K, "vulnerabilities")) if (js(v, "cveID") == id) {
        kev = true;
        res->kv("CISA KEV", "YES: known to be exploited in the wild (added " + js(v, "dateAdded") + ")", BAD, "https://www.cisa.gov/known-exploited-vulnerabilities-catalog?search_api_fulltext=" + id, true);
        if (!js(v, "vulnerabilityName").empty()) res->kv("  name", js(v, "vulnerabilityName"));
        if (js(v, "knownRansomwareCampaignUse") == "Known") res->kv("  ransomware", "used in ransomware campaigns", BAD);
        if (!js(v, "requiredAction").empty()) res->kv("  action", one_line(js(v, "requiredAction"), 200));
        break;
    }
    if (!kev) res->kv("CISA KEV", K.is_object() ? "not on the known-exploited list" : "list unavailable right now", K.is_object() ? DIM : WARN);
    auto& ed = jo(E, "data");
    if (ed.is_array() && !ed.empty()) {
        double p = atof(js(ed[0], "epss").c_str()), pc = atof(js(ed[0], "percentile").c_str());
        char b[96];
        snprintf(b, sizeof b, "%.2f%% chance of exploitation in the next 30 days (higher than %.1f%% of CVEs)", p * 100, pc * 100);
        res->kv("EPSS", b, p >= 0.5 ? BAD : p >= 0.1 ? WARN : DIM, "https://www.first.org/epss/");
    } else res->kv("EPSS", "no score", DIM);
    std::vector<std::pair<std::string, std::string>> piv = {
        {"NVD", "https://nvd.nist.gov/vuln/detail/" + id}, {"CVE.org", "https://www.cve.org/CVERecord?id=" + id},
        {"Exploit-DB", "https://www.exploit-db.com/search?cve=" + id.substr(4)}, {"GitHub PoCs", "https://github.com/search?q=" + id + "&type=repositories"},
        {"GitHub advisories", "https://github.com/advisories?query=" + id}, {"Shodan (vuln filter)", "https://www.shodan.io/search?query=vuln%3A" + id}};
    int refs = 0;
    for (auto& r : jo(cna, "references")) if (refs < 6 && !js(r, "url").empty()) { piv.push_back({"ref: " + str::host_of(js(r, "url")), js(r, "url")}); refs++; }
    res->pivots(piv);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 17. Favicon hash: find other servers running the same site (Shodan/FOFA/Censys)
// ═════════════════════════════════════════════════════════════════════════════
static int32_t mmh3_32(const std::string& s) {   // MurmurHash3 x86_32, seed 0 (what Shodan uses)
    const uint8_t* d = (const uint8_t*)s.data();
    size_t len = s.size(), nb = len / 4;
    uint32_t h = 0, c1 = 0xcc9e2d51, c2 = 0x1b873593;
    auto rotl = [](uint32_t x, int r) { return (x << r) | (x >> (32 - r)); };
    for (size_t i = 0; i < nb; i++) {
        uint32_t k; std::memcpy(&k, d + i * 4, 4);
        k *= c1; k = rotl(k, 15); k *= c2;
        h ^= k; h = rotl(h, 13); h = h * 5 + 0xe6546b64;
    }
    const uint8_t* t = d + nb * 4;
    uint32_t k = 0;
    switch (len & 3) {
        case 3: k ^= t[2] << 16; [[fallthrough]];
        case 2: k ^= t[1] << 8; [[fallthrough]];
        case 1: k ^= t[0]; k *= c1; k = rotl(k, 15); k *= c2; h ^= k;
    }
    h ^= (uint32_t)len;
    h ^= h >> 16; h *= 0x85ebca6b; h ^= h >> 13; h *= 0xc2b2ae35; h ^= h >> 16;
    return (int32_t)h;
}

ResultPtr favicon(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    std::string base = str::starts(t, "http://") || str::starts(t, "https://") ? t : "https://" + t;
    std::string host = str::host_of(base);
    auto res = std::make_shared<Result>("favicon", host.empty() ? t : host);
    banner("Favicon hash", host.empty() ? t : host, "icon fingerprint \xe2\x86\x92 other servers with the same site (Shodan, FOFA, Censys)");
    if (host.empty()) { res->note("Give a domain or URL, e.g. example.com", BAD); return res; }
    std::string scheme = base.substr(0, base.find("://"));
    std::string root = scheme + "://" + host;
    // the page may point at its own icon; otherwise /favicon.ico
    std::vector<std::string> tries = {root + "/favicon.ico"};   // what Shodan hashes, so it comes first
    http::Resp icon, page;
    {
        Spinner sp("fetching " + host);
        page = http::get(base, 15, 800'000);
        std::string lb = str::lower(page.body);
        for (size_t p = lb.find("<link"); p != npos && tries.size() < 5; p = lb.find("<link", p + 5)) {
            size_t e = lb.find('>', p);
            if (e == npos) break;
            std::string tag = lb.substr(p, e - p), orig = page.body.substr(p, e - p);
            if (tag.find("icon") == npos || tag.find("rel=") == npos || tag.find("fluid-icon") != npos || tag.find("mask-icon") != npos) continue;
            size_t h = tag.find("href=");
            if (h == npos) continue;
            h += 5;
            char qc = orig[h];
            std::string href = (qc == '"' || qc == '\'') ? orig.substr(h + 1, orig.find(qc, h + 1) - h - 1) : orig.substr(h, orig.find_first_of(" >", h) - h);
            if (!href.empty() && !str::starts(href, "data:")) tries.push_back(http::urljoin(page.url.empty() ? base : page.url, str::replace_all(href, "&amp;", "&")));
        }
        for (auto& u : tries) {
            sp.update("icon " + u);
            auto r = http::get(u, 15, 2'000'000);
            std::string ct = str::lower(r.header("content-type"));
            if (r.ok() && r.body.size() > 16 && ct.find("text/html") == npos) { icon = r; icon.url = u; break; }
        }
    }
    bool cached = false;
    if (icon.body.empty()) {   // the site would not hand it over (bot wall, error page): DuckDuckGo keeps a copy of most sites' icons
        auto r = http::get("https://icons.duckduckgo.com/ip3/" + host + ".ico", 12, 2'000'000);
        std::string ct = str::lower(r.header("content-type"));
        if (r.ok() && r.body.size() > 64 && ct.find("text/html") == npos) { icon = r; icon.url = "https://icons.duckduckgo.com/ip3/" + host + ".ico"; cached = true; }
    }
    res->section("Site");
    res->kv("Host", host, ACCENT, root);
    if (page.status) res->kv("Page", "HTTP " + std::to_string(page.status) + (page.url.empty() ? "" : "  " + page.url));
    else res->kv("Page", "no answer" + (page.error.empty() ? std::string() : ": " + page.error), WARN);
    res->section("Favicon");
    if (icon.body.empty()) {
        res->kv("Icon", "no favicon found (tried " + std::to_string(tries.size()) + " place" + (tries.size() == 1 ? "" : "s") + ")", WARN);
        return res;
    }
    // Shodan's http.favicon.hash = mmh3 of base64 with a newline every 76 chars and one at the end
    std::string b = hashing::b64_encode(icon.body), wrapped;
    for (size_t i = 0; i < b.size(); i += 76) wrapped += b.substr(i, 76) + "\n";
    int32_t mh = mmh3_32(wrapped);
    std::string md5 = hashing::md5(icon.body), sh = std::to_string(mh);
    res->kv("Icon URL", icon.url, TEXT, icon.url);
    if (cached) res->note("The site itself would not hand over its icon, so this is DuckDuckGo's cached copy. It is usually the same file, but if a search finds nothing, the live icon may differ.", WARN);
    res->kv("Size", str::fmt_int((long long)icon.body.size()) + " bytes  " + icon.header("content-type"));
    res->kv("Shodan hash", sh, ACCENT, "https://www.shodan.io/search?query=http.favicon.hash%3A" + sh, true);
    res->kv("MD5", md5, TEXT, "", true);
    res->note("Servers that show the same icon usually run the same site or product: origin servers hidden behind Cloudflare, staging copies, phishing kits, or other installs of the same software.", DIM);
    std::string fofa = hashing::b64_encode("icon_hash=\"" + sh + "\"");
    res->pivots({{"Shodan", "https://www.shodan.io/search?query=http.favicon.hash%3A" + sh},
                 {"FOFA", "https://en.fofa.info/result?qbase64=" + q(fofa)},
                 {"Censys", "https://search.censys.io/search?resource=hosts&q=services.http.response.favicons.md5_hash%3A" + md5},
                 {"ZoomEye", "https://www.zoomeye.ai/searchResult?q=iconhash%3A%22" + sh + "%22"},
                 {"Open the icon", icon.url}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// 18. Tor relay lookup (Tor Project Onionoo, no key)
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr tor(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    auto res = std::make_shared<Result>("tor", t);
    banner("Tor relay lookup", t, "Tor Project Onionoo \xc2\xb7 relays & exit nodes");
    if (t.empty()) { res->note("Give an IP, relay fingerprint, nickname or contact text.", BAD); return res; }
    json J;
    {
        Spinner sp("Onionoo");
        J = http::get_json("https://onionoo.torproject.org/details?limit=40&search=" + q(t), 25);
    }
    // a search for an IP also matches longer IPs with the same start; keep exact ones when the input is an IP
    std::vector<const json*> rel;
    bool ip = is_ip(t);
    for (auto& r : jo(J, "relays")) {
        if (ip) {
            bool m = false;
            for (auto& a : jo(r, "or_addresses")) { std::string s = a.get<std::string>(); if (s.rfind(':') != npos) s = s.substr(0, s.rfind(':')); if (s == t || s == "[" + t + "]") m = true; }
            for (auto& a : jo(r, "exit_addresses")) if (a.get<std::string>() == t) m = true;
            if (!m) continue;
        }
        rel.push_back(&r);
    }
    res->section("Summary");
    if (!J.is_object()) { res->kv("Onionoo", "no answer, try again later", WARN); return res; }
    int exits = 0, running = 0;
    for (auto* r : rel) { for (auto& f : jo(*r, "flags")) if (f == "Exit") { exits++; break; } running += js(*r, "running") == "yes"; }
    if (rel.empty()) {
        res->kv("Result", ip ? "this IP is not a Tor relay or exit (in the last week)" : "no relay matches", OK);
        size_t d3 = t.rfind('.');
        if (ip && d3 != npos && t.find(':') == npos) {   // neighbours: hosting networks often run whole blocks of relays
            std::string net = t.substr(0, d3);
            json N = http::get_json("https://onionoo.torproject.org/details?search=" + q(net + ".") + "&limit=40&fields=nickname,or_addresses,exit_addresses,as_name,contact", 15);
            int n = 0, ex = 0;
            std::string as, nick;
            if (N.is_object())
                for (auto& r : jo(N, "relays")) {
                    bool same = false;
                    for (auto& a : jo(r, "or_addresses")) if (str::starts(a.get<std::string>(), net + ".")) same = true;
                    if (!same) continue;
                    n++;
                    if (!jo(r, "exit_addresses").empty()) ex++;
                    if (as.empty()) as = js(r, "as_name");
                    if (nick.empty()) nick = js(r, "nickname");
                }
            long long more = N.is_object() ? N.value("relays_truncated", 0LL) : 0;
            if (n) {
                res->kv("Same network (" + net + ".0/24)", std::to_string(n) + (more ? "+" : "") + " Tor relays" + (ex ? ", " + std::to_string(ex) + " of them exits" : "") +
                        (as.empty() ? "" : " · " + as) + ": traffic from this block is very often Tor", WARN, "https://metrics.torproject.org/rs.html#search/" + net + ".", true);
                if (!nick.empty()) res->note("Relay operators often run whole address blocks (e.g. " + nick + "). An address next to them can still be an ordinary server.", DIM);
            }
        }
    }
    else {
        res->kv("Relays", std::to_string(rel.size()) + (rel.size() >= 40 ? "+" : "") + "  (" + std::to_string(running) + " running)", ACCENT);
        if (exits) res->kv("Exit nodes", std::to_string(exits) + (ip ? ": traffic from this IP can be anyone using Tor" : ""), WARN, "", true);
    }
    for (size_t i = 0; i < rel.size() && i < 15; i++) {
        auto& r = *rel[i];
        std::string fp = js(r, "fingerprint");
        res->section(js(r, "nickname") + "  " + fp.substr(0, 8) + "\xe2\x80\xa6");
        std::string flags;
        for (auto& f : jo(r, "flags")) flags += (flags.empty() ? "" : " ") + f.get<std::string>();
        res->kv("Fingerprint", fp, TEXT, "https://metrics.torproject.org/rs.html#details/" + fp, true);
        res->kv("Status", js(r, "running") == "yes" ? "running" : "offline, last seen " + js(r, "last_seen"), js(r, "running") == "yes" ? OK : DIM);
        if (!flags.empty()) res->kv("Flags", flags, flags.find("Exit") != npos ? WARN : TEXT);
        std::string addrs;
        for (auto& a : jo(r, "or_addresses")) addrs += (addrs.empty() ? "" : "  ") + a.get<std::string>();
        if (!addrs.empty()) res->kv("Addresses", addrs, TEXT, "", true);
        std::string ex;
        for (auto& a : jo(r, "exit_addresses")) ex += (ex.empty() ? "" : "  ") + a.get<std::string>();
        if (!ex.empty()) res->kv("Exits from", ex);
        if (!js(r, "country_name").empty()) res->kv("Country", js(r, "country_name"));
        if (!js(r, "as").empty()) res->kv("Network", js(r, "as") + "  " + js(r, "as_name"));
        if (!js(r, "first_seen").empty()) res->kv("First seen", js(r, "first_seen"));
        if (!js(r, "platform").empty()) res->kv("Software", js(r, "platform"));
        if (!js(r, "contact").empty()) res->kv("Contact", one_line(js(r, "contact"), 160), TEXT, "", true);
        auto& fam = jo(r, "effective_family");
        if (fam.is_array() && fam.size() > 1) res->kv("Family", std::to_string(fam.size()) + " relays run by the same operator");
    }
    if (rel.size() > 15) res->note("+" + std::to_string(rel.size() - 15) + " more relays: open Relay Search below.");
    res->pivots({{"Tor Relay Search", "https://metrics.torproject.org/rs.html#search/" + q(t)},
                 {"ExoneraTor (was it a relay on a date?)", "https://metrics.torproject.org/exonerator.html"}});
    return res;
}

}  // namespace mod
