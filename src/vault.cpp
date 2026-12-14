// ReconX Database: records live in data/reconx-db.json next to the cases. Loaded on first use, saved after each change.
#include "vault.hpp"
#include "common.hpp"

#include <algorithm>
#include <ctime>
#include <map>
#include <mutex>
#include <regex>
#include <algorithm>
#include <set>
#include <thread>
#include <unordered_set>

namespace vault {
namespace {

struct Rec {
    std::string kind, ident, module, target, section, key, value, url;
    long long t = 0;
};

std::mutex mx;
bool loaded = false;
std::vector<Rec> recs;
std::unordered_set<std::string> keys;
const size_t CAP = 150'000;   // oldest records go first past this

std::string path() { return fsx::join(fsx::app_dir(), "data\\reconx-db.json"); }
std::string dkey(const Rec& r) { return r.module + "\x1f" + str::lower(r.target) + "\x1f" + r.section + "\x1f" + r.key + "\x1f" + r.value; }

void load() {
    if (loaded) return;
    loaded = true;
    std::string s = fsx::read(path());
    if (s.empty()) return;
    json j = json::parse(s, nullptr, false);
    if (!j.is_object() || !j.contains("r") || !j["r"].is_array()) return;
    for (auto& a : j["r"]) {
        if (!a.is_array() || a.size() < 9) continue;
        Rec r;
        r.kind = a[0].get<std::string>(); r.ident = a[1].get<std::string>(); r.module = a[2].get<std::string>(); r.target = a[3].get<std::string>();
        r.section = a[4].get<std::string>(); r.key = a[5].get<std::string>(); r.value = a[6].get<std::string>(); r.url = a[7].get<std::string>();
        r.t = a[8].is_number() ? a[8].get<long long>() : 0;
        if (keys.insert(dkey(r)).second) recs.push_back(std::move(r));
    }
}

std::string dump_locked() {
    json arr = json::array();
    for (auto& r : recs) arr.push_back(json::array({r.kind, r.ident, r.module, r.target, r.section, r.key, r.value, r.url, r.t}));
    return json{{"v", 1}, {"r", arr}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

void save_locked() {
    fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
    fsx::write(path(), dump_locked());
}

bool skip_section(const std::string& s) {
    std::string l = str::lower(s);
    return l == "pivot links" || str::contains(l, "to try") || str::contains(l, "variants") || str::contains(l, "footprint searches");
}

}   // namespace

std::string ident_kind(const Finding& f, std::string& value) {
    static const char* KINDS[] = {"email", "username", "domain", "ip", "phone", "discord", "roblox", "minecraft", "tiktok", "steam", "telegram", "name"};
    if (str::starts(f.url, "omnisight://")) {
        std::string rest = f.url.substr(12);
        size_t sl = rest.find('/');
        if (sl != std::string::npos) {
            std::string k = rest.substr(0, sl), v = str::urldec(rest.substr(sl + 1));
            for (auto* K : KINDS) if (k == K && !v.empty()) { value = v; return k; }
        }
    }
    // a link to a social profile names the account: x.com/someone → username someone
    if (str::starts(f.url, "http")) {
        std::string h = str::lower(str::host_of(f.url));
        if (str::starts(h, "www.")) h = h.substr(4);
        if (str::starts(h, "m.")) h = h.substr(2);
        size_t p0 = f.url.find('/', f.url.find("://") + 3);
        std::string path = p0 == std::string::npos ? "" : f.url.substr(p0 + 1);
        path = path.substr(0, path.find_first_of("?#"));
        std::vector<std::string> seg = str::split(path, '/');
        seg.erase(std::remove_if(seg.begin(), seg.end(), [](const std::string& x) { return x.empty(); }), seg.end());
        auto clean = [](std::string x) { if (!x.empty() && x[0] == '@') x = x.substr(1); return str::urldec(x); };
        static const std::set<std::string> SIMPLE = {"github.com", "x.com", "twitter.com", "instagram.com", "twitch.tv", "keybase.io", "gitlab.com",
            "medium.com", "dev.to", "codeberg.org", "about.me", "linktr.ee", "soundcloud.com", "pinterest.com", "threads.net", "snapchat.com", "patreon.com", "ko-fi.com"};
        static const std::set<std::string> RESERVED = {"about", "explore", "home", "login", "signup", "search", "settings", "share", "intent", "hashtag",
            "i", "p", "reel", "watch", "add", "orgs", "sponsors", "topics", "privacy", "terms", "help", "en", "policies"};
        std::string handle, kind = "username";
        if (SIMPLE.count(h) && !seg.empty()) handle = clean(seg[0]);
        else if (h == "tiktok.com" && !seg.empty() && seg[0][0] == '@') { handle = clean(seg[0]); kind = "tiktok"; }
        else if (h == "youtube.com" && !seg.empty() && seg[0][0] == '@') handle = clean(seg[0]);
        else if ((h == "reddit.com" || h == "old.reddit.com") && seg.size() >= 2 && (seg[0] == "user" || seg[0] == "u")) handle = clean(seg[1]);
        else if (h == "bsky.app" && seg.size() >= 2 && seg[0] == "profile") { handle = clean(seg[1]); if (str::ends(handle, ".bsky.social")) handle = handle.substr(0, handle.size() - 12); }
        else if ((h == "t.me" || h == "telegram.me") && !seg.empty() && seg[0] != "s" && seg[0][0] != '+') handle = clean(seg[0]);
        else if (h == "steamcommunity.com" && seg.size() >= 2 && seg[0] == "id") { handle = clean(seg[1]); kind = "steam"; }
        else if ((h == "roblox.com") && seg.size() >= 2 && seg[0] == "users" && str::is_digits(seg[1])) { handle = seg[1]; kind = "roblox"; }
        else if (h == "facebook.com" && !seg.empty() && seg[0] != "profile.php" && seg[0] != "people") handle = clean(seg[0]);
        int up = 0, lo = 0, sw = 0;
        for (size_t i = 0; i < handle.size(); i++) {
            bool u = isupper((unsigned char)handle[i]);
            up += u; lo += islower((unsigned char)handle[i]) != 0;
            if (i && u && islower((unsigned char)handle[i - 1])) sw++;
        }
        bool random = handle.size() >= 8 && up >= 4 && lo >= 3 && sw >= 3;
        if (!handle.empty() && !random && !RESERVED.count(str::lower(handle)) && handle.size() >= 2 && handle.size() <= 40 && handle.find('.') != 0) { value = handle; return kind; }
    }
    std::string v = str::trim(f.value);
    if (mod::is_email(v)) { value = str::lower(v); return "email"; }
    if (mod::is_ip(v)) { value = v; return "ip"; }
    return "";
}

void ingest(const Result& res) {
    if (res.kind.empty() || res.target.empty()) return;
    if (str::starts(str::lower(res.target), "password:") || res.kind == "hash") return;
    if (res.kind == "trace" || res.kind == "multi") return;   // their lookups are stored one by one already   // never keep a password around
    long long now = (long long)std::time(nullptr);
    std::lock_guard<std::mutex> g(mx);
    load();
    size_t before = recs.size();
    for (auto& f : res.findings) {
        if (skip_section(f.section) || (f.value.empty() && f.url.empty())) continue;
        Rec r;
        r.module = res.kind; r.target = res.target; r.section = f.section; r.key = f.key;
        r.value = f.value.size() > 400 ? f.value.substr(0, 400) : f.value;
        r.url = f.url.size() > 400 ? "" : f.url;
        r.kind = ident_kind(f, r.ident);
        r.t = now;
        if (keys.insert(dkey(r)).second) recs.push_back(std::move(r));
    }
    if (recs.size() > CAP) {
        size_t drop = recs.size() - CAP;
        for (size_t i = 0; i < drop; i++) keys.erase(dkey(recs[i]));
        recs.erase(recs.begin(), recs.begin() + (long)drop);
    }
    if (recs.size() != before) save_locked();
}

json stats() {
    std::lock_guard<std::mutex> g(mx);
    load();
    std::set<std::string> idents, targets, modules;
    std::map<std::string, int> by_kind;
    long long first = 0, last = 0;
    for (auto& r : recs) {
        if (!r.kind.empty() && idents.insert(r.kind + ":" + str::lower(r.ident)).second) by_kind[r.kind]++;
        targets.insert(r.module + ":" + str::lower(r.target));
        modules.insert(r.module);
        if (!first || r.t < first) first = r.t;
        last = std::max(last, r.t);
    }
    return {{"records", recs.size()}, {"identifiers", idents.size()}, {"searches", targets.size()}, {"modules", modules.size()},
            {"by_kind", by_kind}, {"first", first}, {"last", last}, {"cap", CAP}};
}

json search(const std::string& q0, size_t limit) {
    std::string q = str::lower(str::trim(q0));
    json out = json::array();
    if (q.size() < 2) return {{"q", q0}, {"records", out}, {"total", 0}};
    std::lock_guard<std::mutex> g(mx);
    load();
    size_t total = 0;
    for (size_t i = recs.size(); i-- > 0;) {   // newest first
        auto& r = recs[i];
        bool exact = !r.ident.empty() && str::lower(r.ident) == q;
        if (!exact && !str::contains(str::lower(r.value), q) && !str::contains(str::lower(r.ident), q) &&
            !str::contains(str::lower(r.key), q))
            continue;
        total++;
        if (out.size() < limit)
            out.push_back({{"kind", r.kind}, {"ident", r.ident}, {"module", r.module}, {"target", r.target}, {"section", r.section},
                           {"key", r.key}, {"value", r.value}, {"url", r.url}, {"t", r.t}, {"exact", exact}});
    }
    json searches = json::array();
    std::set<std::string> st;
    for (size_t i = recs.size(); i-- > 0 && searches.size() < 40;) {
        auto& r = recs[i];
        if (!str::contains(str::lower(r.target), q) || !st.insert(r.module + "\x1f" + str::lower(r.target)).second) continue;
        searches.push_back({{"module", r.module}, {"target", r.target}, {"t", r.t}});
    }
    return {{"q", q0}, {"records", out}, {"total", total}, {"searches", searches}};
}

json recent(size_t n) {
    std::lock_guard<std::mutex> g(mx);
    load();
    json out = json::array();
    std::set<std::string> seen;
    for (size_t i = recs.size(); i-- > 0 && out.size() < n;) {
        auto& r = recs[i];
        if (r.kind.empty() || !seen.insert(r.kind + ":" + str::lower(r.ident)).second) continue;
        out.push_back({{"kind", r.kind}, {"v", r.ident}});
    }
    return out;
}

std::vector<Seen> about(const std::string& kind, const std::string& value, size_t limit, long long before_t) {
    std::vector<Seen> out;
    std::string v = str::lower(value);
    std::lock_guard<std::mutex> g(mx);
    load();
    std::set<std::string> seen;
    for (size_t i = recs.size(); i-- > 0 && out.size() < limit;) {
        auto& r = recs[i];
        if (before_t && r.t >= before_t) continue;
        bool hit = (r.kind == kind && str::lower(r.ident) == v) || str::lower(r.target) == v;
        if (!hit || !seen.insert(r.module + ":" + str::lower(r.target)).second) continue;
        out.push_back({r.module, r.target, r.section, r.key});
    }
    return out;
}

bool clear() {
    std::lock_guard<std::mutex> g(mx);
    loaded = true;
    recs.clear();
    keys.clear();
    save_locked();
    return true;
}

}   // namespace vault
