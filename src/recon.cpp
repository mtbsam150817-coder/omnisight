// ReconX — Minecraft profile, Minecraft server, Discord ID and breach lookups.
//
// Each module prints to the console like every other module and also fills Result::data, a
// structured payload the desktop app draws its own views from (skins, server cards, badges …).
#include "platform.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <future>
#include <map>
#include <mutex>
#include <set>

#include "common.hpp"
#include "modules.hpp"
#include "recon.hpp"

using namespace ui;

namespace mod {
namespace {

using http::q;
const auto npos = std::string::npos;

// ── small helpers ────────────────────────────────────────────────────────────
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
bool jb(const json& j, const char* k, bool d = false) {
    return j.is_object() && j.contains(k) && j[k].is_boolean() ? j[k].get<bool>() : d;
}
const json& jo(const json& j, const char* k) {
    static const json NUL;
    return j.is_object() && j.contains(k) ? j[k] : NUL;
}
std::string unquote(std::string s) {
    s = str::trim(s);
    if (s.size() >= 2 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) s = s.substr(1, s.size() - 2);
    return str::trim(s);
}
std::string utc(time_t t, const char* f = "%Y-%m-%d %H:%M UTC") {
    if (t <= 0) return "";
    std::tm tm{};
    gmtime_s(&tm, &t);
    char b[64];
    strftime(b, sizeof b, f, &tm);
    return b;
}
std::string iso(time_t t) { return utc(t, "%Y-%m-%dT%H:%M:%SZ"); }

std::string mime_of(const std::string& b) {
    if (b.size() < 12) return "";
    const unsigned char* u = (const unsigned char*)b.data();
    if (u[0] == 0x89 && u[1] == 'P') return "image/png";
    if (u[0] == 0xFF && u[1] == 0xD8) return "image/jpeg";
    if (u[0] == 'G' && u[1] == 'I' && u[2] == 'F') return "image/gif";
    if (u[0] == 'R' && u[1] == 'I' && u[8] == 'W' && u[9] == 'E') return "image/webp";
    return "";
}
std::string data_url(const std::string& bytes) {
    std::string m = mime_of(bytes);
    return m.empty() ? "" : "data:" + m + ";base64," + hashing::b64_encode(bytes);
}
std::string fetch_image(const std::string& url, size_t limit = 4'000'000) {
    if (url.empty()) return "";
    http::Resp r = http::get(url, 12, limit);
    return r.ok() && !mime_of(r.body).empty() ? r.body : "";
}
std::string thousands(long long n) { return str::fmt_int(n); }

// Snowflakes (Discord): milliseconds since 2015-01-01 in the top 42 bits
bool is_snowflake(const std::string& s) { return s.size() >= 15 && s.size() <= 20 && str::is_digits(s); }
unsigned long long snow(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 10); }
time_t snow_time(unsigned long long id) { return (time_t)(((id >> 22) + 1420070400000ULL) / 1000ULL); }

// ── cached JSON files (data\cache) ───────────────────────────────────────────
std::string cache_dir() {
    std::string d = fsx::join(fsx::app_dir(), "data\\cache");
    fsx::mkdirs(d);
    return d;
}
// The cached copy while it is younger than max_age; otherwise a fresh one (and the stale copy
// when the network is down).
json cached_json(const std::string& name, const std::string& url, long max_age, size_t limit,
                 const std::vector<std::pair<std::string, std::string>>& headers = {}) {
    std::string path = fsx::join(cache_dir(), name);
    json old = json::parse(fsx::read(path), nullptr, false);
    long long now = (long long)std::time(nullptr);
    if (old.is_object() && old.contains("fetched") && old["fetched"].is_number() && old.contains("data") &&
        now - old["fetched"].get<long long>() < max_age)
        return old["data"];
    http::Resp r = http::get(url, 30, limit, headers);
    json j = r.ok() ? json::parse(r.body, nullptr, false) : json();
    if (!j.is_discarded() && !j.is_null()) {
        fsx::write(path, json{{"fetched", now}, {"data", j}}.dump());
        return j;
    }
    return old.is_object() && old.contains("data") ? old["data"] : json();
}

// ══ Minecraft profile ═════════════════════════════════════════════════════════
bool mc_name_ok(const std::string& s) {
    if (s.empty() || s.size() > 16) return false;
    for (char ch : s)
        if (!isalnum((unsigned char)ch) && ch != '_') return false;
    return true;
}
std::string undash(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
    return str::lower(s);
}
bool is_uuid(const std::string& s) {
    std::string u = undash(s);
    if (u.size() != 32) return false;
    for (char ch : u)
        if (!isxdigit((unsigned char)ch)) return false;
    return true;
}
std::string dashed(const std::string& u) {
    if (u.size() != 32) return u;
    return u.substr(0, 8) + "-" + u.substr(8, 4) + "-" + u.substr(12, 4) + "-" + u.substr(16, 4) + "-" + u.substr(20);
}
// Name history: Mojang dropped its own endpoint in 2022, so this asks a public mirror and reads
// whatever list of names it answers with. Empty when that service is unreachable.
json find_names(const json& j, int depth = 0) {
    if (depth > 4) return json();
    if (j.is_array() && !j.empty() && j[0].is_object() && (j[0].contains("username") || j[0].contains("name"))) return j;
    if (j.is_object())
        for (auto& [k, v] : j.items()) {
            std::string lk = str::lower(k);
            if ((v.is_array() || v.is_object()) && (lk.find("name") != npos || lk == "data" || lk == "player" || depth == 0)) {
                json f = find_names(v, depth + 1);
                if (!f.is_null()) return f;
            }
        }
    return json();
}
json name_history(const std::string& uuid) {
    json j = http::get_json("https://api.crafty.gg/api/v2/players/" + dashed(uuid), 8);
    json arr = find_names(j);
    json out = json::array();
    if (!arr.is_array()) return out;
    for (auto& e : arr) {
        std::string n = js(e, "username");
        if (n.empty()) n = js(e, "name");
        if (n.empty()) continue;
        std::string when = js(e, "changed_at");
        if (when.empty()) when = js(e, "changedToAt");
        if (when.empty()) when = js(e, "date");
        if (!when.empty() && str::is_digits(when)) {   // epoch, seconds or milliseconds
            long long t = std::stoll(when);
            if (t > 100000000000LL) t /= 1000;
            when = utc((time_t)t, "%Y-%m-%d");
        } else if (when.size() > 10) when = when.substr(0, 10);
        out.push_back({{"name", n}, {"since", when}});
    }
    return out;
}

}  // namespace

ResultPtr minecraft(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    if (str::starts(str::lower(t), "mc:")) t = str::trim(t.substr(3));
    auto res = std::make_shared<Result>("minecraft", t);
    banner("Minecraft profile", t, "username or UUID \xe2\x86\x92 UUID, skin, cape, name history");
    std::string uuid, name;
    {
        Spinner sp("Mojang API");
        if (is_uuid(t)) uuid = undash(t);
        else if (mc_name_ok(t)) {
            http::Resp r = http::get("https://api.mojang.com/users/profiles/minecraft/" + q(t), 10);
            json j = r.ok() ? r.js() : json();
            uuid = undash(js(j, "id"));
            name = js(j, "name");
            if (uuid.empty()) {
                res->note(r.status == 404 || r.status == 204 || r.ok() ? "No Minecraft Java account has the name " + t + "."
                                                                     : "Mojang did not answer (" + (r.status ? std::to_string(r.status) : r.error) + ").",
                          BAD);
                res->data = {{"view", "minecraft"}, {"found", false}, {"query", t}};
                return res;
            }
        } else {
            res->note("Give a Minecraft username (3–16 letters, digits or _) or a UUID.", BAD);
            return res;
        }
    }
    json prof, names;
    std::string skin, cape, skin_url, cape_url, model = "classic";
    {
        Spinner sp("session server \xc2\xb7 skin \xc2\xb7 name history");
        auto fh = std::async(std::launch::async, [&] { return name_history(uuid); });
        prof = http::get_json("https://sessionserver.mojang.com/session/minecraft/profile/" + uuid + "?unsigned=true", 10);
        if (name.empty()) name = js(prof, "name");
        json tex;
        if (prof.contains("properties") && prof["properties"].is_array())
            for (auto& p : prof["properties"])
                if (js(p, "name") == "textures") tex = json::parse(hashing::b64url_decode(js(p, "value")), nullptr, false);
        auto& T = jo(tex, "textures");
        skin_url = js(jo(T, "SKIN"), "url");
        cape_url = js(jo(T, "CAPE"), "url");
        if (js(jo(jo(T, "SKIN"), "metadata"), "model") == "slim") model = "slim";
        for (auto* u : {&skin_url, &cape_url})
            if (str::starts(*u, "http://")) *u = "https://" + u->substr(7);
        auto fc = std::async(std::launch::async, [&] { return fetch_image(cape_url, 200'000); });
        skin = fetch_image(skin_url, 200'000);
        cape = fc.get();
        names = fh.get();
    }
    if (name.empty() && prof.is_null()) {
        res->note("No Minecraft Java account has that UUID.", BAD);
        res->data = {{"view", "minecraft"}, {"found", false}, {"query", t}};
        return res;
    }
    if (!names.is_array() || names.empty()) names = json::array({{{"name", name}, {"since", ""}}});
    res->section("Minecraft Java account");
    res->kv("Name", name, ACCENT, "https://namemc.com/profile/" + dashed(uuid), true);
    res->kv("UUID", dashed(uuid));
    res->kv("Short UUID", uuid);
    res->kv("Skin model", model == "slim" ? "slim (Alex arms)" : "classic (Steve arms)");
    res->kv("Skin", skin_url.empty() ? "default skin" : skin_url, TEXT, skin_url);
    res->kv("Cape", cape_url.empty() ? "none" : cape_url, cape_url.empty() ? DIM : OK, cape_url, !cape_url.empty());
    res->kv("Names used", std::to_string(names.size()));
    if (names.size() > 1) {
        res->section("Username history");
        for (auto& n : names) res->kv(js(n, "name"), js(n, "since").empty() ? "earlier name" : "since " + js(n, "since"));
    }
    res->pivots({{"NameMC", "https://namemc.com/profile/" + dashed(uuid)},
                 {"LABY", "https://laby.net/@" + name},
                 {"Crafty", "https://crafty.gg/players/" + dashed(uuid)},
                 {"Plancke (Hypixel)", "https://plancke.io/hypixel/player/stats/" + name}});
    res->avatar = skin;
    res->avatar_from = "Minecraft skin";
    res->data = {{"view", "minecraft"},
                 {"found", true},
                 {"name", name},
                 {"uuid", dashed(uuid)},
                 {"uuid_short", uuid},
                 {"model", model},
                 {"skin", data_url(skin)},
                 {"cape", data_url(cape)},
                 {"skin_url", skin_url},
                 {"names", names},
                 {"links", {{"NameMC", "https://namemc.com/profile/" + dashed(uuid)}, {"LABY", "https://laby.net/@" + name}}}};
    return res;
}

// ══ Minecraft server ══════════════════════════════════════════════════════════
namespace {

#ifdef _WIN32
void net_init() {
    static bool done = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
    (void)done;
}
#else
void net_init() {}
#endif

void put_varint(std::string& o, int v) {
    unsigned u = (unsigned)v;
    do {
        unsigned char b = u & 0x7F;
        u >>= 7;
        if (u) b |= 0x80;
        o += (char)b;
    } while (u);
}
void put_string(std::string& o, const std::string& s) {
    put_varint(o, (int)s.size());
    o += s;
}
std::string packet(const std::string& body) {
    std::string o;
    put_varint(o, (int)body.size());
    return o + body;
}

struct Conn {
    SOCKET s = INVALID_SOCKET;
    std::string buf;
    ~Conn() { if (s != INVALID_SOCKET) closesocket(s); }
    bool fill(size_t n) {
        char tmp[8192];
        while (buf.size() < n) {
            int got = recv(s, tmp, sizeof tmp, 0);
            if (got <= 0) return false;
            buf.append(tmp, got);
        }
        return true;
    }
    bool varint(int& v) {
        v = 0;
        for (int i = 0; i < 5; i++) {
            if (!fill(1)) return false;
            unsigned char b = (unsigned char)buf[0];
            buf.erase(0, 1);
            v |= (b & 0x7F) << (7 * i);
            if (!(b & 0x80)) return true;
        }
        return false;
    }
};

// Connects within ms milliseconds; fills the dotted address it reached.
bool tcp_connect(Conn& c, const std::string& host, int port, int ms, std::string& addr) {
    net_init();
    addrinfo hints{}, *ai = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &ai) != 0 || !ai) return false;
    bool ok = false;
    for (addrinfo* p = ai; p && !ok; p = p->ai_next) {
        SOCKET s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        connect(s, p->ai_addr, (int)p->ai_addrlen);
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        timeval tv{ms / 1000, (ms % 1000) * 1000};
        int err = 0;
        socklen_t el = sizeof err;
        if (select((int)s + 1, nullptr, &w, nullptr, &tv) == 1 && getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &el) == 0 && err == 0) {
            nb = 0;
            ioctlsocket(s, FIONBIO, &nb);
            set_recv_timeout(s, ms);
            char a[INET6_ADDRSTRLEN] = "";
            if (p->ai_family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, a, sizeof a);
            else inet_ntop(AF_INET6, &((sockaddr_in6*)p->ai_addr)->sin6_addr, a, sizeof a);
            addr = a;
            c.s = s;
            ok = true;
        } else closesocket(s);
    }
    freeaddrinfo(ai);
    return ok;
}

// The Java Edition "server list ping": handshake, status request, then a ping for the latency.
bool java_ping(const std::string& host, int port, json& status, int& latency, std::string& addr) {
    Conn c;
    auto t0 = std::chrono::steady_clock::now();
    if (!tcp_connect(c, host, port, 4000, addr)) return false;
    int connect_ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::string hs;
    put_varint(hs, 0x00);
    put_varint(hs, -1);   // protocol: "whatever you speak"
    put_string(hs, host);
    hs += (char)((port >> 8) & 0xFF);
    hs += (char)(port & 0xFF);
    put_varint(hs, 1);    // next state: status
    std::string out = packet(hs) + packet(std::string(1, '\x00'));
    if (send(c.s, out.data(), (int)out.size(), 0) <= 0) return false;
    int len = 0, id = 0, slen = 0;
    if (!c.varint(len) || len <= 0 || len > 4 * 1024 * 1024) return false;
    if (!c.varint(id) || id != 0 || !c.varint(slen) || slen <= 0 || slen > 4 * 1024 * 1024) return false;
    if (!c.fill((size_t)slen)) return false;
    status = json::parse(c.buf.substr(0, (size_t)slen), nullptr, false);
    c.buf.erase(0, (size_t)slen);
    if (!status.is_object()) return false;
    // ping / pong
    std::string pg(1, '\x01');
    pg.append(8, '\x00');
    pg[8] = 7;
    pg = packet(pg);
    auto t1 = std::chrono::steady_clock::now();
    latency = connect_ms;
    if (send(c.s, pg.data(), (int)pg.size(), 0) > 0) {
        int plen = 0;
        if (c.varint(plen) && plen > 0 && plen < 64 && c.fill((size_t)plen))
            latency = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count();
    }
    return true;
}

// Chat components (the modern MOTD format) → the legacy § codes, so the app draws one format.
std::string legacy_of(const json& j) {
    static const std::map<std::string, char> COL = {
        {"black", '0'}, {"dark_blue", '1'}, {"dark_green", '2'}, {"dark_aqua", '3'}, {"dark_red", '4'}, {"dark_purple", '5'},
        {"gold", '6'}, {"gray", '7'}, {"dark_gray", '8'}, {"blue", '9'}, {"green", 'a'}, {"aqua", 'b'}, {"red", 'c'},
        {"light_purple", 'd'}, {"yellow", 'e'}, {"white", 'f'}};
    if (j.is_string()) return j.get<std::string>();
    if (j.is_array()) {
        std::string o;
        for (auto& x : j) o += legacy_of(x);
        return o;
    }
    if (!j.is_object()) return "";
    std::string o;
    std::string col = js(j, "color");
    if (COL.count(col)) o += std::string("\xc2\xa7") + COL.at(col);
    else if (col.size() == 7 && col[0] == '#') o += "\xc2\xa7#" + col.substr(1);   // hex colour (1.16+): §#rrggbb
    if (j.value("bold", false)) o += "\xc2\xa7l";
    if (j.value("italic", false)) o += "\xc2\xa7o";
    if (j.value("underlined", false)) o += "\xc2\xa7n";
    if (j.value("strikethrough", false)) o += "\xc2\xa7m";
    o += js(j, "text");
    if (j.contains("extra")) o += legacy_of(j["extra"]);
    return o;
}
std::string strip_codes(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if ((unsigned char)s[i] == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            i += 2;   // skip the code letter (or #rrggbb)
            if (i < s.size() && s[i] == '#') i += 6;
            continue;
        }
        o += s[i];
    }
    return o;
}

struct AC {
    const char* name;
    std::vector<const char*> marks;   // lower-case, matched against plugin names
};
const std::vector<AC>& anticheats() {
    static const std::vector<AC> L = {
        {"Vulcan", {"vulcan"}}, {"Grim", {"grimac", "grim"}}, {"Matrix", {"matrix"}}, {"Spartan", {"spartan"}},
        {"NoCheatPlus", {"nocheatplus", "ncp"}}, {"AAC", {"aac", "advancedanticheat"}}, {"Verus", {"verus"}},
        {"Karhu", {"karhu"}}, {"Intave", {"intave"}}, {"Polar", {"polar"}}, {"Themis", {"themis"}},
        {"Negativity", {"negativity"}}, {"Horizon", {"horizon"}}, {"Kauri", {"kauri"}}, {"Wraith", {"wraith"}},
        {"Reflex", {"reflex"}}, {"Vertex", {"vertex"}}, {"Godseye", {"godseye"}}, {"LightAntiCheat", {"lightanticheat"}},
        {"Soaroma", {"soaromaac", "soaroma"}}, {"Hawk", {"hawkac", "hawk"}}, {"Anticheat Reloaded", {"anticheatreloaded"}},
        {"Sentinel", {"sentinel"}}, {"Watchdog", {"watchdog"}}, {"Artemis", {"artemis"}}, {"Fiona", {"fiona"}},
    };
    return L;
}
// Large networks run their own, which they name in public.
const std::map<std::string, std::string>& network_ac() {
    static const std::map<std::string, std::string> M = {
        {"hypixel.net", "Watchdog (Hypixel's own)"}, {"cubecraft.net", "Sentinel (CubeCraft's own)"},
        {"mineplex.com", "GWEN (Mineplex's own)"}, {"minemen.club", "Polar"}, {"pvp.land", "Polar"},
        {"mccentral.org", "Vulcan"}, {"hoplite.gg", "Polar"}, {"jartexnetwork.com", "Vulcan"},
        {"wynncraft.com", "custom"}, {"2b2t.org", "none (anarchy)"}, {"blocksmc.com", "Grim"},
    };
    return M;
}
std::string software_of(const std::string& ver, const json& mcs) {
    std::string s = js(mcs, "software");
    if (!s.empty()) return s;
    std::string lv = str::lower(ver);
    for (const char* k : {"velocity", "bungeecord", "waterfall", "travertine", "flamecord", "paper", "purpur", "pufferfish", "folia",
                          "spigot", "craftbukkit", "forge", "neoforge", "fabric", "quilt", "sponge", "geyser", "magma", "mohist", "arclight"})
        if (lv.find(k) != npos) {
            std::string n = k;
            n[0] = (char)toupper(n[0]);
            return n;
        }
    if (lv.find("requires mc") != npos || lv.find(" - ") != npos || lv.find('/') != npos) return "Proxy / multi-version (likely ViaVersion)";
    return "";
}

}  // namespace

ResultPtr mcserver(const std::string& in, const Opt&) {
    std::string t = str::lower(unquote(in));
    for (const char* p : {"https://", "http://", "minecraft://"})
        if (str::starts(t, p)) t = t.substr(strlen(p));
    while (!t.empty() && t.back() == '/') t.pop_back();
    auto res = std::make_shared<Result>("mcserver", t);
    banner("Minecraft server", t, "address \xe2\x86\x92 MOTD, logo, version, players, software, anticheat");
    std::string host = t;
    int port = 25565;
    bool explicit_port = false;
    size_t colon = t.rfind(':');
    if (colon != npos && t.find(':') == colon && str::is_digits(t.substr(colon + 1))) {
        host = t.substr(0, colon);
        port = std::max(1, std::min(65535, atoi(t.substr(colon + 1).c_str())));
        explicit_port = true;
    }
    if (host.empty() || host.find(' ') != npos) {
        res->note("Give a server address, like play.example.net or 1.2.3.4:25565.", BAD);
        return res;
    }
    std::string conn_host = host, srv;
    json st, mcs, bed, geo;
    int latency = -1;
    std::string addr;
    bool online = false;
    {
        Spinner sp("SRV record \xc2\xb7 server list ping \xc2\xb7 mcsrvstat");
        auto fm = std::async(std::launch::async, [&] { return http::get_json("https://api.mcsrvstat.us/3/" + q(t), 15, {{"User-Agent", "ReconX"}}); });
        if (!explicit_port && !mod::is_ip(host)) {
            for (auto& rec : http::dns("_minecraft._tcp." + host, "SRV")) {   // "prio weight port target."
                auto p = str::split(rec, ' ');
                if (p.size() >= 4 && str::is_digits(p[2])) {
                    port = atoi(p[2].c_str());
                    conn_host = p[3];
                    while (!conn_host.empty() && conn_host.back() == '.') conn_host.pop_back();
                    srv = conn_host + ":" + p[2];
                    break;
                }
            }
        }
        online = java_ping(conn_host, port, st, latency, addr);
        mcs = fm.get();
        if (!online && !jb(mcs, "online", false))
            bed = http::get_json("https://api.mcsrvstat.us/bedrock/3/" + q(t), 15, {{"User-Agent", "ReconX"}});
        std::string ip_for_geo = !addr.empty() ? addr : js(mcs, "ip");
        if (ip_for_geo.empty()) ip_for_geo = js(bed, "ip");
        if (!ip_for_geo.empty()) geo = http::get_json("https://ipwho.is/" + ip_for_geo, 8);
        if (addr.empty()) addr = ip_for_geo;
    }
    bool bedrock = !online && jb(bed, "online", false);
    bool up = online || jb(mcs, "online", false) || bedrock;
    const json& M = bedrock ? bed : mcs;

    // MOTD, version, players: the live ping first, then mcsrvstat's view
    std::string motd, version, favicon = js(st, "favicon");
    int proto = -1;
    long long pon = -1, pmax = -1;
    json sample = json::array();
    if (online) {
        motd = legacy_of(jo(st, "description"));
        version = js(jo(st, "version"), "name");
        proto = (int)ji(jo(st, "version"), "protocol", -1);
        pon = ji(jo(st, "players"), "online", -1);
        pmax = ji(jo(st, "players"), "max", -1);
        if (jo(st, "players").contains("sample") && st["players"]["sample"].is_array())
            for (auto& p : st["players"]["sample"])
                if (!js(p, "name").empty()) sample.push_back(strip_codes(js(p, "name")));
    } else if (up) {
        auto& raw = jo(jo(M, "motd"), "raw");
        if (raw.is_array())
            for (size_t i = 0; i < raw.size(); i++) motd += (i ? "\n" : "") + (raw[i].is_string() ? raw[i].get<std::string>() : "");
        version = js(M, "version");
        proto = (int)ji(jo(M, "protocol"), "version", -1);
        pon = ji(jo(M, "players"), "online", -1);
        pmax = ji(jo(M, "players"), "max", -1);
        if (favicon.empty()) favicon = js(M, "icon");
        auto& list = jo(jo(M, "players"), "list");
        if (list.is_array())
            for (auto& p : list) if (!js(p, "name").empty()) sample.push_back(js(p, "name"));
    }
    if (!str::starts(favicon, "data:image/png;base64,")) favicon.clear();

    std::vector<std::string> plugins, mods;
    for (auto& p : jo(mcs, "plugins")) if (!js(p, "name").empty()) plugins.push_back(js(p, "name") + (js(p, "version").empty() ? "" : " " + js(p, "version")));
    for (auto& m : jo(mcs, "mods")) if (!js(m, "name").empty()) mods.push_back(js(m, "name") + (js(m, "version").empty() ? "" : " " + js(m, "version")));
    for (const char* k : {"forgeData", "modinfo"}) {
        auto& fd = jo(st, k);
        for (const char* lk : {"mods", "modList"})
            for (auto& m : jo(fd, lk)) {
                std::string n = js(m, "modId");
                if (n.empty()) n = js(m, "modid");
                if (!n.empty() && std::find(mods.begin(), mods.end(), n) == mods.end()) mods.push_back(n + (js(m, "modmarker").empty() ? "" : " " + js(m, "modmarker")));
            }
    }

    // anticheat: plugins that name one, then what the big networks say about their own
    std::set<std::string> acs;
    std::string ac_how;
    for (auto& p : plugins) {
        std::string lp = str::lower(p.substr(0, p.find(' ')));
        for (auto& a : anticheats())
            for (auto* mk : a.marks)
                if (lp == mk || (strlen(mk) > 4 && lp.find(mk) != npos)) { acs.insert(a.name); ac_how = "from the plugin list"; }
    }
    if (acs.empty()) {
        std::string base = mod::registrable(host);
        if (network_ac().count(base)) { acs.insert(network_ac().at(base)); ac_how = "known for this network"; }
    }
    std::string lmotd = str::lower(strip_codes(motd));
    if (acs.empty())
        for (auto& a : anticheats())
            for (auto* mk : a.marks)
                if (strlen(mk) > 4 && lmotd.find(mk) != npos) { acs.insert(a.name); ac_how = "named in the MOTD"; }
    std::string anticheat = acs.empty() ? "" : str::join(std::vector<std::string>(acs.begin(), acs.end()), ", ");

    std::string software = software_of(version, M);
    bool secure_chat = jb(st, "enforcesSecureChat", false);
    bool ncr = jb(st, "preventsChatReports", false);
    std::string eula = jb(mcs, "eula_blocked", false) ? "yes \xe2\x80\x94 Mojang has blocked this server" : "no";

    res->section(up ? "Server" : "Server (offline)");
    res->kv("Status", up ? (bedrock ? "online (Bedrock Edition)" : "online") : "offline or unreachable", up ? OK : BAD, "", up);
    res->kv("Address", t);
    if (!srv.empty()) res->kv("SRV record", srv);
    res->kv("IP", addr + (addr.empty() ? "" : ":" + std::to_string(port)));
    if (latency >= 0) res->kv("Ping", std::to_string(latency) + " ms (from this computer)");
    res->kv("MOTD", str::squash(strip_codes(motd)));
    res->kv("Version", version + (proto >= 0 ? "  (protocol " + std::to_string(proto) + ")" : ""));
    res->kv("Software", software);
    if (pon >= 0) res->kv("Players", thousands(pon) + " / " + thousands(pmax), ACCENT, "", true);
    res->kv("Anticheat", anticheat.empty() ? "not detected" : anticheat + "  (" + ac_how + ")", anticheat.empty() ? DIM : WARN, "", !anticheat.empty());
    if (online) {
        res->kv("Secure chat", secure_chat ? "enforced (signed chat)" : "not enforced");
        if (ncr) res->kv("Chat reports", "blocked (No Chat Reports)");
    }
    res->kv("EULA blocked", eula, jb(mcs, "eula_blocked", false) ? BAD : TEXT);
    if (geo.is_object() && jb(geo, "success", false)) {
        res->section("Hosting");
        res->kv("Location", js(geo, "city") + ", " + js(geo, "country"));
        res->kv("Network", js(jo(geo, "connection"), "org") + " (AS" + js(jo(geo, "connection"), "asn") + ")");
        res->kv("ISP", js(jo(geo, "connection"), "isp"));
    }
    if (!plugins.empty()) {
        res->section("Plugins (" + std::to_string(plugins.size()) + ")");
        res->kv("Plugins", str::join(plugins, ", "));
    }
    if (!mods.empty()) {
        res->section("Mods (" + std::to_string(mods.size()) + ")");
        res->kv("Mods", str::join(mods, ", "));
    }
    if (!sample.empty()) {
        res->section("Players online (sample)");
        std::vector<std::string> v;
        for (auto& s : sample) v.push_back(s.get<std::string>());
        res->kv("Sample", str::join(v, ", "));
    }
    res->pivots({{"mcsrvstat", "https://mcsrvstat.us/server/" + t},
                 {"NameMC servers", "https://namemc.com/server/" + host},
                 {"minecraft-mp", "https://minecraft-mp.com/servers/search/?q=" + q(host)}});

    json gj;
    if (geo.is_object() && jb(geo, "success", false))
        gj = {{"city", js(geo, "city")}, {"country", js(geo, "country")}, {"flag", js(jo(geo, "flag"), "emoji")},
              {"org", js(jo(geo, "connection"), "org")}, {"asn", js(jo(geo, "connection"), "asn")}, {"isp", js(jo(geo, "connection"), "isp")}};
    res->data = {{"view", "mcserver"},  {"online", up},          {"edition", bedrock ? "Bedrock" : "Java"},
                 {"address", t},        {"host", host},          {"port", port},
                 {"srv", srv},          {"ip", addr},            {"ping", latency},
                 {"motd", motd},        {"motd_clean", strip_codes(motd)},
                 {"version", version},  {"protocol", proto},     {"software", software},
                 {"players", pon},      {"max", pmax},           {"sample", sample},
                 {"anticheat", anticheat}, {"anticheat_how", ac_how},
                 {"plugins", plugins},  {"mods", mods},
                 {"secure_chat", secure_chat}, {"no_chat_reports", ncr},
                 {"eula_blocked", jb(mcs, "eula_blocked", false)},
                 {"favicon", favicon},  {"geo", gj}};
    return res;
}

// ══ Discord ID ════════════════════════════════════════════════════════════════
namespace {

const std::vector<std::pair<unsigned long long, const char*>>& badge_flags() {
    static const std::vector<std::pair<unsigned long long, const char*>> F = {
        {1ULL << 0, "Discord Staff"},          {1ULL << 1, "Partnered Server Owner"},  {1ULL << 2, "HypeSquad Events"},
        {1ULL << 3, "Bug Hunter"},             {1ULL << 6, "HypeSquad Bravery"},       {1ULL << 7, "HypeSquad Brilliance"},
        {1ULL << 8, "HypeSquad Balance"},      {1ULL << 9, "Early Supporter"},         {1ULL << 14, "Bug Hunter (gold)"},
        {1ULL << 16, "Verified Bot"},          {1ULL << 17, "Early Verified Bot Developer"},
        {1ULL << 18, "Moderator Programs Alumni"}, {1ULL << 22, "Active Developer"},
    };
    return F;
}
std::string invite_code(const std::string& s) {
    std::string l = str::lower(s);
    for (const char* p : {"https://", "http://", "www."})
        if (str::starts(l, p)) l = l.substr(strlen(p));
    for (const char* p : {"discord.gg/", "discord.com/invite/", "discordapp.com/invite/", ".gg/"})
        if (str::starts(l, p)) {
            std::string code = s.substr(s.size() - (l.size() - strlen(p)));
            size_t e = code.find_first_of("/?#");
            return e == npos ? code : code.substr(0, e);
        }
    return "";
}
std::string hexcolor(long long v) {
    if (v < 0) return "";
    char b[16];
    snprintf(b, sizeof b, "#%06llx", v & 0xFFFFFF);
    return b;
}

ResultPtr discord_invite(const std::string& code, ResultPtr res) {
    json j;
    {
        Spinner sp("Discord invite");
        j = http::get_json("https://discord.com/api/v10/invites/" + q(code) + "?with_counts=true&with_expiration=true", 10);
    }
    auto& g = jo(j, "guild");
    if (!g.is_object()) {
        res->note("That invite is not valid (expired, revoked or mistyped).", BAD);
        res->data = {{"view", "discord"}, {"type", "invite"}, {"found", false}, {"code", code}};
        return res;
    }
    std::string gid = js(g, "id");
    time_t created = is_snowflake(gid) ? snow_time(snow(gid)) : 0;
    auto icon_url = [&](const char* kind, const std::string& hash) -> std::string {
        if (hash.empty()) return "";
        return "https://cdn.discordapp.com/" + std::string(kind) + "/" + gid + "/" + hash + (str::starts(hash, "a_") ? ".gif" : ".png") + "?size=256";
    };
    std::string icon, banner_img;
    {
        Spinner sp("server icon \xc2\xb7 banner");
        auto fb = std::async(std::launch::async, [&] { return fetch_image(icon_url("banners", js(g, "banner")) + "", 3'000'000); });
        icon = fetch_image(icon_url("icons", js(g, "icon")), 2'000'000);
        banner_img = fb.get();
        if (banner_img.empty()) banner_img = fetch_image(icon_url("splashes", js(g, "splash")), 3'000'000);
    }
    json features = jo(g, "features").is_array() ? g["features"] : json::array();
    static const char* VER[] = {"none", "low (verified email)", "medium (5 min on Discord)", "high (10 min in server)", "highest (verified phone)"};
    long long vl = ji(g, "verification_level", -1);
    res->section("Server");
    res->kv("Name", js(g, "name"), ACCENT, "", true);
    res->kv("Server ID", gid);
    res->kv("Created", utc(created));
    res->kv("Description", js(g, "description"));
    res->kv("Members", ji(j, "approximate_member_count", -1) >= 0 ? thousands(ji(j, "approximate_member_count")) : "", OK);
    res->kv("Online", ji(j, "approximate_presence_count", -1) >= 0 ? thousands(ji(j, "approximate_presence_count")) : "");
    res->kv("Boosts", js(g, "premium_subscription_count"));
    res->kv("Vanity URL", js(g, "vanity_url_code").empty() ? "" : "discord.gg/" + js(g, "vanity_url_code"));
    res->kv("Verification", vl >= 0 && vl <= 4 ? VER[vl] : "");
    res->kv("NSFW level", js(g, "nsfw_level"));
    res->section("Invite");
    res->kv("Code", code, TEXT, "https://discord.gg/" + code);
    res->kv("Channel", "#" + js(jo(j, "channel"), "name"));
    auto& inv = jo(j, "inviter");
    if (inv.is_object()) res->kv("Created by", js(inv, "global_name").empty() ? js(inv, "username") : js(inv, "global_name") + " (@" + js(inv, "username") + ")  ID " + js(inv, "id"), OK, "", true);
    res->kv("Expires", js(j, "expires_at").empty() ? "never" : js(j, "expires_at"));
    std::vector<std::string> fv;
    for (auto& f : features) if (f.is_string()) fv.push_back(f.get<std::string>());
    if (!fv.empty()) res->kv("Features", str::join(fv, ", "));
    res->avatar = icon;
    res->avatar_from = "Discord server icon";
    res->data = {{"view", "discord"}, {"type", "invite"}, {"found", true}, {"code", code},
                 {"guild", {{"id", gid}, {"name", js(g, "name")}, {"description", js(g, "description")},
                            {"created", iso(created)}, {"boosts", ji(g, "premium_subscription_count")},
                            {"vanity", js(g, "vanity_url_code")}, {"verification", vl >= 0 && vl <= 4 ? VER[vl] : ""},
                            {"features", fv}, {"icon", data_url(icon)}, {"banner", data_url(banner_img)}}},
                 {"members", ji(j, "approximate_member_count", -1)}, {"online", ji(j, "approximate_presence_count", -1)},
                 {"channel", js(jo(j, "channel"), "name")}, {"expires", js(j, "expires_at")},
                 {"inviter", inv.is_object() ? json{{"id", js(inv, "id")}, {"username", js(inv, "username")}, {"global_name", js(inv, "global_name")}} : json()}};
    return res;
}

}  // namespace

ResultPtr discord(const std::string& in, const Opt&) {
    std::string t = unquote(in);
    if (str::starts(t, "<@") && t.back() == '>') t = t.substr(t[2] == '!' ? 3 : 2, t.size() - (t[2] == '!' ? 4 : 3));
    auto res = std::make_shared<Result>("discord", t);
    banner("Discord ID", t, "user ID \xe2\x86\x92 created, profile, badges \xc2\xb7 invite \xe2\x86\x92 server");
    std::string code = invite_code(t);
    if (!code.empty()) return discord_invite(code, res);
    if (!is_snowflake(t)) {
        if (t.size() >= 2 && t.size() <= 32 && t.find(' ') == npos && t.find('.') == npos) return discord_invite(t, res);
        res->note("Give a Discord user ID (17–20 digits; Developer Mode \xe2\x86\x92 right-click \xe2\x86\x92 Copy User ID) or an invite link.", BAD);
        return res;
    }
    unsigned long long id = snow(t);
    time_t created = snow_time(id);
    long long age_days = (long long)(std::time(nullptr) - created) / 86400;
    int worker = (int)((id & 0x3E0000) >> 17), process = (int)((id & 0x1F000) >> 12), increment = (int)(id & 0xFFF);

    json u;
    std::string source = "id";
    {
        Spinner sp(CONF.discord_token.empty() ? "public profile lookup" : "Discord API (bot token)");
        if (!CONF.discord_token.empty()) {
            http::Resp r = http::get("https://discord.com/api/v10/users/" + t, 10, 600'000, {{"Authorization", "Bot " + CONF.discord_token}});
            if (r.ok()) { u = r.js(); source = "bot"; }
            else if (r.status == 401) res->note("The Discord bot token in Settings was refused (401). Showing what the ID itself tells.", WARN);
        }
        if (source == "id") {   // public lookup services, asked together; the first one that knows the user wins
            auto mesa = std::async(std::launch::async, [&] { return http::get_json("https://discordlookup.mesalytic.moe/v1/user/" + t, 8); });
            auto japi = std::async(std::launch::async, [&] { return http::get_json("https://japi.rest/discord/v1/user/" + t, 8); });
            auto lany = std::async(std::launch::async, [&] { return http::get_json("https://api.lanyard.rest/v1/users/" + t, 8); });
            json p = mesa.get(), j2 = japi.get(), l = lany.get();
            if (p.is_object() && !js(p, "username").empty()) { u = p; source = "public"; }
            else if (jo(j2, "data").is_object() && !js(j2["data"], "username").empty()) { u = j2["data"]; source = "bot"; }   // raw Discord user object
            else if (jo(jo(l, "data"), "discord_user").is_object() && !js(l["data"]["discord_user"], "username").empty()) { u = l["data"]["discord_user"]; source = "bot"; }
        }
    }
    std::string username = js(u, "username"), gname = js(u, "global_name");
    std::string avatar_hash, banner_hash, avatar_link, banner_link;
    bool av_anim = false, bn_anim = false;
    if (source == "bot") {
        avatar_hash = js(u, "avatar");
        banner_hash = js(u, "banner");
    } else if (source == "public") {   // { avatar: {id, link, is_animated}, banner: {...} }
        avatar_hash = js(jo(u, "avatar"), "id");
        avatar_link = js(jo(u, "avatar"), "link");
        banner_hash = js(jo(u, "banner"), "id");
        banner_link = js(jo(u, "banner"), "link");
    }
    av_anim = str::starts(avatar_hash, "a_");
    bn_anim = str::starts(banner_hash, "a_");
    if (avatar_link.empty() && !avatar_hash.empty())
        avatar_link = "https://cdn.discordapp.com/avatars/" + t + "/" + avatar_hash + (av_anim ? ".gif" : ".png") + "?size=256";
    if (banner_link.empty() && !banner_hash.empty())
        banner_link = "https://cdn.discordapp.com/banners/" + t + "/" + banner_hash + (bn_anim ? ".gif" : ".png") + "?size=600";
    std::string default_av = "https://cdn.discordapp.com/embed/avatars/" + std::to_string((id >> 22) % 6) + ".png";
    std::string avatar, banner_img;
    {
        Spinner sp("avatar \xc2\xb7 banner");
        auto fb = std::async(std::launch::async, [&] { return fetch_image(banner_link, 6'000'000); });
        avatar = fetch_image(avatar_link.empty() ? default_av : avatar_link, 4'000'000);
        banner_img = fb.get();
    }
    long long flags = ji(u, "public_flags", ji(u, "flags", 0));
    std::vector<std::string> badges;
    for (auto& f : badge_flags())
        if ((unsigned long long)flags & f.first) badges.push_back(f.second);
    if (jo(u, "badges").is_array())   // the public service names them already
        for (auto& b : u["badges"]) if (b.is_string() && std::find(badges.begin(), badges.end(), b.get<std::string>()) == badges.end()) badges.push_back(b.get<std::string>());
    auto& deco = jo(u, "avatar_decoration_data").is_object() ? u["avatar_decoration_data"] : jo(u, "avatar_decoration");
    bool has_deco = deco.is_object() && !js(deco, "asset").empty();
    auto& dns_ = jo(u, "display_name_styles");
    bool name_style = dns_.is_object() && !dns_.empty();
    auto& clan = jo(u, "primary_guild").is_object() ? u["primary_guild"] : jo(u, "clan");
    std::string tag = js(clan, "tag");
    auto& coll = jo(u, "collectibles");
    bool nameplate = coll.is_object() && jo(coll, "nameplate").is_object();
    // Nitro is not in the API; these perks need it (decorations can also be bought, so they hint)
    std::vector<std::string> perks;
    if (av_anim) perks.push_back("animated avatar");
    if (!banner_hash.empty()) perks.push_back(bn_anim ? "animated banner" : "banner");
    if (name_style) perks.push_back("display name style");
    if (has_deco) perks.push_back("avatar decoration");
    if (nameplate) perks.push_back("nameplate");
    bool nitro = av_anim || !banner_hash.empty() || name_style;
    if (nitro && std::find(badges.begin(), badges.end(), "Nitro") == badges.end()) badges.push_back("Nitro");
    std::string accent = hexcolor(ji(u, "accent_color", -1));
    if (accent.empty()) accent = js(u, "banner_color");
    bool bot = jb(u, "bot", false);

    res->section("Discord user");
    if (!username.empty()) {
        res->kv("Username", "@" + username, ACCENT, "https://discord.com/users/" + t, true);
        res->kv("Display name", gname);
    }
    res->kv("User ID", t);
    res->kv("Created", utc(created));
    res->kv("Account age", thousands(age_days) + " days");
    if (source != "id") {
        res->kv("Bot", bot ? "yes" : "no");
        res->kv("Badges", badges.empty() ? "none" : str::join(badges, ", "), badges.empty() ? DIM : OK, "", !badges.empty());
        res->kv("Nitro", nitro ? "yes (" + str::join(perks, ", ") + " in use)" : (perks.empty() ? "no sign of it" : "perks: " + str::join(perks, ", ")));
        res->kv("Avatar decoration", has_deco ? "yes" : "no");
        res->kv("Display name style", name_style ? "custom font & effect" : "default");
        res->kv("Server tag", tag);
        res->kv("Profile colour", accent);
        res->kv("Avatar", avatar_hash.empty() ? "default" : (av_anim ? "custom (animated)" : "custom"), TEXT, avatar_link);
        res->kv("Banner", banner_hash.empty() ? "none" : (bn_anim ? "custom (animated)" : "custom"), TEXT, banner_link);
    } else
        res->note("Only what the ID itself tells. Add a Discord bot token in Settings for the profile (name, avatar, badges, Nitro).", WARN);
    res->section("Snowflake");
    res->kv("Worker", std::to_string(worker));
    res->kv("Process", std::to_string(process));
    res->kv("Increment", std::to_string(increment));
    res->pivots({{"Discord profile", "https://discord.com/users/" + t}, {"discord.id", "https://discord.id/?prefill=" + t},
                 {"Lookup (search engines)", "https://duckduckgo.com/?q=%22" + t + "%22"}});
    res->avatar = avatar;
    res->avatar_from = "Discord avatar";
    res->data = {{"view", "discord"},       {"type", "user"},          {"found", true},
                 {"source", source},        {"id", t},                 {"created", iso(created)},
                 {"age_days", age_days},    {"worker", worker},        {"process", process},
                 {"increment", increment},  {"username", username},    {"global_name", gname},
                 {"bot", bot},              {"badges", badges},        {"nitro", nitro},
                 {"perks", perks},          {"decoration", has_deco},  {"name_style", name_style},
                 {"tag", tag},              {"accent", accent},
                 {"avatar", data_url(avatar)}, {"avatar_animated", av_anim},
                 {"banner", data_url(banner_img)}, {"banner_animated", bn_anim},
                 {"avatar_custom", !avatar_hash.empty()}};
    return res;
}

// ══ Breaches ══════════════════════════════════════════════════════════════════
namespace {

std::mutex g_catmx;

json norm_hibp(const json& b) {
    json classes = jo(b, "DataClasses").is_array() ? b["DataClasses"] : json::array();
    std::string added = js(b, "AddedDate");
    return {{"name", js(b, "Name")},
            {"title", js(b, "Title")},
            {"domain", js(b, "Domain")},
            {"date", js(b, "BreachDate")},
            {"added", added.substr(0, 10)},
            {"count", ji(b, "PwnCount")},
            {"classes", classes},
            {"desc", str::squash(str::html_unesc(str::strip_tags(js(b, "Description"))))},
            {"logo", js(b, "LogoPath")},
            {"verified", b.value("IsVerified", false)},
            {"sensitive", b.value("IsSensitive", false)},
            {"spam", b.value("IsSpamList", false)},
            {"source", "HIBP"}};
}
json norm_xon(const json& b) {
    json classes = jo(b, "exposedData").is_array() ? b["exposedData"] : json::array();
    return {{"name", js(b, "breachID")},
            {"title", js(b, "breachID")},
            {"domain", js(b, "domain")},
            {"date", js(b, "breachedDate").substr(0, 10)},
            {"added", js(b, "addedDate").substr(0, 10)},
            {"count", ji(b, "exposedRecords")},
            {"classes", classes},
            {"desc", str::squash(js(b, "exposureDescription"))},
            {"logo", js(b, "logo")},
            {"verified", b.value("verified", false)},
            {"sensitive", b.value("sensitive", false)},
            {"spam", false},
            {"industry", js(b, "industry")},
            {"password_risk", js(b, "passwordRisk")},
            {"source", "XposedOrNot"}};
}

}  // namespace

// Every public breach both catalogues know, newest first: HIBP's, plus XposedOrNot's that HIBP
// does not list. Cached for a day.
const json& breach_catalog() {
    static json all;
    static time_t built = 0;
    std::lock_guard<std::mutex> g(g_catmx);
    if (!all.is_null() && std::time(nullptr) - built < 6 * 3600) return all;
    auto fx = std::async(std::launch::async, [] { return cached_json("xon_breaches.json", "https://api.xposedornot.com/v1/breaches", 86400, 12'000'000); });
    json h = cached_json("hibp_breaches.json", "https://haveibeenpwned.com/api/v3/breaches", 86400, 12'000'000, {{"User-Agent", "ReconX"}});
    json x = fx.get();
    json out = json::array();
    std::set<std::string> names, domyear;
    if (h.is_array())
        for (auto& b : h) {
            json n = norm_hibp(b);
            names.insert(str::lower(n["name"].get<std::string>()));
            std::string d = str::lower(n["domain"].get<std::string>());
            if (!d.empty()) domyear.insert(d + "|" + n["date"].get<std::string>().substr(0, 4));
            out.push_back(n);
        }
    auto& xl = jo(x, "exposedBreaches");
    if (xl.is_array())
        for (auto& b : xl) {
            json n = norm_xon(b);
            std::string ln = str::lower(n["name"].get<std::string>()), d = str::lower(n["domain"].get<std::string>());
            if (names.count(ln) || (!d.empty() && domyear.count(d + "|" + n["date"].get<std::string>().substr(0, 4)))) continue;
            out.push_back(n);
        }
    std::sort(out.begin(), out.end(), [](const json& a, const json& b) { return a["date"].get<std::string>() > b["date"].get<std::string>(); });
    if (!out.empty()) {
        all = out;
        built = std::time(nullptr);
    }
    return all.is_null() ? (all = json::array()) : all;
}

ResultPtr breaches(const std::string& in, const Opt&) {
    std::string t = str::trim(in), mode;
    for (const char* m : {"email:", "domain:", "password:"})
        if (str::starts(str::lower(t), m)) {
            mode = std::string(m, strlen(m) - 1);
            t = t.substr(strlen(m));
        }
    if (mode != "password") t = str::lower(unquote(t));
    if (mode.empty()) mode = is_email(t) ? "email" : is_domain(t) ? "domain" : "";
    auto res = std::make_shared<Result>("breaches", mode == "password" ? "password (hidden)" : t);
    banner("Breaches", mode == "password" ? "a password" : t, "email \xc2\xb7 site \xc2\xb7 password \xe2\x86\x92 known data breaches");
    if (mode.empty()) {
        res->note("Give an email address or a website. To check a password, pick Password in the app (it never leaves this computer whole).", BAD);
        return res;
    }
    json found = json::array();
    long long pw_count = -1;
    std::vector<std::string> sources;
    if (mode == "password") {
        Spinner sp("Pwned Passwords (k-anonymity)");
        std::string h = str::upper(hashing::sha1(t));
        // only the first five characters of the hash leave the computer
        http::Resp r = http::get("https://api.pwnedpasswords.com/range/" + h.substr(0, 5), 10, 4'000'000, {{"Add-Padding", "true"}});
        if (r.ok()) {
            pw_count = 0;
            for (auto& line : str::split(r.body, '\n')) {
                size_t c = line.find(':');
                if (c != npos && str::upper(str::trim(line.substr(0, c))) == h.substr(5)) pw_count = atoll(line.substr(c + 1).c_str());
            }
            sources.push_back("Pwned Passwords");
        } else res->note("Pwned Passwords did not answer (" + (r.status ? std::to_string(r.status) : r.error) + ").", BAD);
        res->section("Password");
        if (pw_count >= 0)
            res->kv("Seen in breaches", pw_count ? thousands(pw_count) + " times \xe2\x80\x94 do not use it" : "not found in any known breach",
                    pw_count ? BAD : OK, "", pw_count > 0);
        res->note("Checked with k-anonymity: only the first 5 characters of its SHA-1 hash were sent. The password is not saved.");
    } else {
        Spinner sp(mode == "email" ? "XposedOrNot \xc2\xb7 HIBP \xc2\xb7 breach catalogue" : "breach catalogue");
        std::set<std::string> want;
        if (mode == "email") {
            auto fh = std::async(std::launch::async, [&] {
                json names = json::array();
                if (CONF.hibp_key.empty()) return names;
                http::Resp r = http::get("https://haveibeenpwned.com/api/v3/breachedaccount/" + q(t) + "?truncateResponse=true", 12, 600'000,
                                         {{"hibp-api-key", CONF.hibp_key}, {"User-Agent", "ReconX"}});
                if (r.ok()) for (auto& b : r.js()) names.push_back(js(b, "Name"));
                return names;
            });
            json x = http::get_json("https://api.xposedornot.com/v1/check-email/" + q(t), 12);
            auto& bl = jo(x, "breaches");
            if (bl.is_array()) {
                sources.push_back("XposedOrNot");
                for (auto& row : bl)
                    for (auto& n : (row.is_array() ? row : json::array({row}))) if (n.is_string()) want.insert(str::lower(n.get<std::string>()));
            }
            json hn = fh.get();
            if (!CONF.hibp_key.empty()) sources.push_back("Have I Been Pwned");
            for (auto& n : hn) if (n.is_string()) want.insert(str::lower(n.get<std::string>()));
        }
        const json& cat = breach_catalog();
        std::string dom = mode == "domain" ? mod::registrable(t) : "";
        std::set<std::string> seen;
        for (auto& b : cat) {
            std::string ln = str::lower(b["name"].get<std::string>()), bd = str::lower(b["domain"].get<std::string>());
            bool hit = mode == "email" ? want.count(ln) > 0 : (!bd.empty() && (bd == t || bd == dom || mod::registrable(bd) == dom));
            if (hit && seen.insert(ln).second) found.push_back(b);
        }
        if (mode == "email")   // names neither catalogue describes still count
            for (auto& n : want)
                if (!seen.count(n)) found.push_back({{"name", n}, {"title", n}, {"domain", ""}, {"date", ""}, {"count", 0}, {"classes", json::array()}, {"desc", ""}, {"logo", ""}, {"source", "XposedOrNot"}});
        if (mode == "domain") sources.push_back("HIBP + XposedOrNot catalogues");
        long long total = 0;
        for (auto& b : found) total += b.value("count", 0LL);
        res->section(mode == "email" ? "Breaches with this email" : "Breaches of this site");
        res->kv("Breaches", std::to_string(found.size()), found.empty() ? OK : BAD, "", !found.empty());
        if (mode == "domain" && total) res->kv("Accounts exposed", thousands(total));
        for (auto& b : found) {
            std::string line = b.value("date", "");
            if (b.value("count", 0LL)) line += (line.empty() ? "" : " \xc2\xb7 ") + thousands(b["count"].get<long long>()) + " accounts";
            std::vector<std::string> cl;
            for (auto& c : b["classes"]) if (c.is_string() && cl.size() < 6) cl.push_back(c.get<std::string>());
            if (!cl.empty()) line += " \xc2\xb7 " + str::join(cl, ", ");
            res->kv(b.value("title", b.value("name", "")), line, WARN, b.value("domain", "").empty() ? "" : "https://" + b.value("domain", ""), true);
        }
        if (mode == "email" && CONF.hibp_key.empty())
            res->note("Add a Have I Been Pwned key in Settings to also search HIBP (it covers more breaches).");
        if (found.empty() && mode == "email" && sources.empty()) res->note("XposedOrNot did not answer; try again in a moment.", WARN);
    }
    res->data = {{"view", "breaches"}, {"mode", mode}, {"query", mode == "password" ? "" : t}, {"found", found},
                 {"password_count", pw_count}, {"sources", sources}};
    return res;
}

}  // namespace mod
