// ReconX — Live map: a full-screen, clickable world map in the console.
// Inspired by God's Eye View (github.com/bilawalsidhu/gods-eye-view): live public signals on one map.
// Everything is drawn with half-block characters, two pixels per cell, in 24-bit colour.
//
// Layers (all keyless):  flights (OpenSky worldwide, adsb.lol when zoomed in) · military aircraft (adsb.lol)
//   satellites (CelesTrak elements, propagated here) · earthquakes (USGS) · natural events (NASA EONET)
//   ships (Fintraffic Digitraffic AIS, Baltic Sea) · day/night
#include "platform.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "modules.hpp"
#include "ticker.hpp"

using namespace ui;

namespace mod {
namespace {

constexpr double PI = 3.14159265358979323846;
constexpr double D2R = PI / 180.0, R2D = 180.0 / PI;

double now_unix() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}
double wrap180(double x) {
    x = std::fmod(x + 180.0, 360.0);
    if (x < 0) x += 360.0;
    return x - 180.0;
}
std::string fmtd(double v, int prec = 1) {
    char b[48];
    snprintf(b, sizeof b, "%.*f", prec, v);
    return b;
}
std::string commas(long long n) { return str::fmt_int(n); }

// days since 1970-01-01 for a civil date (Howard Hinnant)
long long days_from_civil(long long y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}
// "2026-12-05T08:12:34.5" (UTC) → unix seconds
double parse_iso(const std::string& s) {
    int Y = 0, M = 0, D = 0, h = 0, m = 0;
    double sec = 0;
    if (sscanf(s.c_str(), "%d-%d-%dT%d:%d:%lf", &Y, &M, &D, &h, &m, &sec) < 3) return 0;
    return days_from_civil(Y, (unsigned)M, (unsigned)D) * 86400.0 + h * 3600 + m * 60 + sec;
}

// ── the base map (Natural Earth, rasterised to 0.125°, stored as a resource) ──
struct WorldMap {
    int W = 0, H = 0;
    std::vector<uint8_t> g;   // 0 sea, 1 land, 2 border, 3 lake
    bool load() {
#ifdef _WIN32
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(10));
        if (!r) return false;
        HGLOBAL hg = LoadResource(nullptr, r);
        DWORD n = SizeofResource(nullptr, r);
        const uint8_t* p = hg ? (const uint8_t*)LockResource(hg) : nullptr;
#else
        static const std::string res = plat::resource("worldmap.bin");
        DWORD n = (DWORD)res.size();
        const uint8_t* p = (const uint8_t*)res.data();
#endif
        if (!p || n < 8 || memcmp(p, "OMAP", 4) != 0) return false;
        W = p[4] | p[5] << 8;
        H = p[6] | p[7] << 8;
        g.reserve((size_t)W * H);
        for (DWORD i = 8; i + 2 < n; i += 3) g.insert(g.end(), (size_t)(p[i + 1] | p[i + 2] << 8), p[i]);
        g.resize((size_t)W * H, 0);
        return true;
    }
    uint8_t at(double lat, double lon) const {
        if (g.empty() || lat > 90 || lat < -90) return 0;
        int x = (int)((wrap180(lon) + 180.0) / 360.0 * W), y = (int)((90.0 - lat) / 180.0 * H);
        x = std::min(W - 1, std::max(0, x));
        y = std::min(H - 1, std::max(0, y));
        return g[(size_t)y * W + x];
    }
};

// ── satellites: mean elements → position (two-body + J2 secular drift) ───────
struct Sat {
    std::string name, id;
    double epoch = 0, n = 0, e = 0, inc = 0, raan = 0, argp = 0, m0 = 0;   // n rad/s, angles rad
    double a = 0, raan_dot = 0, argp_dot = 0, m_dot = 0;
    void init() {
        const double mu = 398600.4418, J2 = 1.08262668e-3, Re = 6378.137;
        a = std::cbrt(mu / (n * n));
        double p = a * (1 - e * e), f = 1.5 * J2 * (Re / p) * (Re / p) * n, s2 = std::sin(inc) * std::sin(inc);
        raan_dot = -f * std::cos(inc);
        argp_dot = f * (2.0 - 2.5 * s2);
        m_dot = n + f * std::sqrt(1 - e * e) * (1.0 - 1.5 * s2);
    }
    // lat, lon (deg), altitude (km), speed (km/s) at unix time t
    void at(double t, double& lat, double& lon, double& alt, double& vel) const {
        double dt = t - epoch, M = std::fmod(m0 + m_dot * dt, 2 * PI), E = M;
        for (int i = 0; i < 12; i++) E -= (E - e * std::sin(E) - M) / (1 - e * std::cos(E));
        double nu = 2 * std::atan2(std::sqrt(1 + e) * std::sin(E / 2), std::sqrt(1 - e) * std::cos(E / 2));
        double r = a * (1 - e * std::cos(E));
        double O = raan + raan_dot * dt, w = argp + argp_dot * dt, u = w + nu;
        double x = r * (std::cos(O) * std::cos(u) - std::sin(O) * std::sin(u) * std::cos(inc));
        double y = r * (std::sin(O) * std::cos(u) + std::cos(O) * std::sin(u) * std::cos(inc));
        double z = r * std::sin(u) * std::sin(inc);
        double jd = t / 86400.0 + 2440587.5, gmst = std::fmod(280.46061837 + 360.98564736629 * (jd - 2451545.0), 360.0);
        lon = wrap180(std::atan2(y, x) * R2D - gmst);
        lat = std::atan2(z, std::sqrt(x * x + y * y)) * R2D;
        alt = r - 6378.137;
        vel = std::sqrt(398600.4418 * (2 / r - 1 / a));
    }
};

// ── live objects ─────────────────────────────────────────────────────────────
enum Kind { FLIGHT, MIL, SAT, QUAKE, EVENT, SHIP, PLACE };
const char* KIND_NAME[] = {"Flight", "Military aircraft", "Satellite", "Earthquake", "Natural event", "Ship", "Place"};

struct Obj {
    Kind kind = FLIGHT;
    double lat = 0, lon = 0, heading = -1, size = 0;   // size: quake magnitude
    std::string id, label, sub;
    json info;
};

struct Feeds {
    std::mutex mx;
    std::vector<Obj> flights, mil, quakes, events, ships;
    std::vector<Sat> sats;
    std::map<std::string, std::vector<std::pair<double, double>>> trails;   // flight hex → past positions
    std::map<std::string, std::string> state;                                // layer → status text
    std::atomic<bool> stop{false}, dirty{true};
    // what the view wants, so the flight feed can pick its source
    std::atomic<double> vlat{20}, vlon{0}, vspan{360};
    int sat_level = 1;   // 0 off · 1 stations + brightest · 2 + GPS/Galileo · 3 + Starlink
};

void set_state(Feeds& F, const std::string& k, const std::string& v) {
    std::lock_guard<std::mutex> g(F.mx);
    F.state[k] = v;
}

// adsb.lol / airplanes.live aircraft record → Obj
Obj from_adsb(const json& a, Kind k) {
    Obj o;
    o.kind = k;
    o.id = a.value("hex", "");
    o.lat = a.value("lat", 0.0);
    o.lon = a.value("lon", 0.0);
    o.heading = a.contains("track") && a["track"].is_number() ? a["track"].get<double>() : -1;
    o.label = str::trim(a.value("flight", ""));
    if (o.label.empty()) o.label = a.value("r", o.id);
    o.sub = a.value("t", "");
    o.info = a;
    return o;
}

void fetch_flights(Feeds& F) {
    std::vector<Obj> v;
    double span = F.vspan, lat = F.vlat, lon = F.vlon;
    if (span <= 9.0) {   // zoomed in: adsb.lol point query (max 250 nm)
        int nm = std::max(25, std::min(250, (int)(span * 60 / 2)));
        json j = http::get_json("https://api.adsb.lol/v2/point/" + fmtd(lat, 4) + "/" + fmtd(lon, 4) + "/" + std::to_string(nm), 15);
        if (j.is_object() && j.contains("ac") && j["ac"].is_array()) {
            for (auto& a : j["ac"])
                if (a.is_object() && a.contains("lat") && a["lat"].is_number()) v.push_back(from_adsb(a, FLIGHT));
            set_state(F, "flights", "adsb.lol");
        } else {
            set_state(F, "flights", "adsb.lol: no answer");
            return;
        }
    } else {             // wide view: OpenSky worldwide snapshot
        http::Resp r = http::get("https://opensky-network.org/api/states/all", 30, 25'000'000);
        json j = r.ok() ? r.js() : json();
        if (!j.is_object() || !j.contains("states") || !j["states"].is_array()) {
            set_state(F, "flights", r.status == 429 ? "OpenSky: daily limit reached" : "OpenSky: no answer");
            return;
        }
        for (auto& s : j["states"]) {
            if (!s.is_array() || s.size() < 11 || !s[5].is_number() || !s[6].is_number()) continue;
            if (s[8].is_boolean() && s[8].get<bool>()) continue;   // on the ground
            Obj o;
            o.kind = FLIGHT;
            o.id = s[0].is_string() ? s[0].get<std::string>() : "";
            o.label = s[1].is_string() ? str::trim(s[1].get<std::string>()) : "";
            if (o.label.empty()) o.label = o.id;
            o.lon = s[5].get<double>();
            o.lat = s[6].get<double>();
            o.heading = s[10].is_number() ? s[10].get<double>() : -1;
            o.sub = s[2].is_string() ? s[2].get<std::string>() : "";
            json in;
            in["origin_country"] = o.sub;
            if (s[7].is_number()) in["alt_m"] = s[7];
            if (s[9].is_number()) in["speed_ms"] = s[9];
            if (s[11].is_number()) in["vrate_ms"] = s[11];
            if (s.size() > 14 && s[14].is_string()) in["squawk"] = s[14];
            o.info = in;
            v.push_back(std::move(o));
        }
        set_state(F, "flights", "OpenSky");
    }
    std::lock_guard<std::mutex> g(F.mx);
    for (auto& o : v) {
        auto& tr = F.trails[o.id];
        if (tr.empty() || std::fabs(tr.back().first - o.lat) + std::fabs(tr.back().second - o.lon) > 1e-4) tr.push_back({o.lat, o.lon});
        if (tr.size() > 24) tr.erase(tr.begin());
    }
    if (F.trails.size() > 30000) F.trails.clear();
    F.flights.swap(v);
    F.dirty = true;
}

void fetch_mil(Feeds& F) {
    json j = http::get_json("https://api.adsb.lol/v2/mil", 20);
    std::vector<Obj> v;
    if (j.is_object() && j.contains("ac") && j["ac"].is_array())
        for (auto& a : j["ac"])
            if (a.is_object() && a.contains("lat") && a["lat"].is_number()) v.push_back(from_adsb(a, MIL));
    set_state(F, "military", v.empty() ? "adsb.lol: no answer" : "adsb.lol");
    std::lock_guard<std::mutex> g(F.mx);
    if (!v.empty()) F.mil.swap(v);
    F.dirty = true;
}

void fetch_quakes(Feeds& F) {
    json j = http::get_json("https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/2.5_day.geojson", 20);
    std::vector<Obj> v;
    if (j.is_object() && j.contains("features"))
        for (auto& f : j["features"]) {
            if (!f.contains("geometry") || !f["geometry"].is_object()) continue;
            auto& c = f["geometry"]["coordinates"];
            if (!c.is_array() || c.size() < 2) continue;
            Obj o;
            o.kind = QUAKE;
            o.lon = c[0].get<double>();
            o.lat = c[1].get<double>();
            auto& p = f["properties"];
            o.size = p.contains("mag") && p["mag"].is_number() ? p["mag"].get<double>() : 0;
            o.id = f.value("id", "");
            o.label = "M" + fmtd(o.size) + " " + (p.contains("place") && p["place"].is_string() ? p["place"].get<std::string>() : "");
            o.info = p;
            if (c.size() > 2 && c[2].is_number()) o.info["depth_km"] = c[2];
            v.push_back(std::move(o));
        }
    set_state(F, "quakes", j.is_object() ? "USGS" : "USGS: no answer");
    std::lock_guard<std::mutex> g(F.mx);
    if (j.is_object()) F.quakes.swap(v);
    F.dirty = true;
}

void fetch_events(Feeds& F) {
    json j = http::get_json("https://eonet.gsfc.nasa.gov/api/v3/events?status=open&days=30", 25);
    std::vector<Obj> v;
    if (j.is_object() && j.contains("events"))
        for (auto& e : j["events"]) {
            if (!e.contains("geometry") || !e["geometry"].is_array() || e["geometry"].empty()) continue;
            auto& g = e["geometry"].back();
            auto& c = g["coordinates"];
            if (!c.is_array() || c.size() < 2) continue;
            double lon, lat;
            if (c[0].is_number()) { lon = c[0].get<double>(); lat = c[1].get<double>(); }
            else if (c[0].is_array() && !c[0].empty() && c[0][0].is_array()) { lon = c[0][0][0].get<double>(); lat = c[0][0][1].get<double>(); }
            else continue;
            Obj o;
            o.kind = EVENT;
            o.lat = lat;
            o.lon = lon;
            o.id = e.value("id", "");
            o.label = e.value("title", "");
            o.sub = e.contains("categories") && e["categories"].is_array() && !e["categories"].empty() ? e["categories"][0].value("title", "") : "";
            o.info = e;
            o.info["last_date"] = g.value("date", "");
            v.push_back(std::move(o));
        }
    set_state(F, "events", j.is_object() ? "NASA EONET" : "EONET: no answer");
    std::lock_guard<std::mutex> g(F.mx);
    if (j.is_object()) F.events.swap(v);
    F.dirty = true;
}

void fetch_ships(Feeds& F) {
    http::Resp r = http::get("https://meri.digitraffic.fi/api/ais/v1/locations", 40, 40'000'000,
                             {{"Digitraffic-User", "ReconX/livemap"}, {"Accept", "application/json"}});
    json j = r.ok() ? r.js() : json();
    std::vector<Obj> v;
    double cutoff = (now_unix() - 1800) * 1000;   // positions from the last 30 minutes
    if (j.is_object() && j.contains("features"))
        for (auto& f : j["features"]) {
            auto& c = f["geometry"]["coordinates"];
            if (!c.is_array() || c.size() < 2) continue;
            auto& p = f["properties"];
            if (p.contains("timestampExternal") && p["timestampExternal"].is_number() && p["timestampExternal"].get<double>() < cutoff) continue;
            Obj o;
            o.kind = SHIP;
            o.lon = c[0].get<double>();
            o.lat = c[1].get<double>();
            o.id = std::to_string(f.value("mmsi", 0LL));
            o.label = "MMSI " + o.id;
            o.heading = p.contains("cog") && p["cog"].is_number() ? p["cog"].get<double>() : -1;
            o.info = p;
            v.push_back(std::move(o));
        }
    set_state(F, "ships", j.is_object() ? "Digitraffic (Baltic)" : "Digitraffic: no answer");
    std::lock_guard<std::mutex> g(F.mx);
    if (j.is_object()) F.ships.swap(v);
    F.dirty = true;
}

// CelesTrak asks clients to fetch each group at most every couple of hours: cache on disk
json celestrak_group(const std::string& grp) {
    std::string dir = fsx::join(fsx::app_dir(), "data\\tmp");
    fsx::mkdirs(dir);
    std::string f = fsx::join(dir, "celestrak_" + grp + ".json");
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    std::wstring wf(f.begin(), f.end());
    bool fresh = false;
    if (GetFileAttributesExW(wf.c_str(), GetFileExInfoStandard, &fa)) {
        ULARGE_INTEGER u;
        u.LowPart = fa.ftLastWriteTime.dwLowDateTime;
        u.HighPart = fa.ftLastWriteTime.dwHighDateTime;
        double t = u.QuadPart / 1e7 - 11644473600.0;
        fresh = now_unix() - t < 2 * 3600;
    }
#else
    long long age = plat::file_age_seconds(f);
    bool fresh = age >= 0 && age < 2 * 3600;
#endif
    if (fresh) {
        json j = json::parse(fsx::read(f, 60'000'000), nullptr, false);
        if (j.is_array()) return j;
    }
    http::Resp r = http::get("https://celestrak.org/NORAD/elements/gp.php?GROUP=" + grp + "&FORMAT=json", 40, 60'000'000);
    json j = r.ok() ? r.js() : json();
    if (j.is_array()) fsx::write(f, r.body);
    else if (fsx::is_file(f)) j = json::parse(fsx::read(f, 60'000'000), nullptr, false);   // stale beats nothing
    return j.is_array() ? j : json::array();
}

void fetch_sats(Feeds& F, int level) {
    std::vector<std::string> groups = {"stations", "visual"};
    if (level >= 2) { groups.push_back("gps-ops"); groups.push_back("galileo"); }
    if (level >= 3) groups.push_back("starlink");
    std::vector<Sat> v;
    std::set<std::string> seen;
    for (auto& grp : groups)
        for (auto& o : celestrak_group(grp)) {
            if (!o.is_object() || !o.contains("MEAN_MOTION")) continue;
            Sat s;
            s.id = std::to_string(o.value("NORAD_CAT_ID", 0LL));
            if (!seen.insert(s.id).second) continue;
            s.name = o.value("OBJECT_NAME", s.id);
            s.epoch = parse_iso(o.value("EPOCH", ""));
            s.n = o.value("MEAN_MOTION", 0.0) * 2 * PI / 86400.0;
            s.e = o.value("ECCENTRICITY", 0.0);
            s.inc = o.value("INCLINATION", 0.0) * D2R;
            s.raan = o.value("RA_OF_ASC_NODE", 0.0) * D2R;
            s.argp = o.value("ARG_OF_PERICENTER", 0.0) * D2R;
            s.m0 = o.value("MEAN_ANOMALY", 0.0) * D2R;
            if (s.n <= 0 || s.epoch <= 0) continue;
            s.init();
            v.push_back(std::move(s));
        }
    set_state(F, "satellites", v.empty() ? "CelesTrak: no answer" : "CelesTrak");
    std::lock_guard<std::mutex> g(F.mx);
    F.sats.swap(v);
    F.dirty = true;
}

void feed_loop(Feeds* F, std::array<bool, 7>* on) {
    double next[6] = {0, 0, 0, 0, 0, 0};
    int sat_loaded = -1;
    double last_span = -1, last_lat = 0, last_lon = 0;
    while (!F->stop) {
        double t = now_unix();
        bool moved = std::fabs(F->vspan - last_span) > 0.01 * std::max(1.0, last_span) || std::fabs(F->vlat - last_lat) > F->vspan / 6 ||
                     std::fabs(wrap180(F->vlon - last_lon)) > F->vspan / 6;
        bool zoomed_in = F->vspan <= 9.0;
        if ((*on)[0] && (t >= next[0] || (moved && zoomed_in && t >= next[0] - (zoomed_in ? 8 : 0)))) {
            last_span = F->vspan; last_lat = F->vlat; last_lon = F->vlon;
            fetch_flights(*F);
            next[0] = now_unix() + (F->vspan <= 9.0 ? 10 : 120);   // OpenSky's anonymous allowance is small
        }
        if ((*on)[1] && t >= next[1]) { fetch_mil(*F); next[1] = now_unix() + 30; }
        if ((*on)[2] && sat_loaded != F->sat_level) { sat_loaded = F->sat_level; if (sat_loaded > 0) fetch_sats(*F, sat_loaded); }
        if ((*on)[3] && t >= next[3]) { fetch_quakes(*F); next[3] = now_unix() + 300; }
        if ((*on)[4] && t >= next[4]) { fetch_events(*F); next[4] = now_unix() + 900; }
        if ((*on)[5] && t >= next[5]) { fetch_ships(*F); next[5] = now_unix() + 120; }
        for (int i = 0; i < 10 && !F->stop; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

// ── drawing ──────────────────────────────────────────────────────────────────
struct Cell {
    RGB fg{0, 0, 0}, bg{0, 0, 0};
    std::string ch = "\xe2\x96\x80";   // ▀ : top pixel = fg, bottom = bg
};

RGB mix(RGB a, RGB b, double t) { return lerp(a, b, std::max(0.0, std::min(1.0, t))); }
RGB scale(RGB a, double f) { return {(int)(a.r * f), (int)(a.g * f), (int)(a.b * f)}; }

struct Sun { double dec, lon; };
Sun sun_now(double t) {
    double d = t / 86400.0 + 2440587.5 - 2451545.0;   // days since J2000
    double g = std::fmod(357.529 + 0.98560028 * d, 360.0) * D2R, q = std::fmod(280.459 + 0.98564736 * d, 360.0);
    double L = (q + 1.915 * std::sin(g) + 0.020 * std::sin(2 * g)) * D2R, e = (23.439 - 0.00000036 * d) * D2R;
    double ra = std::atan2(std::cos(e) * std::sin(L), std::cos(L)) * R2D, dec = std::asin(std::sin(e) * std::sin(L)) * R2D;
    double gmst = std::fmod(280.46061837 + 360.98564736629 * d, 360.0);
    return {dec, wrap180(ra - gmst)};
}
double daylight(const Sun& s, double lat, double lon) {   // 1 day … 0 night, twilight between
    double el = std::asin(std::sin(lat * D2R) * std::sin(s.dec * D2R) + std::cos(lat * D2R) * std::cos(s.dec * D2R) * std::cos((lon - s.lon) * D2R)) * R2D;
    return std::max(0.0, std::min(1.0, (el + 10.0) / 12.0));
}

RGB ground(const WorldMap& M, double lat, double lon, double dpp) {
    int v;
    if (dpp > 0.4) {   // zoomed out: majority of a 3×3 patch, so coastlines keep their shape
        int land = 0, border = 0, lake = 0;
        for (int i = -1; i <= 1; i++)
            for (int j = -1; j <= 1; j++) {
                int s = M.at(lat + i * dpp / 3, lon + j * dpp / 3);
                land += s != 0;
                border += s == 2;
                lake += s == 3;
            }
        v = land < 4 ? 0 : border ? 2 : lake > 4 ? 3 : 1;
    } else
        v = M.at(lat, lon);
    if (lat > 90 || lat < -90) return {0, 0, 0};
    unsigned h = (unsigned)(int)(lat * 37.0) * 2654435761u ^ (unsigned)(int)(lon * 37.0) * 40503u;
    int n = (int)(h >> 28) - 8;   // a little texture
    double al = std::fabs(lat);
    switch (v) {
        case 0: return {6, 22 + n / 3, 46 + n / 2};
        case 2: return {150, 145, 110};
        case 3: return {22, 62, 112};
        default:
            if (al > 66) return {196 + n, 206 + n, 214 + n};
            if (al > 55) return {70 + n, 92 + n, 66 + n};
            if (al < 23) return {36 + n, 96 + n, 48 + n};
            if (al < 35) return {110 + n, 100 + n, 62 + n};   // the dry belts
            return {54 + n, 98 + n, 52 + n};
    }
}

const char* arrow(double hdg) {
    static const char* A[] = {"\xe2\x86\x91", "\xe2\x86\x97", "\xe2\x86\x92", "\xe2\x86\x98", "\xe2\x86\x93", "\xe2\x86\x99", "\xe2\x86\x90", "\xe2\x86\x96"};
    if (hdg < 0) return "\xe2\x80\xa2";
    return A[((int)std::lround(hdg / 45.0)) & 7];
}

// ── icons: small pictures drawn over the pixel map (sixel terminals) ─────────
// Each shape is a test on unit coordinates (x right, y down, nose towards y = -1). A sprite is
// that shape rendered once per size and heading (4×4 supersampled), plus a 1-pixel dark outline
// so it stands out on any ground.
enum Shape { S_PLANE, S_SHIP, S_SAT, S_RING, S_FLAME, S_VOLCANO, S_STORM, S_ICE, S_EVENT, S_PIN, S_HALO };

bool inside(Shape s, double x, double y) {
    double ax = std::fabs(x), r = std::sqrt(x * x + y * y);
    switch (s) {
        case S_PLANE: {
            bool body = y > -0.98 && y < 0.88 && ax < (y < -0.68 ? 0.13 * std::sqrt(std::max(0.0, (y + 0.98) / 0.3)) : 0.13);
            bool wing = ax < 0.96 && y > -0.22 + 0.42 * ax && y < 0.06 + 0.28 * ax;
            bool tail = ax < 0.42 && y > 0.58 + 0.38 * ax && y < 0.82 + 0.1 * ax;
            return body || wing || tail;
        }
        case S_SHIP: {
            if (y < -0.95 || y > 0.9) return false;
            double w = y < -0.25 ? 0.4 * std::sqrt((y + 0.95) / 0.7) : 0.4;
            return ax < w;
        }
        case S_SAT: {   // drawn turned 30°
            double c = std::cos(0.52), si = std::sin(0.52), u = x * c + y * si, v = -x * si + y * c, au = std::fabs(u), av = std::fabs(v);
            return (au < 0.22 && av < 0.22) || (au > 0.34 && au < 0.98 && av < 0.17) || (au < 0.98 && av < 0.04);
        }
        case S_RING: return (r > 0.8 && r < 1.0) || (r > 0.42 && r < 0.58) || r < 0.18;
        case S_FLAME: {
            bool bulb = x * x + (y - 0.35) * (y - 0.35) < 0.5 * 0.5;
            bool tip = y > -0.98 && y < 0.35 && ax < 0.5 * (y + 0.98) / 1.33 + 0.04 * std::sin((y + 1) * 9);
            return bulb || tip;
        }
        case S_VOLCANO: {
            bool cone = y > -0.45 && y < 0.85 && ax < 0.18 + (y + 0.45) * 0.68;
            bool plume = (x - 0.05) * (x - 0.05) + (y + 0.7) * (y + 0.7) < 0.22 * 0.22;
            return cone || plume;
        }
        case S_STORM: {
            if (r > 0.3 && r < 0.55) return true;
            double a = std::atan2(y, x);
            return r >= 0.55 && r < 1.0 && ((a > -1.6 && a < -0.2 && r < 0.55 + (a + 1.6) * 0.32) || (a > 1.55 && a < 2.95 && r < 0.55 + (a - 1.55) * 0.32));
        }
        case S_ICE: {
            for (int k = 0; k < 3; k++) {
                double a = k * PI / 3, u = x * std::cos(a) + y * std::sin(a), v = -x * std::sin(a) + y * std::cos(a);
                if (std::fabs(u) < 0.95 && std::fabs(v) < 0.11) return true;
            }
            return r < 0.2;
        }
        case S_EVENT: return y > -0.9 && y < 0.8 && ax < (y + 0.9) * 0.58;
        case S_PIN: return (r > 0.62 && r < 0.86) || r < 0.2 || (ax < 0.07 && r < 1.0);   // a crosshair
        case S_HALO: return r > 0.82 && r < 1.0;
    }
    return false;
}

struct Sprite {
    int s = 0;
    std::vector<uint8_t> a, edge;   // coverage of the shape and of its outline, 0..255
};

const Sprite& sprite(Shape shape, int size, double heading) {
    static std::map<long, Sprite> cache;
    int step = heading < 0 ? 0 : ((int)std::lround(heading / 10.0) % 36 + 36) % 36;
    long key = ((long)shape * 512 + size) * 64 + step;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    if (cache.size() > 4000) cache.clear();
    Sprite& sp = cache[key];
    sp.s = size;
    sp.a.assign((size_t)size * size, 0);
    double th = step * 10.0 * D2R, c = std::cos(th), si = std::sin(th), half = size / 2.0;
    for (int py = 0; py < size; py++)
        for (int px = 0; px < size; px++) {
            int n = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    double u = (px + (sx + 0.5) / 4 - half) / half, v = (py + (sy + 0.5) / 4 - half) / half;
                    n += inside(shape, u * c + v * si, -u * si + v * c);
                }
            sp.a[(size_t)py * size + px] = (uint8_t)(n * 255 / 16);
        }
    sp.edge.assign(sp.a.size(), 0);
    for (int py = 0; py < size; py++)
        for (int px = 0; px < size; px++) {
            int m = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int qx = px + dx, qy = py + dy;
                    if (qx >= 0 && qy >= 0 && qx < size && qy < size) m = std::max(m, (int)sp.a[(size_t)qy * size + qx]);
                }
            sp.edge[(size_t)py * size + px] = (uint8_t)m;
        }
    return sp;
}

// an RGB canvas the size of the map, in pixels
struct Canvas {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    void blend(int x, int y, RGB c, int a) {
        if (a <= 0 || x < 0 || y < 0 || x >= w || y >= h) return;
        unsigned char* p = &px[((size_t)y * w + x) * 3];
        p[0] = (unsigned char)((p[0] * (255 - a) + c.r * a) / 255);
        p[1] = (unsigned char)((p[1] * (255 - a) + c.g * a) / 255);
        p[2] = (unsigned char)((p[2] * (255 - a) + c.b * a) / 255);
    }
    void icon(const Sprite& sp, int cx, int cy, RGB col, RGB outline = {8, 12, 18}) {
        int x0 = cx - sp.s / 2, y0 = cy - sp.s / 2;
        for (int y = 0; y < sp.s; y++)
            for (int x = 0; x < sp.s; x++) {
                size_t i = (size_t)y * sp.s + x;
                blend(x0 + x, y0 + y, outline, sp.edge[i] * 3 / 4);
                blend(x0 + x, y0 + y, col, sp.a[i]);
            }
    }
    void dot(int cx, int cy, int r, RGB col) {
        for (int y = -r; y <= r; y++)
            for (int x = -r; x <= r; x++)
                if (x * x + y * y <= r * r + r) blend(cx + x, cy + y, col, 255);
    }
};

// ── the interactive view ─────────────────────────────────────────────────────
struct Link { std::string label, url; };

struct View {
    WorldMap M;
    Feeds F;
    std::array<bool, 7> on{{true, true, true, true, true, false, true}};   // flights mil sats quakes events ships night
    double clat = 25, clon = 10, zoom = 1;
    int cols = 120, rows = 34, mapw = 120, maph = 30, panel = 0;
    bool has_sel = false, follow = false;
    Obj sel;
    std::vector<std::string> sel_lines;
    std::vector<Link> sel_links;
    std::map<int, std::string> link_rows;   // screen row → url, for clicks on the panel
    std::vector<std::pair<int, Obj>> placed;   // cell index → object drawn there
    std::string message;
    double message_until = 0;
    // pictures: the map stays pixels, the markers become real icons (sixel terminals)
    bool use_sixel = false, moving = false, drew_fast = false;
    int cw = 10, chh = 20, last_mapw = -1;

    double dpp() const { return 360.0 / (mapw * zoom); }
    void sync_feed_view() {
        F.vlat = clat;
        F.vlon = clon;
        F.vspan = dpp() * mapw;
    }
    void layout() {
        term_size(cols, rows);
        cols = std::max(60, cols);
        rows = std::max(16, rows);
        panel = has_sel ? std::min(44, std::max(34, cols / 3)) : 0;
        mapw = cols - panel;
        maph = rows - 2;
        sync_feed_view();
    }
    bool cell_to_ll(int cx, int cy, double& lat, double& lon) const {
        if (cx < 0 || cx >= mapw || cy < 1 || cy > maph) return false;
        double d = dpp();
        lon = wrap180(clon + (cx + 0.5 - mapw / 2.0) * d);
        lat = clat - ((cy - 1) * 2 + 1 - maph) * d;
        return lat <= 90 && lat >= -90;
    }
    bool ll_to_cell(double lat, double lon, int& cx, int& cy) const {
        double d = dpp();
        double px = wrap180(lon - clon) / d + mapw / 2.0, py = (clat - lat) / d + maph;
        cx = (int)std::floor(px);
        cy = (int)std::floor(py / 2) + 1;
        return cx >= 0 && cx < mapw && cy >= 1 && cy <= maph;
    }
    void say(const std::string& m) {
        message = m;
        message_until = now_unix() + 4;
    }

    std::vector<Obj> snapshot_objects() {
        std::vector<Obj> v;
        double t = now_unix();
        std::lock_guard<std::mutex> g(F.mx);
        if (on[4]) v.insert(v.end(), F.events.begin(), F.events.end());
        if (on[3]) v.insert(v.end(), F.quakes.begin(), F.quakes.end());
        if (on[5]) v.insert(v.end(), F.ships.begin(), F.ships.end());
        if (on[0]) v.insert(v.end(), F.flights.begin(), F.flights.end());
        if (on[1]) v.insert(v.end(), F.mil.begin(), F.mil.end());
        if (on[2] && F.sat_level > 0)
            for (auto& s : F.sats) {
                Obj o;
                o.kind = SAT;
                double alt, vel;
                s.at(t, o.lat, o.lon, alt, vel);
                o.id = s.id;
                o.label = s.name;
                o.info = {{"alt_km", alt}, {"speed_kms", vel}, {"inc", s.inc * R2D}, {"period_min", 2 * PI / s.n / 60}};
                v.push_back(std::move(o));
            }
        return v;
    }

    void style(const Obj& o, std::string& ch, RGB& col, bool zoomed) const {
        switch (o.kind) {
            case FLIGHT: ch = zoomed ? arrow(o.heading) : "\xc2\xb7"; col = {255, 214, 92}; break;
            case MIL: ch = arrow(o.heading); col = {255, 84, 84}; break;
            case SAT:
                ch = str::starts(o.label, "ISS") ? "\xe2\x97\x89" : zoomed ? "\xe2\x9c\xa6" : "\xe2\x88\x99";   // ◉ ✦ ∙
                col = str::starts(o.label, "ISS") ? RGB{255, 255, 255} : RGB{120, 220, 255};
                break;
            case QUAKE:
                ch = o.size >= 5 ? "\xe2\x97\x89" : "\xe2\x97\x8f";   // ◉ ●
                col = o.size >= 6 ? RGB{255, 40, 80} : o.size >= 4.5 ? RGB{255, 120, 40} : RGB{255, 190, 90};
                break;
            case EVENT: {
                std::string c = str::lower(o.sub);
                ch = str::contains(c, "storm") ? "@" : str::contains(c, "ice") ? "*" : "\xe2\x96\xb2";   // ▲
                col = str::contains(c, "wildfire") ? RGB{255, 110, 30} : str::contains(c, "volcano") ? RGB{255, 50, 50} : RGB{180, 160, 255};
                break;
            }
            case SHIP: ch = "\xe2\x97\x86"; col = {80, 230, 200}; break;   // ◆
            default: ch = "+"; col = {255, 255, 255};
        }
    }

    // the picture for a marker: shape, colour, size in cells
    void icon_style(const Obj& o, Shape& sh, RGB& col, double& k, bool zoomed) const {
        std::string ch;
        style(o, ch, col, zoomed);
        switch (o.kind) {
            case FLIGHT: sh = S_PLANE; k = zoomed ? 2.1 : 1.0; break;
            case MIL: sh = S_PLANE; k = zoomed ? 2.3 : 1.3; break;
            case SAT: sh = S_SAT; k = str::starts(o.label, "ISS") ? 2.6 : zoomed ? 1.9 : 1.4; break;
            case QUAKE: sh = S_RING; k = std::max(0.9, std::min(3.6, 0.9 + (o.size - 2.5) * 0.55)); break;
            case EVENT: {
                std::string c = str::lower(o.sub);
                sh = str::contains(c, "wildfire") ? S_FLAME : str::contains(c, "volcano") ? S_VOLCANO : str::contains(c, "storm") ? S_STORM
                   : str::contains(c, "ice") ? S_ICE : S_EVENT;
                if (sh == S_ICE) col = {200, 220, 255};
                k = 1.6;
                break;
            }
            case SHIP: sh = S_SHIP; k = zoomed ? 1.5 : 1.0; break;
            default: sh = S_PIN; k = 2.0;
        }
    }

    void draw() {
        layout();
        clamp();
        double d = dpp(), t = now_unix();
        Sun sun = sun_now(t);
        std::vector<Cell> cells((size_t)mapw * maph);
        double grid = d * mapw > 180 ? 30 : d * mapw > 60 ? 10 : d * mapw > 15 ? 5 : d * mapw > 4 ? 1 : 0.25;
        for (int y = 0; y < maph; y++)
            for (int x = 0; x < mapw; x++) {
                RGB px[2];
                for (int k = 0; k < 2; k++) {
                    double lat = clat - (y * 2 + k + 0.5 - maph) * d, lon = wrap180(clon + (x + 0.5 - mapw / 2.0) * d);
                    if (lat > 90 || lat < -90) { px[k] = {0, 0, 0}; continue; }
                    RGB c = ground(M, lat, lon, d);
                    // graticule
                    double fl = std::fabs(std::remainder(lat, grid)), fo = std::fabs(std::remainder(lon, grid));
                    if (fl < d / 2 || fo < d / 2) c = mix(c, {90, 130, 160}, 0.18);
                    if (on[6]) c = scale(c, 0.32 + 0.68 * daylight(sun, lat, lon));
                    px[k] = c;
                }
                Cell& ce = cells[(size_t)y * mapw + x];
                ce.fg = px[0];
                ce.bg = px[1];
            }
        // with pictures the map is painted from these cells, before any marker changes them
        Canvas cv;
        if (use_sixel) {
            cv.w = mapw * cw;
            cv.h = maph * chh;
            cv.px.resize((size_t)cv.w * cv.h * 3);
            int top = chh / 2;
            for (int y = 0; y < maph; y++)
                for (int py = 0; py < chh; py++) {
                    unsigned char* row = &cv.px[((size_t)(y * chh + py) * cv.w) * 3];
                    for (int x = 0; x < mapw; x++) {
                        const Cell& ce = cells[(size_t)y * mapw + x];
                        RGB c = py < top ? ce.fg : ce.bg;
                        for (int k = 0; k < cw; k++, row += 3) { row[0] = (unsigned char)c.r; row[1] = (unsigned char)c.g; row[2] = (unsigned char)c.b; }
                    }
                }
        }
        auto to_px = [&](double lat, double lon, int& x, int& y) {
            x = (int)std::lround((wrap180(lon - clon) / d + mapw / 2.0) * cw);
            y = (int)std::lround(((clat - lat) / d + maph) * chh / 2.0);
            return x >= -40 && y >= -40 && x < cv.w + 40 && y < cv.h + 40;
        };
        // trails and ground tracks under the markers
        auto put = [&](double lat, double lon, const std::string& ch, RGB col) {
            if (use_sixel) {
                int x, y;
                if (to_px(lat, lon, x, y)) cv.dot(x, y, std::max(1, cw / 6), col);
                return;
            }
            int cx, cy;
            if (!ll_to_cell(lat, lon, cx, cy)) return;
            Cell& ce = cells[(size_t)(cy - 1) * mapw + cx];
            ce.bg = mix(ce.fg, ce.bg, 0.5);
            ce.ch = ch;
            ce.fg = col;
        };
        if (has_sel && sel.kind == SAT) {
            std::lock_guard<std::mutex> g(F.mx);
            for (auto& s : F.sats)
                if (s.id == sel.id)
                    for (int m = -45; m <= 90; m += 1) {
                        double la, lo, al, ve;
                        s.at(t + m * 60.0, la, lo, al, ve);
                        put(la, lo, "\xc2\xb7", m < 0 ? RGB{60, 110, 140} : RGB{120, 220, 255});
                    }
        }
        if (has_sel && (sel.kind == FLIGHT || sel.kind == MIL)) {
            std::lock_guard<std::mutex> g(F.mx);
            auto it = F.trails.find(sel.id);
            if (it != F.trails.end())
                for (auto& p : it->second) put(p.first, p.second, "\xc2\xb7", {200, 170, 80});
        }
        // markers: later kinds are drawn on top
        placed.clear();
        auto objs = snapshot_objects();
        bool zoomed = d * mapw < 120;
        std::vector<int> owner((size_t)mapw * maph, -1);
        for (size_t i = 0; i < objs.size(); i++) {
            int cx, cy;
            if (!ll_to_cell(objs[i].lat, objs[i].lon, cx, cy)) continue;
            int idx = (cy - 1) * mapw + cx;
            std::string ch;
            RGB col;
            style(objs[i], ch, col, zoomed);
            Cell& ce = cells[(size_t)idx];
            if (owner[idx] < 0) ce.bg = mix(ce.fg, ce.bg, 0.5);
            ce.ch = ch;
            ce.fg = col;
            owner[idx] = (int)i;
        }
        for (size_t idx = 0; idx < owner.size(); idx++)
            if (owner[idx] >= 0) placed.push_back({(int)idx, objs[(size_t)owner[idx]]});
        if (use_sixel)
            for (auto& ob : objs) {
                int x, y;
                if (!to_px(ob.lat, ob.lon, x, y)) continue;
                Shape sh;
                RGB col;
                double k;
                icon_style(ob, sh, col, k, zoomed);
                cv.icon(sprite(sh, std::max(6, (int)std::lround(k * cw)), sh == S_PLANE || sh == S_SHIP ? ob.heading : -1), x, y, col);
            }
        if (has_sel) {   // keep the selection current and mark it
            for (auto& o : objs)
                if (o.kind == sel.kind && o.id == sel.id) { sel.lat = o.lat; sel.lon = o.lon; sel.heading = o.heading; if (sel.kind == SAT) sel.info = o.info; break; }
            if (follow) { clat = sel.lat; clon = sel.lon; }
            int cx, cy;
            if (ll_to_cell(sel.lat, sel.lon, cx, cy)) {
                Cell& ce = cells[(size_t)(cy - 1) * mapw + cx];
                std::string ch;
                RGB col;
                style(sel, ch, col, true);
                ce.ch = sel.kind == PLACE ? "\xe2\x8c\x96" : ch;   // ⌖
                ce.fg = {0, 0, 0};
                ce.bg = {255, 230, 120};
            }
            int x, y;
            if (use_sixel && to_px(sel.lat, sel.lon, x, y)) {
                if (sel.kind == PLACE) cv.icon(sprite(S_PIN, std::max(10, cw * 2), -1), x, y, {255, 230, 120});
                else {
                    Shape sh;
                    RGB col;
                    double k;
                    icon_style(sel, sh, col, k, true);
                    cv.icon(sprite(S_HALO, std::max(12, (int)std::lround(k * cw * 1.7) + 6), -1), x, y, {255, 230, 120}, {0, 0, 0});
                    cv.icon(sprite(sh, std::max(8, (int)std::lround(k * cw)), sh == S_PLANE || sh == S_SHIP ? sel.heading : -1), x, y, col);
                }
            }
        }

        // compose the frame
        std::string o;
        o.reserve((size_t)cols * rows * 30);
        if (use_sixel && last_mapw != mapw) o += "\x1b[2J";   // the old picture may reach under the panel
        last_mapw = mapw;
        o += "\x1b[H";
        // top bar
        size_t nf, nm, nq, ne, ns, nsat;
        std::string fstate;
        {
            std::lock_guard<std::mutex> g(F.mx);
            nf = F.flights.size(); nm = F.mil.size(); nq = F.quakes.size(); ne = F.events.size(); ns = F.ships.size(); nsat = F.sats.size();
            fstate = F.state["flights"];
        }
        time_t tt = (time_t)t;
        tm u{};
        gmtime_s(&u, &tt);
        char clock[16];
        strftime(clock, sizeof clock, "%H:%M:%S", &u);
        auto tag = [&](int i, const char* k, const std::string& n, RGB col) {
            return (on[i] ? c(std::string(k), col, true) : faint(k)) + (on[i] ? c(" " + n, TEXT) : faint(" " + n)) + "  ";
        };
        std::string top = " " + acc("\xe2\x97\x89 RECONX LIVE MAP", true) + dim("  " + std::string(clock) + " UTC  ") +
                          tag(0, "1\xe2\x86\x91", commas((long long)nf), {255, 214, 92}) + tag(1, "2\xe2\x86\x91", commas((long long)nm), {255, 84, 84}) +
                          tag(2, "3\xe2\x9c\xa6", commas((long long)nsat), {120, 220, 255}) + tag(3, "4\xe2\x97\x8f", commas((long long)nq), {255, 150, 60}) +
                          tag(4, "5\xe2\x96\xb2", commas((long long)ne), {255, 110, 30}) + tag(5, "6\xe2\x97\x86", commas((long long)ns), {80, 230, 200}) +
                          (on[6] ? c("7\xe2\x98\xbe", {170, 170, 220}, true) : faint("7\xe2\x98\xbe")) + dim("  " + fstate);
        {   // live items (latest quake, ISS, newest exploited CVE…) on the right, when there is room
            int room = cols - (int)vlen(top) - 4;
            std::string live = room >= 34 ? ticker::item(std::min(room, 90)) : "";
            if (!live.empty()) top += std::string((size_t)std::max(2, cols - (int)vlen(top) - (int)vlen(live) - 1), ' ') + live + "\x1b[48;2;4;10;20m";
        }
        o += "\x1b[48;2;4;10;20m" + pad(trunc_ansi_(top, cols), cols) + RESET + "\r\n";
        // map rows + panel
        std::vector<std::string> pl = panel_lines();
        link_rows.clear();
        RGB lf{-1, -1, -1}, lb{-1, -1, -1};
        for (int y = 0; y < maph; y++) {
            lf = lb = {-1, -1, -1};
            if (use_sixel) {   // the picture goes here afterwards
                if (panel) o += "\x1b[" + std::to_string(mapw) + "C";
            } else
            for (int x = 0; x < mapw; x++) {
                Cell& ce = cells[(size_t)y * mapw + x];
                if (ce.fg.r != lf.r || ce.fg.g != lf.g || ce.fg.b != lf.b) { o += fg(ce.fg); lf = ce.fg; }
                if (ce.bg.r != lb.r || ce.bg.g != lb.g || ce.bg.b != lb.b) {
                    char b[32];
                    snprintf(b, sizeof b, "\x1b[48;2;%d;%d;%dm", ce.bg.r, ce.bg.g, ce.bg.b);
                    o += b;
                    lb = ce.bg;
                }
                o += ce.ch;
            }
            o += RESET;
            if (panel) {
                std::string line = y < (int)pl.size() ? pl[(size_t)y] : "";
                o += "\x1b[48;2;10;16;28m" + c("\xe2\x94\x82", FAINT) + pad(trunc_ansi_(line, panel - 1), panel - 1) + RESET;
            }
            o += "\r\n";
        }
        // bottom bar
        std::string help = now_unix() < message_until ? " " + c(message, WARN)
                         : dim(" drag/arrows pan \xc2\xb7 wheel/+\xe2\x88\x92 zoom \xc2\xb7 click select \xc2\xb7 Tab next \xc2\xb7 1\xe2\x80\x93" "7 layers \xc2\xb7 s satellites \xc2\xb7 / search \xc2\xb7 f follow \xc2\xb7 g Earth \xc2\xb7 w 3D \xc2\xb7 q quit");
        std::string pos = dim(fmtd(clat, 2) + ", " + fmtd(clon, 2) + "  \xc3\x97" + fmtd(zoom, zoom < 10 ? 1 : 0) + " ");
        int room = cols - (int)vlen(pos);
        o += "\x1b[48;2;4;10;20m" + pad(trunc_ansi_(help, (size_t)std::max(10, room)), (size_t)std::max(10, room)) + pos + RESET;
        if (use_sixel) {
            static const std::vector<std::array<int, 3>> keep = {
                {255, 214, 92}, {255, 84, 84}, {120, 220, 255}, {255, 255, 255}, {80, 230, 200}, {255, 40, 80}, {255, 120, 40},
                {255, 190, 90}, {255, 110, 30}, {255, 50, 50}, {180, 160, 255}, {200, 220, 255}, {255, 230, 120}, {8, 12, 18},
                {0, 0, 0}, {200, 170, 80}, {60, 110, 140}};
            o += "\x1b[2;1H";
            o += sixel_rgb(std::move(cv.px), cv.w, cv.h, moving ? 64 : 160, moving ? 2 : 1, keep);
            drew_fast = moving;
        }
        fwrite(o.data(), 1, o.size(), stdout);
        fflush(stdout);
    }

    static std::string trunc_ansi_(const std::string& s, size_t w) {
        if (vlen(s) <= w) return s;
        // cut visible characters, keep escape sequences
        std::string out;
        size_t vis = 0;
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '\x1b') {
                size_t j = i + 1;
                if (j < s.size() && s[j] == '[') {
                    j++;
                    while (j < s.size() && !isalpha((unsigned char)s[j])) j++;
                    j++;
                } else if (j < s.size() && s[j] == ']') {
                    while (j < s.size() && !(s[j] == '\x1b' && j + 1 < s.size() && s[j + 1] == '\\') && s[j] != '\x07') j++;
                    if (j < s.size()) j += s[j] == '\x07' ? 1 : 2;
                }
                j = std::min(j, s.size());
                out.append(s, i, j - i);
                i = j;
                continue;
            }
            size_t n = 1;
            unsigned char ch = (unsigned char)s[i];
            if (ch >= 0xF0) n = 4; else if (ch >= 0xE0) n = 3; else if (ch >= 0xC0) n = 2;
            if (vis + 1 > w) break;
            out.append(s, i, n);
            vis++;
            i += n;
        }
        return out + RESET;
    }

    std::vector<std::string> panel_lines() {
        std::vector<std::string> v;
        if (!has_sel) return v;
        v.push_back(" " + acc(KIND_NAME[sel.kind], true));
        v.push_back(" " + wht(sel.label, true));
        v.push_back("");
        for (auto& l : sel_lines) v.push_back(l);
        if (sel.kind == SAT && sel.info.is_object()) {   // live values
            v.push_back(" " + dim(pad("Position", 13)) + c(fmtd(sel.lat, 2) + ", " + fmtd(sel.lon, 2), TEXT));
            v.push_back(" " + dim(pad("Altitude", 13)) + c(fmtd(sel.info.value("alt_km", 0.0), 0) + " km", TEXT));
            v.push_back(" " + dim(pad("Speed", 13)) + c(fmtd(sel.info.value("speed_kms", 0.0), 2) + " km/s", TEXT));
        }
        v.push_back("");
        v.push_back(" " + dim("Links") + faint("  click, or press o for the first"));
        for (size_t i = 0; i < sel_links.size(); i++) {
            link_rows[(int)v.size() + 1] = sel_links[i].url;   // +1: the top bar
            v.push_back(" " + acc("[" + std::to_string(i + 1) + "]") + " " + href(sel_links[i].url, c(sel_links[i].label, {140, 200, 255})));
        }
        v.push_back("");
        v.push_back(" " + faint(follow ? "f stop following \xc2\xb7 c centre \xc2\xb7 Esc close" : "f follow \xc2\xb7 c centre \xc2\xb7 Esc close"));
        return v;
    }

    void kv(const std::string& k, const std::string& val) {
        if (str::trim(val).empty() || val == "null") return;
        sel_lines.push_back(" " + dim(pad(k, 13)) + c(val, TEXT));
    }

    void select(const Obj& o) {
        sel = o;
        has_sel = true;
        sel_lines.clear();
        sel_links.clear();
        const json& in = o.info;
        auto js = [&](const char* k) -> std::string {
            if (!in.is_object() || !in.contains(k) || in[k].is_null()) return "";
            if (in[k].is_string()) return in[k].get<std::string>();
            if (in[k].is_number_integer()) return std::to_string(in[k].get<long long>());
            if (in[k].is_number()) return fmtd(in[k].get<double>(), 1);
            if (in[k].is_boolean()) return in[k].get<bool>() ? "yes" : "no";
            return "";
        };
        std::string ll = fmtd(o.lat, 5) + "," + fmtd(o.lon, 5);
        std::string earth = "https://earth.google.com/web/search/" + ll;
        switch (o.kind) {
            case FLIGHT:
            case MIL: {
                kv("ICAO hex", o.id);
                kv("Type", js("t"));
                kv("Registration", js("r"));
                kv("Country", js("origin_country"));
                std::string alt = in.contains("alt_baro") && in["alt_baro"].is_number() ? commas(in["alt_baro"].get<long long>()) + " ft"
                                : in.contains("alt_m") && in["alt_m"].is_number() ? commas((long long)(in["alt_m"].get<double>() * 3.28084)) + " ft" : "";
                kv("Altitude", alt);
                std::string spd = in.contains("gs") && in["gs"].is_number() ? fmtd(in["gs"].get<double>(), 0) + " kt"
                                : in.contains("speed_ms") && in["speed_ms"].is_number() ? fmtd(in["speed_ms"].get<double>() * 1.94384, 0) + " kt" : "";
                kv("Speed", spd);
                if (o.heading >= 0) kv("Heading", fmtd(o.heading, 0) + "\xc2\xb0");
                kv("Squawk", js("squawk"));
                kv("Position", fmtd(o.lat, 3) + ", " + fmtd(o.lon, 3));
                // details from adsbdb: owner, type, route
                if (!o.id.empty()) {
                    json a = http::get_json("https://api.adsbdb.com/v0/aircraft/" + o.id, 5);
                    if (a.is_object() && a.contains("response") && a["response"].is_object() && a["response"].contains("aircraft")) {
                        auto& ac = a["response"]["aircraft"];
                        kv("Aircraft", ac.value("manufacturer", "") + " " + ac.value("type", ""));
                        kv("Registration", ac.value("registration", ""));
                        kv("Owner", ac.value("registered_owner", ""));
                        std::string ph = ac.contains("url_photo") && ac["url_photo"].is_string() ? ac["url_photo"].get<std::string>() : "";
                        if (!ph.empty()) sel_links.push_back({"Aircraft photo", ph});
                    }
                    std::string cs = str::trim(o.label);
                    if (!cs.empty() && cs != o.id) {
                        json r = http::get_json("https://api.adsbdb.com/v0/callsign/" + cs, 5);
                        if (r.is_object() && r.contains("response") && r["response"].is_object() && r["response"].contains("flightroute")) {
                            auto& fr = r["response"]["flightroute"];
                            auto ap = [&](const char* k) {
                                return fr.contains(k) && fr[k].is_object() ? fr[k].value("municipality", "") + " (" + fr[k].value("iata_code", "") + ")" : std::string();
                            };
                            kv("Airline", fr.contains("airline") && fr["airline"].is_object() ? fr["airline"].value("name", "") : "");
                            kv("From", ap("origin"));
                            kv("To", ap("destination"));
                        }
                    }
                }
                sel_links.insert(sel_links.begin(), {"ADS-B Exchange", "https://globe.adsbexchange.com/?icao=" + o.id});
                if (!str::trim(o.label).empty() && o.label != o.id) sel_links.push_back({"Flightradar24", "https://www.flightradar24.com/" + str::trim(o.label)});
                break;
            }
            case SAT:
                kv("NORAD id", o.id);
                kv("Inclination", fmtd(in.value("inc", 0.0), 1) + "\xc2\xb0");
                kv("Period", fmtd(in.value("period_min", 0.0), 1) + " min");
                sel_lines.push_back(" " + faint("Track: 45 min back, 90 min ahead"));
                sel_links.push_back({"N2YO live tracker", "https://www.n2yo.com/satellite/?s=" + o.id});
                sel_links.push_back({"CelesTrak catalog", "https://celestrak.org/satcat/table-satcat.php?CATNR=" + o.id});
                break;
            case QUAKE: {
                kv("Magnitude", fmtd(o.size, 1) + " " + js("magType"));
                kv("Depth", js("depth_km") + " km");
                if (in.contains("time") && in["time"].is_number()) {
                    time_t tt = (time_t)(in["time"].get<double>() / 1000);
                    tm u{};
                    gmtime_s(&u, &tt);
                    char b[40];
                    strftime(b, sizeof b, "%Y-%m-%d %H:%M UTC", &u);
                    kv("Time", b);
                }
                kv("Felt reports", js("felt"));
                kv("Tsunami flag", in.value("tsunami", 0) ? "yes" : "");
                kv("Alert", js("alert"));
                if (!js("url").empty()) sel_links.push_back({"USGS event page", js("url")});
                break;
            }
            case EVENT:
                kv("Category", o.sub);
                kv("Last update", js("last_date").substr(0, 16));
                if (in.contains("sources") && in["sources"].is_array())
                    for (auto& s : in["sources"])
                        if (s.is_object() && s.contains("url") && s["url"].is_string()) sel_links.push_back({"Source: " + s.value("id", "link"), s["url"].get<std::string>()});
                sel_links.push_back({"NASA EONET", "https://eonet.gsfc.nasa.gov/api/v3/events/" + o.id});
                break;
            case SHIP: {
                kv("MMSI", o.id);
                kv("Speed", js("sog") + " kn");
                kv("Course", js("cog") + "\xc2\xb0");
                kv("Heading", js("heading") + "\xc2\xb0");
                json m = http::get_json("https://meri.digitraffic.fi/api/ais/v1/vessels/" + o.id, 5, {{"Digitraffic-User", "ReconX/livemap"}});
                if (m.is_object()) {
                    std::string nm = m.value("name", "");
                    if (!nm.empty()) { sel.label = nm; }
                    kv("Call sign", m.value("callSign", ""));
                    kv("IMO", m.contains("imo") && m["imo"].is_number() && m["imo"].get<long long>() > 0 ? std::to_string(m["imo"].get<long long>()) : "");
                    kv("Destination", m.value("destination", ""));
                    kv("Draught", m.contains("draught") && m["draught"].is_number() ? fmtd(m["draught"].get<double>() / 10, 1) + " m" : "");
                }
                sel_links.push_back({"MarineTraffic", "https://www.marinetraffic.com/en/ais/details/ships/mmsi:" + o.id});
                sel_links.push_back({"VesselFinder", "https://www.vesselfinder.com/vessels/details/" + o.id});
                break;
            }
            case PLACE: {
                json g = http::get_json("https://api.bigdatacloud.net/data/reverse-geocode-client?latitude=" + fmtd(o.lat, 5) + "&longitude=" + fmtd(o.lon, 5) + "&localityLanguage=en", 6);
                if (g.is_object()) {
                    std::string place = g.value("locality", "");
                    if (place.empty()) place = g.value("city", "");
                    sel.label = place.empty() ? (g.value("countryName", "").empty() ? "Open water" : g.value("countryName", "")) : place;
                    kv("Area", g.value("principalSubdivision", ""));
                    kv("Country", g.value("countryName", ""));
                }
                kv("Coordinates", fmtd(o.lat, 5) + ", " + fmtd(o.lon, 5));
                Sun s = sun_now(now_unix());
                kv("Daylight", daylight(s, o.lat, o.lon) > 0.5 ? "day" : daylight(s, o.lat, o.lon) > 0 ? "twilight" : "night");
                sel_links.push_back({"Google Maps", "https://www.google.com/maps/search/?api=1&query=" + ll});
                sel_links.push_back({"Street View", "https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=" + ll});
                break;
            }
        }
        sel_links.push_back({"Google Earth", earth});
    }

    // the object drawn at (or right next to) a cell
    bool pick(int cx, int cy, Obj& out) const {
        int best = 99;
        for (auto& p : placed) {
            int x = p.first % mapw, y = p.first / mapw + 1;
            int dd = std::abs(x - cx) + std::abs(y - cy);
            if (dd < best && dd <= 1) { best = dd; out = p.second; }
        }
        return best < 99;
    }

    void zoom_at(double f, int cx, int cy) {
        double lat, lon;
        bool at = cell_to_ll(cx, cy, lat, lon);
        double nz = std::max(1.0, std::min(4096.0, zoom * f));
        if (at) {   // keep the point under the cursor fixed
            double d0 = dpp(), d1 = 360.0 / (mapw * nz);
            clon = wrap180(lon - (lon - clon) * d1 / d0);
            clat = lat - (lat - clat) * d1 / d0;
        }
        zoom = nz;
        clamp();
    }
    void clamp() {
        double half = maph * dpp();   // keep the poles at the edge when the whole height fits
        if (half >= 90) clat = 0;
        else clat = std::max(-90.0 + half, std::min(90.0 - half, clat));
        clon = wrap180(clon);
        sync_feed_view();
    }

    void search(HANDLE hin, DWORD mode) {
        SetConsoleMode(hin, mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
        printf("\x1b[%d;1H\x1b[2K\x1b[?25h", rows);
        fputs((" " + acc("Fly to", true) + dim(" (place, address or lat, lon — Enter cancels): ")).c_str(), stdout);
        fflush(stdout);
        std::string q = str::trim(read_line());
        printf("\x1b[?25l");
        SetConsoleMode(hin, mode);
        if (q.empty()) return;
        fly_to(q);
    }
    bool fly_to(const std::string& q) {
        double la, lo;
        if (sscanf(q.c_str(), "%lf , %lf", &la, &lo) == 2 && std::fabs(la) <= 90 && std::fabs(lo) <= 180) {
            clat = la; clon = lo; zoom = std::max(zoom, 60.0); clamp();
            Obj p; p.kind = PLACE; p.lat = la; p.lon = lo; p.label = q; select(p);
            return true;
        }
        json j = http::get_json("https://photon.komoot.io/api/?limit=1&q=" + http::q(q), 8);
        if (j.is_object() && j.contains("features") && j["features"].is_array() && !j["features"].empty()) {
            auto& c = j["features"][0]["geometry"]["coordinates"];
            auto& p = j["features"][0]["properties"];
            clon = c[0].get<double>();
            clat = c[1].get<double>();
            std::string type = p.value("type", "");
            zoom = type == "country" ? 8 : type == "state" ? 20 : type == "city" ? 80 : 240;
            clamp();
            Obj o; o.kind = PLACE; o.lat = clat; o.lon = clon; o.label = p.value("name", q); select(o);
            return true;
        }
        say("Could not find \"" + q + "\"");
        return false;
    }

    void next_object() {
        if (placed.empty()) return;
        size_t i = 0;
        if (has_sel)
            for (size_t k = 0; k < placed.size(); k++)
                if (placed[k].second.id == sel.id && placed[k].second.kind == sel.kind) { i = (k + 1) % placed.size(); break; }
        select(placed[i].second);
    }
};

}  // namespace

// launches the real God's Eye View (tools.cpp)
bool godseye_start(std::string& err);

ResultPtr livemap(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    auto res = std::make_shared<Result>("livemap", target.empty() ? "world" : target);
    ticker::start();   // the live items in the top bar, fetched in the background
    static View* live = nullptr;   // one at a time
    View V;
    if (!V.M.load()) {
        res->note("The world map is missing from this build.", BAD);
        return res;
    }
    bool interactive = opt.interactive && console_input() && !ASKER && !QUIET && !live;
    if (!interactive) {   // a snapshot: what is live right now around the target
        banner("Live map", target.empty() ? "world" : target, "flights · military aircraft · satellites · earthquakes · natural events · ships");
        if (!target.empty()) V.fly_to(target);
        V.F.vlat = V.clat; V.F.vlon = V.clon; V.F.vspan = V.has_sel ? 4.0 : 360.0;
        {
            Spinner sp("collecting live feeds");
            std::vector<std::thread> th;   // the five feeds at once (each locks the shared feed state itself)
            th.emplace_back([&] { fetch_flights(V.F); });
            th.emplace_back([&] { fetch_mil(V.F); });
            th.emplace_back([&] { fetch_quakes(V.F); });
            th.emplace_back([&] { fetch_events(V.F); });
            th.emplace_back([&] { fetch_sats(V.F, 1); });
            for (auto& t : th) t.join();
        }
        res->section("Live now");
        res->kv("Flights", commas((long long)V.F.flights.size()) + (V.has_sel ? " within ~120 km" : " airborne worldwide") + "  (" + V.F.state["flights"] + ")", TEXT);
        res->kv("Military aircraft", commas((long long)V.F.mil.size()));
        res->kv("Satellites", commas((long long)V.F.sats.size()) + " tracked (stations + brightest)");
        res->kv("Earthquakes", commas((long long)V.F.quakes.size()) + " of M2.5+ in the last day");
        res->kv("Natural events", commas((long long)V.F.events.size()) + " open (fires, storms, volcanoes …)");
        std::vector<Obj> big;
        for (auto& q2 : V.F.quakes) if (q2.size >= 4.5) big.push_back(q2);
        std::sort(big.begin(), big.end(), [](const Obj& a, const Obj& b) { return a.size > b.size; });
        if (!big.empty()) {
            res->section("Strongest earthquakes today");
            for (size_t i = 0; i < big.size() && i < 6; i++)
                res->kv(fmtd(big[i].lat, 2) + ", " + fmtd(big[i].lon, 2), big[i].label, big[i].size >= 6 ? BAD : WARN,
                        big[i].info.value("url", ""), true);
        }
        if (console_input() == false && !ASKER) {   // a frame of the map, for logs and tests
            V.layout();
            V.draw();
            fputs("\n", stdout);
        }
        std::vector<std::string> a = {"--map"};
        if (!target.empty()) a.push_back(target);
        if (in_app() && OPEN_CONSOLE && OPEN_CONSOLE(a)) res->note("The interactive map opened in a window of its own: drag, zoom, click anything.", OK);
        else res->note("Run it from the console for the interactive map: drag, zoom, click anything.", DIM);
        res->pivots({{"God's Eye View (full 3D)", "https://github.com/bilawalsidhu/gods-eye-view"}, {"ADS-B Exchange", "https://globe.adsbexchange.com/"}});
        return res;
    }

    // ── interactive ──
    live = &V;
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old_mode = 0;
    GetConsoleMode(hin, &old_mode);
    DWORD mode = ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT;   // no quick-edit, raw keys
    SetConsoleMode(hin, mode);
    fputs("\x1b[?1049h\x1b[?25l\x1b[2J", stdout);
    std::thread feeder(feed_loop, &V.F, &V.on);
    if (!target.empty()) V.fly_to(target);
    V.say("Loading live feeds…  click anything on the map");
    bool drag = false;
    int dx0 = 0, dy0 = 0;
    double dlat0 = 0, dlon0 = 0, last_draw = 0, last_input = 0;
    bool need = true, quit = false;
    V.use_sixel = getenv("OMNISIGHT_NOSIXEL") == nullptr && sixel_cells(V.cw, V.chh);
    while (!quit) {
        double t = now_unix();
        V.moving = t - last_input < 0.15;
        if (V.drew_fast && !V.moving) need = true;   // the sharp frame once the map stops moving
        if (need || V.F.dirty || t - last_draw > 1.0) {
            V.F.dirty = false;
            V.draw();
            last_draw = now_unix();
            need = false;
        }
        if (WaitForSingleObject(hin, V.drew_fast ? 30 : 120) != WAIT_OBJECT_0) continue;
        last_input = now_unix();
        INPUT_RECORD recs[64];
        DWORD got = 0;
        if (!ReadConsoleInputW(hin, recs, 64, &got)) break;
        for (DWORD i = 0; i < got && !quit; i++) {
            auto& r = recs[i];
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) { fputs("\x1b[2J", stdout); need = true; }
            else if (r.EventType == MOUSE_EVENT) {
                auto& m = r.Event.MouseEvent;
                int mx = m.dwMousePosition.X, my = m.dwMousePosition.Y;
                if (m.dwEventFlags == MOUSE_WHEELED) {
                    { short wd = (short)HIWORD(m.dwButtonState); int notches = std::max(1, std::min(8, std::abs((int)wd) / 120)); V.zoom_at(std::pow(wd > 0 ? 1.4 : 1 / 1.4, notches), mx, my); }
                    need = true;
                } else if (m.dwEventFlags == MOUSE_MOVED && drag && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                    double d = V.dpp();
                    V.clon = wrap180(dlon0 - (mx - dx0) * d);
                    V.clat = dlat0 + (my - dy0) * 2 * d;
                    V.follow = false;
                    V.clamp();
                    need = true;
                } else if (m.dwEventFlags == 0 && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                    drag = mx < V.mapw;
                    dx0 = mx; dy0 = my; dlat0 = V.clat; dlon0 = V.clon;
                } else if (m.dwEventFlags == 0 && m.dwButtonState == 0 && drag) {   // release: a click if it did not move
                    drag = false;
                    if (std::abs(mx - dx0) + std::abs(my - dy0) <= 1) {
                        Obj o;
                        double la, lo;
                        if (V.pick(mx, my, o)) V.select(o);
                        else if (V.cell_to_ll(mx, my, la, lo)) { Obj p; p.kind = PLACE; p.lat = la; p.lon = lo; V.select(p); }
                        need = true;
                    }
                }
                if (m.dwEventFlags == 0 && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) && mx >= V.mapw) {
                    auto it = V.link_rows.find(my);
                    if (it != V.link_rows.end()) { fsx::open_url(it->second); V.say("Opened in your browser"); need = true; }
                }
            } else if (r.EventType == KEY_EVENT && r.Event.KeyEvent.bKeyDown) {
                auto& k = r.Event.KeyEvent;
                WORD vk = k.wVirtualKeyCode;
                wchar_t ch = k.uChar.UnicodeChar;
                double step = V.dpp() * V.mapw / 8;
                need = true;
                if (ch == L'q' || ch == L'Q' || (ch == 3)) quit = true;
                else if (vk == VK_ESCAPE) { if (V.has_sel) { V.has_sel = false; V.follow = false; } else quit = true; }
                else if (vk == VK_LEFT || ch == L'a') { V.clon -= step; V.follow = false; V.clamp(); }
                else if (vk == VK_RIGHT || ch == L'd') { V.clon += step; V.follow = false; V.clamp(); }
                else if (vk == VK_UP || ch == L'W') { V.clat += step / 2; V.follow = false; V.clamp(); }
                else if (vk == VK_DOWN || ch == L'S') { V.clat -= step / 2; V.follow = false; V.clamp(); }
                else if (ch == L'+' || ch == L'=' || vk == VK_PRIOR) V.zoom_at(1.6, V.mapw / 2, V.maph / 2 + 1);
                else if (ch == L'-' || ch == L'_' || vk == VK_NEXT) V.zoom_at(1 / 1.6, V.mapw / 2, V.maph / 2 + 1);
                else if (ch >= L'1' && ch <= L'7') { V.on[(size_t)(ch - L'1')] = !V.on[(size_t)(ch - L'1')]; V.F.dirty = true; }
                else if (ch == L's') {
                    V.F.sat_level = (V.F.sat_level + 1) % 4;
                    static const char* L[] = {"Satellites off", "Satellites: space stations + brightest", "Satellites: + GPS and Galileo", "Satellites: + Starlink (thousands)"};
                    V.say(L[V.F.sat_level]);
                    if (V.F.sat_level == 0) { std::lock_guard<std::mutex> g(V.F.mx); V.F.sats.clear(); }
                } else if (vk == VK_TAB || ch == L'n') V.next_object();
                else if (ch == L'f') { V.follow = V.has_sel && !V.follow; }
                else if (ch == L'c' && V.has_sel) { V.clat = V.sel.lat; V.clon = V.sel.lon; V.clamp(); }
                else if ((ch == L'o' || vk == VK_RETURN) && V.has_sel && !V.sel_links.empty()) { fsx::open_url(V.sel_links[0].url); V.say("Opened in your browser"); }
                else if (ch == L'g') {
                    double la = V.has_sel ? V.sel.lat : V.clat, lo = V.has_sel ? V.sel.lon : V.clon;
                    fsx::open_url("https://earth.google.com/web/search/" + fmtd(la, 5) + "," + fmtd(lo, 5));
                    V.say("Google Earth opened in your browser");
                } else if (ch == L'v') {   // the real aerial photo of that spot
                    double la = V.has_sel ? V.sel.lat : V.clat, lo = V.has_sel ? V.sel.lon : V.clon;
                    satview_run(la, lo, V.has_sel ? V.sel.label : fmtd(la, 4) + ", " + fmtd(lo, 4), 17, false);
                    SetConsoleMode(hin, mode);
                    fputs("\x1b[?25l\x1b[2J", stdout);
                } else if (ch == L'w') {
                    std::string err;
                    V.say(godseye_start(err) ? "God's Eye View (3D) is starting — it opens in your browser" : err);
                } else if (ch == L'/') V.search(hin, mode);
                else if (ch == L'h' || ch == L'?') V.say("1 flights 2 military 3 satellites 4 quakes 5 events 6 ships 7 night · s satellite set · v satellite photo · w full 3D God's Eye View");
                else if (ch == L'0') { V.clat = 25; V.clon = 10; V.zoom = 1; V.clamp(); }
                else need = false;
            }
        }
    }
    V.F.stop = true;
    feeder.join();
    fputs("\x1b[?25h\x1b[?1049l", stdout);
    fflush(stdout);
    SetConsoleMode(hin, old_mode);
    live = nullptr;
    res->section("Live map");
    res->kv("Last view", fmtd(V.clat, 3) + ", " + fmtd(V.clon, 3) + "  zoom \xc3\x97" + fmtd(V.zoom, 1), TEXT,
            "https://earth.google.com/web/search/" + fmtd(V.clat, 5) + "," + fmtd(V.clon, 5));
    if (V.has_sel) res->kv("Selected", std::string(KIND_NAME[V.sel.kind]) + " · " + V.sel.label, ACCENT, V.sel_links.empty() ? "" : V.sel_links[0].url, true);
    return res;
}


// ══ God's Eye View inside the app: the same feeds, as JSON for the page's own map ═══════
// GET /api/geo?layer=flights|mil|sats|quakes|events|ships|cams|webcams|geocode
namespace {
struct GeoCache { double at = 0; json data; };
std::mutex g_geomx;
std::map<std::string, GeoCache> g_geo;
Feeds& geo_feeds() { static Feeds F; return F; }

json obj_rows(const std::vector<Obj>& v) {
    json out = json::array();
    for (auto& o : v) {
        json r = {o.id, o.label, std::round(o.lat * 1e4) / 1e4, std::round(o.lon * 1e4) / 1e4, std::round(o.heading), o.sub};
        out.push_back(r);
    }
    return out;
}
// flights and military: [hex, callsign, lat, lon, track, type/country, alt_m, speed_kt, reg]
json plane_rows(const std::vector<Obj>& v) {
    json out = json::array();
    for (auto& o : v) {
        const json& in = o.info;
        double alt = -1, kt = -1;
        if (in.contains("alt_m") && in["alt_m"].is_number()) alt = in["alt_m"].get<double>();
        else if (in.contains("alt_baro") && in["alt_baro"].is_number()) alt = in["alt_baro"].get<double>() * 0.3048;
        if (in.contains("speed_ms") && in["speed_ms"].is_number()) kt = in["speed_ms"].get<double>() * 1.943844;
        else if (in.contains("gs") && in["gs"].is_number()) kt = in["gs"].get<double>();
        std::string reg = in.contains("r") && in["r"].is_string() ? in["r"].get<std::string>() : "";
        out.push_back({o.id, o.label, std::round(o.lat * 1e4) / 1e4, std::round(o.lon * 1e4) / 1e4, std::round(o.heading), o.sub,
                       std::round(alt), std::round(kt), reg});
    }
    return out;
}

// cameras: [source, id, name, lat, lon, image]
void add_cam(json& out, const char* src, const std::string& id, const std::string& name, double lat, double lon, const std::string& img) {
    if (img.empty() || (lat == 0 && lon == 0) || std::fabs(lat) > 90 || std::fabs(lon) > 180) return;
    out.push_back({src, id, name, std::round(lat * 1e5) / 1e5, std::round(lon * 1e5) / 1e5, img});
}
double numish(const json& v) {
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) return std::atof(v.get<std::string>().c_str());
    return 0;
}
json public_cams() {
    json out = json::array();
    auto nyc = std::async(std::launch::async, [] { return http::get_json("https://webcams.nyctmc.org/api/cameras", 30); });
    auto tfl = std::async(std::launch::async, [] { return http::get_json("https://api.tfl.gov.uk/Place/Type/JamCam", 30); });
    auto fi = std::async(std::launch::async, [] {
        http::Resp r = http::get("https://tie.digitraffic.fi/api/weathercam/v1/stations", 30, 10'000'000,
                                 {{"Digitraffic-User", "ReconX/godseye"}, {"Accept", "application/json"}});
        return r.ok() ? r.js() : json();
    });
    std::vector<std::future<json>> ca;
    for (int d = 1; d <= 12; d++)
        ca.push_back(std::async(std::launch::async, [d] {
            char u[128];
            snprintf(u, sizeof u, "https://cwwp2.dot.ca.gov/data/d%d/cctv/cctvStatusD%02d.json", d, d);
            http::Resp r = http::get(u, 30, 20'000'000);
            return r.ok() ? r.js() : json();
        }));
    json j = nyc.get();
    if (j.is_array())
        for (auto& c : j)
            if (c.value("isOnline", "") == "true")
                add_cam(out, "NYC DOT", c.value("id", ""), c.value("name", "") + (c.value("area", "").empty() ? "" : ", " + c.value("area", "")),
                        numish(c.value("latitude", json())), numish(c.value("longitude", json())), c.value("imageUrl", ""));
    j = tfl.get();
    if (j.is_array())
        for (auto& c : j) {
            std::string img, avail = "true";
            if (c.contains("additionalProperties") && c["additionalProperties"].is_array())
                for (auto& p : c["additionalProperties"]) {
                    if (p.value("key", "") == "imageUrl") img = p.value("value", "");
                    if (p.value("key", "") == "available") avail = p.value("value", "true");
                }
            if (avail == "true") add_cam(out, "TfL London", c.value("id", ""), c.value("commonName", ""), numish(c.value("lat", json())), numish(c.value("lon", json())), img);
        }
    j = fi.get();
    if (j.is_object() && j.contains("features") && j["features"].is_array())
        for (auto& f : j["features"]) {
            auto& g = f["geometry"]["coordinates"];
            auto& p = f["properties"];
            if (!g.is_array() || g.size() < 2 || !p.contains("presets") || !p["presets"].is_array() || p["presets"].empty()) continue;
            std::string pre = p["presets"][0].value("id", "");
            std::string nm = str::replace_all(p.value("name", ""), "_", " ");
            add_cam(out, "Fintraffic", p.value("id", ""), nm, numish(g[1]), numish(g[0]), pre.empty() ? "" : "https://weathercam.digitraffic.fi/" + pre + ".jpg");
        }
    for (auto& fut : ca) {
        json c = fut.get();
        if (!c.is_object() || !c.contains("data") || !c["data"].is_array()) continue;
        for (auto& e : c["data"]) {
            const json& v = e.contains("cctv") ? e["cctv"] : e;
            if (v.value("inService", "true") != "true") continue;
            const json& L = v.contains("location") ? v["location"] : json::object();
            std::string img;
            if (v.contains("imageData") && v["imageData"].contains("static")) img = v["imageData"]["static"].value("currentImageURL", "");
            add_cam(out, "Caltrans", L.value("district", "") + "-" + v.value("index", ""), L.value("locationName", "") + (L.value("nearbyPlace", "").empty() ? "" : ", " + L.value("nearbyPlace", "")),
                    numish(L.value("latitude", json())), numish(L.value("longitude", json())), img);
        }
    }
    return out;
}
// Windy's webcam directory: public webcams worldwide, needs a free key; 50 at a time near a point
json windy_near(double lat, double lon, double km) {
    json out = json::array();
    if (CONF.windy_key.empty()) return out;
    char u[256];
    snprintf(u, sizeof u, "https://api.windy.com/webcams/api/v3/webcams?limit=50&nearby=%.4f,%.4f,%d&include=images,location", lat, lon,
             (int)std::max(5.0, std::min(250.0, km)));
    http::Resp r = http::get(u, 20, 5'000'000, {{"x-windy-api-key", str::trim(CONF.windy_key)}});
    json j = r.ok() ? r.js() : json();
    if (j.is_object() && j.contains("webcams") && j["webcams"].is_array())
        for (auto& w : j["webcams"]) {
            const json& L = w.contains("location") ? w["location"] : json::object();
            std::string img;
            if (w.contains("images") && w["images"].contains("current")) img = w["images"]["current"].value("preview", "");
            add_cam(out, "Windy", std::to_string(w.value("webcamId", 0LL)), w.value("title", ""), numish(L.value("latitude", json())), numish(L.value("longitude", json())), img);
        }
    return out;
}
}  // namespace

json geo_api(const std::map<std::string, std::string>& q) {
    auto get = [&](const char* k) { auto it = q.find(k); return it == q.end() ? std::string() : it->second; };
    std::string layer = get("layer");
    double lat = std::atof(get("lat").c_str()), lon = std::atof(get("lon").c_str()), span = get("span").empty() ? 360 : std::atof(get("span").c_str());
    if (layer == "geocode") {
        std::string s = str::trim(get("q"));
        if (s.empty()) return json{{"found", false}};
        double la, lo;
        if (sscanf(s.c_str(), "%lf , %lf", &la, &lo) == 2 && std::fabs(la) <= 90 && std::fabs(lo) <= 180) return json{{"found", true}, {"lat", la}, {"lon", lo}, {"name", s}, {"zoom", 11}};
        // Photon first, then Open-Meteo's place search, then Nominatim: any one of them can be busy.
        // Photon and Open-Meteo are asked at the same time and their answers taken in that order, so the
        // place found is the same as asking one after the other, without adding up the waits.
        static std::mutex gmx;
        static std::map<std::string, json> gcache;
        std::string ck = str::lower(s);
        {
            std::lock_guard<std::mutex> g(gmx);
            auto it = gcache.find(ck);
            if (it != gcache.end()) return it->second;
        }
        auto bg = [](std::function<json()> f) {   // a detached request: an unused answer never holds up the reply
            auto pr = std::make_shared<std::promise<json>>();
            auto fu = pr->get_future();
            std::thread([pr, f] { json r; try { r = f(); } catch (...) {} pr->set_value(r); }).detach();
            return fu;
        };
        auto photon = bg([s] {
            for (int tries = 0; tries < 2; tries++) {
                json j = http::get_json("https://photon.komoot.io/api/?limit=1&q=" + http::q(s), tries ? 7 : 5);
                if (j.is_object() && j.contains("features") && j["features"].is_array()) {
                    if (j["features"].empty()) return json();   // answered: no such place
                    auto& c = j["features"][0]["geometry"]["coordinates"];
                    auto& p = j["features"][0]["properties"];
                    if (c.is_array() && c.size() >= 2 && p.is_object()) {
                        std::string type = p.value("type", "");
                        std::string name = p.value("name", s);
                        if (p.contains("country") && p["country"].is_string() && p["country"].get<std::string>() != name) name += ", " + p["country"].get<std::string>();
                        return json{{"found", true}, {"lat", c[1]}, {"lon", c[0]}, {"name", name}, {"zoom", type == "country" ? 5 : type == "state" ? 7 : type == "city" ? 11 : 14}};
                    }
                    return json();
                }
            }
            return json();
        });
        auto meteo = bg([s] {
            json m = http::get_json("https://geocoding-api.open-meteo.com/v1/search?count=1&language=en&name=" + http::q(s), 6);
            if (m.is_object() && m.contains("results") && m["results"].is_array() && !m["results"].empty()) {
                auto& r = m["results"][0];
                if (r.contains("latitude") && r.contains("longitude"))
                    return json{{"found", true}, {"lat", r["latitude"]}, {"lon", r["longitude"]},
                                {"name", r.value("name", s) + (r.contains("country") && r["country"].is_string() ? ", " + r["country"].get<std::string>() : std::string())}, {"zoom", 11}};
            }
            return json();
        });
        auto keep = [&](const json& r) { std::lock_guard<std::mutex> g(gmx); if (gcache.size() > 500) gcache.clear(); gcache[ck] = r; return r; };
        json r = photon.get();
        if (r.is_object()) return keep(r);
        r = meteo.get();
        if (r.is_object()) return keep(r);
        json n = http::get_json("https://nominatim.openstreetmap.org/search?format=jsonv2&limit=1&q=" + http::q(s), 8);
        if (n.is_array() && !n.empty() && n[0].contains("lat")) {
            double a = atof(n[0].value("lat", "0").c_str()), b = atof(n[0].value("lon", "0").c_str());
            return keep(json{{"found", true}, {"lat", a}, {"lon", b}, {"name", n[0].value("display_name", s)}, {"zoom", 12}});
        }
        return json{{"found", false}};
    }
    // how long each answer is reused, so the sources are asked politely
    bool local = layer == "flights" && span <= 9.0;
    std::string key = layer;
    if (local) { char b[64]; snprintf(b, sizeof b, "flights@%.1f,%.1f,%.0f", lat, lon, span); key = b; }
    if (layer == "webcams") { char b[64]; snprintf(b, sizeof b, "webcams@%.1f,%.1f,%.0f", lat, lon, span); key = b; }
    double ttl = layer == "flights" ? (local ? 8 : 75) : layer == "mil" ? 25 : layer == "sats" ? 7200 : layer == "quakes" ? 300 : layer == "events" ? 900
               : layer == "ships" ? 90 : layer == "cams" ? 1800 : layer == "webcams" ? 540 : 0;
    if (ttl == 0) return json{{"error", "unknown layer"}};
    double now = now_unix();
    {
        std::lock_guard<std::mutex> g(g_geomx);
        auto it = g_geo.find(key);
        if (it != g_geo.end() && now - it->second.at < ttl) return it->second.data;
    }
    Feeds& F = geo_feeds();
    json data;
    auto status = [&](const std::string& k) { std::lock_guard<std::mutex> g(F.mx); return F.state.count(k) ? F.state[k] : std::string(); };
    if (layer == "flights") {
        F.vlat = lat; F.vlon = lon; F.vspan = local ? span : 360;
        fetch_flights(F);
        if (!local && status("flights") != "OpenSky") {   // OpenSky busy or out of allowance: live aircraft around the centre instead
            std::string why = status("flights");
            F.vspan = 8.3;
            fetch_flights(F);
            std::lock_guard<std::mutex> g(F.mx);
            F.state["flights"] = why + " · adsb.lol near the centre";
        }
        std::lock_guard<std::mutex> g(F.mx);
        data = {{"rows", plane_rows(F.flights)}, {"source", F.state["flights"]}};
    } else if (layer == "mil") {
        fetch_mil(F);
        std::lock_guard<std::mutex> g(F.mx);
        data = {{"rows", plane_rows(F.mil)}, {"source", F.state["military"]}};
    } else if (layer == "quakes") {
        fetch_quakes(F);
        std::lock_guard<std::mutex> g(F.mx);
        json rows = json::array();
        for (auto& o : F.quakes)
            rows.push_back({o.id, o.label, o.lat, o.lon, o.size, o.info.value("depth_km", json(0)), o.info.value("time", json(0)), o.info.value("url", "")});
        data = {{"rows", rows}, {"source", F.state["quakes"]}};
    } else if (layer == "events") {
        fetch_events(F);
        std::lock_guard<std::mutex> g(F.mx);
        data = {{"rows", obj_rows(F.events)}, {"source", F.state["events"]}};
    } else if (layer == "ships") {
        fetch_ships(F);
        std::lock_guard<std::mutex> g(F.mx);
        json rows = json::array();
        for (auto& o : F.ships)
            rows.push_back({o.id, o.label, o.lat, o.lon, std::round(o.heading), o.info.contains("sog") ? o.info["sog"] : json(0)});
        data = {{"rows", rows}, {"source", F.state["ships"]}};
    } else if (layer == "sats") {
        // every active satellite CelesTrak tracks: the page moves them along their orbits itself
        json rows = json::array();
        std::set<std::string> seen;
        for (auto& o : celestrak_group("active")) {
            if (!o.is_object() || !o.contains("MEAN_MOTION")) continue;
            std::string id = std::to_string(o.value("NORAD_CAT_ID", 0LL));
            if (!seen.insert(id).second) continue;
            double ep = parse_iso(o.value("EPOCH", ""));
            if (ep <= 0) continue;
            rows.push_back({id, o.value("OBJECT_NAME", id), ep, o.value("MEAN_MOTION", 0.0), o.value("ECCENTRICITY", 0.0), o.value("INCLINATION", 0.0),
                            o.value("RA_OF_ASC_NODE", 0.0), o.value("ARG_OF_PERICENTER", 0.0), o.value("MEAN_ANOMALY", 0.0)});
        }
        data = {{"rows", rows}, {"source", rows.empty() ? "CelesTrak: no answer" : "CelesTrak"}};
    } else if (layer == "cams") {
        json rows = public_cams();
        data = {{"rows", rows}, {"source", "NYC DOT · Caltrans · TfL · Fintraffic"}, {"windy", !CONF.windy_key.empty()}};
    } else if (layer == "webcams") {
        json rows = windy_near(lat, lon, span * 111.0 / 2);
        data = {{"rows", rows}, {"source", CONF.windy_key.empty() ? "Windy: add a free key in API keys" : "Windy"}};
    }
    (void)status;
    data["at"] = now;
    // keep a good answer; a failed one is not cached, so the next ask tries again
    bool empty = !data.contains("rows") || data["rows"].empty();
    std::lock_guard<std::mutex> g(g_geomx);
    if (!empty || !g_geo.count(key)) g_geo[key] = {empty ? now - ttl + 15 : now, data};
    else return g_geo[key].data;   // stale beats nothing
    if (g_geo.size() > 400) g_geo.clear();
    return data;
}
}  // namespace mod
