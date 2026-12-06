// OMNISIGHT v3 — the live ticker on the home screen: real things happening right now, refreshed in
// the background (USGS earthquakes, military aircraft on adsb.lol, the ISS, CISA's newest known
// exploited vulnerability, Stockholm weather). Nothing here waits on the network: the home screen
// just shows whatever has arrived.
#include "ticker.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>

#include "http.hpp"

using namespace ui;

namespace ticker {
namespace {
std::mutex MX;
std::map<std::string, Seg> SEGS;   // by source, so each refresh replaces its own line
std::atomic<bool> STARTED{false};

void put(const std::string& key, const std::string& icon, RGB col, const std::string& label, const std::string& text) {
    std::lock_guard<std::mutex> g(MX);
    SEGS[key] = {icon, col, label, text};
}

std::string ago(long long ms_then) {
    long long now = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    long long m = std::max(0LL, (now - ms_then) / 60000);
    if (m < 1) return "just now";
    if (m < 60) return std::to_string(m) + " min ago";
    if (m < 48 * 60) return std::to_string(m / 60) + " h ago";
    return std::to_string(m / 1440) + " days ago";
}
std::string f1(double v) {
    char b[32];
    snprintf(b, sizeof b, "%.1f", v);
    return b;
}

void quakes() {
    json j = http::get_json("https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/2.5_day.geojson", 15);
    if (!j.is_object() || !j.contains("features") || !j["features"].is_array() || j["features"].empty()) return;
    const json* latest = nullptr;
    const json* big = nullptr;
    for (auto& f : j["features"]) {
        if (!f.contains("properties")) continue;
        auto& p = f["properties"];
        if (!p.contains("mag") || !p["mag"].is_number() || !p.contains("time") || !p["time"].is_number()) continue;
        if (!latest || p["time"].get<long long>() > (*latest)["properties"]["time"].get<long long>()) latest = &f;
        if (!big || p["mag"].get<double>() > (*big)["properties"]["mag"].get<double>()) big = &f;
    }
    auto line = [](const json& f) {
        auto& p = f["properties"];
        return "M" + f1(p["mag"].get<double>()) + " " + p.value("place", std::string("somewhere")) + " \xc2\xb7 " + ago(p["time"].get<long long>());
    };
    if (latest) put("quake", "\xe2\x97\x89", {255, 110, 110}, "Latest quake", line(*latest));
    if (big && big != latest) put("quake2", "\xe2\x97\x8e", {255, 150, 90}, "Strongest today", line(*big));
    put("quakes", "\xe2\x89\x88", {255, 170, 120}, "Earthquakes", std::to_string(j["features"].size()) + " above M2.5 in the last day");
}

void military() {
    json j = http::get_json("https://api.adsb.lol/v2/mil", 15);
    if (!j.is_object() || !j.contains("ac") || !j["ac"].is_array()) return;
    int n = 0;
    std::string ex;
    for (auto& a : j["ac"]) {
        if (!a.is_object() || !a.contains("lat")) continue;
        n++;
        if (ex.empty() && a.contains("flight") && a["flight"].is_string() && a.contains("t") && a["t"].is_string()) {
            std::string fl = str::trim(a["flight"].get<std::string>());
            if (!fl.empty()) ex = fl + " (" + a["t"].get<std::string>() + ")";
        }
    }
    if (n) put("mil", "\xe2\x9e\x9a", {170, 210, 255}, "Military aircraft", std::to_string(n) + " in the air right now" + (ex.empty() ? "" : ", e.g. " + ex));
}

void iss() {
    json j = http::get_json("https://api.wheretheiss.at/v1/satellites/25544", 10);
    if (!j.is_object() || !j.contains("latitude") || !j["latitude"].is_number()) return;
    double la = j["latitude"].get<double>(), lo = j["longitude"].get<double>();
    char q[160];
    snprintf(q, sizeof q, "https://api.bigdatacloud.net/data/reverse-geocode-client?latitude=%.4f&longitude=%.4f&localityLanguage=en", la, lo);
    json g = http::get_json(q, 8);
    std::string where;
    if (g.is_object()) {
        where = g.value("countryName", "");
        if (where.empty() && g.contains("localityInfo") && g["localityInfo"].contains("informative"))
            for (auto& i : g["localityInfo"]["informative"])
                if (str::icontains(i.value("name", ""), "ocean") || str::icontains(i.value("name", ""), "sea")) { where = i.value("name", ""); break; }
    }
    char ll[48];
    snprintf(ll, sizeof ll, "%.1f\xc2\xb0%c %.1f\xc2\xb0%c", std::fabs(la), la >= 0 ? 'N' : 'S', std::fabs(lo), lo >= 0 ? 'E' : 'W');
    int kmh = j.contains("velocity") && j["velocity"].is_number() ? (int)j["velocity"].get<double>() : 27600;
    put("iss", "\xe2\x9c\xa6", {255, 230, 140}, "ISS", "over " + (where.empty() ? std::string("open water") : where) + " (" + ll + ") at " + str::fmt_int(kmh) + " km/h");
}

void kev() {
    json j = http::get_json("https://www.cisa.gov/sites/default/files/feeds/known_exploited_vulnerabilities.json", 30);
    if (!j.is_object() || !j.contains("vulnerabilities") || !j["vulnerabilities"].is_array()) return;
    const json* best = nullptr;
    for (auto& v : j["vulnerabilities"])
        if (v.is_object() && (!best || v.value("dateAdded", "") > best->value("dateAdded", ""))) best = &v;
    if (!best) return;
    std::string what = str::trim(best->value("vendorProject", "") + " " + best->value("product", ""));
    put("kev", "\xe2\x96\xb2", {255, 200, 90}, "Newly exploited", best->value("cveID", "") + " " + what + " \xc2\xb7 added " + best->value("dateAdded", ""));
}

void weather() {
    json j = http::get_json("https://api.open-meteo.com/v1/forecast?latitude=59.33&longitude=18.07&current=temperature_2m,weather_code,wind_speed_10m&wind_speed_unit=ms", 10);
    if (!j.is_object() || !j.contains("current")) return;
    auto& c = j["current"];
    if (!c.contains("temperature_2m") || !c["temperature_2m"].is_number()) return;
    int code = c.value("weather_code", 0);
    const char* sky = code == 0 ? "clear" : code <= 2 ? "partly cloudy" : code == 3 ? "overcast" : code <= 48 ? "fog" : code <= 57 ? "drizzle"
                    : code <= 67 ? "rain" : code <= 77 ? "snow" : code <= 82 ? "showers" : code <= 86 ? "snow showers" : "thunderstorm";
    double t = c["temperature_2m"].get<double>();
    std::string ws = c.contains("wind_speed_10m") && c["wind_speed_10m"].is_number() ? ", wind " + f1(c["wind_speed_10m"].get<double>()) + " m/s" : "";
    put("wx", "\xe2\x98\xbc", {150, 200, 255}, "Stockholm", f1(t) + "\xc2\xb0" "C, " + sky + ws);
}
}  // namespace

void start() {
    if (STARTED.exchange(true)) return;
    std::thread([] {
        int round = 0;
        for (;;) {
            try { quakes(); } catch (...) {}
            try { military(); } catch (...) {}
            try { iss(); } catch (...) {}
            try { weather(); } catch (...) {}
            if (round % 12 == 0) try { kev(); } catch (...) {}   // the KEV list changes a few times a week
            round++;
            std::this_thread::sleep_for(std::chrono::minutes(5));
        }
    }).detach();
}

std::vector<Seg> segments() {
    std::lock_guard<std::mutex> g(MX);
    static const char* ORDER[] = {"quake", "mil", "iss", "kev", "quake2", "wx", "quakes"};
    std::vector<Seg> v;
    for (auto* k : ORDER) {
        auto it = SEGS.find(k);
        if (it != SEGS.end()) v.push_back(it->second);
    }
    return v;
}

std::string line(int w, const Seg& lead) {
    auto segs = segments();
    std::string head = " " + c(lead.icon, lead.col, true) + " " + dim(lead.label + " ") + c(lead.text, TEXT);
    if (segs.empty()) return head + dim("   \xc2\xb7  live feed connecting\xe2\x80\xa6");
    // one live item at a time, changing every 6 seconds, with a tiny progress dot row
    long long t = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    size_t i = (size_t)(t / 6000) % segs.size();
    const Seg& s = segs[i];
    std::string dots;
    for (size_t k = 0; k < segs.size(); k++) dots += k == i ? acc("\xe2\x97\x8f") : faint("\xc2\xb7");
    std::string live = c(s.icon, s.col, true) + " " + c(s.label + " ", s.col) + c(s.text, TEXT);
    int room = w - (int)vlen(head) - (int)vlen(dots) - 8;
    if (room < 20) return trunc(strip_ansi(head), (size_t)w);
    std::string lv = (int)vlen(live) > room ? c(s.icon, s.col, true) + " " + c(s.label + " ", s.col) + c(trunc(s.text, (size_t)std::max(5, room - (int)vlen(s.label) - 3)), TEXT) : live;
    std::string out = head + faint("   \xe2\x94\x82  ") + lv;
    int gap = w - (int)vlen(out) - (int)vlen(dots) - 1;
    return out + std::string((size_t)std::max(1, gap), ' ') + dots;
}

std::string item(int w) {
    auto segs = segments();
    if (segs.empty() || w < 24) return "";
    long long t = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    size_t i = (size_t)(t / 6000) % segs.size();
    const Seg& s = segs[i];
    std::string dots;
    for (size_t k = 0; k < segs.size(); k++) dots += k == i ? acc("\xe2\x97\x8f") : faint("\xc2\xb7");
    int room = w - (int)segs.size() - 2 - (int)vlen(s.label) - 3;
    if (room < 8) return "";
    return c(s.icon, s.col, true) + " " + c(s.label + " ", s.col) + c(trunc(s.text, (size_t)room), TEXT) + "  " + dots;
}

}  // namespace ticker
