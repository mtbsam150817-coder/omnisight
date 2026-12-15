// ReconX Intel: offline lookups in data/reconx-intel.db (open datasets only; see scripts/build_intel.py).
#include "intel.hpp"
#include "common.hpp"
#include "sqlite_db.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <thread>

using namespace ui;

namespace intel {
namespace {

std::mutex mx;
sql::Db db;
std::string opened;

std::string native(std::string p) {
#ifndef _WIN32
    for (char& c : p) if (c == '\\') c = '/';
#endif
    return p;
}

std::string find_path() {
    std::vector<std::string> c = {fsx::join(fsx::app_dir(), "data\\reconx-intel.db"), fsx::join(fsx::exe_dir(), "data\\reconx-intel.db")};
#ifdef OMNISIGHT_DATADIR
    c.push_back(std::string(OMNISIGHT_DATADIR) + "/data/reconx-intel.db");
#endif
    for (auto& p : c) if (fsx::is_file(p)) return p;
    return c[0];
}

bool open_locked() {
    std::string p = find_path();
    if (db && p == opened) return true;
    db.close();
    opened = p;
    if (!fsx::is_file(p) || !db.open(native(p), true)) return false;
    if (db.one_s("SELECT v FROM meta WHERE k='schema'").empty()) { db.close(); return false; }
    return true;
}

std::string fmt_n(long long n) {
    std::string s = std::to_string(n), o;
    int k = 0;
    for (size_t i = s.size(); i-- > 0;) { o.insert(o.begin(), s[i]); if (++k % 3 == 0 && i && s[i - 1] != '-') o.insert(o.begin(), ','); }
    return o;
}

bool v4(const std::string& s, unsigned long long& out) {
    unsigned a[4]; char tail;
    if (sscanf(s.c_str(), "%u.%u.%u.%u%c", &a[0], &a[1], &a[2], &a[3], &tail) != 4) return false;
    for (unsigned x : a) if (x > 255) return false;
    out = ((unsigned long long)a[0] << 24) | (a[1] << 16) | (a[2] << 8) | a[3];
    return true;
}
std::string v4s(unsigned long long x) {
    return std::to_string((x >> 24) & 255) + "." + std::to_string((x >> 16) & 255) + "." + std::to_string((x >> 8) & 255) + "." + std::to_string(x & 255);
}
bool v6(std::string s, unsigned char out[16]) {
    std::memset(out, 0, 16);
    size_t pct = s.find('%');
    if (pct != std::string::npos) s = s.substr(0, pct);
    if (s.find(':') == std::string::npos) return false;
    // embedded IPv4 at the end
    unsigned long long tail4 = 0;
    bool has4 = false;
    size_t lc = s.rfind(':');
    if (s.find('.', lc) != std::string::npos) {
        if (!v4(s.substr(lc + 1), tail4)) return false;
        has4 = true;
        s = s.substr(0, lc + 1) + "0:0";
    }
    std::vector<unsigned> head, tailv;
    size_t dc = s.find("::");
    auto parse = [](const std::string& part, std::vector<unsigned>& v) {
        if (part.empty()) return true;
        for (auto& g : str::split(part, ':')) {
            if (g.empty() || g.size() > 4) return false;
            for (char c : g) if (!isxdigit((unsigned char)c)) return false;
            v.push_back((unsigned)std::stoul(g, nullptr, 16));
        }
        return true;
    };
    if (dc == std::string::npos) {
        if (!parse(s, head) || head.size() != 8) return false;
    } else {
        if (!parse(s.substr(0, dc), head) || !parse(s.substr(dc + 2), tailv) || head.size() + tailv.size() > 7) return false;
        while (head.size() + tailv.size() < 8) head.push_back(0);
        head.insert(head.end(), tailv.begin(), tailv.end());
    }
    for (int i = 0; i < 8; i++) { out[2 * i] = (unsigned char)(head[i] >> 8); out[2 * i + 1] = (unsigned char)(head[i] & 255); }
    if (has4) { out[12] = (tail4 >> 24) & 255; out[13] = (tail4 >> 16) & 255; out[14] = (tail4 >> 8) & 255; out[15] = tail4 & 255; }
    return true;
}

std::string country_name(const std::string& cc) {
    if (cc.size() != 2) return cc;
    auto q = db.prep("SELECT name FROM country WHERE iso2=?");
    q.bind(1, str::upper(cc));
    return q.step() ? q.s(0) + " (" + str::upper(cc) + ")" : str::upper(cc);
}

std::string clip(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    size_t cut = n;
    while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) cut--;
    return s.substr(0, cut) + "…";
}

const std::map<std::string, std::string> PLATFORM_NAME = {
    {"github", "GitHub"}, {"x", "X"}, {"instagram", "Instagram"}, {"tiktok", "TikTok"}, {"youtube", "YouTube"}, {"twitch", "Twitch"},
    {"reddit", "Reddit"}, {"mastodon", "Mastodon"}, {"bluesky", "Bluesky"}, {"facebook", "Facebook"}, {"linkedin", "LinkedIn"},
    {"telegram", "Telegram"}, {"threads", "Threads"}, {"vk", "VK"}, {"truthsocial", "Truth Social"}, {"snapchat", "Snapchat"},
    {"soundcloud", "SoundCloud"}, {"flickr", "Flickr"}, {"pinterest", "Pinterest"}, {"medium", "Medium"}, {"tumblr", "Tumblr"},
    {"discord", "Discord server"}, {"gab", "Gab"}, {"patreon", "Patreon"}, {"hackernews", "Hacker News"}, {"weibo", "Weibo"},
    {"ok", "Odnoklassniki"}};

std::string pname(const std::string& p) { auto it = PLATFORM_NAME.find(p); return it == PLATFORM_NAME.end() ? p : it->second; }

std::string url_for(const std::string& kind, const std::string& ref) {
    if (kind == "person") return "https://www.wikidata.org/wiki/" + ref;
    if (kind == "exploit") return "https://www.exploit-db.com/exploits/" + ref;
    if (kind == "asn") return "https://bgp.he.net/AS" + ref;
    if (kind == "breach") return "https://haveibeenpwned.com/PwnedWebsites#" + ref;
    if (kind == "kev") return "https://nvd.nist.gov/vuln/detail/" + ref;
    if (kind == "tor") return "https://metrics.torproject.org/rs.html#details/" + ref;
    if (kind == "airport") return "https://ourairports.com/airports/" + ref + "/";
    if (kind == "city") return "https://www.geonames.org/" + ref;
    if (kind == "sanc" && str::starts(ref, "ofac:")) return "https://sanctionssearch.ofac.treas.gov/Details.aspx?id=" + ref.substr(5);
    if (kind == "sanc") return "https://main.un.org/securitycouncil/en/content/un-sc-consolidated-list";
    if (kind == "actor") {
        char c = ref.empty() ? 0 : ref[0];
        return "https://attack.mitre.org/" + std::string(c == 'G' ? "groups/" : c == 'C' ? "campaigns/" : "software/") + ref + "/";
    }
    return "";
}

// ── fact builders: each adds rows to the result and returns how many ─────────────────────────────

// approximate location of an address (DB-IP lite): city for IPv4, country for IPv6
int geo_facts(Result& r, bool is4, unsigned long long x, const unsigned char* b) {
    if (is4) {
        auto q = db.prep("SELECT p.cc, p.region, p.city, p.lat, p.lon FROM geo4 g JOIN geoplace p ON p.id=g.place WHERE g.s<=? ORDER BY g.s DESC LIMIT 1");
        q.bind(1, (long long)x);
        if (!q.step() || q.s(0).empty() || q.s(0) == "ZZ") return 0;
        std::vector<std::string> parts;
        for (int c : {2, 1}) if (!q.s(c).empty() && (parts.empty() || parts.back() != q.s(c))) parts.push_back(q.s(c));
        parts.push_back(country_name(q.s(0)));
        double la = q.d(3), lo = q.d(4);
        char ll[64];
        snprintf(ll, sizeof ll, "%.3f,%.3f", la, lo);
        std::string place = str::join(parts, ", ");
        r.kv("Location (approximate)", place + " · city-level guess from DB-IP, not a street address", ACCENT,
             std::string("https://www.openstreetmap.org/?mlat=") + std::to_string(la) + "&mlon=" + std::to_string(lo) + "#map=10/" + std::to_string(la) + "/" + std::to_string(lo), true);
        if (la != 0 || lo != 0) r.places.push_back({place, ll});
        return 1;
    }
    auto q = db.prep("SELECT cc FROM geo6 WHERE s<=? ORDER BY s DESC LIMIT 1");
    q.blob(1, b, 16);
    if (!q.step() || q.s(0).empty() || q.s(0) == "ZZ") return 0;
    r.kv("Location (approximate)", country_name(q.s(0)) + " · country-level guess from DB-IP", ACCENT, "", true);
    return 1;
}

int ip_facts(Result& r, const std::string& addr, bool full) {
    int n = 0;
    unsigned long long x = 0;
    unsigned char b[16];
    bool is4 = v4(addr, x);
    if (!is4 && !v6(addr, b)) return 0;
    long long asn = 0;
    std::string range;
    if (is4) {
        auto q = db.prep("SELECT s,e,asn FROM ip4 WHERE s<=? ORDER BY s DESC LIMIT 1");
        q.bind(1, (long long)x);
        if (q.step() && (unsigned long long)q.i(1) >= x) { asn = q.i(2); range = v4s(q.i(0)) + " – " + v4s(q.i(1)); }
    } else {
        auto q = db.prep("SELECT asn FROM ip6 WHERE s<=? AND e>=? ORDER BY s DESC LIMIT 1");
        q.blob(1, b, 16).blob(2, b, 16);
        if (q.step()) asn = q.i(0);
    }
    if (asn) {
        auto a = db.prep("SELECT cc, org FROM asn WHERE asn=?");
        a.bind(1, asn);
        if (a.step()) {
            r.kv("Network owner", "AS" + std::to_string(asn) + " · " + a.s(1), ACCENT, url_for("asn", std::to_string(asn)), true); n++;
            if (full) { r.kv("Registered in", country_name(a.s(0))); n++; }
        }
        if (full && !range.empty()) { r.kv("Address block", range); n++; }
    }
    n += geo_facts(r, is4, x, b);
    bool flagged = false;
    {
        auto q = is4 ? db.prep("SELECT kind, provider, label, cidr FROM net4 WHERE s<=? AND e>=?")
                     : db.prep("SELECT kind, provider, label, cidr FROM net6 WHERE s<=? AND e>=?");
        if (is4) q.all((long long)x, (long long)x); else q.blob(1, b, 16).blob(2, b, 16);
        std::set<std::string> seen;
        while (q.step()) {
            if (!seen.insert(q.s(0) + q.s(1) + q.s(2)).second) continue;
            if (q.s(0) == "drop") { r.kv("Spamhaus DROP", q.s(2) + " · " + q.s(3), BAD, "https://www.spamhaus.org/drop/", true); flagged = true; }
            else if (q.s(0) == "bogon") { r.kv("Bogon", q.s(2) + " · " + q.s(3), BAD, "https://www.team-cymru.com/bogon-reference", true); flagged = true; }
            else r.kv("Cloud / hosting", q.s(1) + " · " + q.s(2) + " (" + q.s(3) + ")", WARN, "", true);
            n++;
        }
    }
    {
        auto q = db.prep("SELECT t.nick, t.exit, t.fp, t.first_seen, t.as_name FROM tor_ip i JOIN tor t USING(fp) WHERE i.ip=?");
        q.bind(1, addr);
        while (q.step()) {
            r.kv("Tor relay", q.s(0) + (q.i(1) ? " · EXIT node: traffic leaves Tor here" : " · relay (not an exit)") + " · since " + q.s(3).substr(0, 10),
                 q.i(1) ? BAD : WARN, url_for("tor", q.s(2)), true);
            flagged = true; n++;
        }
    }
    {
        auto q = db.prep("SELECT malware, port, status, first_seen, last_online FROM c2 WHERE ip=?");
        q.bind(1, addr);
        while (q.step()) {
            r.kv("Botnet C2", q.s(0) + " command server on port " + q.s(1) + " · " + q.s(2) + " · last online " + q.s(4), BAD,
                 "https://feodotracker.abuse.ch/browse/host/" + addr + "/", true);
            flagged = true; n++;
        }
    }
    if (is4) {
        auto q = db.prep("SELECT lists FROM badip WHERE ip=?");
        q.bind(1, (long long)x);
        if (q.step()) {
            long long l = q.i(0);
            r.kv("Blocklists", "named on " + std::to_string(l) + " public blocklist" + (l == 1 ? "" : "s") + " (attacks, scanning, spam, abuse)",
                 l >= 3 ? BAD : WARN, "https://github.com/stamparm/ipsum", true);
            flagged = true; n++;
        }
    }
    if (full && !flagged) { r.kv("Threat lists", "not on the Tor, botnet C2, Spamhaus DROP or public blocklists", OK); n++; }
    return n;
}

struct Dom { std::string host, reg, suffix; bool priv = false; };

Dom split_domain(std::string h) {
    h = str::lower(str::trim(h));
    while (!h.empty() && h.back() == '.') h.pop_back();
    if (str::starts(h, "www.")) h = h.substr(4);
    Dom d{h, h, "", false};
    auto lab = str::split(h, '.');
    auto q = db.prep("SELECT private FROM psl WHERE suffix=?");
    for (size_t i = 0; i < lab.size(); i++) {
        std::string cand, wild;
        for (size_t k = i; k < lab.size(); k++) cand += (k > i ? "." : "") + lab[k];
        wild = "*." + (i + 1 < lab.size() ? cand.substr(lab[i].size() + 1) : std::string());
        bool hit = false;
        for (auto& c : {cand, wild}) {
            q.reset();
            q.bind(1, c);
            if (q.step()) { hit = true; d.priv = q.i(0) != 0; break; }
        }
        if (hit) {
            d.suffix = cand;
            d.reg = i > 0 ? lab[i - 1] + "." + cand : cand;
            return d;
        }
    }
    if (lab.size() >= 2) { d.suffix = lab.back(); d.reg = lab[lab.size() - 2] + "." + lab.back(); }
    return d;
}

int breach_rows(Result& r, const std::string& reg, const std::string& label) {
    int n = 0;
    auto q = db.prep("SELECT name, title, date, accounts, classes, verified, fabricated, spam, stealer FROM breach WHERE domain=? ORDER BY date DESC LIMIT 8");
    q.bind(1, reg);
    while (q.step()) {
        std::string v = q.s(1) + " · " + q.s(2) + " · " + fmt_n(q.i(3)) + " accounts";
        if (!q.i(5)) v += " · unverified";
        if (q.i(6)) v += " · likely fabricated";
        if (q.i(7)) v += " · spam list";
        if (q.i(8)) v += " · stealer-log compilation";
        r.kv(label, v, WARN, url_for("breach", q.s(0)), true);
        r.kv("  Kinds of data", q.s(4), DIM);
        n += 2;
    }
    return n;
}

// who runs this website: Wikidata "official website" of a notable organisation, person or place
int owner_rows(Result& r, const Dom& d) {
    int n = 0;
    auto q = db.prep("SELECT w.domain, p.qid, p.name, p.about, p.human FROM website w JOIN person p ON p.qid=w.qid WHERE w.domain IN (?,?) ORDER BY w.domain=? DESC LIMIT 4");
    q.all(d.host, d.reg, d.host);
    std::string first;
    while (q.step()) {
        if (first.empty()) first = q.s(0);
        else if (q.s(0) != first) break;   // an exact host match wins over the parent domain
        std::string qid = "Q" + std::to_string(q.i(1));
        r.kv("Official website of", q.s(2) + (q.s(3).empty() ? "" : " — " + clip(q.s(3), 90)) + (q.s(0) != d.host ? " (for " + q.s(0) + ")" : ""),
             ACCENT, "omnisight://intel/" + http::q("person:" + qid), true);
        n++;
    }
    return n;
}

int domain_facts(Result& r, const std::string& host, bool full) {
    int n = 0;
    Dom d = split_domain(host);
    if (d.host.empty() || d.host.find('.') == std::string::npos) return 0;
    if (d.reg != d.host) { r.kv("Registrable domain", d.reg); n++; }
    if (d.priv) { r.kv("Shared platform", "*." + d.suffix + " is a hosting/platform suffix: anyone can make a site under it", WARN); n++; }
    {
        auto q = db.prep("SELECT domain, rank FROM rank WHERE domain IN (?,?) ORDER BY rank LIMIT 1");
        q.all(d.host, d.reg);
        if (q.step()) {
            long long rk = q.i(1);
            r.kv("Popularity", "#" + fmt_n(rk) + " of the top 1 million sites (Tranco" + (q.s(0) != d.host ? ", for " + q.s(0) : std::string()) + ")",
                 rk <= 10000 ? OK : TEXT, "https://tranco-list.eu/query", rk <= 100000);
            n++;
        } else if (full) { r.kv("Popularity", "not in the top 1 million sites: small, new or rarely visited", DIM); n++; }
    }
    {
        auto q = db.prep("SELECT disposable, free FROM maildom WHERE domain IN (?,?)");
        q.all(d.host, d.reg);
        if (q.step()) {
            if (q.i(0)) r.kv("Mail service", "throwaway (disposable) e-mail service", BAD, "", true);
            else if (q.i(1)) r.kv("Mail service", "free e-mail provider (anyone can sign up)", WARN);
            n++;
        }
    }
    {
        auto q = db.prep("SELECT domain FROM phish WHERE domain IN (?,?,?)");
        q.all(d.host, d.reg, "www." + d.host);
        if (q.step()) {
            r.kv("Phishing", (q.s(0) == d.reg || q.s(0) == d.host ? q.s(0) : d.host) + " is on the active phishing list (Phishing.Database): do not log in here", BAD,
                 "https://github.com/Phishing-Database/Phishing.Database", true);
            n++;
        }
    }
    n += owner_rows(r, d);
    n += breach_rows(r, d.reg, "Data breach");
    if (full) {
        std::string tld = d.host.substr(d.host.rfind('.') + 1);
        auto q = db.prep("SELECT kind, rdap FROM tld WHERE tld=?");
        q.bind(1, tld);
        if (q.step()) {
            std::string k = q.s(0);
            r.kv("Top-level domain", "." + tld + (k == "country" ? " · country code: " + country_name(tld == "uk" ? "GB" : tld) : " · " + k));
            if (!q.s(1).empty()) r.kv("RDAP server", q.s(1), TEXT, q.s(1));
            n++;
        }
    }
    return n;
}

int email_facts(Result& r, const std::string& email, bool full) {
    size_t at = email.rfind('@');
    if (at == std::string::npos) return 0;
    std::string dom = str::lower(email.substr(at + 1));
    int n = 0;
    Dom d = split_domain(dom);
    auto q = db.prep("SELECT disposable, free FROM maildom WHERE domain IN (?,?)");
    q.all(d.host, d.reg);
    if (q.step()) {
        if (q.i(0)) r.kv("Address type", "throwaway (disposable) address: made to be thrown away", BAD, "", true);
        else if (q.i(1)) r.kv("Address type", "free mailbox (" + dom + "): personal, anyone can make one", TEXT);
    } else {
        r.kv("Address type", "own domain (" + dom + "): a company, school or personal domain", ACCENT);
    }
    n++;
    auto rk = db.prep("SELECT rank FROM rank WHERE domain IN (?,?) ORDER BY rank LIMIT 1");
    rk.all(d.host, d.reg);
    if (rk.step()) { r.kv("Domain popularity", "#" + fmt_n(rk.i(0)) + " of the top 1 million sites"); n++; }
    else if (full) { r.kv("Domain popularity", "not in the top 1 million sites", DIM); n++; }
    n += breach_rows(r, d.reg, "Provider breach");
    return n;
}

int phone_facts(Result& r, const std::string& in, bool full) {
    std::string s = str::trim(in), dg;
    if (!(str::starts(s, "+") || str::starts(s, "00"))) return 0;
    for (char c : s) if (isdigit((unsigned char)c)) dg += c;
    if (str::starts(s, "00")) dg = dg.substr(2);
    if (dg.size() < 6 || dg.size() > 15) return 0;
    int n = 0;
    auto longest = [&](const char* table, const char* col) -> std::pair<std::string, std::string> {
        auto q = db.prep(std::string("SELECT prefix, ") + col + " FROM " + table + " WHERE prefix=?");
        for (size_t len = std::min<size_t>(dg.size(), 12); len >= 2; len--) {
            q.reset();
            q.bind(1, dg.substr(0, len));
            if (q.step()) return {q.s(0), q.s(1)};
        }
        return {};
    };
    // country from the calling code
    for (int len = 4; len >= 1; len--) {
        if ((int)dg.size() <= len) continue;
        auto q = db.prep("SELECT name, iso2 FROM country WHERE phone=? OR phone LIKE ? ORDER BY pop DESC LIMIT 4");
        std::string cc = dg.substr(0, len);
        q.all(cc, cc + " %");
        std::vector<std::string> names;
        while (q.step()) names.push_back(q.s(0));
        if (!names.empty()) {
            if (full) { r.kv("Calling code", "+" + cc + " · " + str::join(names, ", ") + (names.size() >= 4 ? " …" : "")); n++; }
            break;
        }
    }
    auto car = longest("phone_carrier", "carrier");
    if (!car.second.empty()) { r.kv("Mobile carrier", car.second + " (prefix +" + car.first + "; the number may have moved carrier since)", ACCENT, "", true); n++; }
    auto geo = longest("phone_geo", "place");
    if (!geo.second.empty()) { r.kv("Area", geo.second + " (prefix +" + geo.first + ")", ACCENT, "", true); n++; }
    if (full && car.second.empty() && geo.second.empty()) { r.kv("Prefix", "no carrier or area recorded for this prefix", DIM); n++; }
    return n;
}

long long qnum(const std::string& q) { return q.size() > 1 && (q[0] == 'Q' || q[0] == 'q') ? std::atoll(q.c_str() + 1) : 0; }

// accounts of one Wikidata item: {platform, handle}
std::vector<std::pair<std::string, std::string>> accounts_of(long long qid) {
    std::vector<std::pair<std::string, std::string>> out;
    auto a = db.prep("SELECT p.key, coalesce(a.handle, a.lh) FROM account a JOIN platform p ON p.id=a.pid WHERE a.qid=? ORDER BY p.key");
    a.bind(1, qid);
    while (a.step()) out.push_back({a.s(0), a.s(1)});
    return out;
}

std::vector<Linked> linked_locked(const std::string& handle0, const std::string& platform) {
    std::vector<Linked> out;
    std::string h = str::lower(str::trim(handle0));
    if (!h.empty() && h[0] == '@') h = h.substr(1);
    if (h.size() < 2) return out;
    auto q = platform.empty() ? db.prep("SELECT DISTINCT qid FROM account WHERE lh=? LIMIT 8")
                              : db.prep("SELECT DISTINCT qid FROM account WHERE lh=? AND pid=(SELECT id FROM platform WHERE key=?) LIMIT 8");
    if (platform.empty()) q.bind(1, h); else q.all(h, platform);
    std::vector<long long> ids;
    while (q.step()) ids.push_back(q.i(0));
    int shown = 0;
    for (long long id : ids) {
        if (++shown > 4) break;
        std::string qid = "Q" + std::to_string(id), nm, ab;
        auto p = db.prep("SELECT name, about FROM person WHERE qid=?");
        p.bind(1, id);
        if (p.step()) { nm = p.s(0); ab = p.s(1); }
        if (nm.empty()) nm = "Wikidata item " + qid;
        for (auto& [pl, hd] : accounts_of(id)) out.push_back({pl, hd, account_url(pl, hd), qid, nm, ab});
    }
    return out;
}

int username_facts(Result& r, const std::string& handle, const std::string& platform) {
    auto L = linked_locked(handle, platform);
    if (L.empty()) return 0;
    int n = 0;
    std::string cur;
    std::string h = str::lower(handle);
    if (!h.empty() && h[0] == '@') h = h.substr(1);
    for (auto& l : L) {
        if (l.qid != cur) {
            cur = l.qid;
            std::vector<std::string> via;
            for (auto& m : L) if (m.qid == cur && str::lower(m.handle) == h) via.push_back(pname(m.platform));
            r.kv("Official account of", l.name + (l.about.empty() ? "" : " — " + l.about), ACCENT, url_for("person", l.qid), true);
            r.kv("  Matched on", str::join(via, ", ") + " (Wikidata lists " + handle + " as their account there)", DIM);
            n += 2;
        }
        // a Mastodon address looks like an e-mail address; written with a leading @ it reads as the account it is
        std::string shown = l.platform == "mastodon" && !l.handle.empty() && l.handle[0] != '@' ? "@" + l.handle : l.handle;
        r.kv("  " + pname(l.platform), shown, TEXT, l.url, str::lower(l.handle) != h);
        n++;
    }
    return n;
}

int cve_facts(Result& r, const std::string& cve, bool full) {
    int n = 0;
    std::string c = str::upper(str::trim(cve));
    {
        auto v = db.prep("SELECT pub, mod, status, score, sev, vec, ver, cwes, products, nref, exploits, about FROM cve WHERE id=?");
        v.bind(1, c);
        if (v.step()) {
            std::string nvd = "https://nvd.nist.gov/vuln/detail/" + c;
            if (!v.s(11).empty()) { r.kv("What it is", clip(v.s(11), full ? 600 : 320), TEXT, nvd); n++; }
            if (!v.s(3).empty()) {
                double sc = v.d(3);
                char b[96];
                snprintf(b, sizeof b, "%.1f", sc);
                r.kv("Severity", std::string(b) + " " + v.s(4) + " (CVSS " + v.s(6) + ")", sc >= 9 ? BAD : sc >= 7 ? WARN : TEXT, nvd, sc >= 7);
                n++;
            } else { r.kv("Severity", "not scored yet by NVD (" + v.s(2) + ")", DIM); n++; }
            r.kv("Published", v.s(0) + (v.s(1) != v.s(0) && !v.s(1).empty() ? " · last changed " + v.s(1) : "")); n++;
            for (auto& w : str::split(v.s(7), ',')) {
                if (w.size() < 5) continue;
                auto q = db.prep("SELECT name FROM cwe WHERE id=?");
                q.bind(1, std::atoll(w.c_str() + 4));
                std::string nm = q.step() ? q.s(0) : "";
                r.kv("Weakness", w + (nm.empty() ? "" : " · " + nm), TEXT, "omnisight://intel/" + http::q("cwe:" + w.substr(4)));
                n++;
            }
            std::vector<std::string> prods;
            for (auto& pr : str::split(v.s(8), ' ')) {
                if (pr.empty()) continue;
                std::string x = str::replace_all(pr, "_", " ");
                size_t cc = x.find(':');
                if (cc != std::string::npos) x = (x.substr(0, cc) == x.substr(cc + 1) ? x.substr(cc + 1) : x.substr(0, cc) + " " + x.substr(cc + 1));
                prods.push_back(x);
                if (prods.size() >= 8) break;
            }
            if (!prods.empty()) { r.kv("Affects", str::join(prods, ", ")); n++; }
            int ne = 0;
            for (auto& u : str::split(v.s(10), ' ')) if (!u.empty() && ne < 3) { r.kv(ne++ ? "  Exploit reference" : "Exploit reference", u, BAD, u, true); n++; }
            if (full) {
                if (!v.s(5).empty()) r.kv("Vector", v.s(5), DIM);
                r.kv("References", v.s(9) + " links on NVD", DIM, nvd);
                n += 2;
            }
        }
    }
    auto k = db.prep("SELECT vendor, product, name, added, due, ransomware, about, cwes FROM kev WHERE cve=?");
    k.bind(1, c);
    if (k.step()) {
        r.kv("Exploited in the wild", "YES · on CISA's KEV list since " + k.s(3) + " (" + k.s(0) + " " + k.s(1) + ")", BAD, url_for("kev", c), true);
        r.kv("  What", k.s(2));
        if (k.s(5) == "Known") r.kv("  Ransomware", "used in ransomware campaigns", BAD, "", true);
        if (full) { r.kv("  Details", k.s(6), DIM); r.kv("  Patch deadline (US gov)", k.s(4)); if (!k.s(7).empty()) r.kv("  Weakness", k.s(7)); }
        n += 3;
    } else if (full) { r.kv("Exploited in the wild", "not on CISA's known-exploited list", OK); n++; }
    {
        auto x = db.prep("SELECT e.eid, e.title, e.date, e.type, e.platform, e.verified FROM exploit_cve c JOIN exploit e ON e.eid=c.eid WHERE c.cve=? ORDER BY e.date DESC LIMIT 12");
        x.bind(1, c);
        int ne = 0;
        while (x.step()) {
            r.kv(ne ? "  Public exploit" : "Public exploit", x.s(1) + " · " + x.s(3) + "/" + x.s(4) + " · " + x.s(2) + (x.i(5) ? " · verified" : ""),
                 ne ? WARN : BAD, url_for("exploit", x.s(0)), ne < 3);
            ne++;
        }
        if (ne) n += ne;
        else if (full) { r.kv("Public exploit", "no exploit code for it in Exploit-DB", OK); n++; }
    }
    auto e = db.prep("SELECT score, pct FROM epss WHERE cve=?");
    e.bind(1, c);
    if (e.step()) {
        double s = e.d(0), p = e.d(1);
        char buf[160];
        double top = std::max(0.1, (1 - p) * 100);
        snprintf(buf, sizeof buf, "%.1f%% chance of exploitation in the next 30 days (top %.1f%% of all CVEs)", s * 100, top);
        r.kv("EPSS", buf, s >= 0.1 ? BAD : s >= 0.01 ? WARN : TEXT, "https://www.first.org/epss/", s >= 0.1);
        n++;
    }
    return n;
}

int mac_facts(Result& r, const std::string& mac, bool full) {
    std::string hx;
    for (char c : mac) if (isxdigit((unsigned char)c)) hx += (char)toupper((unsigned char)c);
    if (hx.size() < 6) return 0;
    int n = 0;
    auto q = db.prep("SELECT prefix, registry, org, address FROM oui WHERE prefix=?");
    for (size_t len : {9, 7, 6}) {
        if (hx.size() < len) continue;
        q.reset();
        q.bind(1, hx.substr(0, len));
        if (q.step()) {
            r.kv("Made by", q.s(2), ACCENT, "https://maclookup.app/search/result?mac=" + hx.substr(0, 6), true);
            if (full) { r.kv("  Registered address", q.s(3), DIM); r.kv("  Block", q.s(1) + " " + q.s(0)); }
            n++;
            break;
        }
    }
    int first = std::stoi(hx.substr(0, 2), nullptr, 16);
    if (first & 2) { r.kv("Address kind", "locally administered: a randomised/private MAC (phones do this for privacy), not tied to a maker", WARN); n++; }
    else if (!n && full) { r.kv("Made by", "not in the IEEE registry", DIM); n++; }
    if (first & 1) { r.kv("Multicast", "this is a group (multicast) address, not a single device", DIM); n++; }
    return n;
}

int asn_facts(Result& r, long long asn, bool full) {
    auto a = db.prep("SELECT cc, org, n4, n6, addrs4 FROM asn WHERE asn=?");
    a.bind(1, asn);
    if (!a.step()) return 0;
    int n = 0;
    r.kv("Network", "AS" + std::to_string(asn) + " · " + a.s(1), ACCENT, url_for("asn", std::to_string(asn)), true);
    r.kv("Registered in", country_name(a.s(0)));
    r.kv("Announces", fmt_n(a.i(2)) + " IPv4 blocks (" + fmt_n(a.i(4)) + " addresses) · " + fmt_n(a.i(3)) + " IPv6 blocks");
    n += 3;
    auto t = db.prep("SELECT COUNT(*), SUM(exit) FROM tor WHERE asn=?");
    t.bind(1, "AS" + std::to_string(asn));
    if (t.step() && t.i(0)) { r.kv("Tor relays here", fmt_n(t.i(0)) + " relays, " + fmt_n(t.i(1)) + " exits", WARN); n++; }
    auto c = db.prep("SELECT COUNT(*) FROM c2 WHERE asn=?");
    c.bind(1, asn);
    if (c.step() && c.i(0)) { r.kv("Botnet C2 here", fmt_n(c.i(0)) + " known command servers", BAD, "", true); n++; }
    if (full) {
        auto s = db.prep("SELECT s, e FROM ip4 WHERE asn=? ORDER BY e-s DESC LIMIT 5");
        s.bind(1, asn);
        while (s.step()) { r.kv("  Block", v4s(s.i(0)) + " – " + v4s(s.i(1)), DIM); n++; }
    }
    return n;
}

int crypto_facts(Result& r, const std::string& addr) {
    auto q = db.prep("SELECT c.coin, s.src, s.id, s.name, s.program FROM crypto c JOIN sanc s ON s.src=c.src AND s.id=c.id WHERE c.addr=?");
    q.bind(1, str::trim(addr));
    int n = 0;
    while (q.step()) {
        r.kv("SANCTIONED wallet", q.s(0) + " address of " + q.s(3) + " (" + str::upper(q.s(1)) + " · " + q.s(4) + ")", BAD,
             url_for("sanc", q.s(1) + ":" + q.s(2)), true);
        n++;
    }
    return n;
}

int sanction_name_facts(Result& r, const std::string& name) {
    if (name.size() < 4) return 0;
    auto q = db.prep("SELECT DISTINCT s.src, s.id, s.name, s.type, s.program, s.country FROM sanc_name n JOIN sanc s USING(src,id) "
                     "WHERE n.name=? COLLATE NOCASE LIMIT 6");
    q.bind(1, str::trim(name));
    int n = 0;
    while (q.step()) {
        std::string v = q.s(2) + " · " + q.s(3) + " · " + str::upper(q.s(0)) + " " + q.s(4) + (q.s(5).empty() ? "" : " · " + q.s(5));
        r.kv("Sanctions list match", v, BAD, url_for("sanc", q.s(0) + ":" + q.s(1)), true);
        n++;
    }
    return n;
}

int sha1_facts(Result& r, const std::string& h) {
    auto q = db.prep("SELECT reason, listed FROM sslbl WHERE sha1=?");
    q.bind(1, str::lower(h));
    if (!q.step()) return 0;
    r.kv("Malicious TLS certificate", q.s(0) + " · listed " + q.s(1), BAD, "https://sslbl.abuse.ch/ssl-certificates/sha1/" + str::lower(h) + "/", true);
    return 1;
}

int airport_rows(Result& r, sql::Stmt& q) {
    int n = 0;
    while (q.step()) {
        std::string codes = q.s(9).empty() ? q.s(8) : q.s(9) + " / " + q.s(8);
        r.kv(q.s(2), q.s(1) + " · " + codes + " · " + q.s(7) + ", " + country_name(q.s(5)), ACCENT, url_for("airport", q.s(0)), true);
        r.places.push_back({q.s(2), std::to_string(q.d(3)) + "," + std::to_string(q.d(4))});
        if (!q.s(10).empty()) r.kv("  Wikipedia", q.s(10), TEXT, q.s(10));
        n++;
    }
    return n;
}
const char* AIRPORT_COLS = "ident, type, name, lat, lon, cc, region, city, icao, iata, wiki";

int port_facts(Result& r, int port) {
    auto q = db.prep("SELECT proto, service, about FROM port WHERE port=? ORDER BY proto LIMIT 8");
    q.bind(1, port);
    int n = 0;
    std::set<std::string> seen;
    while (q.step()) {
        if (!seen.insert(q.s(1)).second) continue;
        r.kv("Port " + std::to_string(port) + "/" + q.s(0), q.s(1) + (q.s(2).empty() ? "" : " · " + q.s(2)));
        n++;
    }
    return n;
}

// known vulnerabilities in a product (NVD CPE names): "nginx", "fortinet:fortios", "apache http server"
int product_cves(Result& r, const std::string& prod0, int limit) {
    std::string p = str::lower(str::trim(prod0));
    if (p.size() < 2 || p.size() > 60) return 0;
    std::string under = str::replace_all(p, " ", "_");
    std::string where = p.find(':') != std::string::npos ? "p.prod=?1" : "(p.prod LIKE '%:'||?1 OR p.prod=?1||':'||?1)";
    auto cnt = db.prep("SELECT COUNT(*), SUM(c.score>=9), SUM(c.id IN (SELECT cve FROM kev)) FROM cve_prod p JOIN cve c ON c.id=p.cve WHERE " + where);
    cnt.bind(1, under);
    if (!cnt.step() || cnt.i(0) == 0) return 0;
    long long total = cnt.i(0), crit = cnt.i(1), kevn = cnt.i(2);
    r.kv("Known vulnerabilities", fmt_n(total) + " CVEs name " + p + (crit ? " · " + fmt_n(crit) + " critical" : "") +
         (kevn ? " · " + fmt_n(kevn) + " exploited in the wild" : ""), kevn ? BAD : crit ? WARN : TEXT, "https://nvd.nist.gov/vuln/search", true);
    auto q = db.prep("SELECT c.id, c.score, c.sev, c.pub, c.about, c.id IN (SELECT cve FROM kev) k FROM cve_prod p JOIN cve c ON c.id=p.cve WHERE " + where +
                     " ORDER BY k DESC, c.pub DESC LIMIT ?2");
    q.bind(1, under).bind(2, (long long)limit);
    int n = 1;
    while (q.step()) {
        char b[32] = "";
        if (!q.s(1).empty()) snprintf(b, sizeof b, "%.1f ", q.d(1));
        r.kv(q.s(0), std::string(q.i(5) ? "EXPLOITED · " : "") + b + q.s(2) + " · " + q.s(3) + " · " + clip(q.s(4), 120),
             q.i(5) ? BAD : q.d(1) >= 9 ? WARN : TEXT, "omnisight://intel/" + q.s(0), q.i(5) || q.d(1) >= 9);
        n++;
    }
    return n;
}

// postal code -> places ("90210", "SE 111 22", "75008", "SW1A")
int postal_facts(Result& r, const std::string& in) {
    std::string t = str::upper(str::trim(in)), cc;
    static const std::regex PC(R"(^(?:([A-Z]{2})[ \-])?([0-9A-Z][0-9A-Z \-]{1,9})$)");
    std::smatch m;
    if (!std::regex_match(t, m, PC)) return 0;
    cc = m[1].str();
    std::string code = m[2].str();
    if (code.find_first_of("0123456789") == std::string::npos) return 0;
    int n = 0;
    std::set<std::string> seen;
    for (std::string c : {code, str::replace_all(code, " ", ""), code.substr(0, code.find(' '))}) {
        if (c.size() < 2 || !seen.insert(c).second) continue;
        auto q = db.prep(cc.empty() ? "SELECT cc, code, place, admin1, admin2, lat, lon FROM postal WHERE code=?1 LIMIT 12"
                                    : "SELECT cc, code, place, admin1, admin2, lat, lon FROM postal WHERE code=?1 AND cc=?2 LIMIT 12");
        q.bind(1, c);
        if (!cc.empty()) q.bind(2, cc);
        while (q.step()) {
            std::string where = q.s(2) + (q.s(4).empty() || q.s(4) == q.s(2) ? "" : ", " + q.s(4)) + (q.s(3).empty() ? "" : ", " + q.s(3));
            char ll[64] = "";
            if (!q.s(5).empty()) snprintf(ll, sizeof ll, "%.4f,%.4f", q.d(5), q.d(6));
            r.kv("Postal code " + q.s(1) + " (" + q.s(0) + ")", where + " · " + country_name(q.s(0)), ACCENT,
                 *ll ? "https://www.openstreetmap.org/?mlat=" + std::string(ll).substr(0, std::string(ll).find(',')) + "&mlon=" + std::string(ll).substr(std::string(ll).find(',') + 1) + "#map=13/" + str::replace_all(ll, ",", "/") : "", true);
            if (*ll && r.places.size() < 12) r.places.push_back({q.s(2) + " " + q.s(1) + " (" + q.s(0) + ")", ll});
            n++;
        }
        if (n) break;
    }
    return n;
}

// airline from a flight callsign ("BAW123", "SAS4521") or ICAO/IATA airline code; aircraft type from its ICAO code
int airline_facts(Result& r, const std::string& in) {
    std::string t = str::upper(str::trim(in));
    static const std::regex CS(R"(^([A-Z]{3})\d{1,4}[A-Z]{0,2}$)"), CODE(R"(^[A-Z0-9]{2,3}$)"), TYPE(R"(^[A-Z][A-Z0-9]{1,3}$)");
    std::smatch m;
    std::string code;
    if (std::regex_match(t, m, CS)) code = m[1].str();
    else if (std::regex_match(t, CODE)) code = t;
    int n = 0;
    if (!code.empty()) {
        auto q = db.prep(code.size() == 3 ? "SELECT icao, iata, name, callsign, country, active FROM airline WHERE icao=? ORDER BY active DESC LIMIT 2"
                                          : "SELECT icao, iata, name, callsign, country, active FROM airline WHERE iata=? ORDER BY active DESC LIMIT 2");
        q.bind(1, code);
        while (q.step()) {
            r.kv("Airline", q.s(2) + (q.s(4).empty() ? "" : " · " + q.s(4)) + (q.i(5) ? "" : " · no longer flying"), ACCENT,
                 "omnisight://intel/" + http::q("airline:" + (q.s(0).empty() ? q.s(1) : q.s(0))), true);
            std::string codes = (q.s(0).empty() ? "" : "ICAO " + q.s(0)) + (q.s(1).empty() ? "" : (q.s(0).empty() ? "" : " · ") + std::string("IATA ") + q.s(1));
            if (!codes.empty()) r.kv("  Codes", codes);
            if (!q.s(3).empty()) r.kv("  Radio callsign", q.s(3));
            n++;
        }
    }
    if (std::regex_match(t, TYPE)) {
        auto q = db.prep("SELECT name, iata FROM actype WHERE icao=? LIMIT 1");
        q.bind(1, t);
        if (q.step()) { r.kv("Aircraft type", t + " · " + q.s(0), ACCENT); n++; }
    }
    return n;
}

// ── one record, opened from a search hit (kind:ref) ──────────────────────────────────────────
bool record(Result& r, const std::string& kind, const std::string& ref) {
    if (kind == "person") {
        auto p = db.prep("SELECT name, about, human FROM person WHERE qid=?");
        p.bind(1, qnum(ref));
        if (!p.step()) return false;
        r.section(p.i(2) ? "Notable person (Wikidata)" : "Organisation / brand (Wikidata)");
        r.kv("Name", p.s(0), ACCENT, url_for("person", ref), true);
        r.kv("Description", p.s(1));
        auto w = db.prep("SELECT domain FROM website WHERE qid=? LIMIT 6");
        w.bind(1, qnum(ref));
        while (w.step()) r.kv("Official website", w.s(0), ACCENT, "omnisight://domain/" + w.s(0), true);
        r.section("Official accounts");
        for (auto& [pl, hd] : accounts_of(qnum(ref))) r.kv(pname(pl), pl == "mastodon" && !hd.empty() && hd[0] != '@' ? "@" + hd : hd, TEXT, account_url(pl, hd), true);
        r.pivots({{"Search the name in the Name module", "omnisight://name/" + http::q(p.s(0))}, {"Wikidata", url_for("person", ref)}});
        return true;
    }
    if (kind == "sanc") {
        size_t c = ref.find(':');
        if (c == std::string::npos) return false;
        std::string src = ref.substr(0, c), id = ref.substr(c + 1);
        auto s = db.prep("SELECT name, type, program, listed, country, remarks FROM sanc WHERE src=? AND id=?");
        s.all(src, id);
        if (!s.step()) return false;
        r.section("Sanctioned " + s.s(1) + " (" + (src == "ofac" ? "US Treasury OFAC" : "UN Security Council") + ")");
        r.kv("Name", s.s(0), BAD, url_for("sanc", ref), true);
        r.kv("Type", s.s(1)); r.kv("Programme", s.s(2)); r.kv("Listed on", s.s(3)); r.kv("Country", s.s(4));
        r.kv("Remarks", clip(s.s(5), 1500), DIM);
        r.section("Also known as");
        auto n = db.prep("SELECT name, kind FROM sanc_name WHERE src=? AND id=? AND kind<>'primary' LIMIT 40");
        n.all(src, id);
        while (n.step()) r.kv(n.s(1), n.s(0));
        r.section("Addresses");
        auto ad = db.prep("SELECT addr, country FROM sanc_addr WHERE src=? AND id=? LIMIT 20");
        ad.all(src, id);
        while (ad.step()) r.kv("Address", ad.s(0) + (ad.s(1).empty() ? "" : (ad.s(0).empty() ? "" : ", ") + ad.s(1)));
        r.section("Crypto addresses");
        auto cr = db.prep("SELECT coin, addr FROM crypto WHERE src=? AND id=?");
        cr.all(src, id);
        while (cr.step()) r.kv(cr.s(0), cr.s(1), BAD, "omnisight://crypto/" + http::q(cr.s(1)), true);
        return true;
    }
    if (kind == "actor") {
        auto a = db.prep("SELECT kind, name, aliases, about, url, platforms FROM actor WHERE id=?");
        a.bind(1, ref);
        if (!a.step()) return false;
        std::string k = a.s(0);
        r.section(k == "group" ? "Threat group (MITRE ATT&CK)" : k == "campaign" ? "Campaign (MITRE ATT&CK)" : "Malware / tool (MITRE ATT&CK)");
        r.kv("Name", a.s(1) + " · " + ref, BAD, a.s(4), true);
        r.kv("Also called", a.s(2));
        r.kv("Platforms", a.s(5));
        r.kv("About", clip(a.s(3), 1800), DIM);
        if (k == "group" || k == "campaign") {
            r.section("Malware and tools it uses");
            auto u = db.prep("SELECT a.id, a.name, a.kind FROM actor_uses x JOIN actor a ON a.id=x.tool WHERE x.actor=? ORDER BY a.name LIMIT 80");
            u.bind(1, ref);
            while (u.step()) r.kv(u.s(2), u.s(1) + " · " + u.s(0), TEXT, "omnisight://intel/" + http::q("actor:" + u.s(0)));
        } else {
            r.section("Used by");
            auto u = db.prep("SELECT a.id, a.name, a.kind FROM actor_uses x JOIN actor a ON a.id=x.actor WHERE x.tool=? ORDER BY a.name LIMIT 80");
            u.bind(1, ref);
            while (u.step()) r.kv(u.s(2), u.s(1) + " · " + u.s(0), TEXT, "omnisight://intel/" + http::q("actor:" + u.s(0)));
        }
        return true;
    }
    if (kind == "city") {
        auto c = db.prep("SELECT name, ascii, lat, lon, cc, admin1, pop, tz FROM city WHERE id=?");
        c.bind(1, std::atoll(ref.c_str()));
        if (!c.step()) return false;
        r.section("City (GeoNames)");
        r.kv("Name", c.s(0), ACCENT, url_for("city", ref), true);
        r.kv("Country", country_name(c.s(4)));
        r.kv("Population", fmt_n(c.i(6)));
        r.kv("Time zone", c.s(7));
        r.kv("Coordinates", std::to_string(c.d(2)) + ", " + std::to_string(c.d(3)), TEXT,
             "https://www.openstreetmap.org/?mlat=" + std::to_string(c.d(2)) + "&mlon=" + std::to_string(c.d(3)) + "#map=12/" + std::to_string(c.d(2)) + "/" + std::to_string(c.d(3)));
        r.places.push_back({c.s(0), std::to_string(c.d(2)) + "," + std::to_string(c.d(3))});
        r.section("Airports nearby");
        auto a = db.prep(std::string("SELECT ") + AIRPORT_COLS + " FROM airport WHERE type IN ('large_airport','medium_airport') AND lat BETWEEN ? AND ? AND lon BETWEEN ? AND ? LIMIT 6");
        a.all(c.d(2) - 0.6, c.d(2) + 0.6, c.d(3) - 0.8, c.d(3) + 0.8);
        airport_rows(r, a);
        return true;
    }
    if (kind == "airport") {
        auto a = db.prep(std::string("SELECT ") + AIRPORT_COLS + " FROM airport WHERE ident=?");
        a.bind(1, ref);
        r.section("Airport (OurAirports)");
        return airport_rows(r, a) > 0;
    }
    if (kind == "asn") { r.section("Network (ASN)"); return asn_facts(r, std::atoll(ref.c_str()), true) > 0; }
    if (kind == "exploit") {
        auto x = db.prep("SELECT title, date, type, platform, verified, cves FROM exploit WHERE eid=?");
        x.bind(1, std::atoll(ref.c_str()));
        if (!x.step()) return false;
        r.section("Public exploit (Exploit-DB)");
        r.kv("Exploit", x.s(0), BAD, url_for("exploit", ref), true);
        r.kv("Published", x.s(1)); r.kv("Type", x.s(2)); r.kv("Platform", x.s(3));
        r.kv("Verified by Exploit-DB", x.i(4) ? "yes" : "no");
        for (auto& c : str::split(x.s(5), ',')) if (!c.empty()) r.kv("CVE", c, WARN, "omnisight://intel/" + http::q(c), true);
        r.kv("EDB-ID", ref, DIM);
        return true;
    }
    if (kind == "kev" || kind == "cve") { r.section("Vulnerability"); return cve_facts(r, ref, true) > 0; }
    if (kind == "cwe") {
        auto w = db.prep("SELECT name, abstraction, about, likelihood, consequences FROM cwe WHERE id=?");
        w.bind(1, std::atoll(ref.c_str()));
        if (!w.step()) return false;
        std::string url = "https://cwe.mitre.org/data/definitions/" + ref + ".html";
        r.section("Weakness type (MITRE CWE)");
        r.kv("Weakness", "CWE-" + ref + " · " + w.s(0), ACCENT, url, true);
        r.kv("Level", w.s(1)); r.kv("What it is", w.s(2));
        r.kv("Likelihood of exploit", w.s(3)); r.kv("What an attacker gets", w.s(4), WARN);
        auto c = db.prep("SELECT COUNT(*) FROM cve WHERE (','||cwes||',') LIKE '%,CWE-'||?||',%'");
        c.bind(1, ref);
        if (c.step() && c.i(0)) r.kv("CVEs of this kind", fmt_n(c.i(0)));
        auto a = db.prep("SELECT id, name, severity FROM capec WHERE (','||cwes||',') LIKE '%,CWE-'||?||',%' LIMIT 12");
        a.bind(1, ref);
        while (a.step()) r.kv("Attacked by", "CAPEC-" + a.s(0) + " · " + a.s(1) + (a.s(2).empty() ? "" : " · " + a.s(2)), TEXT, "omnisight://intel/" + http::q("capec:" + a.s(0)));
        return true;
    }
    if (kind == "capec") {
        auto a = db.prep("SELECT name, severity, likelihood, about, cwes FROM capec WHERE id=?");
        a.bind(1, std::atoll(ref.c_str()));
        if (!a.step()) return false;
        r.section("Attack pattern (MITRE CAPEC)");
        r.kv("Attack pattern", "CAPEC-" + ref + " · " + a.s(0), ACCENT, "https://capec.mitre.org/data/definitions/" + ref + ".html", true);
        r.kv("Typical severity", a.s(1)); r.kv("Likelihood", a.s(2)); r.kv("How it works", a.s(3));
        for (auto& w : str::split(a.s(4), ',')) if (w.size() > 4) r.kv("Uses weakness", w, TEXT, "omnisight://intel/" + http::q("cwe:" + w.substr(4)));
        return true;
    }
    if (kind == "airline") {
        auto q = db.prep("SELECT icao, iata, name, callsign, country, active FROM airline WHERE icao=? OR iata=? OR name=? ORDER BY active DESC LIMIT 1");
        q.all(ref, ref, ref);
        if (!q.step()) return false;
        r.section("Airline (OpenFlights)");
        r.kv("Airline", q.s(2), ACCENT, "", true);
        r.kv("ICAO code", q.s(0)); r.kv("IATA code", q.s(1)); r.kv("Radio callsign", q.s(3)); r.kv("Country", q.s(4));
        r.kv("Still flying", q.i(5) ? "yes" : "no");
        if (!q.s(0).empty()) r.pivots({{"Live flights (ADS-B Exchange)", "https://globe.adsbexchange.com/?callsign=" + q.s(0)}, {"Flightradar24", "https://www.flightradar24.com/data/airlines/" + str::lower(q.s(1) + "-" + q.s(0))}});
        return true;
    }
    if (kind == "breach") {
        auto b = db.prep("SELECT title, domain, date, added, accounts, classes, verified, sensitive, fabricated, spam, malware, stealer, about FROM breach WHERE name=?");
        b.bind(1, ref);
        if (!b.step()) return false;
        r.section("Data breach (Have I Been Pwned catalogue)");
        r.kv("Breach", b.s(0), WARN, url_for("breach", ref), true);
        r.kv("Site", b.s(1), TEXT, b.s(1).empty() ? "" : "omnisight://domain/" + b.s(1));
        r.kv("Happened", b.s(2)); r.kv("Made public", b.s(3));
        r.kv("Accounts", fmt_n(b.i(4)));
        r.kv("Kinds of data", b.s(5), WARN);
        std::vector<std::string> flags;
        if (!b.i(6)) flags.push_back("unverified");
        if (b.i(7)) flags.push_back("sensitive");
        if (b.i(8)) flags.push_back("likely fabricated");
        if (b.i(9)) flags.push_back("spam list");
        if (b.i(10)) flags.push_back("malware");
        if (b.i(11)) flags.push_back("stealer-log compilation");
        if (!flags.empty()) r.kv("Flags", str::join(flags, ", "));
        r.kv("About", b.s(12), DIM);
        r.note("ReconX keeps only this catalogue entry. It never holds the leaked records themselves.", DIM);
        return true;
    }
    if (kind == "tor") {
        auto t = db.prep("SELECT nick, flags, exit, cc, asn, as_name, first_seen, contact, addrs FROM tor WHERE fp=?");
        t.bind(1, ref);
        if (!t.step()) return false;
        r.section("Tor relay");
        r.kv("Nickname", t.s(0), t.i(2) ? BAD : WARN, url_for("tor", ref), true);
        r.kv("Role", t.i(2) ? "exit node" : "relay");
        r.kv("Flags", t.s(1)); r.kv("Country", country_name(t.s(3))); r.kv("Network", t.s(4) + " · " + t.s(5));
        r.kv("Running since", t.s(6));
        for (auto& a : str::split(t.s(8), ' ')) if (!a.empty()) r.kv("Address", a, TEXT, "omnisight://ip/" + a);
        r.kv("Operator contact (published)", t.s(7), DIM);
        r.kv("Fingerprint", ref, DIM);
        return true;
    }
    if (kind == "site") {
        auto s = db.prep("SELECT cat, url, check_url FROM site WHERE name=?");
        s.bind(1, ref);
        if (!s.step()) return false;
        r.section("Username site");
        r.kv("Site", ref, ACCENT);
        r.kv("Category", s.s(0));
        r.kv("Profile address", s.s(1));
        r.kv("Checked at", s.s(2), DIM);
        return true;
    }
    if (kind == "country") {
        auto c = db.prep("SELECT iso2, iso3, name, capital, area, pop, continent, tld, currency, phone, langs, neighbours FROM country WHERE iso2=?");
        c.bind(1, str::upper(ref));
        if (!c.step()) return false;
        r.section("Country (GeoNames)");
        r.kv("Name", c.s(2), ACCENT, "https://www.geonames.org/countries/" + c.s(0) + "/", true);
        r.kv("Codes", c.s(0) + " · " + c.s(1)); r.kv("Capital", c.s(3)); r.kv("Population", fmt_n(c.i(5)));
        r.kv("Area", fmt_n((long long)c.d(4)) + " km²"); r.kv("Internet domain", c.s(7)); r.kv("Calling code", "+" + c.s(9));
        r.kv("Currency", c.s(8)); r.kv("Languages", c.s(10)); r.kv("Neighbours", c.s(11));
        return true;
    }
    return false;
}

std::string detect(const std::string& t) {
    static const std::regex CVE(R"(^CVE-\d{4}-\d{4,}$)", std::regex::icase), ASN(R"(^AS\d{1,10}$)", std::regex::icase),
        MAC(R"(^([0-9A-Fa-f]{2}[:\-.]?){5}[0-9A-Fa-f]{2}$|^([0-9A-Fa-f]{4}\.){2}[0-9A-Fa-f]{4}$)"), SHA1(R"(^[0-9A-Fa-f]{40}$)"),
        PHONE(R"(^(\+|00)[\d\s().\-]{6,20}$)"), IATA(R"(^[A-Z]{3}$)"), ICAO(R"(^[A-Z]{4}$)"), PORT(R"(^\d{1,5}$)");
    std::string s = str::trim(t);
    if (mod::is_ip(s)) return "ip";
    if (std::regex_match(s, CVE)) return "cve";
    if (std::regex_match(s, ASN)) return "asn";
    if (std::regex_match(s, SHA1)) return "sha1";
    if (std::regex_match(s, MAC)) return "mac";
    if (mod::is_email(s)) return "email";
    if (std::regex_match(s, PHONE)) return "phone";
    if (std::regex_match(s, IATA)) return "iata";
    if (std::regex_match(s, ICAO)) return "icao";
    if (std::regex_match(s, PORT) && std::atoi(s.c_str()) <= 65535) return "port";
    if (mod::is_domain(s)) return "domain";
    return "text";
}

// background update state
std::mutex umx;
std::string ustate = "idle", umsg;
long long ubytes = 0;

}   // namespace

std::string account_url(const std::string& p, const std::string& h0) {
    std::string h = h0;
    if (p == "github") return "https://github.com/" + h;
    if (p == "x") return "https://x.com/" + h;
    if (p == "instagram") return "https://www.instagram.com/" + h + "/";
    if (p == "tiktok") return "https://www.tiktok.com/@" + h;
    if (p == "youtube") return str::starts(h, "UC") && h.size() == 24 ? "https://www.youtube.com/channel/" + h : "https://www.youtube.com/@" + (h[0] == '@' ? h.substr(1) : h);
    if (p == "twitch") return "https://www.twitch.tv/" + h;
    if (p == "reddit") return "https://www.reddit.com/user/" + h;
    if (p == "bluesky") return "https://bsky.app/profile/" + h;
    if (p == "facebook") return "https://www.facebook.com/" + h;
    if (p == "linkedin") return "https://www.linkedin.com/in/" + h;
    if (p == "telegram") return "https://t.me/" + h;
    if (p == "threads") return "https://www.threads.net/@" + h;
    if (p == "vk") return "https://vk.com/" + h;
    if (p == "truthsocial") return "https://truthsocial.com/@" + h;
    if (p == "snapchat") return "https://www.snapchat.com/add/" + h;
    if (p == "soundcloud") return "https://soundcloud.com/" + h;
    if (p == "flickr") return "https://www.flickr.com/people/" + h;
    if (p == "pinterest") return "https://www.pinterest.com/" + h + "/";
    if (p == "medium") return "https://medium.com/@" + (h[0] == '@' ? h.substr(1) : h);
    if (p == "tumblr") return "https://" + h + ".tumblr.com/";
    if (p == "discord") return "https://discord.gg/" + h;
    if (p == "gab") return "https://gab.com/" + h;
    if (p == "patreon") return "https://www.patreon.com/" + h;
    if (p == "hackernews") return "https://news.ycombinator.com/user?id=" + h;
    if (p == "weibo") return "https://weibo.com/" + h;
    if (p == "ok") return "https://ok.ru/" + h;
    if (p == "mastodon") {
        std::string x = h[0] == '@' ? h.substr(1) : h;
        size_t at = x.find('@');
        if (at != std::string::npos) return "https://" + x.substr(at + 1) + "/@" + x.substr(0, at);
    }
    return "";
}

std::string path() { std::lock_guard<std::mutex> g(mx); return find_path(); }

bool available() {
    std::lock_guard<std::mutex> g(mx);
    return open_locked();
}

json info() {
    std::lock_guard<std::mutex> g(mx);
    json out = {{"available", false}, {"path", find_path()}};
    if (!open_locked()) return out;
    out["available"] = true;
    for (auto q = db.prep("SELECT k, v FROM meta"); q.step();) out[q.s(0)] = q.s(1);
    json src = json::array();
    for (auto q = db.prep("SELECT id, name, what, license, url, rows, updated FROM sources ORDER BY ord"); q.step();)
        src.push_back({{"id", q.s(0)}, {"name", q.s(1)}, {"what", q.s(2)}, {"license", q.s(3)}, {"url", q.s(4)}, {"rows", q.i(5)}, {"updated", q.s(6)}});
    out["sources"] = src;
    std::error_code ec;
    out["bytes"] = (long long)std::filesystem::file_size(std::filesystem::u8path(native(opened)), ec);
    out["engine"] = "SQLite " SQLITE_VERSION " + FTS5";
    json counts = json::object();
    for (const char* t : {"ip4", "ip6", "asn", "rank", "breach", "kev", "epss", "oui", "sanc", "crypto", "city", "airport", "phone_carrier",
                          "phone_geo", "actor", "person", "account", "tor", "site", "maildom", "geo4", "geoplace", "exploit", "phish", "website"})
        counts[t] = db.one_i(std::string("SELECT COUNT(*) FROM ") + t);
    out["counts"] = counts;
    return out;
}

json search(const std::string& q0, int limit) {
    std::lock_guard<std::mutex> g(mx);
    json hits = json::array();
    std::string fq = sql::fts_query(q0);
    if (!open_locked() || fq.empty()) return {{"q", q0}, {"hits", hits}};
    auto st = db.prep("SELECT title, body, kind, ref FROM fts WHERE fts MATCH ? ORDER BY bm25(fts, 8.0, 1.0) LIMIT ?");
    st.all(fq, (long long)limit);
    while (st.step()) {
        std::string k = st.s(2), ref = st.s(3);
        hits.push_back({{"title", st.s(0)}, {"sub", clip(st.s(1), 180)}, {"kind", k}, {"ref", ref}, {"url", url_for(k, ref)},
                        {"open", "omnisight://intel/" + http::q(k + ":" + ref)}});
    }
    long long total = 0;
    auto c = db.prep("SELECT COUNT(*) FROM fts WHERE fts MATCH ?");
    c.bind(1, fq);
    if (c.step()) total = c.i(0);
    return {{"q", q0}, {"hits", hits}, {"total", total}, {"kind", detect(q0)}};
}

std::vector<Linked> linked(const std::string& handle, const std::string& platform) {
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return {};
    return linked_locked(handle, platform);
}

bool enriches(const std::string& m) {
    static const std::set<std::string> E = {"ip", "domain", "email", "phone", "username", "crypto", "cve", "asn", "tor", "url", "threat",
                                            "breaches", "sanctions", "name", "hash", "wigle", "tiktok", "roblox", "steam", "activity", "company", "typo", "aircraft"};
    return E.count(m) > 0;
}

void enrich(const std::string& m, const std::string& target, Result& r) {
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return;
    std::string t = str::trim(target);
    Result tmp(r.kind, r.target);
    tmp.mute = true;   // the rows go to a silent draft first, so an empty lookup leaves no empty section behind
    int n = 0;
    std::string kind = detect(t);
    if ((m == "ip" || m == "threat" || m == "tor") && kind == "ip") n = ip_facts(tmp, t, false);
    else if ((m == "domain" || m == "threat" || m == "typo" || m == "company") && kind == "domain") n = domain_facts(tmp, t, false);
    else if (m == "url") { std::string h = str::host_of(t); if (!h.empty()) n = mod::is_ip(h) ? ip_facts(tmp, h, false) : domain_facts(tmp, h, false); }
    else if ((m == "email" || m == "breaches") && kind == "email") n = email_facts(tmp, t, false);
    else if (m == "breaches" && kind == "domain") n = domain_facts(tmp, t, false);
    else if (m == "phone") n = phone_facts(tmp, t, false);
    else if (m == "username" || m == "activity") n = username_facts(tmp, t, "");
    else if (m == "tiktok") n = username_facts(tmp, t, "tiktok");
    else if (m == "crypto") n = crypto_facts(tmp, t);
    else if (m == "cve" && kind == "cve") n = cve_facts(tmp, t, false);
    else if (m == "cve") n = product_cves(tmp, t, 15);
    else if (m == "aircraft") n = airline_facts(tmp, t);
    else if (m == "asn") { std::string d; for (char c : t) if (isdigit((unsigned char)c)) d += c; if (!d.empty() && d.size() < 11) n = asn_facts(tmp, std::atoll(d.c_str()), false); }
    else if (m == "hash" && kind == "sha1") n = sha1_facts(tmp, t);
    else if (m == "wigle" && kind == "mac") n = mac_facts(tmp, t, false);
    else if (m == "sanctions" || m == "name") {
        n = sanction_name_facts(tmp, t);
        if (m == "name") {
            auto q = db.prep("SELECT ref FROM fts WHERE fts MATCH ? AND kind='person' LIMIT 12");
            q.bind(1, "title:(" + sql::fts_query(t) + ")");
            int shown = 0;
            while (q.step() && shown < 3) {
                long long id = qnum(q.s(0));
                auto p = db.prep("SELECT name, about FROM person WHERE qid=?");
                p.bind(1, id);
                if (!p.step() || str::lower(p.s(0)) != str::lower(t)) continue;
                shown++;
                tmp.kv("Notable match", p.s(0) + (p.s(1).empty() ? "" : " — " + p.s(1)), ACCENT, url_for("person", q.s(0)), true);
                for (auto& [pl, h] : accounts_of(id)) tmp.kv("  " + pname(pl), h, TEXT, account_url(pl, h), true);
                n++;
            }
        }
    }
    if (!n) return;
    r.section("Offline intel (ReconX Intel database)");
    for (auto& f : tmp.findings) {
        RGB col = f.tone == "ok" ? OK : f.tone == "bad" ? BAD : f.tone == "warn" ? WARN : f.tone == "accent" ? ACCENT : f.key.size() > 2 && f.key[0] == ' ' ? DIM : TEXT;
        r.kv(f.key, f.value, col, f.url, f.hit);
    }
    for (auto& p : tmp.places) r.places.push_back(p);
}

namespace {
struct Ds { const char* id; const char* title; const char* about; const char* cols; const char* sql; const char* open; };
// each query: ?1 = filter text ('' for none), ?2 = limit, ?3 = offset; column 0 is the reference opened on click
const Ds DATASETS[] = {
    {"kev", "Exploited right now", "CISA's known-exploited vulnerabilities, newest first", "CVE|Product|Vulnerability|Added|Ransomware",
     "SELECT cve, cve, vendor||' '||product, name, added, ransomware FROM kev WHERE ?1='' OR (cve||' '||vendor||' '||product||' '||name) LIKE '%'||?1||'%' ORDER BY added DESC LIMIT ?2 OFFSET ?3", "kev:"},
    {"exploit", "Public exploits", "Exploit-DB proofs of concept, newest first", "EDB-ID|Title|Type|Platform|Published|CVEs",
     "SELECT eid, eid, title, type, platform, date, cves FROM exploit WHERE ?1='' OR (title||' '||platform||' '||cves) LIKE '%'||?1||'%' ORDER BY date DESC, eid DESC LIMIT ?2 OFFSET ?3", "exploit:"},
    {"breach", "Biggest breaches", "Have I Been Pwned catalogue by size (which data leaked, never the records)", "Breach|Site|Accounts|Happened|Kinds of data",
     "SELECT name, title, domain, accounts, date, classes FROM breach WHERE ?1='' OR (title||' '||domain||' '||classes) LIKE '%'||?1||'%' ORDER BY accounts DESC LIMIT ?2 OFFSET ?3", "breach:"},
    {"breachnew", "Newest breaches", "Most recently published breaches", "Breach|Site|Accounts|Published|Kinds of data",
     "SELECT name, title, domain, accounts, added, classes FROM breach WHERE ?1='' OR (title||' '||domain||' '||classes) LIKE '%'||?1||'%' ORDER BY added DESC LIMIT ?2 OFFSET ?3", "breach:"},
    {"tor", "Tor exit nodes", "Relays where Tor traffic leaves onto the internet", "Nickname|Country|Network|Running since|Addresses",
     "SELECT fp, nick, cc, as_name, substr(first_seen,1,10), addrs FROM tor WHERE exit=1 AND (?1='' OR (nick||' '||cc||' '||as_name||' '||addrs) LIKE '%'||?1||'%') ORDER BY first_seen LIMIT ?2 OFFSET ?3", "tor:"},
    {"c2", "Botnet servers", "Command-and-control servers tracked by abuse.ch Feodo Tracker", "IP|Malware|Port|Status|Last online|Network",
     "SELECT ip, ip, malware, port, status, last_online, as_name FROM c2 WHERE ?1='' OR (ip||' '||malware||' '||as_name) LIKE '%'||?1||'%' ORDER BY last_online DESC LIMIT ?2 OFFSET ?3", ""},
    {"phish", "Phishing domains", "Domains currently used for phishing (Phishing.Database)", "Domain",
     "SELECT domain, domain FROM phish WHERE ?1='' OR domain LIKE '%'||?1||'%' LIMIT ?2 OFFSET ?3", ""},
    {"drop", "Hijacked networks", "Spamhaus DROP: address blocks run by spammers and criminals", "Block|Reference",
     "SELECT cidr, cidr, label FROM net4 WHERE kind='drop' AND (?1='' OR (cidr||' '||label) LIKE '%'||?1||'%') UNION ALL SELECT cidr, cidr, label FROM net6 WHERE kind='drop' AND (?1='' OR (cidr||' '||label) LIKE '%'||?1||'%') LIMIT ?2 OFFSET ?3", ""},
    {"sanc", "Sanctions lists", "US Treasury OFAC and UN Security Council, newest first", "Name|Type|Programme|Country|Listed",
     "SELECT src||':'||id, name, type, program, country, listed FROM sanc WHERE ?1='' OR (name||' '||program||' '||country) LIKE '%'||?1||'%' ORDER BY listed DESC LIMIT ?2 OFFSET ?3", "sanc:"},
    {"crypto", "Sanctioned wallets", "Crypto addresses on the OFAC list", "Address|Coin|List",
     "SELECT addr, addr, coin, src FROM crypto WHERE ?1='' OR (addr||' '||coin) LIKE '%'||?1||'%' LIMIT ?2 OFFSET ?3", ""},
    {"actor", "Threat actors", "MITRE ATT&CK groups, malware and campaigns", "ID|Name|Kind|Also called",
     "SELECT id, id, name, kind, aliases FROM actor WHERE ?1='' OR (id||' '||name||' '||aliases) LIKE '%'||?1||'%' ORDER BY kind DESC, name LIMIT ?2 OFFSET ?3", "actor:"},
    {"cve", "Every CVE", "All published vulnerabilities (NIST NVD), newest first; filter by CVE ID or product", "CVE|Score|Severity|Published|Products|What it is",
     "SELECT id, id, score, sev, pub, products, substr(about,1,180) FROM cve WHERE ?1='' OR id LIKE ?1||'%' OR id IN (SELECT cve FROM cve_prod WHERE prod LIKE '%'||replace(lower(?1),' ','_')||'%' LIMIT 20000) ORDER BY pub DESC, id DESC LIMIT ?2 OFFSET ?3", "cve:"},
    {"critical", "Critical CVEs", "CVSS 9.0 and up, newest first", "CVE|Score|Published|Products|What it is",
     "SELECT id, id, score, pub, products, substr(about,1,180) FROM cve WHERE score>=9 AND (?1='' OR id IN (SELECT cve FROM cve_prod WHERE prod LIKE '%'||replace(lower(?1),' ','_')||'%' LIMIT 20000)) ORDER BY pub DESC, id DESC LIMIT ?2 OFFSET ?3", "cve:"},
    {"cwe", "Weakness types", "MITRE CWE: the kinds of bugs CVEs are", "CWE|Name|Level|Likelihood",
     "SELECT id, 'CWE-'||id, name, abstraction, likelihood FROM cwe WHERE ?1='' OR ('CWE-'||id||' '||name) LIKE '%'||?1||'%' ORDER BY id LIMIT ?2 OFFSET ?3", "cwe:"},
    {"capec", "Attack patterns", "MITRE CAPEC: how attackers use weaknesses", "CAPEC|Name|Severity|Likelihood",
     "SELECT id, 'CAPEC-'||id, name, severity, likelihood FROM capec WHERE ?1='' OR ('CAPEC-'||id||' '||name) LIKE '%'||?1||'%' ORDER BY id LIMIT ?2 OFFSET ?3", "capec:"},
    {"badip", "Blocklisted IPs", "IPsum: addresses named on the most public blocklists", "IP|Blocklists",
     "SELECT ((ip>>24)&255)||'.'||((ip>>16)&255)||'.'||((ip>>8)&255)||'.'||(ip&255) a, a, lists FROM badip WHERE ?1='' OR a LIKE ?1||'%' ORDER BY lists DESC, ip LIMIT ?2 OFFSET ?3", ""},
    {"airline", "Airlines", "Airlines by ICAO code, radio callsign and country (OpenFlights)", "ICAO|IATA|Airline|Callsign|Country|Flying",
     "SELECT CASE WHEN icao<>'' THEN icao ELSE iata END, icao, iata, name, callsign, country, CASE active WHEN 1 THEN 'yes' ELSE 'no' END FROM airline WHERE (icao<>'' OR iata<>'') AND (?1='' OR (icao||' '||iata||' '||name||' '||callsign||' '||country) LIKE '%'||?1||'%') ORDER BY active DESC, name LIMIT ?2 OFFSET ?3", "airline:"},
    {"postal", "Postal codes", "Postal codes worldwide with place and position (GeoNames); filter by code or place", "Code|Country|Place|Region|District",
     "SELECT cc||' '||code, code, cc, place, admin1, admin2 FROM postal WHERE ?1='' OR code LIKE ?1||'%' OR place LIKE ?1||'%' LIMIT ?2 OFFSET ?3", ""},
    {"site", "Username sites", "Every site ReconX knows how to check a username on (WhatsMyName, Maigret, Sherlock)", "Site|Tags|Profile address",
     "SELECT name, name, cat, url FROM site WHERE ?1='' OR (name||' '||cat||' '||url) LIKE '%'||?1||'%' ORDER BY name COLLATE NOCASE LIMIT ?2 OFFSET ?3", "site:"},
    {"website", "Who runs which website", "Official websites of notable organisations, people and places (Wikidata)", "Website|Owner|About",
     "SELECT 'person:Q'||p.qid, w.domain, p.name, p.about FROM website w JOIN person p ON p.qid=w.qid WHERE ?1='' OR (w.domain||' '||p.name) LIKE '%'||?1||'%' LIMIT ?2 OFFSET ?3", ""},
};

bool has_table(const char* t) { return db.one_i(std::string("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='") + t + "'") > 0; }
}   // namespace

json ip_brief(const std::string& ip) {
    std::lock_guard<std::mutex> g(mx);
    json o = json::object();
    if (!open_locked()) return o;
    Result r("intel", ip);
    r.mute = true;
    ip_facts(r, ip, false);
    for (auto& f : r.findings) {
        if (f.key == "Network owner") {
            o["org"] = f.value;
            size_t sp = f.value.find(' ');
            o["asn"] = f.value.substr(0, sp);
        } else if (f.key == "Location (approximate)") o["city"] = f.value.substr(0, f.value.find(" · "));
        else if (f.key == "Cloud / hosting") o["cloud"] = f.value;
        else if (f.key == "Tor relay") o["tor"] = true;
        else if (f.tone == "bad") o["bad"] = f.key + ": " + f.value;
    }
    return o;
}

json vuln_brief(const std::string& sw) {
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked() || !has_table("cve_prod")) return json::object();
    // web technology names -> NVD CPE vendor:product
    static const std::map<std::string, std::string> CPE = {
        {"nginx", "f5:nginx|nginx:nginx"}, {"apache", "apache:http_server"}, {"apache http server", "apache:http_server"}, {"iis", "microsoft:internet_information_services"},
        {"microsoft iis", "microsoft:internet_information_services"}, {"php", "php:php"}, {"wordpress", "wordpress:wordpress"}, {"drupal", "drupal:drupal"},
        {"joomla", "joomla:joomla\\!"}, {"jquery", "jquery:jquery"}, {"jquery ui", "jqueryui:jquery_ui"}, {"bootstrap", "getbootstrap:bootstrap"},
        {"angularjs", "angularjs:angular.js"}, {"react", "facebook:react"}, {"vue.js", "vuejs:vue.js"}, {"next.js", "vercel:next.js"}, {"nuxt.js", "nuxt:nuxt"},
        {"magento", "magento:magento"}, {"shopify", ""}, {"wix", ""}, {"squarespace", ""}, {"cloudflare", ""}, {"tomcat", "apache:tomcat"},
        {"apache tomcat", "apache:tomcat"}, {"express", "expressjs:express"}, {"django", "djangoproject:django"}, {"laravel", "laravel:laravel"},
        {"ruby on rails", "rubyonrails:rails"}, {"asp.net", "microsoft:asp.net"}, {"openresty", "openresty:openresty"}, {"litespeed", "litespeedtech:litespeed_web_server"},
        {"varnish", "varnish-cache:varnish"}, {"confluence", "atlassian:confluence_server"}, {"jira", "atlassian:jira_server"}, {"grafana", "grafana:grafana"},
        {"gitlab", "gitlab:gitlab"}, {"jenkins", "jenkins:jenkins"}, {"exchange", "microsoft:exchange_server"}, {"sharepoint", "microsoft:sharepoint_server"},
        {"moodle", "moodle:moodle"}, {"prestashop", "prestashop:prestashop"}, {"woocommerce", "woocommerce:woocommerce"}, {"ghost", "ghost:ghost"},
        {"phpmyadmin", "phpmyadmin:phpmyadmin"}, {"roundcube", "roundcube:webmail"}, {"zimbra", "zimbra:collaboration"}, {"citrix", "citrix:netscaler_application_delivery_controller"},
        {"fortinet", "fortinet:fortios"}, {"pulse secure", "ivanti:connect_secure"}, {"openssl", "openssl:openssl"}, {"openssh", "openbsd:openssh"}};
    std::string k = str::lower(str::trim(sw));
    size_t sl = k.find('/');
    if (sl != std::string::npos) k = k.substr(0, sl);   // "nginx/1.18.0" -> "nginx"
    std::string cpe;
    auto it = CPE.find(k);
    if (it != CPE.end()) { if (it->second.empty()) return json::object(); cpe = it->second; }
    else if (k.find(' ') == std::string::npos && k.size() >= 3) cpe = k + ":" + k;
    else return json::object();
    auto parts = str::split(cpe, '|');
    std::string in = "?";
    for (size_t i = 1; i < parts.size(); i++) in += ",?";
    auto q = db.prep("SELECT COUNT(DISTINCT c.id), SUM(c.score>=9), SUM(c.id IN (SELECT cve FROM kev)), MAX(c.pub) FROM cve_prod p JOIN cve c ON c.id=p.cve WHERE p.prod IN (" + in + ")");
    for (size_t i = 0; i < parts.size(); i++) q.bind((int)i + 1, parts[i]);
    if (!q.step() || !q.i(0)) return json::object();
    return {{"name", sw}, {"cpe", parts[0]}, {"total", q.i(0)}, {"critical", q.i(1)}, {"exploited", q.i(2)}, {"newest", q.s(3)}};
}

json datasets() {
    std::lock_guard<std::mutex> g(mx);
    json out = json::array();
    if (!open_locked()) return out;
    for (auto& d : DATASETS) out.push_back({{"id", d.id}, {"title", d.title}, {"about", d.about}});
    return out;
}

json browse(const std::string& id, const std::string& filter, int offset, int limit) {
    std::lock_guard<std::mutex> g(mx);
    if (!open_locked()) return {{"error", "the Intel database is not installed"}};
    const Ds* d = nullptr;
    for (auto& x : DATASETS) if (id == x.id) d = &x;
    if (!d) return {{"error", "unknown dataset"}};
    static const std::map<std::string, const char*> NEED = {{"exploit", "exploit"}, {"phish", "phish"}, {"website", "website"}, {"cve", "cve"}, {"critical", "cve"}, {"cwe", "cwe"},
                                                                    {"capec", "capec"}, {"badip", "badip"}, {"airline", "airline"}, {"postal", "postal"}};
    auto nd = NEED.find(id);
    if (nd != NEED.end() && !has_table(nd->second)) return {{"error", "this dataset needs a newer database: press Update"}};
    limit = std::clamp(limit, 1, 200);
    offset = std::max(0, offset);
    std::string f = str::trim(filter).substr(0, 100);
    json rows = json::array();
    auto q = db.prep(d->sql);
    q.bind(1, f).bind(2, (long long)limit + 1).bind(3, (long long)offset);
    int ncol = q.cols();
    bool more = false;
    while (q.step()) {
        if ((int)rows.size() == limit) { more = true; break; }
        json row = json::array();
        for (int c = 1; c < ncol; c++) row.push_back(q.s(c));
        std::string ref = q.s(0), open;
        if (id == "website") open = "omnisight://intel/" + http::q(ref);
        else if (*d->open) open = "omnisight://intel/" + http::q(std::string(d->open) + ref);
        else if (id == "drop") open = "omnisight://intel/" + http::q(ref.substr(0, ref.find('/')));
        else open = "omnisight://intel/" + http::q(ref);
        rows.push_back({{"cells", row}, {"open", open}});
    }
    return {{"id", d->id}, {"title", d->title}, {"about", d->about}, {"cols", str::split(d->cols, '|')}, {"rows", rows},
            {"offset", offset}, {"more", more}, {"filter", f}};
}

json bulk(const std::string& text, size_t max_lines) {
    std::lock_guard<std::mutex> g(mx);
    json out = json::array();
    if (!open_locked()) return {{"error", "the Intel database is not installed"}, {"rows", out}};
    std::set<std::string> seen;
    size_t total = 0;
    for (auto& raw : str::split(text, '\n')) {
        std::string t = str::trim(raw);
        if (!t.empty() && t.back() == '\r') t.pop_back();
        t = str::trim(t);
        if (t.empty() || t[0] == '#' || !seen.insert(str::lower(t)).second) continue;
        if (++total > max_lines) break;
        Result r("intel", t);
        r.mute = true;
        std::string k = detect(t);
        if (k == "ip") ip_facts(r, t, false);
        else if (k == "domain") domain_facts(r, t, false);
        else if (k == "email") email_facts(r, t, false);
        else if (k == "phone") phone_facts(r, t, false);
        else if (k == "cve") cve_facts(r, t, false);
        else if (k == "asn") asn_facts(r, std::atoll(t.c_str() + 2), false);
        else if (k == "mac") mac_facts(r, t, false);
        else if (k == "sha1") sha1_facts(r, t);
        else if (k == "port") port_facts(r, std::atoi(t.c_str()));
        else {
            std::string h = str::host_of(t);
            if (!h.empty() && h != t) { k = "url"; if (mod::is_ip(h)) ip_facts(r, h, false); else domain_facts(r, h, false); }
            else {
                crypto_facts(r, t);
                sanction_name_facts(r, t);
                if (t.find(' ') == std::string::npos && t.size() <= 60) username_facts(r, t, "");
            }
        }
        int worst = 0;   // 0 nothing, 1 info, 2 warn, 3 bad
        json facts = json::array();
        std::string loc;
        for (auto& fd : r.findings) {
            if (fd.key.empty() || fd.key[0] == ' ') continue;
            int w = fd.tone == "bad" ? 3 : fd.tone == "warn" ? 2 : 1;
            worst = std::max(worst, w);
            if (fd.key == "Location (approximate)") loc = fd.value.substr(0, fd.value.find(" · "));
            if (facts.size() < 6) facts.push_back({{"k", fd.key}, {"v", clip(fd.value, 160)}, {"tone", fd.tone}, {"url", fd.url}});
        }
        out.push_back({{"q", t}, {"kind", k}, {"verdict", worst == 3 ? "bad" : worst == 2 ? "warn" : worst ? "info" : "none"},
                       {"facts", facts}, {"loc", loc}, {"open", "omnisight://intel/" + http::q(t)}});
    }
    return {{"rows", out}, {"truncated", total > max_lines}, {"max", max_lines}};
}

json update_status() {
    std::lock_guard<std::mutex> g(umx);
    return {{"state", ustate}, {"msg", umsg}, {"bytes", ubytes}};
}

bool start_update(std::string& err) {
    {
        std::lock_guard<std::mutex> g(umx);
        if (ustate == "checking" || ustate == "downloading") { err = "already running"; return false; }
        ustate = "checking"; umsg = "looking for the newest database"; ubytes = 0;
    }
    std::thread([] {
        auto fail = [](const std::string& m) { std::lock_guard<std::mutex> g(umx); ustate = "error"; umsg = m; };
        std::string repo = CONF.update_url;
        if (repo.find('/') == std::string::npos || str::starts(repo, "http")) return fail("updates are set to a custom address; get reconx-intel.db from your release page");
        std::vector<std::pair<std::string, std::string>> h{{"Accept", "application/vnd.github+json"}, {"User-Agent", "ReconX-updater"}};
        json j = http::get_json("https://api.github.com/repos/" + repo + "/releases?per_page=10", 20, h);
        std::string url, sha_url;
        long long size = 0;
        if (j.is_array())
            for (auto& rel : j) {
                if (!rel.is_object() || !rel.contains("assets") || !rel["assets"].is_array()) continue;
                for (auto& a : rel["assets"]) {
                    std::string n = a.value("name", ""), u = a.value("browser_download_url", "");
                    if (n == "reconx-intel.db") { url = u; size = a.value("size", 0LL); }
                    if (n == "reconx-intel.db.sha256") sha_url = u;
                }
                if (!url.empty()) break;
                sha_url.clear();
            }
        if (url.empty()) return fail("no release has a reconx-intel.db asset yet");
        if (!str::starts(url, "https://")) return fail("refusing a download that is not HTTPS");
        if (sha_url.empty()) return fail("the release publishes no SHA-256 for the database, so it cannot be verified");
        http::Resp sr = http::get(sha_url, 20, 4096);
        std::string want = str::lower(str::trim(sr.body).substr(0, 64));
        if (!sr.ok() || want.size() != 64) return fail("could not read the database's SHA-256");
        {
            std::lock_guard<std::mutex> g(umx);
            ustate = "downloading"; ubytes = size;
            umsg = "downloading " + std::to_string(size / 1000000) + " MB";
        }
        http::Resp got = http::get(url, 1800, (size_t)2'000'000'000);
        if (!got.ok()) return fail("download failed (" + (got.status ? std::to_string(got.status) : got.error) + ")");
        std::string hex = str::lower(hashing::sha256(got.body));   // hashing::sha256 already returns lower-case hex
        if (hex != want) return fail("the download did not match its published SHA-256: discarded");
        if (got.body.compare(0, 15, "SQLite format 3") != 0) return fail("the download is not a database");
        std::string dst = fsx::join(fsx::app_dir(), "data\\reconx-intel.db");
        fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
        if (!fsx::write(dst + ".part", got.body)) return fail("could not write the database file");
        {
            std::lock_guard<std::mutex> g(mx);
            db.close();
            opened.clear();
            std::error_code ec;
            std::filesystem::rename(std::filesystem::u8path(native(dst + ".part")), std::filesystem::u8path(native(dst)), ec);
            if (ec) return fail("could not replace the old database: " + ec.message());
        }
        std::lock_guard<std::mutex> g(umx);
        ustate = "done"; umsg = "installed the newest database"; ubytes = (long long)got.body.size();
    }).detach();
    return true;
}

}   // namespace intel

// ── the Intel module: anything in, offline facts out ─────────────────────────────────────────
namespace mod {
ResultPtr intel(const std::string& in, const Opt&) {
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("intel", t);
    banner("ReconX Intel database", t, "offline: IP owners, threat lists, breaches catalogue, CVEs, sanctions, people, places");
    std::lock_guard<std::mutex> g(intel::mx);
    if (!intel::open_locked()) {
        res->note("The Intel database is not installed. Open Database → Intel and press Download, or put reconx-intel.db in the data folder.", WARN);
        return res;
    }
    // a record opened from a search hit: kind:ref
    static const std::set<std::string> KINDS = {"person", "sanc", "actor", "city", "airport", "asn", "kev", "cve", "breach", "tor", "site", "country", "exploit", "cwe", "capec", "airline"};
    size_t c = t.find(':');
    if (c != std::string::npos && KINDS.count(t.substr(0, c))) {
        if (!intel::record(*res, t.substr(0, c), t.substr(c + 1))) res->note("That record is not in this version of the database.", WARN);
        return res;
    }
    {
        static const std::regex CW(R"(^(CWE|CAPEC)-(\d{1,5})$)", std::regex::icase);
        std::smatch m;
        if (std::regex_match(t, m, CW)) {
            if (!intel::record(*res, str::lower(m[1].str()), m[2].str())) res->note("That ID is not in this version of the database.", WARN);
            return res;
        }
    }
    std::string kind = intel::detect(t);
    int n = 0;
    if (kind == "ip") { res->section("IP address"); n = intel::ip_facts(*res, t, true); }
    else if (kind == "cve") { res->section("Vulnerability"); n = intel::cve_facts(*res, t, true); }
    else if (kind == "asn") { res->section("Network (ASN)"); n = intel::asn_facts(*res, std::atoll(t.c_str() + 2), true); }
    else if (kind == "mac") { res->section("MAC address"); n = intel::mac_facts(*res, t, true); }
    else if (kind == "sha1") { res->section("Certificate / file hash"); n = intel::sha1_facts(*res, t); if (!n) res->kv("SSL blacklist", "not a known malicious certificate", OK); }
    else if (kind == "email") { res->section("E-mail address"); n = intel::email_facts(*res, t, true); }
    else if (kind == "phone") { res->section("Phone number"); n = intel::phone_facts(*res, t, true); }
    else if (kind == "domain") { res->section("Domain"); n = intel::domain_facts(*res, t, true); }
    else if (kind == "port") { res->section("Port"); n = intel::port_facts(*res, std::atoi(t.c_str())); }
    else if (kind == "iata" || kind == "icao") {
        res->section("Airport");
        auto q = intel::db.prep(std::string("SELECT ") + intel::AIRPORT_COLS + " FROM airport WHERE iata=? OR icao=? OR ident=? LIMIT 3");
        q.all(t, t, t);
        n = intel::airport_rows(*res, q);
    }
    // anything else (and short codes that were not airports): crypto, accounts, sanctions, full text
    if (kind == "text" || kind == "iata" || kind == "icao" || kind == "port") {
        res->section("Postal code");
        int np = intel::postal_facts(*res, t);
        res->section("Flight / airline");
        np += intel::airline_facts(*res, t);
        n += np;
        if (np && kind != "text") kind = "matched";
        if (kind == "text" && t.size() <= 40) { res->section("Known vulnerabilities (NVD)"); n += intel::product_cves(*res, t, 15); }
        res->section("Sanctions");
        n += intel::crypto_facts(*res, t);
        n += intel::sanction_name_facts(*res, t);
        if (t.find(' ') == std::string::npos) {
            res->section("Accounts of notable people (Wikidata)");
            n += intel::username_facts(*res, t, "");
        }
    }
    // full-text matches across every dataset
    std::string fq = sql::fts_query(t);
    bool coded = std::regex_match(t, std::regex(R"(^[A-Za-z]{0,2}[ -]?\d[\d -]{2,8}$|^[A-Za-z]{3}\d{1,4}[A-Za-z]{0,2}$)"));
    if (!fq.empty() && kind != "ip" && kind != "email" && kind != "phone" && kind != "mac" && kind != "sha1" && !(coded && n > 0)) {
        auto st = intel::db.prep("SELECT title, body, kind, ref FROM fts WHERE fts MATCH ? ORDER BY bm25(fts, 8.0, 1.0) LIMIT 24");
        st.bind(1, fq);
        static const std::map<std::string, std::string> KN = {{"person", "Person/brand"}, {"sanc", "Sanctions"}, {"actor", "Threat actor"}, {"city", "City"},
            {"airport", "Airport"}, {"asn", "Network"}, {"kev", "Exploited CVE"}, {"breach", "Breach"}, {"tor", "Tor relay"}, {"site", "Username site"}, {"country", "Country"}, {"exploit", "Exploit"},
            {"cwe", "Weakness type"}, {"capec", "Attack pattern"}, {"airline", "Airline"}};
        bool first = true;
        while (st.step()) {
            if (first) { res->section("Everything matching in the database"); first = false; }
            auto k = KN.find(st.s(2));
            res->kv(k == KN.end() ? st.s(2) : k->second, st.s(0) + " · " + intel::clip(st.s(1), 110), TEXT, "omnisight://intel/" + http::q(st.s(2) + ":" + st.s(3)), true);
            n++;
        }
    }
    if (!n) res->note("Nothing about this in the offline database. Try the online modules for a live lookup.", DIM);
    std::string built = intel::db.one_s("SELECT v FROM meta WHERE k='built'");
    res->note("Answered offline from the ReconX Intel database (built " + built + "). Nothing was sent anywhere.", DIM);
    return res;
}
}   // namespace mod
