// ReconX — Sherlock + Maigret + Consensus lookup engine (port of v1 consensus.py).
#include "lookup.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "common.hpp"
#include "http.hpp"
#include "pool.hpp"

namespace lookup {

Cfg CFG;

const char* st_name(St s) {
    switch (s) {
        case FOUND: return "found";
        case NOT_FOUND: return "none";
        case UNKNOWN: return "unknown";
        case BLOCKED: return "blocked";
        case LIMITED: return "limited";
        case ERR: return "error";
        case SKIPPED: return "skipped";
        case FALSE_POS: return "false_positive";
    }
    return "?";
}

static const char* SHERLOCK_RAW = "https://raw.githubusercontent.com/sherlock-project/sherlock/master/sherlock_project/resources/data.json";
static const char* MAIGRET_RAW = "https://raw.githubusercontent.com/soxoj/maigret/main/maigret/resources/data.json";
static const char* REPO_RAW = "https://raw.githubusercontent.com/OSINT-Experts-Society/Consensus-OSINT/main/consensus_osint/data/";

static std::string data_dir() { return fsx::join(fsx::app_dir(), "data"); }

// ── regex (Python flavour → ECMAScript) ────────────────────────────────────
static std::mutex g_rx_mx;
static std::unordered_map<std::string, std::shared_ptr<std::regex>> g_rx;

static std::shared_ptr<std::regex> compile(std::string p, bool icase, bool dotall) {
    std::string key = std::string(icase ? "i" : "-") + (dotall ? "s" : "-") + p;
    {
        std::lock_guard<std::mutex> g(g_rx_mx);
        auto it = g_rx.find(key);
        if (it != g_rx.end()) return it->second;
    }
    // leading inline flags
    while (str::starts(p, "(?")) {
        size_t e = p.find(')');
        if (e == std::string::npos) break;
        std::string fl = p.substr(2, e - 2);
        if (fl.empty() || fl.find_first_not_of("imsux") != std::string::npos) break;
        if (fl.find('i') != std::string::npos) icase = true;
        if (fl.find('s') != std::string::npos) dotall = true;
        p = p.substr(e + 1);
    }
    std::string o;
    bool in_class = false;
    for (size_t i = 0; i < p.size(); i++) {
        char ch = p[i];
        if (ch == '\\' && i + 1 < p.size()) {
            char n = p[i + 1];
            if (n == 'Z') o += "$";
            else if (n == 'A') o += "^";
            else { o += ch; o += n; }
            i++;
            continue;
        }
        if (in_class) {
            if (ch == ']') in_class = false;
            o += ch;
            continue;
        }
        if (ch == '[') { in_class = true; o += ch; if (i + 1 < p.size() && p[i + 1] == ']') { o += ']'; i++; } continue; }
        if (ch == '(' && p.compare(i, 4, "(?P<") == 0) {
            size_t e = p.find('>', i);
            if (e != std::string::npos) { o += "("; i = e; continue; }
        }
        if (ch == '(' && p.compare(i, 3, "(?<") == 0 && i + 3 < p.size() && p[i + 3] != '=' && p[i + 3] != '!') {
            size_t e = p.find('>', i);
            if (e != std::string::npos) { o += "("; i = e; continue; }
        }
        if (ch == '.' && dotall) { o += "[\\s\\S]"; continue; }
        o += ch;
    }
    std::shared_ptr<std::regex> rx;
    try {
        auto fl = std::regex::ECMAScript | std::regex::optimize;
        if (icase) fl |= std::regex::icase;
        rx = std::make_shared<std::regex>(o, fl);
    } catch (...) {
        rx = nullptr;
    }
    std::lock_guard<std::mutex> g(g_rx_mx);
    g_rx[key] = rx;
    return rx;
}

// returns 1 match, 0 no match, -1 pattern unusable
static int rx_search(const std::string& pat, const std::string& text, bool icase, bool dotall, std::string* g1 = nullptr) {
    auto rx = compile(pat, icase, dotall);
    if (!rx) return -1;
    const std::string& t = text.size() > 300'000 ? text.substr(0, 300'000) : text;
    try {
        std::smatch m;
        if (!std::regex_search(t, m, *rx)) return 0;
        if (g1) *g1 = m.size() > 1 && m[1].matched ? m[1].str() : m[0].str();
        return 1;
    } catch (...) {
        return -1;
    }
}

bool py_search(const std::string& pattern, const std::string& text, std::string* group1, bool icase) {
    return rx_search(pattern, text, icase, true, group1) == 1;
}

static std::string rx_escape(const std::string& s) {
    std::string o;
    for (char ch : s) {
        if (!isalnum((unsigned char)ch) && ch != '_' && (unsigned char)ch < 0x80) o += '\\';
        o += ch;
    }
    return o;
}

// ── error / bot-wall pages ─────────────────────────────────────────────────
static const std::vector<std::pair<std::string, St>> MARKERS = {
    {"<title>Attention Required! | Cloudflare</title>", BLOCKED}, {"<title>Just a moment", BLOCKED},
    {"Please stand by, while we are checking your browser", BLOCKED}, {"Checking your browser before accessing", BLOCKED},
    {"This website is using a security service to protect itself from online attacks.", BLOCKED},
    {"/cdn-cgi/challenge-platform/h/b/orchestrate/chl_page", BLOCKED}, {"<span id=\"challenge-error-text\">", BLOCKED},
    {"AwsWafIntegration.forceRefreshToken", BLOCKED}, {"Object.defineProperty(r,\"perimeterxIdentifiers\"", BLOCKED},
    {"Incapsula incident ID", BLOCKED}, {"<title>Client Challenge</title>", BLOCKED}, {"<title>DDoS-Guard</title>", BLOCKED},
    {"SlardarWAF", BLOCKED}, {"/.within.website/x/", BLOCKED}, {"window.POW_CHALLENGE_DATA", BLOCKED},
    {"<title>Vercel Security Checkpoint</title>", BLOCKED}, {"Generated by cloudfront (CloudFront)", BLOCKED},
    {"unusual traffic from your computer network", LIMITED}, {"<title>Access denied</title>", BLOCKED},
    {"<title>403 Forbidden</title>", BLOCKED}, {"captcha-delivery.com", BLOCKED}, {"<title>Human Verification</title>", BLOCKED},
    {"<title>Are you a robot?</title>", BLOCKED}, {"<title>Verifying your browser", BLOCKED},
    {"Checking if the site connection is secure", BLOCKED}, {"<title>Access Denied</title>", BLOCKED},
};
static const std::set<int> REJECTED = {400, 405, 406, 409, 415, 422, 423};
static const std::vector<std::string> SOFT404 = {"not found", "not exist", "no such user", "no such page", "nothing here", "404",
                                                 "nicht gefunden", "introuvable", "no encontrad", "não encontrad", "не найден"};

static bool error_page(const std::string& text, int status, const std::vector<std::string>& fail_flags, bool ignore_403, St& out) {
    for (auto& f : fail_flags)
        if (!f.empty() && text.find(f) != std::string::npos) { out = UNKNOWN; return true; }
    for (auto& m : MARKERS)
        if (text.find(m.first) != std::string::npos) { out = m.second; return true; }
    if (status == 403 && !ignore_403) { out = BLOCKED; return true; }
    if (status == 401 || status == 999) { out = BLOCKED; return true; }
    if (status == 429) { out = LIMITED; return true; }
    if (status >= 500) { out = UNKNOWN; return true; }
    return false;
}

static std::string heading(const std::string& text, const std::string& tag) {
    std::string low = str::lower(text.substr(0, 20000));
    size_t i = low.find("<" + tag);
    if (i == std::string::npos) return "";
    size_t j = low.find('>', i);
    if (j == std::string::npos) return "";
    size_t k = low.find("</" + tag, j);
    if (k == std::string::npos) return "";
    return str::trim(low.substr(j + 1, k - j - 1));
}

static bool soft_404(const std::string& text, const std::string& user) {
    std::string head = heading(text, "title") + " | " + heading(text, "h1");
    if (!user.empty()) head = str::replace_all(head, str::lower(user), " ");
    std::string t = head;
    while (!t.empty() && (t.back() == ' ' || t.back() == '|')) t.pop_back();
    while (!t.empty() && (t[0] == ' ' || t[0] == '|')) t.erase(0, 1);
    if (t.empty()) return false;
    for (auto& p : SOFT404)
        if (head.find(p) != std::string::npos) return true;
    return false;
}

static bool any_in(const std::vector<std::string>& needles, const std::string& hay) {
    for (auto& n : needles)
        if (!n.empty() && hay.find(n) != std::string::npos) return true;
    return false;
}

// ── database ───────────────────────────────────────────────────────────────
struct Detect {
    std::vector<std::string> types;
    std::vector<std::string> found_strings, missing_strings;
    std::vector<int> found_status, missing_status;
    std::string contract;
};
struct Sher {
    std::vector<std::string> types, msgs;
    std::vector<int> codes;
};
struct Site {
    std::string id, name, url, url_probe, method = "GET", payload_format, regex_check, category, source, strip_chars;
    std::vector<std::pair<std::string, std::string>> headers;
    json payload;
    bool nsfw = false, follow = true, weak = false, ignore_403 = false, sherlock = false, maigret = false;
    int rank = 0;
    int m_rank = 0;                       // Maigret's popularity rank (alexaRank), for the fast scope
    std::vector<std::string> m_errors;    // Maigret: text that means "this check could not run"
    std::vector<std::string> fail_flags;
    Detect d;
    Sher sh;
};
struct DB {
    std::vector<Site> sites;
    std::vector<json> rules;
    std::string built = "unknown";
    int n_sherlock = 0, n_maigret = 0;
};

static std::shared_future<std::shared_ptr<DB>> g_db;
static std::mutex g_db_mx;

static std::vector<std::string> str_list(const json& v) {
    std::vector<std::string> o;
    if (v.is_string()) o.push_back(v.get<std::string>());
    else if (v.is_array())
        for (auto& x : v)
            if (x.is_string()) o.push_back(x.get<std::string>());
    return o;
}
static std::vector<int> int_list(const json& v) {
    std::vector<int> o;
    if (v.is_number_integer()) o.push_back(v.get<int>());
    else if (v.is_array())
        for (auto& x : v)
            if (x.is_number_integer()) o.push_back(x.get<int>());
    return o;
}
static std::string sval(const json& o, const char* k) {
    if (!o.is_object()) return "";
    auto it = o.find(k);
    return it != o.end() && it->is_string() ? it->get<std::string>() : "";
}
static bool bval(const json& o, const char* k, bool def = false) {
    if (!o.is_object()) return def;
    auto it = o.find(k);
    return it != o.end() && it->is_boolean() ? it->get<bool>() : def;
}
static bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

static std::string norm(std::string u) {
    u = str::lower(u);
    u = str::replace_all(u, "https://", "");
    u = str::replace_all(u, "http://", "");
    u = str::replace_all(u, "www.", "");
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

static std::shared_ptr<DB> load_db() {
    auto db = std::make_shared<DB>();
    std::unordered_set<std::string> seen;
    std::string dd = data_dir();
    std::string sh = fsx::read(fsx::join(dd, "sherlock\\data.json"));
    if (!sh.empty()) {
        json j = json::parse(sh, nullptr, false);
        if (j.is_object()) {
            for (auto it = j.begin(); it != j.end(); ++it) {
                const json& e = it.value();
                if (!e.is_object() || !e.contains("url") || !e["url"].is_string()) continue;
                Site s;
                s.sherlock = true;
                s.source = "sherlock";
                s.name = it.key();
                s.id = "sherlock-" + str::lower(it.key());
                s.url = str::replace_all(e["url"].get<std::string>(), "{}", "{username}");
                s.url_probe = str::replace_all(sval(e, "urlProbe"), "{}", "{username}");
                std::string m = str::upper(sval(e, "request_method"));
                s.method = m.empty() ? "GET" : m;
                if (e.contains("headers") && e["headers"].is_object())
                    for (auto h = e["headers"].begin(); h != e["headers"].end(); ++h)
                        if (h.value().is_string()) s.headers.push_back({h.key(), h.value().get<std::string>()});
                if (e.contains("request_payload") && !e["request_payload"].is_null()) {
                    std::string p = str::replace_all(e["request_payload"].dump(), "{}", "{username}");
                    s.payload = json::parse(p, nullptr, false);
                }
                s.regex_check = sval(e, "regexCheck");
                s.nsfw = bval(e, "isNSFW");
                s.sh.types = str_list(e.value("errorType", json()));
                s.sh.msgs = str_list(e.value("errorMsg", json()));
                s.sh.codes = int_list(e.value("errorCode", json()));
                s.follow = std::find(s.sh.types.begin(), s.sh.types.end(), "response_url") == s.sh.types.end();
                std::string k = norm(s.url_probe.empty() ? s.url : s.url_probe);
                if (seen.count(k)) continue;
                seen.insert(k);
                seen.insert("page:" + norm(s.url));
                db->sites.push_back(std::move(s));
                db->n_sherlock++;
            }
        }
    }
    for (const char* fn : {"sites_wmn.json", "sites.json", "sites_fediverse.json"}) {
        std::string raw = fsx::read(fsx::join(dd, std::string("consensus\\") + fn));
        if (raw.empty()) continue;
        json d = json::parse(raw, nullptr, false);
        raw.clear();
        raw.shrink_to_fit();
        if (!d.is_object()) continue;
        if (d.contains("built") && d["built"].is_string()) db->built = d["built"].get<std::string>();
        if (!d.contains("sites") || !d["sites"].is_array()) continue;
        for (auto& e : d["sites"]) {
            if (bval(e, "disabled")) continue;
            std::string idt = sval(e, "id_type");
            if (!idt.empty() && idt != "username") continue;
            if (!e.contains("url") || !e["url"].is_string()) continue;
            Site s;
            s.source = "consensus";
            s.id = sval(e, "id");
            s.name = sval(e, "name");
            if (s.name.empty()) s.name = s.id;
            s.url = e["url"].get<std::string>();
            s.url_probe = sval(e, "url_probe");
            std::string k = norm(s.url_probe.empty() ? s.url : s.url_probe);
            if (seen.count(k) || seen.count("page:" + norm(s.url))) continue;
            seen.insert(k);
            std::string m = str::upper(sval(e, "method"));
            s.method = m.empty() ? "GET" : m;
            if (e.contains("headers") && e["headers"].is_object())
                for (auto h = e["headers"].begin(); h != e["headers"].end(); ++h)
                    if (h.value().is_string()) s.headers.push_back({h.key(), h.value().get<std::string>()});
            if (e.contains("payload") && !e["payload"].is_null()) s.payload = e["payload"];
            s.payload_format = sval(e, "payload_format");
            s.regex_check = sval(e, "regex_check");
            s.category = sval(e, "category");
            s.strip_chars = sval(e, "strip_chars");
            s.nsfw = bval(e, "nsfw");
            s.follow = bval(e, "follow_redirects", true);
            s.weak = bval(e, "weak");
            s.ignore_403 = bval(e, "ignore_403");
            if (e.contains("rank") && e["rank"].is_number_integer()) s.rank = e["rank"].get<int>();
            if (e.contains("fail_flags") && e["fail_flags"].is_object())
                for (auto f = e["fail_flags"].begin(); f != e["fail_flags"].end(); ++f) s.fail_flags.push_back(f.key());
            if (e.contains("detect") && e["detect"].is_object()) {
                const json& dt = e["detect"];
                s.d.types = str_list(dt.value("type", json()));
                s.d.found_strings = str_list(dt.value("found_strings", json()));
                s.d.missing_strings = str_list(dt.value("missing_strings", json()));
                s.d.found_status = int_list(dt.value("found_status", json()));
                s.d.missing_status = int_list(dt.value("missing_status", json()));
                s.d.contract = sval(dt, "contract");
            }
            if (s.d.types.empty()) s.d.types.push_back("status_code");
            db->sites.push_back(std::move(s));
        }
    }
    // Maigret (MIT, github.com/soxoj/maigret): ~16,000 sites. Most are forums and wikis that
    // share an engine template (XenForo, phpBB, MediaWiki …); a site's own fields override it.
    // Loaded after Sherlock and Consensus, so it adds the sites they do not already cover.
    std::string mg = fsx::read(fsx::join(dd, "maigret\\data.json"));
    if (mg.empty()) {   // a copy that updated itself has the new exe but not this file yet
        auto r = http::get(MAIGRET_RAW, 90, 40'000'000);
        if (r.ok() && json::parse(r.body, nullptr, false).is_object()) {
            fsx::mkdirs(fsx::join(dd, "maigret"));
            fsx::write(fsx::join(dd, "maigret\\data.json"), r.body);
            mg = r.body;
        }
    }
    if (!mg.empty()) {
        json j = json::parse(mg, nullptr, false);
        mg.clear();
        mg.shrink_to_fit();
        if (j.is_object() && j.contains("sites") && j["sites"].is_object()) {
            const json engines = j.contains("engines") && j["engines"].is_object() ? j["engines"] : json::object();
            for (auto it = j["sites"].begin(); it != j["sites"].end(); ++it) {
                if (!it.value().is_object()) continue;
                json e = json::object();
                std::string eng = sval(it.value(), "engine");
                if (!eng.empty() && engines.contains(eng) && engines[eng].is_object() && engines[eng].contains("site") &&
                    engines[eng]["site"].is_object())
                    e = engines[eng]["site"];
                for (auto f = it.value().begin(); f != it.value().end(); ++f) e[f.key()] = f.value();
                if (bval(e, "disabled")) continue;
                std::string idt = sval(e, "type");
                if (!idt.empty() && idt != "username") continue;   // numeric ids (vk_id, gaia_id …)
                if (e.contains("protection") && e["protection"].is_array() && !e["protection"].empty()) continue;   // needs a real browser
                std::string url = sval(e, "url");
                if (url.empty()) continue;
                std::string main_url = sval(e, "urlMain");
                while (!main_url.empty() && main_url.back() == '/') main_url.pop_back();
                std::string sub = sval(e, "urlSubpath");
                auto expand = [&](std::string u) {
                    u = str::replace_all(u, "{urlMain}", main_url);
                    u = str::replace_all(u, "{urlSubpath}", sub);
                    return u;
                };
                url = expand(url);
                if (url.find("{username}") == std::string::npos || url.find('{') != url.find("{username}")) continue;
                Site s;
                s.maigret = true;
                s.source = "maigret";
                s.name = it.key();
                s.id = "maigret-" + str::lower(it.key());
                s.url = url;
                s.url_probe = expand(sval(e, "urlProbe"));
                std::string k = norm(s.url_probe.empty() ? s.url : s.url_probe);
                if (seen.count(k) || seen.count("page:" + norm(s.url))) continue;
                seen.insert(k);
                seen.insert("page:" + norm(s.url));
                std::string ct = sval(e, "checkType");
                if (ct != "message" && ct != "response_url") ct = "status_code";
                bool head = bval(e, "requestHeadOnly");
                if (head && ct == "message") ct = "status_code";   // a HEAD answer has no text to read
                std::string m = str::upper(sval(e, "requestMethod"));
                s.method = head ? "HEAD" : m.empty() ? "GET" : m;
                if (e.contains("headers") && e["headers"].is_object())
                    for (auto h = e["headers"].begin(); h != e["headers"].end(); ++h)
                        if (h.value().is_string()) s.headers.push_back({h.key(), h.value().get<std::string>()});
                if (e.contains("requestPayload") && !e["requestPayload"].is_null()) s.payload = e["requestPayload"];
                s.regex_check = sval(e, "regexCheck");
                s.ignore_403 = bval(e, "ignore403");
                for (auto& t : str_list(e.value("tags", json()))) {
                    if (t == "nsfw" || t == "porn") s.nsfw = true;
                    if (s.category.empty() && t.size() > 2) s.category = t;   // first topic tag; country codes are 2 letters
                }
                if (e.contains("alexaRank") && e["alexaRank"].is_number_integer()) s.m_rank = e["alexaRank"].get<int>();
                if (e.contains("errors") && e["errors"].is_object())
                    for (auto x = e["errors"].begin(); x != e["errors"].end(); ++x) s.m_errors.push_back(x.key());
                s.d.types = {ct};
                if (ct == "message") {
                    s.d.found_strings = str_list(e.value("presenseStrs", json()));
                    s.d.missing_strings = str_list(e.value("absenceStrs", json()));
                }
                s.follow = ct != "response_url";
                db->sites.push_back(std::move(s));
                db->n_maigret++;
            }
        }
    }
    std::string rr = fsx::read(fsx::join(dd, "consensus\\rules.json"));
    if (!rr.empty()) {
        json j = json::parse(rr, nullptr, false);
        if (j.is_object() && j.contains("rules") && j["rules"].is_array())
            for (auto& r : j["rules"]) db->rules.push_back(r);
    }
    return db;
}

void preload() {
    std::lock_guard<std::mutex> g(g_db_mx);
    if (!g_db.valid()) g_db = std::async(std::launch::async, load_db).share();
}

static std::shared_ptr<DB> db() {
    preload();
    std::shared_future<std::shared_ptr<DB>> f;
    {
        std::lock_guard<std::mutex> g(g_db_mx);
        f = g_db;
    }
    return f.get();
}

Stats stats() {
    auto d = db();
    Stats s;
    s.sites = (int)d->sites.size();
    s.sherlock = d->n_sherlock;
    s.maigret = d->n_maigret;
    s.consensus = s.sites - s.sherlock - s.maigret;
    for (auto& r : d->rules) {
        std::string k = sval(r, "kind");
        if (k == "username") s.user_rules++;
        else if (k == "email" && !bval(r, "loud")) s.email_rules++;
    }
    s.built = d->built;
    return s;
}

std::vector<std::string> update() {
    std::vector<std::string> got;
    std::string dd = data_dir();
    fsx::mkdirs(fsx::join(dd, "consensus"));
    fsx::mkdirs(fsx::join(dd, "sherlock"));
    for (const char* fn : {"sites.json", "sites_wmn.json", "sites_fediverse.json", "rules.json"}) {
        auto r = http::get(std::string(REPO_RAW) + fn, 90, 80'000'000);
        if (!r.ok()) continue;
        json j = json::parse(r.body, nullptr, false);
        if (!j.is_object()) continue;
        if (fsx::write(fsx::join(dd, std::string("consensus\\") + fn), r.body)) got.push_back(fn);
    }
    auto r = http::get(SHERLOCK_RAW, 60, 8'000'000);
    if (r.ok() && json::parse(r.body, nullptr, false).is_object() && fsx::write(fsx::join(dd, "sherlock\\data.json"), r.body))
        got.push_back("sherlock data.json");
    auto mr = http::get(MAIGRET_RAW, 90, 40'000'000);
    if (mr.ok() && json::parse(mr.body, nullptr, false).is_object()) {
        fsx::mkdirs(fsx::join(dd, "maigret"));
        if (fsx::write(fsx::join(dd, "maigret\\data.json"), mr.body)) got.push_back("maigret data.json");
    }
    {
        std::lock_guard<std::mutex> g(g_db_mx);
        g_db = std::shared_future<std::shared_ptr<DB>>();
    }
    preload();
    return got;
}

// ── site checks ────────────────────────────────────────────────────────────
static json subst(const json& v, const std::string& user) {
    if (v.is_string()) return str::replace_all(v.get<std::string>(), "{username}", user);
    if (v.is_object()) {
        json o = json::object();
        for (auto it = v.begin(); it != v.end(); ++it) o[it.key()] = subst(it.value(), user);
        return o;
    }
    if (v.is_array()) {
        json o = json::array();
        for (auto& x : v) o.push_back(subst(x, user));
        return o;
    }
    return v;
}

static std::string jstr(const json& v) { return v.is_string() ? v.get<std::string>() : v.dump(); }

static St api_contract(const std::string& contract, int status, const std::string& text, const std::string& user) {
    if (status == 404) return NOT_FOUND;
    if (status != 200) return UNKNOWN;
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) return UNKNOWN;
    std::string u = str::lower(user);
    auto eq = [&](const json& o, const char* k) {
        return o.is_object() && o.contains(k) && !o[k].is_null() && str::lower(jstr(o[k])) == u;
    };
    if (contract == "discourse") return j.is_object() && eq(j.value("user", json()), "username") ? FOUND : UNKNOWN;
    if (contract == "mediawiki") {
        if (j.is_object() && j.contains("query") && j["query"].is_object() && j["query"].contains("users") &&
            j["query"]["users"].is_array() && j["query"]["users"].size() == 1) {
            const json& us = j["query"]["users"][0];
            if (us.is_object() && us.contains("missing") && !us.contains("userid")) return NOT_FOUND;
            if (us.is_object() && us.contains("userid") && !us["userid"].is_null()) return FOUND;
        }
        return UNKNOWN;
    }
    if (contract == "gitlab") {
        if (!j.is_array()) return UNKNOWN;
        for (auto& x : j)
            if (eq(x, "username")) return FOUND;
        return NOT_FOUND;
    }
    if (contract == "lemmy") {
        if (j.is_object() && j.contains("person_view") && j["person_view"].is_object())
            return eq(j["person_view"].value("person", json()), "name") ? FOUND : UNKNOWN;
        return UNKNOWN;
    }
    if (contract == "gitea" || contract == "mastodon") return eq(j, "login") || eq(j, "username") ? FOUND : UNKNOWN;
    return str::lower(text).find(u) != std::string::npos ? FOUND : UNKNOWN;
}

static const std::vector<std::string> SHERLOCK_WAF = {
    ".loading-spinner{visibility:hidden}body.no-js .challenge-running{display:none}", "<span id=\"challenge-error-text\">",
    "AwsWafIntegration.forceRefreshToken", "{return l.onPageView}}),Object.defineProperty(r,\"perimeterxIdentifiers\"",
    "<title>Just a moment", "<title>Attention Required! | Cloudflare</title>"};

static St eval_sherlock(const Sher& sh, int status, const std::string& text) {
    if (any_in(SHERLOCK_WAF, text)) return BLOCKED;
    if (status == 429) return LIMITED;
    std::vector<std::string> types = sh.types.empty() ? std::vector<std::string>{"status_code"} : sh.types;
    bool have = false;
    St verdict = UNKNOWN;
    for (auto& t : types) {
        St v;
        if (t == "message") v = any_in(sh.msgs, text) ? NOT_FOUND : FOUND;
        else if (t == "status_code") v = (has(sh.codes, status) || status >= 300 || status < 200) ? NOT_FOUND : FOUND;
        else if (t == "response_url") v = (status >= 200 && status < 300) ? FOUND : NOT_FOUND;
        else v = UNKNOWN;
        if (v == NOT_FOUND) return NOT_FOUND;
        if (!have) { verdict = v; have = true; }
    }
    return verdict;
}

// Maigret's own rules: a profile exists when a "presence" string shows up (or none are listed)
// and no "absence" string does; status_code / response_url sites want a plain 2xx answer.
static St eval_maigret(const Site& s, int status, const std::string& text) {
    if (any_in(SHERLOCK_WAF, text)) return BLOCKED;
    if (status == 429) return LIMITED;
    for (auto& e : s.m_errors)
        if (!e.empty() && text.find(e) != std::string::npos) return UNKNOWN;   // login wall, captcha, rate limit
    if (status == 403 && !s.ignore_403) return BLOCKED;
    if (status >= 500 || status == 0) return UNKNOWN;
    const std::string t = s.d.types.empty() ? std::string("status_code") : s.d.types[0];
    if (t == "message") {
        if (any_in(s.d.missing_strings, text)) return NOT_FOUND;
        if (!s.d.found_strings.empty() && !any_in(s.d.found_strings, text)) return NOT_FOUND;
        if (s.d.found_strings.empty() && str::trim(text).empty()) return UNKNOWN;
        return FOUND;
    }
    return status >= 200 && status < 300 ? FOUND : NOT_FOUND;
}

static St evaluate(const Site& s, int status, const std::string& text, const std::string& user) {
    if (s.sherlock) return eval_sherlock(s.sh, status, text);
    if (s.maigret) return eval_maigret(s, status, text);
    const Detect& d = s.d;
    if (d.types.size() == 1 && d.types[0] == "profile_api") return api_contract(d.contract, status, text, user);
    St err;
    if (error_page(text, status, s.fail_flags, s.ignore_403 || has(d.missing_status, 403), err)) return err;
    std::vector<std::string> fs, ms;
    for (auto& x : d.found_strings) fs.push_back(str::replace_all(x, "{username}", user));
    for (auto& x : d.missing_strings) ms.push_back(str::replace_all(x, "{username}", user));
    const auto& fst = d.found_status;
    const auto& mst = d.missing_status;
    if (REJECTED.count(status) && !has(mst, status) && !has(fst, status)) return UNKNOWN;
    bool any_nf = false, any_unk = false;
    bool ok2xx = status >= 200 && status < 300;
    for (auto& t : d.types) {
        if (t == "wmn") {
            bool ok = !fst.empty() ? has(fst, status) : ok2xx;
            bool hf = fs.empty() ? true : any_in(fs, text);
            bool hm = ms.empty() ? false : any_in(ms, text);
            if (ok && hf && !hm) {}
            else if (hm || (!mst.empty() && has(mst, status)) || (ok && !fs.empty() && !hf)) any_nf = true;
            else any_unk = true;
        } else if (t == "message") {
            if (any_in(ms, text)) any_nf = true;
            else if (status >= 300 && status < 400 && !(!fs.empty() && any_in(fs, text))) any_unk = true;
            else if (!fs.empty() && !any_in(fs, text)) any_nf = true;
            else if (fs.empty()) {
                bool nonascii = false;
                for (unsigned char ch : user) if (ch > 127) nonascii = true;
                if (nonascii && text.find(user) == std::string::npos) any_nf = true;
            }
        } else if (t == "response_url") {
            if (!(ok2xx && (fs.empty() || any_in(fs, text)))) any_nf = true;
        } else {
            if (ok2xx && !has(mst, status)) {
                if (!ms.empty() && any_in(ms, text)) any_nf = true;
                else if (!fs.empty() && !any_in(fs, text)) any_nf = true;
            } else any_nf = true;
        }
    }
    if (any_nf) return NOT_FOUND;
    if (any_unk) return UNKNOWN;
    bool positive = !fs.empty() && any_in(fs, text);
    if (!positive) {
        if (str::trim(text).empty() && s.method != "HEAD") return UNKNOWN;
        if (soft_404(text, user)) return NOT_FOUND;
        if (ms.empty() && s.method != "HEAD" && str::lower(text).find(str::lower(user)) == std::string::npos) return UNKNOWN;
    }
    return FOUND;
}

struct SiteRes {
    St st;
    std::string url;
    bool weak;
};

static SiteRes check_site(const Site& s, const std::string& user) {
    if (!s.regex_check.empty()) {
        if (rx_search(s.regex_check, user, false, false) == 0) return {SKIPPED, "", false};
    }
    std::string u = user;
    for (char ch : s.strip_chars) u = str::replace_all(u, std::string(1, ch), "");
    std::string qu = str::urlenc(u, "@._-~");
    std::string probe = str::replace_all(s.url_probe.empty() ? s.url : s.url_probe, "{username}", qu);
    std::string profile = str::replace_all(s.url, "{username}", qu);
    http::Req rq;
    rq.url = probe;
    rq.method = s.method;
    rq.headers = s.headers;
    if (!s.payload.is_null() && !s.payload.is_discarded()) {
        json p = subst(s.payload, u);
        if (p.is_object() && s.payload_format == "simple") {
            std::string b;
            for (auto it = p.begin(); it != p.end(); ++it) {
                if (!b.empty()) b += "&";
                b += http::q(it.key()) + "=" + http::q(jstr(it.value()));
            }
            rq.body = b;
            rq.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
        } else if (p.is_object() || p.is_array()) {
            rq.body = p.dump();
            rq.headers.push_back({"Content-Type", "application/json"});
        } else
            rq.body = jstr(p);
    }
    bool resp_url = std::find(s.d.types.begin(), s.d.types.end(), "response_url") != s.d.types.end();
    rq.follow = s.follow && !resp_url;
    rq.timeout = CFG.timeout;
    rq.limit = 400'000;
    auto r = http::request(rq);
    if (r.status == 0) return {ERR, profile, false};
    St st = evaluate(s, r.status, r.body, u);
    bool weak = s.weak;
    if (st == FOUND && !s.sherlock && s.d.types.size() == 1 && s.d.types[0] == "message" && s.d.found_strings.empty() &&
        str::lower(r.body).find(str::lower(u)) == std::string::npos)
        weak = true;
    return {st, profile, weak};
}

// ── request rules ──────────────────────────────────────────────────────────
static const json* walk(const json& obj, const json& path) {
    const json* cur = &obj;
    if (!path.is_array()) return nullptr;
    for (auto& k : path) {
        if (k.is_number_integer() && cur->is_array()) {
            long long i = k.get<long long>(), n = (long long)cur->size();
            if (i < 0) i += n;
            if (i < 0 || i >= n) return nullptr;
            cur = &(*cur)[(size_t)i];
        } else if (k.is_string() && cur->is_object() && cur->contains(k.get<std::string>())) {
            cur = &(*cur)[k.get<std::string>()];
        } else
            return nullptr;
    }
    return cur;
}

static bool truthy(const json& v) {
    if (v.is_null()) return false;
    if (v.is_string()) return !v.get<std::string>().empty();
    if (v.is_array() || v.is_object()) return !v.empty();
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0.0;
    return true;
}

static St rule_eval(const json& det, std::string text, int status, const std::string& kind, const std::string& query) {
    std::string dtype = sval(det, "type");
    if (dtype.empty()) dtype = "status_code";
    auto fs = str_list(det.value("found_strings", json()));
    auto ms = str_list(det.value("missing_strings", json()));
    auto fst = int_list(det.value("found_status", json()));
    auto mst = int_list(det.value("missing_status", json()));
    bool strict = bval(det, "strict"), icase = bval(det, "ignore_case");
    bool status_ok = (strict && !fst.empty()) ? has(fst, status) : ((status >= 200 && status < 300) || has(fst, status));
    if (icase && dtype != "json") {
        text = str::lower(text);
        for (auto& x : fs) x = str::lower(x);
        for (auto& x : ms) x = str::lower(x);
    }
    auto evidence_only = [&]() -> St {
        if (str::trim(text).empty()) return UNKNOWN;
        if (kind == "username") {
            if (soft_404(text, query)) return NOT_FOUND;
            return (str::lower(text).find(str::lower(query)) != std::string::npos || !ms.empty()) ? FOUND : UNKNOWN;
        }
        return UNKNOWN;
    };
    if (dtype == "json") {
        if (has(mst, status)) return NOT_FOUND;
        json body = json::parse(text, nullptr, false);
        if (body.is_discarded()) return UNKNOWN;
        json jf = det.value("json_found_path", json::array()), jm = det.value("json_missing_path", json::array());
        if (jf.is_null()) jf = json::array();
        if (jm.is_null()) jm = json::array();
        if (!jm.empty()) {
            const json* v = walk(body, jm);
            if (v && (det.contains("json_missing_value") ? *v == det["json_missing_value"] : truthy(*v))) return NOT_FOUND;
        }
        if (!jf.empty()) {
            const json* v = walk(body, jf);
            if (v && (det.contains("json_found_value") ? *v == det["json_found_value"] : truthy(*v)))
                return status_ok ? FOUND : UNKNOWN;
            return (strict || !v) ? UNKNOWN : NOT_FOUND;
        }
        if (!jm.empty()) return (status_ok && walk(body, jm)) ? FOUND : UNKNOWN;
        return UNKNOWN;
    }
    if (dtype == "status_code") {
        if (has(mst, status)) return NOT_FOUND;
        if (status_ok) return evidence_only();
        if (status >= 500 || REJECTED.count(status) || kind == "email") return UNKNOWN;
        return NOT_FOUND;
    }
    if (has(mst, status)) return NOT_FOUND;
    std::vector<bool> hits;
    for (auto& s : fs) hits.push_back(text.find(s) != std::string::npos);
    for (auto& pat : str_list(det.value("found_regex", json()))) {
        int r = rx_search(pat, text, icase, true);
        if (r >= 0) hits.push_back(r == 1);
    }
    bool matched = false;
    if (!hits.empty()) {
        if (sval(det, "match") == "all") matched = std::all_of(hits.begin(), hits.end(), [](bool b) { return b; });
        else matched = std::any_of(hits.begin(), hits.end(), [](bool b) { return b; });
    }
    bool neg = any_in(ms, text);
    for (auto& pat : str_list(det.value("missing_regex", json())))
        if (!neg && rx_search(pat, text, icase, true) == 1) neg = true;
    if (matched && status_ok && bval(det, "found_first")) return FOUND;
    if (neg) return NOT_FOUND;
    if (!hits.empty()) return matched ? (status_ok ? FOUND : UNKNOWN) : (strict ? UNKNOWN : NOT_FOUND);
    return status_ok ? evidence_only() : UNKNOWN;
}

using PH = std::vector<std::pair<std::string, std::string>>;

static PH placeholders(const std::string& q) {
    std::string norm = str::lower(str::trim(q));
    PH m;
    for (const char* k : {"query", "username", "user", "email", "phone"}) {
        std::string K = k;
        m.push_back({K + "_re_lower", rx_escape(str::lower(q))});
        m.push_back({K + "_lower", str::lower(q)});
        m.push_back({K + "_upper", str::upper(q)});
        m.push_back({K + "_re", rx_escape(q)});
        m.push_back({K, q});
    }
    m.push_back({"md5", hashing::md5(norm)});
    m.push_back({"sha256", hashing::sha256(norm)});
    return m;
}

static std::string fill_s(std::string v, const PH& m) {
    if (v.find('{') == std::string::npos) return v;
    for (auto& kv : m) v = str::replace_all(v, "{" + kv.first + "}", kv.second);
    return v;
}
static json fill(const json& v, const PH& m) {
    if (v.is_string()) return fill_s(v.get<std::string>(), m);
    if (v.is_object()) {
        json o = json::object();
        for (auto it = v.begin(); it != v.end(); ++it) o[it.key()] = fill(it.value(), m);
        return o;
    }
    if (v.is_array()) {
        json o = json::array();
        for (auto& x : v) o.push_back(fill(x, m));
        return o;
    }
    return v;
}

static std::vector<std::pair<std::string, std::string>> extract(const json& rules, const std::string& text) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!rules.is_array()) return out;
    json body;
    bool parsed = false, bad = false;
    for (auto& rule : rules) {
        if (!rule.is_object()) continue;
        std::string name = sval(rule, "name");
        if (name.empty()) name = "value";
        std::string schema = str::upper(sval(rule, "schema"));
        if (schema.empty()) schema = "JSON";
        if (schema == "JSON") {
            if (!parsed) {
                body = json::parse(text, nullptr, false);
                bad = body.is_discarded();
                parsed = true;
            }
            if (bad) continue;
            const json* v = walk(body, rule.value("path", json::array()));
            if (!v || !truthy(*v) || v->is_object() || v->is_array()) continue;
            std::string s = jstr(*v);
            std::string pre = sval(rule, "prefix");
            if (!pre.empty() && !str::starts(s, pre)) s = pre + s;
            out.push_back({name, s.substr(0, 200)});
        } else if (schema == "HTML") {
            std::string pat = sval(rule, "regex");
            if (pat.empty()) pat = sval(rule, "path");
            if (pat.empty()) continue;
            std::string g;
            if (rx_search(pat, text, false, true, &g) == 1) out.push_back({name, str::trim(g).substr(0, 200)});
        }
    }
    return out;
}

struct RuleRes {
    St st;
    std::vector<std::pair<std::string, std::string>> extra;
};

static RuleRes check_rule(const json& rule, const std::string& query) {
    PH m = placeholders(query);
    std::string rx = sval(rule, "regex_check");
    if (!rx.empty() && rx_search(rx, query, false, false) == 0) return {SKIPPED, {}};
    std::string url = sval(rule, "check_url");
    if (url.empty()) url = sval(rule, "url");
    url = fill_s(url, m);
    http::Req rq;
    rq.url = url;
    std::string meth = str::upper(sval(rule, "method"));
    rq.method = meth.empty() ? "GET" : meth;
    bool has_ct = false;
    std::string ct;
    if (rule.contains("headers") && rule["headers"].is_object())
        for (auto it = rule["headers"].begin(); it != rule["headers"].end(); ++it) {
            std::string v = fill_s(jstr(it.value()), m);
            rq.headers.push_back({it.key(), v});
            if (str::lower(it.key()) == "content-type") { has_ct = true; ct = v; }
        }
    if (rule.contains("form") && rule["form"].is_object()) {
        json f = fill(rule["form"], m);
        std::string b;
        for (auto it = f.begin(); it != f.end(); ++it) {
            if (!b.empty()) b += "&";
            b += http::q(it.key()) + "=" + http::q(jstr(it.value()));
        }
        rq.body = b;
        if (!has_ct) rq.headers.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    } else if (rule.contains("payload") && !rule["payload"].is_null()) {
        const json& p = rule["payload"];
        if (p.is_object() || p.is_array()) {
            rq.body = fill(p, m).dump();
            if (!has_ct) rq.headers.push_back({"Content-Type", "application/json"});
        } else {
            PH mm = m;
            if (str::icontains(ct, "json"))
                for (auto& kv : mm) {
                    std::string d = json(kv.second).dump();
                    kv.second = d.substr(1, d.size() - 2);
                }
            rq.body = fill_s(jstr(p), mm);
        }
    }
    rq.follow = bval(rule, "follow_redirects", true);
    rq.timeout = CFG.timeout;
    rq.limit = 400'000;
    auto r = http::request(rq);
    if (r.status == 0) return {ERR, {}};
    json det = rule.value("detect", json::object());
    St err;
    if (error_page(r.body, r.status, {}, false, err) && !has(int_list(det.value("missing_status", json())), r.status)) return {err, {}};
    std::string kind = sval(rule, "kind");
    if (kind.empty()) kind = "email";
    St st = rule_eval(det, r.body, r.status, kind, query);
    return {st, st == FOUND ? extract(rule.value("extract", json()), r.body) : std::vector<std::pair<std::string, std::string>>{}};
}

// ── public API ─────────────────────────────────────────────────────────────
static std::mutex g_ctrl_mx;
static std::map<std::string, St> g_control;

static std::string control_name(const std::string& user) {
    static std::mt19937 rng{std::random_device{}()};
    static const char* al = "abcdefghijklmnopqrstuvwxyz0123456789";
    int n = std::max(8, std::min(15, (int)user.size() + 4));
    std::string s = "x";
    for (int i = 1; i < n; i++) s += al[rng() % 36];
    return s;
}

std::vector<Row> search_username(const std::string& user, const Progress& progress, const std::string& scope_in) {
    auto d = db();
    std::string scope = scope_in.empty() ? CFG.scope : scope_in;
    std::vector<const Site*> sites;
    for (auto& s : d->sites)
        if (CFG.nsfw || !s.nsfw) sites.push_back(&s);
    if (scope == "fast") {
        std::vector<const Site*> ranked;
        for (auto* s : sites)
            if (s->rank > 0) ranked.push_back(s);
        std::sort(ranked.begin(), ranked.end(), [](const Site* a, const Site* b) { return a->rank < b->rank; });
        if (ranked.size() > 1500) ranked.resize(1500);
        std::unordered_set<const Site*> keep(ranked.begin(), ranked.end());
        std::vector<const Site*> mtop;   // Maigret's own default: its 500 most popular sites
        for (auto* s : sites)
            if (s->maigret && s->m_rank > 0) mtop.push_back(s);
        std::sort(mtop.begin(), mtop.end(), [](const Site* a, const Site* b) { return a->m_rank < b->m_rank; });
        if (mtop.size() > 500) mtop.resize(500);
        keep.insert(mtop.begin(), mtop.end());
        std::vector<const Site*> f;
        for (auto* s : sites)
            if (keep.count(s) || s->sherlock || std::find(s->d.types.begin(), s->d.types.end(), "wmn") != s->d.types.end())
                f.push_back(s);
        sites.swap(f);
    }
    std::vector<const json*> rules;
    for (auto& r : d->rules)
        if (sval(r, "kind") == "username" && !bval(r, "loud") && (CFG.nsfw || !bval(r, "nsfw"))) rules.push_back(&r);
    int total = (int)(sites.size() + rules.size());
    std::vector<Row> out(total);
    std::atomic<int> done{0}, found{0};
    {
        Pool pool(CFG.threads);
        // Control check: ask a site that said "found" about a random name nobody owns. It starts the
        // moment a hit comes in, so it runs alongside the slow sites instead of after all of them.
        std::string control = control_name(user);
        std::atomic<int> cdone{0}, csent{0};
        auto key_of = [&](size_t i) {
            return i < sites.size() ? sites[i]->id : "rule:" + sval(*rules[i - sites.size()], "id");
        };
        auto verify = [&](size_t i) {
            std::string key = key_of(i);
            csent++;
            {
                std::lock_guard<std::mutex> g(g_ctrl_mx);
                if (g_control.count(key)) { cdone++; return; }
            }
            pool.submit([&, i, key] {
                St c = ERR;
                for (int attempt = 0; attempt < 4 && !ui::CANCEL; attempt++) {
                    if (attempt) std::this_thread::sleep_for(std::chrono::milliseconds(600 * attempt * attempt));
                    std::string name = attempt ? control_name(user) : control;   // a fresh name each retry
                    c = i < sites.size() ? check_site(*sites[i], name).st : check_rule(*rules[i - sites.size()], name).st;
                    if (c == FOUND || c == NOT_FOUND) break;                     // a clear answer either way
                }
                if (!ui::CANCEL) {
                    std::lock_guard<std::mutex> g(g_ctrl_mx);
                    g_control[key] = c;
                }
                cdone++;
            });
        };
        for (size_t i = 0; i < sites.size(); i++)
            pool.submit([&, i] {
                if (ui::CANCEL) { out[i].status = SKIPPED; done++; return; }
                const Site* s = sites[i];
                auto r = check_site(*s, user);
                Row& row = out[i];
                row.name = s->name;
                row.url = r.url;
                row.status = r.st;
                row.category = s->category;
                row.weak = r.weak;
                row.source = s->source;
                if (r.st == FOUND) { found++; verify(i); }
                done++;
            });
        for (size_t j = 0; j < rules.size(); j++)
            pool.submit([&, j] {
                size_t i = sites.size() + j;
                if (ui::CANCEL) { out[i].status = SKIPPED; done++; return; }
                const json& r = *rules[j];
                auto rr = check_rule(r, user);
                Row& row = out[i];
                row.name = sval(r, "name");
                if (row.name.empty()) row.name = sval(r, "id");
                row.url = fill_s(sval(r, "url"), placeholders(user));
                while (!row.url.empty() && row.url.back() == '/') row.url.pop_back();
                row.status = rr.st;
                row.category = sval(r, "category");
                row.source = "consensus rule";
                row.extra = rr.extra;
                if (rr.st == FOUND) { found++; verify(i); }
                done++;
            });
        pool.wait([&] {
            if (progress) {
                if (done < total) progress(done, total, found, "");
                else progress(done, total, found, "verifying hits with a control name · " + std::to_string(cdone.load()) + "/" + std::to_string(csent.load()));
            }
        });
        std::vector<size_t> hits;
        for (size_t i = 0; i < out.size(); i++)
            if (out[i].status == FOUND) hits.push_back(i);
        for (size_t i : hits) {
            std::string key = key_of(i);
            St c = ERR;
            {
                std::lock_guard<std::mutex> g(g_ctrl_mx);
                auto it = g_control.find(key);
                if (it != g_control.end()) c = it->second;
            }
            if (c == FOUND) out[i].status = FALSE_POS;
            else if (c != NOT_FOUND) out[i].weak = true;
            else out[i].verified = true;
            out[i].control = c;
        }
    }
    return out;
}

std::vector<Row> search_email(const std::string& email, const Progress& progress) {
    auto d = db();
    std::vector<const json*> rules;
    for (auto& r : d->rules)
        if (sval(r, "kind") == "email" && !bval(r, "loud") && (CFG.nsfw || !bval(r, "nsfw"))) rules.push_back(&r);
    std::vector<Row> out(rules.size());
    std::atomic<int> done{0}, found{0};
    Pool pool(std::min(CFG.threads, 32));
    for (size_t i = 0; i < rules.size(); i++)
        pool.submit([&, i] {
            const json& r = *rules[i];
            Row& row = out[i];
            row.name = sval(r, "name");
            if (row.name.empty()) row.name = sval(r, "id");
            row.url = fill_s(sval(r, "url"), placeholders(email));
            if (row.url.find('{') != std::string::npos) row.url.clear();
            row.category = sval(r, "category");
            row.source = "consensus rule";
            if (ui::CANCEL) { row.status = SKIPPED; done++; return; }
            auto rr = check_rule(r, email);
            row.status = rr.st;
            row.extra = rr.extra;
            if (rr.st == FOUND) found++;
            done++;
        });
    pool.wait([&] {
        if (progress) progress(done, (int)rules.size(), found, "");
    });
    return out;
}

}  // namespace lookup
