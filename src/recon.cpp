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
#include <cmath>
#include <ctime>
#include <future>
#include <regex>
#include <map>
#include <mutex>
#include <set>

#include "common.hpp"
#include "modules.hpp"
#include "recon.hpp"
#include "intel.hpp"
#include "pool.hpp"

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
// ISO time or epoch (s / ms) → "YYYY-MM-DD HH:MM:SS" UTC; "" when there is none.
std::string mc_when(const json& v) {
    if (v.is_number()) {
        long long t = v.get<long long>();
        if (t > 100000000000LL) t /= 1000;
        return t > 0 ? utc((time_t)t, "%Y-%m-%d %H:%M:%S") : "";
    }
    if (!v.is_string()) return "";
    std::string w = v.get<std::string>();
    if (w.empty()) return "";
    if (str::is_digits(w)) return mc_when(json(std::stoll(w)));
    if (w.size() >= 19) { w = w.substr(0, 19); if (w[10] == 'T') w[10] = ' '; }
    return w;
}
std::string first_str(const json& o, std::initializer_list<const char*> keys) {
    for (auto k : keys) if (o.is_object() && o.contains(k) && o[k].is_string() && !o[k].get<std::string>().empty()) return o[k].get<std::string>();
    return "";
}
json first_of(const json& o, std::initializer_list<const char*> keys) {
    for (auto k : keys) if (o.is_object() && o.contains(k) && !o[k].is_null()) return o[k];
    return json();
}
// Names newest first; the first name (no change date) last.
void sort_names(json& names) {
    std::vector<json> v(names.begin(), names.end());
    std::stable_sort(v.begin(), v.end(), [](const json& a, const json& b) {
        std::string x = js(a, "since"), y = js(b, "since");
        if (x.empty() != y.empty()) return y.empty();
        return x > y;
    });
    names = json::array();
    for (auto& e : v) names.push_back(e);
}

struct McHistory { json names = json::array(), skins = json::array(); std::string source; };

// laby.net: the longest name and skin history around. It sits behind a browser check, so it
// answers some connections and not others; when it does not, crafty.gg is asked instead.
McHistory laby_history(const std::string& uuid) {
    McHistory h;
    http::Resp r = http::get("https://laby.net/api/v3/user/" + dashed(uuid) + "/profile", 10, 2'000'000,
                             {{"Accept", "application/json"}, {"Referer", "https://laby.net/"}});
    json j = r.ok() ? r.js() : json();
    if (!j.is_object() || j.contains("error")) return h;
    json nh = first_of(j, {"name_history", "nameHistory", "usernames", "names"});
    if (nh.is_array())
        for (auto& e : nh) {
            std::string n = first_str(e, {"name", "username"});
            if (n.empty()) continue;
            h.names.push_back({{"name", n}, {"since", mc_when(first_of(e, {"changed_at", "changedAt", "changed_to_at"}))},
                               {"accurate", !e.contains("accurate") || !e["accurate"].is_boolean() || e["accurate"].get<bool>()}});
        }
    json tx = first_of(j, {"textures"});
    json sk = tx.is_object() ? first_of(tx, {"SKIN", "skin", "skins"}) : json();
    if (sk.is_array())
        for (auto& e : sk) {
            std::string hash = first_str(e, {"image_hash", "imageHash", "hash", "texture_hash"});
            if (hash.empty() || hash.size() > 80) continue;
            h.skins.push_back({{"hash", hash}, {"url", "https://textures.minecraft.net/texture/" + hash},
                               {"slim", str::lower(first_str(e, {"model", "variant"})) == "slim"},
                               {"seen", mc_when(first_of(e, {"first_seen_at", "firstSeenAt", "first_seen"}))},
                               {"last", mc_when(first_of(e, {"last_seen_at", "lastSeenAt", "last_seen"}))}});
        }
    if (!h.names.empty() || !h.skins.empty()) h.source = "laby.net";
    return h;
}
McHistory crafty_history(const std::string& uuid) {
    McHistory h;
    json j = http::get_json("https://api.crafty.gg/api/v2/players/" + dashed(uuid), 8);
    const json& d = j.is_object() && j.contains("data") && j["data"].is_object() ? j["data"] : j;
    json arr = d.is_object() && d.contains("usernames") ? d["usernames"] : find_names(j);
    if (arr.is_array())
        for (auto& e : arr) {
            std::string n = first_str(e, {"username", "name"});
            if (n.empty()) continue;
            h.names.push_back({{"name", n}, {"since", mc_when(first_of(e, {"changed_at", "changedToAt", "date"}))}, {"accurate", true}});
        }
    if (d.is_object() && d.contains("skins") && d["skins"].is_array())
        for (auto& e : d["skins"]) {
            std::string tex = js(e, "texture");
            if (tex.empty() || tex.size() > 200000) continue;
            h.skins.push_back({{"hash", js(e, "hash")}, {"png", "data:image/png;base64," + tex}, {"slim", e.value("slim", false)},
                               {"seen", mc_when(first_of(e, {"created_at"}))}, {"last", ""}});
        }
    if (!h.names.empty() || !h.skins.empty()) h.source = "crafty.gg";
    return h;
}
McHistory mc_history(const std::string& uuid) {
    auto fl = std::async(std::launch::async, [&] { return laby_history(uuid); });
    McHistory c = crafty_history(uuid), l = fl.get();
    McHistory out = l.names.size() >= c.names.size() && !l.names.empty() ? l : c;
    if (out.skins.empty()) out.skins = l.skins.empty() ? c.skins : l.skins;
    else if (out.source == "crafty.gg" && l.skins.size() > c.skins.size()) out.skins = l.skins;
    sort_names(out.names);
    // laby.net gives hashes: fetch the pictures from Mojang's own texture server, a few at a time
    std::vector<std::future<std::string>> imgs;
    size_t n = std::min<size_t>(out.skins.size(), 12);
    for (size_t i = 0; i < n; i++) {
        std::string u = js(out.skins[i], "url");
        imgs.push_back(std::async(std::launch::async, [u] { return u.empty() ? std::string() : data_url(fetch_image(u, 200'000)); }));
    }
    json kept = json::array();
    for (size_t i = 0; i < n; i++) {
        json s = out.skins[i];
        std::string png = imgs[i].get();
        if (!png.empty()) s["png"] = png;
        if (js(s, "png").empty()) continue;
        kept.push_back(s);
    }
    std::stable_sort(kept.begin(), kept.end(), [](const json& a, const json& b) { return js(a, "seen") > js(b, "seen"); });
    out.skins = kept;
    return out;
}

// The colour a player's dot has on the locator bar (Java 1.21.6+): the game takes UUID.hashCode()
// as an RGB colour and sets its HSB brightness to 0.9, exactly as java.awt.Color does.
std::string locator_color(const std::string& uuid32) {
    if (uuid32.size() != 32) return "";
    uint64_t hi = std::stoull(uuid32.substr(0, 16), nullptr, 16), lo = std::stoull(uuid32.substr(16), nullptr, 16);
    uint64_t hilo = hi ^ lo;
    uint32_t h = (uint32_t)(hilo >> 32) ^ (uint32_t)hilo;
    int r = (h >> 16) & 255, g = (h >> 8) & 255, b = h & 255;
    // Color.RGBtoHSB
    int cmax = std::max({r, g, b}), cmin = std::min({r, g, b});
    float hue = 0, sat = cmax ? (float)(cmax - cmin) / (float)cmax : 0;
    if (sat != 0) {
        float rc = (float)(cmax - r) / (float)(cmax - cmin), gc = (float)(cmax - g) / (float)(cmax - cmin), bc = (float)(cmax - b) / (float)(cmax - cmin);
        if (r == cmax) hue = bc - gc;
        else if (g == cmax) hue = 2.0f + rc - bc;
        else hue = 4.0f + gc - rc;
        hue /= 6.0f;
        if (hue < 0) hue += 1.0f;
    }
    // Color.HSBtoRGB with brightness 0.9
    float bri = 0.9f;
    int R, G, B;
    if (sat == 0) R = G = B = (int)(bri * 255.0f + 0.5f);
    else {
        float hh = (hue - (float)std::floor(hue)) * 6.0f, f = hh - (float)std::floor(hh);
        float p = bri * (1.0f - sat), qq = bri * (1.0f - sat * f), t = bri * (1.0f - sat * (1.0f - f));
        float rr, gg, bb;
        switch ((int)hh) {
            case 0: rr = bri, gg = t, bb = p; break;
            case 1: rr = qq, gg = bri, bb = p; break;
            case 2: rr = p, gg = bri, bb = t; break;
            case 3: rr = p, gg = qq, bb = bri; break;
            case 4: rr = t, gg = p, bb = bri; break;
            default: rr = bri, gg = p, bb = qq; break;
        }
        R = (int)(rr * 255.0f + 0.5f), G = (int)(gg * 255.0f + 0.5f), B = (int)(bb * 255.0f + 0.5f);
    }
    char buf[8];
    snprintf(buf, sizeof buf, "#%02X%02X%02X", R, G, B);
    return buf;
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
    json prof, names, skins;
    McHistory hist;
    std::string skin, cape, skin_url, cape_url, model = "classic";
    {
        Spinner sp("session server \xc2\xb7 skin \xc2\xb7 name history");
        auto fh = std::async(std::launch::async, [&] { return mc_history(uuid); });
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
        hist = fh.get();
        names = hist.names;
        skins = hist.skins;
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
    std::string loc = locator_color(uuid);
    res->kv("Locator bar colour", loc);
    if (names.size() > 1) {
        res->section("Username history");
        for (auto& n : names) res->kv(js(n, "name"), js(n, "since").empty() ? "first name" : "since " + js(n, "since") + " UTC");
    }
    if (skins.size() > 1) {
        res->section("Skin history");
        for (auto& k : skins) res->kv(js(k, "seen").empty() ? "skin" : "first seen " + js(k, "seen").substr(0, 10), js(k, "url").empty() ? js(k, "hash") : js(k, "url"), TEXT, js(k, "url"));
    }
    if (!hist.source.empty()) res->note("Name and skin history from " + hist.source + ".", DIM);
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
                 {"skins", skins},
                 {"history_from", hist.source},
                 {"locator", loc},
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

namespace {

// How strong a password looks on its own: its length, the kinds of characters in it, common
// patterns, and a rough time to guess it offline. Nothing here is sent anywhere.
json pw_strength(const std::string& p) {
    bool lo = false, up = false, di = false, sy = false;
    for (unsigned char c : p) {
        if (islower(c)) lo = true;
        else if (isupper(c)) up = true;
        else if (isdigit(c)) di = true;
        else sy = true;
    }
    int pool = (lo ? 26 : 0) + (up ? 26 : 0) + (di ? 10 : 0) + (sy ? 33 : 0);
    std::vector<std::string> pat;
    std::string l = str::lower(p);
    static const char* common[] = {"password", "passw0rd", "qwerty", "123456", "abc123", "letmein", "welcome", "admin", "iloveyou",
                                   "monkey", "dragon", "football", "baseball", "master", "login", "princess", "sunshine", "shadow",
                                   "azerty", "111111", "000000", "trustno1", "starwars", "superman", "hello"};
    for (auto c : common)
        if (l.find(c) != npos) { pat.push_back("contains a very common password (\xe2\x80\x9c" + std::string(c) + "\xe2\x80\x9d)"); break; }
    int run = 1, best = 1;
    for (size_t i = 1; i < l.size(); i++) {
        int d = (int)(unsigned char)l[i] - (int)(unsigned char)l[i - 1];
        if (d == 1 || d == -1) best = std::max(best, ++run); else run = 1;
    }
    if (best >= 4) pat.push_back("has " + std::to_string(best) + " characters in sequence (like abcd or 4321)");
    int rep = 1, brep = 1;
    for (size_t i = 1; i < p.size(); i++) { if (p[i] == p[i - 1]) brep = std::max(brep, ++rep); else rep = 1; }
    if (brep >= 3) pat.push_back("repeats one character " + std::to_string(brep) + " times in a row");
    auto keyboard = [&]() -> std::string {
        for (std::string r : {"qwertyuiop", "asdfghjkl", "zxcvbnm", "1234567890", "azertyuiop", "qwertzuiop"})
            for (size_t i = 0; i + 4 <= r.size(); i++) if (l.find(r.substr(i, 4)) != npos) return r.substr(i, 4);
        return "";
    };
    std::string kb = keyboard();
    if (!kb.empty() && best < 4) pat.push_back("follows a row of the keyboard (\xe2\x80\x9c" + kb + "\xe2\x80\x9d)");
    static const std::regex yr("(19[5-9][0-9]|20[0-3][0-9])");
    std::smatch m;
    if (std::regex_search(p, m, yr)) pat.push_back("contains a year (" + m.str(1) + ")");
    if (!p.empty() && !lo && !up && !sy) pat.push_back("is digits only");
    if (p.size() < 8) pat.push_back("is shorter than 8 characters");
    double bits = p.empty() ? 0 : p.size() * std::log2((double)std::max(pool, 1));
    bits = std::max(0.0, bits - 8.0 * pat.size());
    double secs = std::pow(2.0, bits) / 2 / 1e10;   // offline, a fast GPU rig: ten billion guesses a second
    int score = bits < 28 ? 0 : bits < 40 ? 1 : bits < 60 ? 2 : bits < 80 ? 3 : 4;
    static const char* labels[] = {"Very weak", "Weak", "Fair", "Strong", "Very strong"};
    return {{"length", p.size()}, {"lower", lo}, {"upper", up}, {"digits", di}, {"symbols", sy}, {"bits", std::round(bits)},
            {"crack_seconds", secs}, {"score", score}, {"label", labels[score]}, {"patterns", pat}};
}

// XposedOrNot's breach analytics for an email: a risk score, how the leaked passwords were
// stored, what kinds of data leaked, the industries and the years. Only counts, no records.
json xon_analytics(const json& an, std::vector<std::string>& sites) {
    json out = json::object();
    auto& bm = jo(an, "BreachMetrics");
    auto& rk = jo(bm, "risk");
    if (rk.is_array() && !rk.empty()) { out["risk_label"] = js(rk[0], "risk_label"); out["risk_score"] = ji(rk[0], "risk_score"); }
    auto& ps = jo(bm, "passwords_strength");
    if (ps.is_array() && !ps.empty())
        out["passwords"] = {{"plain", ji(ps[0], "PlainText")}, {"easy", ji(ps[0], "EasyToCrack")}, {"strong", ji(ps[0], "StrongHash")}, {"unknown", ji(ps[0], "Unknown")}};
    auto& yw = jo(bm, "yearwise_details");
    if (yw.is_array() && !yw.empty() && yw[0].is_object()) {
        json y = json::object();
        for (auto& [k, v] : yw[0].items()) if (v.is_number() && v.get<double>() > 0 && k.size() == 5) y[k.substr(1)] = (long long)v.get<double>();
        out["years"] = y;
    }
    static const std::map<std::string, std::string> IND = {{"misc", "Miscellaneous"}, {"ente", "Entertainment"}, {"heal", "Healthcare"},
        {"elec", "Electronics"}, {"mini", "Mining"}, {"musi", "Music"}, {"manu", "Manufacturing"}, {"ener", "Energy"}, {"news", "News & media"},
        {"hosp", "Hospitality"}, {"food", "Food"}, {"phar", "Pharmaceutical"}, {"educ", "Education"}, {"cons", "Construction"},
        {"agri", "Agriculture"}, {"tele", "Telecoms"}, {"info", "Information technology"}, {"tran", "Transport"}, {"aero", "Aerospace"},
        {"fina", "Finance"}, {"reta", "Retail"}, {"nonp", "Non-profit"}, {"govt", "Government"}, {"spor", "Sports"}, {"envi", "Environment"}};
    auto& ind = jo(bm, "industry");
    if (ind.is_array() && !ind.empty() && ind[0].is_array()) {
        json il = json::array();
        for (auto& e : ind[0])
            if (e.is_array() && e.size() == 2 && e[0].is_string() && e[1].is_number() && e[1].get<double>() > 0) {
                std::string c = e[0].get<std::string>();
                il.push_back({IND.count(c) ? IND.at(c) : c, (long long)e[1].get<double>()});
            }
        std::sort(il.begin(), il.end(), [](const json& a, const json& b) { return a[1].get<long long>() > b[1].get<long long>(); });
        out["industries"] = il;
    }
    // the data tree: category → kinds of data, each with the number of breaches that leaked it
    json cats = json::array();
    std::function<void(const json&, const std::string&)> walk = [&](const json& n, const std::string& cat) {
        if (!n.is_object()) return;
        std::string nm = js(n, "name");
        if (str::starts(nm, "data_") && n.contains("value")) {
            for (auto& c : cats) if (c["name"] == cat) { c["items"].push_back({nm.substr(5), ji(n, "value")}); return; }
            cats.push_back({{"name", cat}, {"items", json::array({json::array({nm.substr(5), ji(n, "value")})})}});
            return;
        }
        std::string c = cat;
        if (!nm.empty() && !str::starts(nm, "data_")) {   // drop the emoji in front of the category name
            size_t i = 0;
            while (i < nm.size() && !isalpha((unsigned char)nm[i])) i++;
            c = nm.substr(i);
        }
        for (auto& ch : jo(n, "children")) walk(ch, c);
    };
    auto& xd = jo(bm, "xposed_data");
    if (xd.is_array()) for (auto& n : xd) walk(n, "Other");
    for (auto& c : cats) std::sort(c["items"].begin(), c["items"].end(), [](const json& a, const json& b) { return a[1].get<long long>() > b[1].get<long long>(); });
    out["categories"] = cats;
    for (auto& x : str::split(js(jo(an, "BreachesSummary"), "site"), ';')) if (!str::trim(x).empty()) sites.push_back(str::trim(x));
    return out;
}

bool free_mail(const std::string& d) {
    static const std::set<std::string> F = {"gmail.com", "googlemail.com", "outlook.com", "hotmail.com", "live.com", "msn.com", "yahoo.com",
        "ymail.com", "icloud.com", "me.com", "mac.com", "aol.com", "proton.me", "protonmail.com", "pm.me", "gmx.com", "gmx.net", "gmx.de",
        "web.de", "mail.ru", "yandex.ru", "yandex.com", "zoho.com", "qq.com", "163.com", "126.com", "tutanota.com", "tuta.io", "hey.com",
        "fastmail.com", "mail.com", "inbox.com", "hotmail.co.uk", "yahoo.co.uk", "outlook.fr", "hotmail.fr", "libero.it", "orange.fr", "t-online.de"};
    return F.count(d) > 0;
}

}  // namespace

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
    json found = json::array(), strength, analytics = json::object(), pastes = json::array(), org = json::array();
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
        strength = pw_strength(t);
        res->kv("Strength", strength["label"].get<std::string>() + " \xc2\xb7 about " + std::to_string((int)strength["bits"].get<double>()) + " bits",
                strength["score"].get<int>() >= 3 ? OK : strength["score"].get<int>() >= 2 ? WARN : BAD);
        for (auto& pt : strength["patterns"]) res->kv("Weakness", "It " + pt.get<std::string>(), WARN);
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
            auto fp = std::async(std::launch::async, [&] {
                json out = json::array();
                if (CONF.hibp_key.empty()) return out;
                http::Resp r = http::get("https://haveibeenpwned.com/api/v3/pasteaccount/" + q(t), 12, 2'000'000,
                                         {{"hibp-api-key", CONF.hibp_key}, {"User-Agent", "ReconX"}});
                if (r.ok())
                    for (auto& p : r.js())
                        out.push_back({{"source", js(p, "Source")}, {"title", js(p, "Title")}, {"date", js(p, "Date").substr(0, 10)}, {"emails", ji(p, "EmailCount")}});
                return out;
            });
            std::vector<std::string> sites;
            json an = http::get_json("https://api.xposedornot.com/v1/breach-analytics?email=" + q(t), 15);
            if (an.is_object() && an.contains("BreachMetrics")) {
                analytics = xon_analytics(an, sites);
                sources.push_back("XposedOrNot analytics");
                for (auto& n : sites) want.insert(str::lower(n));
            } else {
                json x = http::get_json("https://api.xposedornot.com/v1/check-email/" + q(t), 12);
                auto& bl = jo(x, "breaches");
                if (bl.is_array()) {
                    sources.push_back("XposedOrNot");
                    for (auto& row : bl)
                        for (auto& n : (row.is_array() ? row : json::array({row}))) if (n.is_string()) want.insert(str::lower(n.get<std::string>()));
                } else if (jo(x, "Error").is_string() || jo(an, "Error").is_string()) sources.push_back("XposedOrNot");
            }
            pastes = fp.get();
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
        if (mode == "email") {
            std::string ed = mod::registrable(t.substr(t.find('@') + 1));
            if (!ed.empty() && !free_mail(ed))
                for (auto& b : cat) {
                    std::string bd = str::lower(b["domain"].get<std::string>());
                    if (!bd.empty() && (bd == ed || mod::registrable(bd) == ed) && org.size() < 12) org.push_back(b);
                }
        }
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
        if (!pastes.empty()) res->kv("Pastes", std::to_string(pastes.size()) + " public paste" + (pastes.size() == 1 ? "" : "s") + " list this email", WARN);
        if (!org.empty()) res->kv("Breaches of the email's own domain", std::to_string(org.size()), WARN);
        if (analytics.contains("risk_score")) res->kv("Risk (XposedOrNot)", analytics.value("risk_label", "") + " \xc2\xb7 " + std::to_string(analytics["risk_score"].get<long long>()) + "/100",
                                                     analytics["risk_score"].get<long long>() >= 60 ? BAD : WARN);
        if (mode == "email" && CONF.hibp_key.empty())
            res->note("Add a Have I Been Pwned key in Settings to also search HIBP (it covers more breaches).");
        if (found.empty() && mode == "email" && sources.empty()) res->note("XposedOrNot did not answer; try again in a moment.", WARN);
    }
    res->data = {{"view", "breaches"}, {"mode", mode}, {"query", mode == "password" ? "" : t}, {"found", found},
                 {"password_count", pw_count}, {"sources", sources}, {"strength", strength}, {"analytics", analytics},
                 {"pastes", pastes}, {"org", org}, {"hibp_key", !CONF.hibp_key.empty()}};
    return res;
}

}  // namespace mod

// ══ Platforms: TikTok, Roblox, Steam, FiveM, Facebook ═════════════════════════
// Every platform answers in one shape, which the app draws as a profile card:
// data = {view:"profile", platform, icon, found, name, username, avatar, url, fields:[{k,v,url}]}
namespace mod {
namespace {

struct Profile {
    std::string platform, icon, name, username, avatar_url, url, bio;
    std::vector<std::array<std::string, 3>> fields;   // key, value, link
    void f(const std::string& k, const std::string& v, const std::string& u = "") { if (!v.empty()) fields.push_back({k, v, u}); }
};
std::string num(const json& v) {
    if (v.is_number_integer() || v.is_number_unsigned()) return str::fmt_int(v.get<long long>());
    if (v.is_number()) return str::fmt_int((long long)v.get<double>());
    if (v.is_string() && str::is_digits(v.get<std::string>()) && !v.get<std::string>().empty()) return str::fmt_int(std::stoll(v.get<std::string>()));
    return v.is_string() ? v.get<std::string>() : "";
}
std::string day(time_t t) { return t > 0 ? utc(t, "%Y-%m-%d") : ""; }
std::string day_iso(const std::string& s) { return s.size() >= 10 ? s.substr(0, 10) : s; }

ResultPtr profile_out(ResultPtr res, Profile& p) {
    std::string av = p.avatar_url.empty() ? "" : fetch_image(p.avatar_url, 3'000'000);
    res->section(p.platform + " profile");
    bool named = false;
    for (auto& f : p.fields) named |= f[0] == "Name";
    if (!named) res->kv("Name", p.name, WHITE, p.url, true);
    for (auto& f : p.fields) res->kv(f[0], f[1], f[0] == "Name" ? WHITE : TEXT, f[2], f[0] == "Name");
    if (!p.bio.empty()) res->kv("Bio", p.bio);
    if (!av.empty()) { res->avatar = av; res->avatar_from = p.platform + " profile picture"; }
    json fl = json::array();
    for (auto& f : p.fields) fl.push_back({{"k", f[0]}, {"v", f[1]}, {"url", f[2]}});
    res->data = {{"view", "profile"}, {"found", true},      {"platform", p.platform}, {"icon", p.icon},  {"name", p.name},
                 {"username", p.username}, {"avatar", data_url(av)}, {"url", p.url},     {"bio", p.bio},    {"fields", fl}};
    return res;
}
ResultPtr not_found(ResultPtr res, const std::string& platform, const std::string& icon, const std::string& q0, const std::string& why) {
    res->note(why, BAD);
    res->data = {{"view", "profile"}, {"found", false}, {"platform", platform}, {"icon", icon}, {"query", q0}, {"why", why}};
    return res;
}
std::string clean_handle(std::string t) {
    t = str::trim(t);
    for (const char* pre : {"https://", "http://", "www."}) if (str::starts(str::lower(t), pre)) t = t.substr(strlen(pre));
    size_t sl = t.find('/');
    if (sl != npos && t.find('.') < sl) t = t.substr(sl + 1);   // tiktok.com/@name → @name
    if (!t.empty() && t[0] == '@') t = t.substr(1);
    size_t cut = t.find_first_of("/?#");
    if (cut != npos) t = t.substr(0, cut);
    return str::trim(t);
}
const std::vector<std::pair<std::string, std::string>> BROWSER = {
    {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36"},
    {"Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"},
    {"Accept-Language", "en-US,en;q=0.9"}};

}  // namespace

// TikTok: the public profile page carries the account as JSON.
ResultPtr tiktok(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = std::make_shared<Result>("tiktok", t);
    banner("TikTok profile", t, "username \xe2\x86\x92 followers, likes, created, ID, privacy");
    if (t.empty() || t.size() > 40) return not_found(res, "TikTok", "tiktok", t, "Give a TikTok username, e.g. @tiktok.");
    http::Resp r;
    {
        Spinner sp("tiktok.com");
        r = http::get("https://www.tiktok.com/@" + q(t) + "?lang=en", 20, 3'000'000, BROWSER);
    }
    if (!r.ok()) return not_found(res, "TikTok", "tiktok", t, "TikTok did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").");
    // std::regex recurses per character and overflows the stack on a page this size: plain finds
    json j;
    size_t a0 = r.body.find("id=\"__UNIVERSAL_DATA_FOR_REHYDRATION__\"");
    size_t a1 = a0 == npos ? npos : r.body.find('>', a0);
    size_t a2 = a1 == npos ? npos : r.body.find("</script>", a1);
    if (a2 != npos) j = json::parse(r.body.substr(a1 + 1, a2 - a1 - 1), nullptr, false);
    const json& ud = jo(jo(j, "__DEFAULT_SCOPE__"), "webapp.user-detail");
    const json& u = jo(jo(ud, "userInfo"), "user");
    json st = jo(jo(ud, "userInfo"), "statsV2");
    if (!st.is_object() || st.empty()) st = jo(jo(ud, "userInfo"), "stats");
    if (!u.is_object() || js(u, "uniqueId").empty()) {
        int code = ud.is_object() && ud.contains("statusCode") && ud["statusCode"].is_number() ? ud["statusCode"].get<int>() : -1;
        return not_found(res, "TikTok", "tiktok", t,
                         code == 10221 || code == 10202 ? "No TikTok account is called @" + t + " (or it was banned)."
                         : code == 10222               ? "@" + t + " exists but is private."
                                                       : "TikTok did not show this profile. Try again in a minute.");
    }
    Profile p{"TikTok", "tiktok"};
    p.username = js(u, "uniqueId");
    p.name = js(u, "nickname").empty() ? p.username : js(u, "nickname");
    p.url = "https://www.tiktok.com/@" + p.username;
    p.avatar_url = js(u, "avatarLarger").empty() ? js(u, "avatarMedium") : js(u, "avatarLarger");
    p.bio = js(u, "signature");
    std::string id = js(u, "id");
    long long ct = u.contains("createTime") && u["createTime"].is_number() ? u["createTime"].get<long long>() : 0;
    if (ct <= 0 && str::is_digits(id) && id.size() > 12) ct = (long long)(std::stoull(id) >> 32);   // the ID holds its creation time
    p.f("Name", p.name);
    p.f("Username", "@" + p.username, p.url);
    p.f("Followers", num(st.value("followerCount", json())));
    p.f("Following", num(st.value("followingCount", json())));
    p.f("Friends", num(st.value("friendCount", json())));
    p.f("Total Likes", num(st.value("heartCount", st.value("heart", json()))));
    p.f("Videos", num(st.value("videoCount", json())));
    p.f("Liked videos", num(st.value("diggCount", json())));
    p.f("Created", day((time_t)ct));
    p.f("Language", js(u, "language"));
    p.f("TikTok ID", id);
    p.f("Sec UID", js(u, "secUid"));
    p.f("Account type", u.value("privateAccount", false) ? "Private" : "Public");
    int fv = u.contains("followingVisibility") && u["followingVisibility"].is_number() ? u["followingVisibility"].get<int>() : 0;
    p.f("Following list", fv == 1 ? "public" : fv == 2 ? "private" : "");
    if (u.value("verified", false)) p.f("Verified", "Yes");
    if (u.contains("isOrganization") && u["isOrganization"].is_number() && u["isOrganization"].get<int>() == 1) p.f("Organisation", "Yes");
    if (jo(u, "commerceUserInfo").value("commerceUser", false)) p.f("Business account", js(jo(u, "commerceUserInfo"), "category").empty() ? "Yes" : js(jo(u, "commerceUserInfo"), "category"));
    long long um = u.contains("uniqueIdModifyTime") && u["uniqueIdModifyTime"].is_number() ? u["uniqueIdModifyTime"].get<long long>() : 0;
    long long nm = u.contains("nickNameModifyTime") && u["nickNameModifyTime"].is_number() ? u["nickNameModifyTime"].get<long long>() : 0;
    if (um > 0) p.f("Username changed", day((time_t)um));
    if (nm > 0) p.f("Name changed", day((time_t)nm));
    if (!js(u, "roomId").empty()) p.f("Live now", "Yes");
    profile_out(res, p);
    res->pivots({{"TikTok", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// Roblox: the public web APIs.
ResultPtr roblox(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "users/")) t = t.substr(6);
    auto res = std::make_shared<Result>("roblox", t);
    banner("Roblox profile", t, "username or user ID \xe2\x86\x92 created, friends, groups, old names");
    if (t.empty()) return not_found(res, "Roblox", "roblox", t, "Give a Roblox username or user ID.");
    std::string id;
    {
        Spinner sp("users.roblox.com");
        if (str::is_digits(t)) id = t;
        else {
            http::Resp r = http::post("https://users.roblox.com/v1/usernames/users", json{{"usernames", {t}}, {"excludeBannedUsers", false}}.dump(), "application/json", 12);
            json j = r.ok() ? r.js() : json();
            if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) id = num(j["data"][0].value("id", json()));
            id = str::replace_all(str::replace_all(id, ",", ""), " ", "");
            if (id.empty() && !r.ok()) return not_found(res, "Roblox", "roblox", t, "Roblox did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").");
        }
    }
    if (id.empty()) return not_found(res, "Roblox", "roblox", t, "No Roblox account is called " + t + ".");
    json u, fr, fo, fg, hist, groups, thumb, promo, games, pres, inv;
    {
        Spinner sp("profile \xc2\xb7 friends \xc2\xb7 groups \xc2\xb7 linked accounts \xc2\xb7 games");
        // v5.1: the public parts of what Roblox OSINT panels show: the social links on the profile,
        // the games the account made, whether it is online right now and whether the inventory is open
        auto g1 = std::async(std::launch::async, [&] { return http::get_json("https://accountinformation.roblox.com/v1/users/" + id + "/promotion-channels?alwaysReturnUrls=true", 10); });
        auto g2 = std::async(std::launch::async, [&] { return http::get_json("https://games.roblox.com/v2/users/" + id + "/games?accessFilter=2&limit=50&sortOrder=Desc", 10); });
        auto g3 = std::async(std::launch::async, [&] { http::Resp r = http::post("https://presence.roblox.com/v1/presence/users", json{{"userIds", {std::stoll(id)}}}.dump(), "application/json", 10); return r.ok() ? r.js() : json(); });
        auto g4 = std::async(std::launch::async, [&] { return http::get_json("https://inventory.roblox.com/v1/users/" + id + "/can-view-inventory", 10); });
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://friends.roblox.com/v1/users/" + id + "/friends/count", 10); });
        auto b = std::async(std::launch::async, [&] { return http::get_json("https://friends.roblox.com/v1/users/" + id + "/followers/count", 10); });
        auto c = std::async(std::launch::async, [&] { return http::get_json("https://friends.roblox.com/v1/users/" + id + "/followings/count", 10); });
        auto d = std::async(std::launch::async, [&] { return http::get_json("https://users.roblox.com/v1/users/" + id + "/username-history?limit=50&sortOrder=Desc", 10); });
        auto e = std::async(std::launch::async, [&] { return http::get_json("https://groups.roblox.com/v2/users/" + id + "/groups/roles", 10); });
        auto f = std::async(std::launch::async, [&] { return http::get_json("https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds=" + id + "&size=420x420&format=Png", 10); });
        u = http::get_json("https://users.roblox.com/v1/users/" + id, 10);
        fr = a.get(), fo = b.get(), fg = c.get(), hist = d.get(), groups = e.get(), thumb = f.get();
        promo = g1.get(), games = g2.get(), pres = g3.get(), inv = g4.get();
    }
    for (json* x : {&u, &fr, &fo, &fg, &hist, &groups, &thumb, &promo, &games, &pres, &inv}) if (!x->is_object()) *x = json::object();   // a lookup that failed comes back as null
    if (js(u, "name").empty()) return not_found(res, "Roblox", "roblox", t, "No Roblox account has the ID " + id + ".");
    Profile p{"Roblox", "roblox"};
    p.username = js(u, "name");
    p.name = js(u, "displayName").empty() ? p.username : js(u, "displayName");
    p.url = "https://www.roblox.com/users/" + id + "/profile";
    p.bio = js(u, "description");
    if (thumb.contains("data") && thumb["data"].is_array() && !thumb["data"].empty()) p.avatar_url = js(thumb["data"][0], "imageUrl");
    p.f("Display name", p.name);
    p.f("Username", "@" + p.username, p.url);
    p.f("User ID", id);
    p.f("Created", day_iso(js(u, "created")));
    {
        std::string c = day_iso(js(u, "created"));
        std::tm tm{};
        if (c.size() == 10 && sscanf(c.c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
            tm.tm_year -= 1900; tm.tm_mon -= 1;
            long long days = (long long)((std::time(nullptr) - std::mktime(&tm)) / 86400);
            if (days >= 0) p.f("Account age", days < 30 ? std::to_string(days) + " days (very new, a common sign of an alt)" : days < 365 ? std::to_string(days / 30) + " months" : std::to_string(days / 365) + " years");
        }
    }
    if (pres.contains("userPresences") && pres["userPresences"].is_array() && !pres["userPresences"].empty()) {
        auto& pr = pres["userPresences"][0];
        int t2 = pr.value("userPresenceType", 0);
        static const char* PT[] = {"offline (or hidden)", "online on the website or app", "in a game right now", "in Roblox Studio right now", "invisible"};
        std::string loc = js(pr, "lastLocation");
        p.f("Status", std::string(t2 >= 0 && t2 <= 4 ? PT[t2] : "unknown") + (t2 == 2 && !loc.empty() && loc != "Website" ? ": " + loc : ""),
            t2 == 2 && !js(pr, "placeId").empty() ? "https://www.roblox.com/games/" + js(pr, "placeId") : "");
    }
    if (inv.is_object() && inv.contains("canView")) p.f("Inventory", inv.value("canView", false) ? "public" : "private");
    p.f("Friends", num(fr.value("count", json())));
    p.f("Followers", num(fo.value("count", json())));
    p.f("Following", num(fg.value("count", json())));
    p.f("Verified badge", u.value("hasVerifiedBadge", false) ? "Yes" : "No");
    if (u.value("isBanned", false)) p.f("Banned", "Yes");
    std::vector<std::string> old;
    if (hist.contains("data") && hist["data"].is_array())
        for (auto& h : hist["data"]) if (!js(h, "name").empty()) old.push_back(js(h, "name"));
    p.f("Old usernames", old.empty() ? "none public" : str::join(old, ", "));
    std::vector<std::string> gs;
    if (groups.contains("data") && groups["data"].is_array())
        for (auto& g : groups["data"]) {
            std::string gn = js(jo(g, "group"), "name"), role = js(jo(g, "role"), "name");
            if (!gn.empty()) gs.push_back(gn + (role.empty() ? "" : " (" + role + ")"));
            if (gs.size() >= 12) break;
        }
    if (!gs.empty()) p.f("Groups", std::to_string(groups["data"].size()) + ": " + str::join(gs, ", "));
    // linked accounts the owner put on the profile
    json linked = json::array();
    if (promo.is_object())
        for (auto& [k, v] : promo.items()) {
            if (!v.is_string() || v.get<std::string>().empty()) continue;
            std::string url = v.get<std::string>(), name = k;
            if (!str::starts(url, "http")) {
                static const std::map<std::string, std::string> B = {{"youtube", "https://www.youtube.com/"}, {"twitch", "https://www.twitch.tv/"},
                    {"twitter", "https://x.com/"}, {"facebook", "https://www.facebook.com/"}, {"guilded", "https://www.guilded.gg/"}};
                url = (B.count(k) ? B.at(k) : "https://") + url;
            }
            if (!name.empty()) name[0] = (char)toupper((unsigned char)name[0]);
            if (name == "Twitter") name = "X";
            p.f(name, url, url);
            linked.push_back({{"platform", name}, {"url", url}});
        }
    std::vector<json> gl;
    long long visits = 0;
    if (games.contains("data") && games["data"].is_array())
        for (auto& g : games["data"]) {
            long long v = g.value("placeVisits", 0LL);
            visits += v;
            std::string place = js(jo(g, "rootPlace"), "id");
            gl.push_back({{"name", js(g, "name")}, {"visits", v}, {"created", day_iso(js(g, "created"))}, {"updated", day_iso(js(g, "updated"))},
                          {"url", place.empty() ? "" : "https://www.roblox.com/games/" + place}});
        }
    if (!gl.empty()) p.f("Games made", std::to_string(gl.size()) + " public · " + str::fmt_int(visits) + " visits in total");
    profile_out(res, p);
    res->data["linked"] = linked;
    res->data["past"] = old;
    res->data["games"] = gl;
    if (!linked.empty() || !old.empty()) {
        res->section("Leads");
        for (auto& l : linked) res->kv(l["platform"].get<std::string>(), l["url"].get<std::string>(), OK, l["url"].get<std::string>(), true);
        for (auto& o : old) res->kv("Past username", o, ACCENT, "omnisight://username/" + o, true);
    }
    if (!gl.empty()) {
        res->section("Games made");
        for (size_t i = 0; i < gl.size() && i < 12; i++)
            res->kv(gl[i]["name"].get<std::string>(), str::fmt_int(gl[i]["visits"].get<long long>()) + " visits · updated " + gl[i]["updated"].get<std::string>(), TEXT, gl[i]["url"].get<std::string>());
    }
    res->pivots({{"Roblox profile", p.url}, {"Rolimons", "https://www.rolimons.com/player/" + id}, {"RoMonitor stats", "https://romonitorstats.com/user/" + id + "/"}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// Steam: the community profile's public XML.
ResultPtr steam(const std::string& in, const Opt&) {
    std::string t = unquote(in), path;
    std::string lt = str::lower(t);
    size_t at = lt.find("steamcommunity.com/");
    if (at != npos) {
        std::string rest = t.substr(at + 19);
        if (str::starts(rest, "profiles/") || str::starts(rest, "id/")) path = rest.substr(0, rest.find('/', rest.find('/') + 1));
    }
    t = str::trim(t);
    if (path.empty()) path = (str::is_digits(t) && t.size() == 17 ? "profiles/" : "id/") + t;
    auto res = std::make_shared<Result>("steam", t);
    banner("Steam profile", t, "custom URL name or SteamID64 \xe2\x86\x92 profile, bans, games");
    if (t.empty()) return not_found(res, "Steam", "steam", t, "Give a Steam custom URL name or a SteamID64 (17 digits).");
    http::Resp r;
    {
        Spinner sp("steamcommunity.com");
        r = http::get("https://steamcommunity.com/" + path + "/?xml=1", 15, 2'000'000, BROWSER);
    }
    if (!r.ok()) return not_found(res, "Steam", "steam", t, "Steam did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").");
    auto tag_at = [&](const std::string& name, size_t from, size_t* next) {
        size_t a = r.body.find("<" + name + ">", from);
        if (a == npos) return std::string();
        a += name.size() + 2;
        size_t b = r.body.find("</" + name + ">", a);
        if (b == npos) return std::string();
        if (next) *next = b;
        std::string v = r.body.substr(a, b - a);
        if (str::starts(v, "<![CDATA[") && str::ends(v, "]]>")) v = v.substr(9, v.size() - 12);
        return str::trim(str::html_unesc(v));
    };
    auto tag = [&](const std::string& name) { return tag_at(name, 0, nullptr); };
    std::string id64 = tag("steamID64");
    if (id64.empty()) return not_found(res, "Steam", "steam", t, "No Steam profile at steamcommunity.com/" + path + ".");
    Profile p{"Steam", "steam"};
    p.name = tag("steamID");
    p.username = tag("customURL").empty() ? id64 : tag("customURL");
    p.url = "https://steamcommunity.com/profiles/" + id64;
    p.avatar_url = tag("avatarFull");
    p.bio = str::squash(str::strip_tags(str::replace_all(tag("summary"), "<br>", " ")));
    if (p.bio == "No information given.") p.bio.clear();
    uint64_t n64 = std::stoull(id64);
    uint32_t acc = (uint32_t)(n64 & 0xFFFFFFFF);
    p.f("Name", p.name);
    p.f("Custom URL", tag("customURL"), tag("customURL").empty() ? "" : "https://steamcommunity.com/id/" + tag("customURL"));
    p.f("SteamID64", id64, p.url);
    p.f("SteamID", "STEAM_0:" + std::to_string(acc & 1) + ":" + std::to_string(acc >> 1));
    p.f("SteamID3", "[U:1:" + std::to_string(acc) + "]");
    p.f("Real name", tag("realname"));
    p.f("Location", tag("location"));
    p.f("Member since", tag("memberSince"));
    p.f("Status", tag("stateMessage").empty() ? tag("onlineState") : str::squash(str::strip_tags(tag("stateMessage"))));
    std::string priv = tag("privacyState");
    p.f("Profile", priv == "public" ? "Public" : priv == "friendsonly" ? "Friends only" : priv == "private" ? "Private" : priv);
    p.f("VAC banned", tag("vacBanned") == "1" ? "Yes" : "No");
    p.f("Trade ban", tag("tradeBanState"));
    p.f("Limited account", tag("isLimitedAccount") == "1" ? "Yes" : "No");
    p.f("Hours played (2 weeks)", tag("hoursPlayed2Wk"));
    std::vector<std::string> games;
    for (size_t pos = 0, nx = 0; games.size() < 6; pos = nx + 1) {
        std::string g = tag_at("gameName", pos, &nx);
        if (g.empty()) break;
        games.push_back(g);
    }
    if (!games.empty()) p.f("Most played", str::join(games, ", "));
    profile_out(res, p);
    res->pivots({{"Steam profile", p.url}, {"SteamDB", "https://steamdb.info/calculator/" + id64 + "/"}, {"SteamID.uk", "https://steamid.uk/profile/" + id64}});
    return res;
}

// FiveM: a server join code (cfx.re/join/abc123) or a Cfx.re forum account.
ResultPtr fivem(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in)), lt = str::lower(t);
    auto res = std::make_shared<Result>("fivem", t);
    banner("FiveM", t, "Cfx.re username, or a server code (cfx.re/join/xxxxxx)");
    if (t.empty()) return not_found(res, "FiveM", "fivem", t, "Give a Cfx.re forum username or a server join code.");
    size_t jn = lt.find("cfx.re/join/");
    std::string code = jn != npos ? t.substr(jn + 12) : str::starts(lt, "join:") ? t.substr(5) : "";
    if (!code.empty()) {
        code = code.substr(0, code.find_first_of("/?# "));
        json j;
        {
            Spinner sp("FiveM server list");
            http::Resp r = http::get("https://servers-frontend.fivem.net/api/servers/single/" + q(code), 15, 3'000'000, BROWSER);
            j = r.ok() ? r.js() : json();
        }
        const json& d = jo(j, "Data");
        if (!d.is_object() || d.empty()) return not_found(res, "FiveM", "fivem", t, "No FiveM server answers to the code " + code + " (it may be offline).");
        Profile p{"FiveM", "fivem"};
        p.name = strip_codes(js(d, "hostname"));
        static const std::regex CARET(R"(\^[0-9])");
        p.name = std::regex_replace(p.name, CARET, "");
        p.username = code;
        p.url = "https://cfx.re/join/" + code;
        p.f("Server", p.name);
        p.f("Join code", code, p.url);
        p.f("Players", std::to_string(d.value("clients", 0)) + " / " + num(d.value("sv_maxclients", d.value("svMaxclients", json()))));
        const json& vars = jo(d, "vars");
        p.f("Project", js(vars, "sv_projectName"));
        p.f("Description", js(vars, "sv_projectDesc"));
        p.f("Locale", js(vars, "locale"));
        p.f("Tags", js(vars, "tags"));
        p.f("Game build", js(vars, "sv_enforceGameBuild"));
        p.f("Map / mode", str::trim(js(d, "mapname") + " " + js(d, "gametype")));
        p.f("Owner", js(d, "ownerName"), js(d, "ownerProfile"));
        p.f("Server software", js(d, "server"));
        p.f("Resources", d.contains("resources") && d["resources"].is_array() ? std::to_string(d["resources"].size()) : "");
        p.f("Discord", js(vars, "Discord").empty() ? js(vars, "discord") : js(vars, "Discord"));
        p.avatar_url = js(d, "ownerAvatar");
        profile_out(res, p);
        return res;
    }
    std::string name = clean_handle(t);
    if (str::starts(name, "u/")) name = name.substr(2);
    json j;
    {
        Spinner sp("forum.cfx.re");
        http::Resp r = http::get("https://forum.cfx.re/u/" + q(name) + ".json", 15, 2'000'000, {{"Accept", "application/json"}});
        j = r.ok() ? r.js() : json();
    }
    const json& u = jo(j, "user");
    if (js(u, "username").empty()) return not_found(res, "FiveM", "fivem", t, "No Cfx.re (FiveM forum) account is called " + name + ".");
    Profile p{"FiveM", "fivem"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = "https://forum.cfx.re/u/" + p.username;
    std::string av = js(u, "avatar_template");
    if (!av.empty()) p.avatar_url = (str::starts(av, "http") ? "" : "https://forum.cfx.re") + str::replace_all(av, "{size}", "240");
    p.bio = js(u, "bio_raw");
    p.f("Username", p.username, p.url);
    p.f("Forum user ID", num(u.value("id", json())));
    p.f("Joined", day_iso(js(u, "created_at")));
    p.f("Last seen", day_iso(js(u, "last_seen_at")));
    p.f("Last posted", day_iso(js(u, "last_posted_at")));
    p.f("Trust level", num(u.value("trust_level", json())));
    p.f("Title", js(u, "title"));
    p.f("Badges", num(u.value("badge_count", json())));
    p.f("Profile views", num(u.value("profile_view_count", json())));
    p.f("Location", js(u, "location"));
    p.f("Time zone", js(u, "timezone"));
    p.f("Website", js(u, "website"), js(u, "website"));
    if (u.value("moderator", false) || u.value("admin", false)) p.f("Staff", u.value("admin", false) ? "Admin" : "Moderator");
    profile_out(res, p);
    res->pivots({{"Cfx.re forum", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// Facebook shows nothing to visitors who are not signed in, so this checks the profile link
// and hands over the searches that work in a browser.
#include "social.inc"
#include "social2.inc"
#include "deep.inc"

ResultPtr facebook(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "profile.php")) t = t.substr(t.find("id=") != npos ? t.find("id=") + 3 : 0);
    auto res = std::make_shared<Result>("facebook", t);
    banner("Facebook", t, "username or profile ID \xe2\x86\x92 profile link, searches");
    if (t.empty()) return not_found(res, "Facebook", "facebook", t, "Give a Facebook username or numeric profile ID.");
    std::string url = str::is_digits(t) ? "https://www.facebook.com/profile.php?id=" + t : "https://www.facebook.com/" + q(t);
    Profile p{"Facebook", "facebook"};
    p.name = t;
    p.username = t;
    p.url = url;
    p.f("Profile", url, url);
    p.f(str::is_digits(t) ? "Profile ID" : "Username", t);
    {
        Spinner sp("facebook.com");
        facebook_public(p, url);
    }
    bool pub = false;
    for (auto& f : p.fields) pub |= f[0] != "Profile" && f[0] != "Username" && f[0] != "Profile ID";
    p.f("Note", pub ? "Facebook shows only a page's public intro without a sign-in; personal profiles need a signed-in browser."
                    : "Facebook needs a signed-in browser to show this profile, so open it there.");
    profile_out(res, p);
    res->pivots({{"Facebook profile", url},
                 {"Facebook people search", "https://www.facebook.com/search/people/?q=" + q(t)},
                 {"Google", "https://www.google.com/search?q=site%3Afacebook.com+%22" + q(t) + "%22"},
                 {"\xe2\x86\x92 Username search", "omnisight://username/" + t}});
    return res;
}

// TikTok comments for the app (GET /api/tiktok?op=user|videos|comments|replies). TikTok has no way to
// list everything one account has commented, so the app pages through videos and their comments here
// and filters on its side: comments on the account's own videos, or its comments on another creator's.
namespace {
std::mutex g_ttmx;
std::map<std::string, json> g_ttusers;
json tt_get(const std::string& path) {
    for (int tries = 0; tries < 2; tries++) {
        http::Resp r = http::get("https://www.tiktok.com/api/" + path + (path.find('?') == npos ? "?" : "&") + "aid=1988&app_language=en", 15, 8'000'000, BROWSER);
        if (r.ok() && !r.body.empty()) { json j = json::parse(r.body, nullptr, false); if (j.is_object()) return j; }
    }
    return json();
}
std::string tt_img(const json& o) {
    const json& l = jo(o, "url_list");
    return l.is_array() && !l.empty() && l[0].is_string() ? l[0].get<std::string>() : std::string();
}
long long jll(const json& o, const char* k) {
    if (!o.is_object() || !o.contains(k)) return 0;
    const json& v = o[k];
    if (v.is_number()) return v.get<long long>();
    if (v.is_string()) return atoll(v.get<std::string>().c_str());
    return 0;
}
json tt_user(const std::string& name) {
    std::string t = str::lower(clean_handle(name));
    {
        std::lock_guard<std::mutex> g(g_ttmx);
        auto it = g_ttusers.find(t);
        if (it != g_ttusers.end()) return it->second;
    }
    http::Resp r = http::get("https://www.tiktok.com/@" + q(t) + "?lang=en", 20, 3'000'000, BROWSER);
    json j;
    size_t a0 = r.body.find("id=\"__UNIVERSAL_DATA_FOR_REHYDRATION__\"");
    size_t a1 = a0 == npos ? npos : r.body.find('>', a0);
    size_t a2 = a1 == npos ? npos : r.body.find("</script>", a1);
    if (a2 != npos) j = json::parse(r.body.substr(a1 + 1, a2 - a1 - 1), nullptr, false);
    const json& ui = jo(jo(jo(j, "__DEFAULT_SCOPE__"), "webapp.user-detail"), "userInfo");
    const json& u = jo(ui, "user");
    if (!u.is_object() || js(u, "secUid").empty()) return json{{"error", "TikTok did not show @" + t + " (no such account, private, or TikTok is busy)."}};
    const json& st = jo(ui, "stats");
    json out = {{"secUid", js(u, "secUid")}, {"uid", js(u, "id")}, {"unique_id", js(u, "uniqueId")}, {"nickname", js(u, "nickname")},
                {"avatar", js(u, "avatarThumb")}, {"videos", jll(st, "videoCount")}, {"private", u.value("privateAccount", false)}};
    std::lock_guard<std::mutex> g(g_ttmx);
    g_ttusers[t] = out;
    return out;
}
json tt_comment(const json& c) {
    const json& u = jo(c, "user");
    return json{{"cid", js(c, "cid")}, {"text", js(c, "text")}, {"time", jll(c, "create_time")}, {"likes", jll(c, "digg_count")},
                {"replies", jll(c, "reply_comment_total")}, {"video", js(c, "aweme_id")}, {"reply_to", js(c, "reply_id")},
                {"uid", js(u, "uid")}, {"user", js(u, "unique_id")}, {"nick", js(u, "nickname")}, {"avatar", tt_img(jo(u, "avatar_thumb"))},
                {"pinned", jll(c, "stick_position") > 0}, {"liked_by_author", c.value("is_author_digged", false)}};
}
}  // namespace

json tiktok_api(const std::map<std::string, std::string>& qm) {
    auto get = [&](const char* k) { auto it = qm.find(k); return it == qm.end() ? std::string() : it->second; };
    std::string op = get("op");
    auto digits = [](const std::string& s) { return !s.empty() && s.size() < 40 && str::is_digits(s); };
    if (op == "user") return tt_user(get("user"));
    if (op == "videos") {
        json u = tt_user(get("user"));
        if (u.contains("error")) return u;
        std::string cursor = digits(get("cursor")) ? get("cursor") : "0";
        json j = tt_get("creator/item_list/?count=15&type=1&cursor=" + cursor + "&secUid=" + http::q(js(u, "secUid")));
        if (!j.is_object() || !j.contains("itemList")) return json{{"error", "TikTok did not list the videos. Try again in a minute."}, {"user", u}};
        json vids = json::array();
        long long last = 0;
        for (auto& it : j["itemList"]) {
            if (!it.is_object()) continue;
            const json& s2 = jo(it, "stats");
            const json& v = jo(it, "video");
            long long ct = jll(it, "createTime");
            if (ct) last = ct;
            vids.push_back({{"id", js(it, "id")}, {"desc", js(it, "desc")}, {"time", ct}, {"cover", js(v, "cover")},
                            {"plays", jll(s2, "playCount")}, {"likes", jll(s2, "diggCount")}, {"comments", jll(s2, "commentCount")}, {"shares", jll(s2, "shareCount")}});
        }
        bool more = j.value("hasMorePrevious", false) && last > 0;
        return json{{"user", u}, {"videos", vids}, {"cursor", more ? std::to_string(last * 1000) : std::string()}, {"more", more}};
    }
    if (op == "comments" || op == "replies") {
        std::string vid = get("video"), cid = get("comment"), cursor = digits(get("cursor")) ? get("cursor") : "0";
        if (!digits(vid) || (op == "replies" && !digits(cid))) return json{{"error", "bad video or comment id"}};
        json j = op == "comments" ? tt_get("comment/list/?count=50&cursor=" + cursor + "&aweme_id=" + vid)
                                  : tt_get("comment/list/reply/?count=50&cursor=" + cursor + "&item_id=" + vid + "&comment_id=" + cid);
        if (!j.is_object()) return json{{"error", "TikTok did not answer"}};
        json out = json::array();
        if (j.contains("comments") && j["comments"].is_array())
            for (auto& c : j["comments"]) if (c.is_object()) out.push_back(tt_comment(c));
        return json{{"comments", out}, {"cursor", std::to_string(jll(j, "cursor"))}, {"more", jll(j, "has_more") != 0}, {"total", jll(j, "total")}};
    }
    return json{{"error", "unknown op"}};
}

// One entry point for all of them: "tiktok:name", "roblox:name", … (the app picks the platform from a list)
ResultPtr platforms(const std::string& in, const Opt& o) {
    std::string t = str::trim(unquote(in));
    size_t c = t.find(':');
    if (c != npos && t.compare(c, 3, "://") == 0) c = npos;   // a bare URL, not "pf:"
    std::string pf = c == npos ? "" : str::lower(t.substr(0, c)), rest = c == npos ? t : str::trim(t.substr(c + 1));
    struct P { std::vector<const char*> keys; const char* name; ResultPtr (*fn)(const std::string&, const Opt&); };
    static const std::vector<P> ALL = {
        {{"discord"}, "Discord", discord}, {{"minecraft", "mc"}, "Minecraft", minecraft}, {{"tiktok", "tt"}, "TikTok", tiktok},
        {{"roblox"}, "Roblox", roblox}, {{"steam"}, "Steam", steam}, {{"fivem", "cfx"}, "FiveM", fivem}, {{"facebook", "fb"}, "Facebook", facebook},
        {{"instagram", "ig", "insta"}, "Instagram", instagram}, {{"x", "twitter"}, "X", xtwitter}, {{"reddit"}, "Reddit", reddit},
        {{"github", "gh"}, "GitHub", github}, {{"gitlab"}, "GitLab", gitlab}, {{"youtube", "yt"}, "YouTube", youtube},
        {{"twitch"}, "Twitch", twitch}, {{"kick"}, "Kick", kick}, {{"bluesky", "bsky"}, "Bluesky", bluesky},
        {{"mastodon", "masto"}, "Mastodon", mastodon}, {{"telegram", "tg"}, "Telegram", telegram}, {{"snapchat", "snap"}, "Snapchat", snapchat},
        {{"pinterest"}, "Pinterest", pinterest}, {{"duolingo"}, "Duolingo", duolingo}, {{"linktree", "linktr"}, "Linktree", linktree},
        {{"keybase"}, "Keybase", keybase}, {{"hackernews", "hn"}, "Hacker News", hackernews}, {{"dev", "devto"}, "DEV", devto},
        {{"spotify"}, "Spotify", spotify}, {{"chess", "chesscom", "chess.com"}, "Chess.com", chesscom}, {{"lichess"}, "Lichess", lichess},
        {{"huggingface", "hf"}, "Hugging Face", huggingface}, {{"codeberg"}, "Codeberg", codeberg}, {{"npm"}, "npm", npm},
        {{"codeforces", "cf"}, "Codeforces", codeforces}, {{"leetcode", "lc"}, "LeetCode", leetcode}, {{"speedrun", "src"}, "Speedrun.com", speedrun},
        {{"monkeytype", "mt"}, "Monkeytype", monkeytype}, {{"scratch"}, "Scratch", scratch}, {{"osm", "openstreetmap"}, "OpenStreetMap", openstreetmap},
        {{"gravatar"}, "Gravatar", gravatar}, {{"wattpad"}, "Wattpad", wattpad}, {{"mixcloud"}, "Mixcloud", mixcloud}, {{"lobsters"}, "Lobsters", lobsters},
        {{"docker", "dockerhub"}, "Docker Hub", dockerhub}, {{"sketchfab"}, "Sketchfab", sketchfab}, {{"anilist"}, "AniList", anilist},
        {{"wikipedia", "wiki"}, "Wikipedia", wikipedia}, {{"tryhackme", "thm"}, "TryHackMe", tryhackme}, {{"medium"}, "Medium", medium},
        {{"soundcloud", "sc"}, "SoundCloud", soundcloud}, {{"bitbucket"}, "Bitbucket", bitbucket}, {{"aboutme", "about.me"}, "about.me", aboutme},
        {{"untappd"}, "Untappd", untappd}, {{"flickr"}, "Flickr", flickr}, {{"vimeo"}, "Vimeo", vimeo}, {{"pastebin"}, "Pastebin", pastebin}};
    for (auto& p : ALL)
        for (auto k : p.keys)
            if (pf == k) {
                ResultPtr r = p.fn(rest, o);
                if (r && r->data.is_object() && r->data.value("found", true)) {
                    Spinner sp("breach catalogue");
                    attach_breaches(r, p.name);
                }
                return r;
            }
    auto res = std::make_shared<Result>("platforms", t);
    std::vector<std::string> ks;
    for (auto& p : ALL) ks.push_back(std::string(p.keys[0]) + ":");
    std::string name = t;
    if (!name.empty() && name[0] == '@') name = name.substr(1);
    bool plain = !pf.empty() ? false : !name.empty() && name.size() <= 40 && name.find_first_of(" /\\") == npos;
    if (!plain) {
        res->note("Pick a platform before the name, e.g. chess:hikaru or instagram:nasa — or give just a name to check every platform. Platforms: " + str::join(ks, " "), BAD);
        return res;
    }
    // just a name: every platform that knows accounts by name reads its profile at the same time
    banner("Platforms", "@" + name, "the same name on " + std::to_string(ALL.size() - 2) + " platforms, each profile read in full");
    struct Got { const P* p; ResultPtr r; };
    std::vector<std::future<Got>> fut;
    {
        Spinner sp("reading @" + name + " on " + std::to_string(ALL.size() - 2) + " platforms");
        for (auto& p : ALL) {
            std::string k = p.keys[0];
            if (k == "discord" || k == "fivem") continue;   // these take IDs and server codes, not names
            fut.push_back(std::async(std::launch::async, [&p, name]() -> Got {
                try { return {&p, p.fn(name, Opt{"", false})}; } catch (...) { return {&p, nullptr}; }
            }));
        }
    }
    std::vector<Got> found, missing;
    for (auto& f : fut) {
        Got g = f.get();
        bool ok = g.r && (g.r->data.is_object() ? g.r->data.value("found", g.r->hits > 0) : g.r->hits > 0);
        (ok ? found : missing).push_back(g);
    }
    res->section("Where @" + name + " exists");
    for (auto& g : found) {
        std::string what;
        for (auto& f : g.r->findings) if (f.hit && !f.value.empty() && f.section != "Pivot links") { what = f.value; break; }
        std::string url;
        for (auto& f : g.r->findings) if (!f.url.empty() && str::starts(f.url, "http")) { url = f.url; break; }
        res->kv(g.p->name, what.empty() ? "account found" : what.substr(0, 140), OK, url, true);
    }
    if (found.empty()) res->kv("Result", "no platform has an account called @" + name, DIM);
    std::vector<std::string> none;
    for (auto& g : missing) none.push_back(g.p->name);
    std::sort(none.begin(), none.end());
    if (!none.empty()) res->kv("Not found on", str::join(none, ", "), DIM);
    for (auto& g : found) {   // each profile in full, under its platform's name
        for (auto f : g.r->findings) {
            if (f.section == "Pivot links") continue;
            f.section = std::string(g.p->name) + " · " + f.section;
            res->findings.push_back(f);
            if (f.hit) res->hits++;
        }
        if (res->avatar.empty() && !g.r->avatar.empty()) { res->avatar = g.r->avatar; res->avatar_from = g.p->name; }
    }
    res->note("Same name does not mean same person: compare names, pictures, bios and links across the profiles before you connect them.", DIM);
    res->note("Give platform:name (e.g. chess:hikaru) to look at one platform only.", FAINT);
    return res;
}

}  // namespace mod
