// ReconX Database: records live in data/reconx.db (SQLite, full-text indexed) next to the cases.
// Older versions kept data/reconx-db.json; it is imported once on first use and renamed *.migrated.
#include "vault.hpp"
#include "common.hpp"
#include "sqlite_db.hpp"

#include <algorithm>
#include <ctime>
#include <map>
#include <mutex>
#include <filesystem>
#include <set>

namespace vault {
namespace {

std::mutex mx;
bool opened = false;
sql::Db db;
const long long CAP = 500'000;   // oldest records go first past this

std::string dir() { return fsx::join(fsx::app_dir(), "data"); }
std::string path() { return fsx::join(fsx::app_dir(), "data\\reconx.db"); }
std::string old_path() { return fsx::join(fsx::app_dir(), "data\\reconx-db.json"); }

const char* SCHEMA = R"(
CREATE TABLE IF NOT EXISTS rec(id INTEGER PRIMARY KEY, kind TEXT, ident TEXT, li TEXT, module TEXT, target TEXT, lt TEXT,
  section TEXT, key TEXT, value TEXT, url TEXT, t INTEGER, dk TEXT UNIQUE);
CREATE INDEX IF NOT EXISTS rec_ident ON rec(kind, li);
CREATE INDEX IF NOT EXISTS rec_target ON rec(lt);
CREATE INDEX IF NOT EXISTS rec_t ON rec(t);
CREATE VIRTUAL TABLE IF NOT EXISTS rec_fts USING fts5(value, ident, key, target, content='rec', content_rowid='id',
  tokenize='unicode61 remove_diacritics 2');
CREATE TRIGGER IF NOT EXISTS rec_ai AFTER INSERT ON rec BEGIN
  INSERT INTO rec_fts(rowid, value, ident, key, target) VALUES (new.id, new.value, new.ident, new.key, new.target); END;
CREATE TRIGGER IF NOT EXISTS rec_ad AFTER DELETE ON rec BEGIN
  INSERT INTO rec_fts(rec_fts, rowid, value, ident, key, target) VALUES('delete', old.id, old.value, old.ident, old.key, old.target); END;
)";

struct Rec {
    std::string kind, ident, module, target, section, key, value, url;
    long long t = 0;
};
std::string dkey(const Rec& r) { return r.module + "\x1f" + str::lower(r.target) + "\x1f" + r.section + "\x1f" + r.key + "\x1f" + r.value; }

int put_all(const std::vector<Rec>& v) {
    int n = 0;
    db.exec("BEGIN");
    auto st = db.prep("INSERT OR IGNORE INTO rec(kind,ident,li,module,target,lt,section,key,value,url,t,dk) VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
    for (auto& r : v) {
        st.all(r.kind, r.ident, str::lower(r.ident), r.module, r.target, str::lower(r.target), r.section, r.key, r.value, r.url, r.t, dkey(r));
        if (st.run() && sqlite3_changes(db.raw()) > 0) n++;
        st.reset();
    }
    db.exec("COMMIT");
    return n;
}

void migrate() {
    std::string s = fsx::read(old_path());
    if (s.empty()) return;
    json j = json::parse(s, nullptr, false);
    std::vector<Rec> v;
    if (j.is_object() && j.contains("r") && j["r"].is_array())
        for (auto& a : j["r"]) {
            if (!a.is_array() || a.size() < 9) continue;
            Rec r;
            auto g = [&](int i) { return a[i].is_string() ? a[i].get<std::string>() : std::string(); };
            r.kind = g(0); r.ident = g(1); r.module = g(2); r.target = g(3); r.section = g(4); r.key = g(5); r.value = g(6); r.url = g(7);
            r.t = a[8].is_number() ? a[8].get<long long>() : 0;
            v.push_back(std::move(r));
        }
    put_all(v);
    std::error_code ec;
    std::filesystem::rename(std::filesystem::u8path(old_path()), std::filesystem::u8path(old_path() + ".migrated"), ec);
}

bool open_locked() {
    if (opened) return (bool)db;
    opened = true;
    fsx::mkdirs(dir());
    if (!db.open(path())) return false;
    db.exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    db.exec(SCHEMA);
    migrate();
    return true;
}

bool skip_section(const std::string& s) {
    std::string l = str::lower(s);
    return l == "pivot links" || str::contains(l, "to try") || str::contains(l, "variants") || str::contains(l, "footprint searches");
}

json row_json(const sql::Stmt& q, bool exact) {
    return {{"kind", q.s(0)}, {"ident", q.s(1)}, {"module", q.s(2)}, {"target", q.s(3)}, {"section", q.s(4)},
            {"key", q.s(5)}, {"value", q.s(6)}, {"url", q.s(7)}, {"t", q.i(8)}, {"exact", exact}};
}
const char* COLS = "kind,ident,module,target,section,key,value,url,t";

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
    if (str::starts(str::lower(res.target), "password:") || res.kind == "hash") return;   // never keep a password around
    if (res.kind == "trace" || res.kind == "multi" || res.kind == "intel") return;   // their lookups are stored one by one already
    long long now = (long long)std::time(nullptr);
    std::vector<Rec> v;
    for (auto& f : res.findings) {
        if (skip_section(f.section) || (f.value.empty() && f.url.empty())) continue;
        Rec r;
        r.module = res.kind; r.target = res.target; r.section = f.section; r.key = f.key;
        r.value = f.value.size() > 400 ? f.value.substr(0, 400) : f.value;
        r.url = f.url.size() > 400 ? "" : f.url;
        r.kind = ident_kind(f, r.ident);
        r.t = now;
        v.push_back(std::move(r));
    }
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked() || v.empty()) return;
    put_all(v);
    long long n = db.one_i("SELECT COUNT(*) FROM rec");
    if (n > CAP) db.exec("DELETE FROM rec WHERE id IN (SELECT id FROM rec ORDER BY id LIMIT " + std::to_string(n - CAP) + ")");
}

json stats() {
    std::lock_guard<std::mutex> g(mx);
    json by_kind = json::object();
    if (!open_locked()) return {{"records", 0}, {"identifiers", 0}, {"searches", 0}, {"modules", 0}, {"by_kind", by_kind}, {"first", 0}, {"last", 0}, {"cap", CAP}};
    long long idents = 0;
    for (auto q = db.prep("SELECT kind, COUNT(DISTINCT li) FROM rec WHERE kind<>'' GROUP BY kind"); q.step();) {
        by_kind[q.s(0)] = q.i(1);
        idents += q.i(1);
    }
    std::error_code ec;
    long long size = (long long)std::filesystem::file_size(std::filesystem::u8path(path()), ec);
    if (ec) size = 0;
    return {{"records", db.one_i("SELECT COUNT(*) FROM rec")}, {"identifiers", idents},
            {"searches", db.one_i("SELECT COUNT(*) FROM (SELECT DISTINCT module, lt FROM rec)")},
            {"modules", db.one_i("SELECT COUNT(DISTINCT module) FROM rec")}, {"by_kind", by_kind},
            {"first", db.one_i("SELECT MIN(t) FROM rec")}, {"last", db.one_i("SELECT MAX(t) FROM rec")}, {"cap", CAP},
            {"bytes", size}, {"engine", "SQLite " SQLITE_VERSION " + FTS5"}};
}

json search(const std::string& q0, size_t limit) {
    std::string q = str::lower(str::trim(q0));
    json out = json::array(), searches = json::array();
    if (q.size() < 2) return {{"q", q0}, {"records", out}, {"total", 0}, {"searches", searches}};
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return {{"q", q0}, {"records", out}, {"total", 0}, {"searches", searches}};
    std::set<long long> ids;
    long long total = 0;
    // exact identifier matches first, then full-text matches (every word as a prefix), newest first
    {
        auto st = db.prep(std::string("SELECT ") + COLS + ",id FROM rec WHERE li=? ORDER BY id DESC LIMIT ?");
        st.all(q, (long long)limit);
        while (st.step()) { ids.insert(st.i(9)); out.push_back(row_json(st, true)); }
    }
    std::string fq = sql::fts_query(q);
    if (!fq.empty()) {
        auto c = db.prep("SELECT COUNT(*) FROM rec_fts WHERE rec_fts MATCH ?");
        c.bind(1, fq);
        if (c.step()) total = c.i(0);
        auto st = db.prep(std::string("SELECT ") + COLS + ",id FROM rec WHERE id IN (SELECT rowid FROM rec_fts WHERE rec_fts MATCH ?) ORDER BY id DESC LIMIT ?");
        st.all(fq, (long long)limit);
        while (st.step() && out.size() < limit)
            if (!ids.count(st.i(9))) out.push_back(row_json(st, false));
    }
    total = std::max<long long>(total, (long long)out.size());
    auto st = db.prep("SELECT module, target, MAX(t) FROM rec WHERE lt LIKE ? ESCAPE '\\' GROUP BY module, lt ORDER BY MAX(t) DESC LIMIT 40");
    std::string like;
    for (char c : q) { if (c == '%' || c == '_' || c == '\\') like += '\\'; like += c; }
    st.bind(1, "%" + like + "%");
    while (st.step()) searches.push_back({{"module", st.s(0)}, {"target", st.s(1)}, {"t", st.i(2)}});
    return {{"q", q0}, {"records", out}, {"total", total}, {"searches", searches}};
}

json recent(size_t n) {
    std::lock_guard<std::mutex> g(mx);
    json out = json::array();
    if (!open_locked()) return out;
    auto st = db.prep("SELECT kind, ident FROM rec WHERE kind<>'' GROUP BY kind, li ORDER BY MAX(id) DESC LIMIT ?");
    st.bind(1, (long long)n);
    while (st.step()) out.push_back({{"kind", st.s(0)}, {"v", st.s(1)}});
    return out;
}

std::vector<Seen> about(const std::string& kind, const std::string& value, size_t limit, long long before_t) {
    std::vector<Seen> out;
    std::string v = str::lower(value);
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return out;
    auto st = db.prep("SELECT module, target, section, key FROM rec WHERE ((kind=? AND li=?) OR lt=?) AND (?=0 OR t<?) "
                      "GROUP BY module, lt ORDER BY MAX(id) DESC LIMIT ?");
    st.all(kind, v, v, before_t, before_t, (long long)limit);
    while (st.step()) out.push_back({st.s(0), st.s(1), st.s(2), st.s(3)});
    return out;
}

bool clear() {
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return false;
    bool ok = db.exec("DELETE FROM rec; INSERT INTO rec_fts(rec_fts) VALUES('rebuild'); VACUUM;");
    return ok;
}

}   // namespace vault
