// ReconX 5.1: MultiSearch (one query, every module that fits, and a written summary) and a VIN decoder.
// MultiSearch is the public-data version of the "multi-source search" and "digital footprint" pages
// that lookup panels offer: it only runs ReconX's own modules, which read public sources.
#include "common.hpp"
#include "modules.hpp"

#include <algorithm>
#include <future>
#include <map>
#include <regex>
#include <set>

using namespace ui;

namespace mod {
namespace {

using http::q;

std::string kind_of(const std::string& t) {
    static const std::regex VIN(R"(^[A-HJ-NPR-Z0-9]{17}$)", std::regex::icase);
    static const std::regex DOM(R"(^(?!-)[a-z0-9-]{1,63}(\.[a-z0-9-]{1,63})*\.[a-z]{2,24}$)", std::regex::icase);
    static const std::regex PHONE(R"(^\+?[0-9][0-9 ().-]{6,18}[0-9]$)");
    std::string s = str::trim(t);
    if (is_email(s)) return "email";
    if (is_ip(s)) return "ip";
    if (str::is_digits(s) && s.size() >= 17 && s.size() <= 20) return "discord";
    if (std::regex_match(s, VIN) && std::any_of(s.begin(), s.end(), ::isdigit) && std::any_of(s.begin(), s.end(), ::isalpha)) return "vin";
    if ((s[0] == '+' || (s.size() >= 9 && s[0] == '0')) && std::regex_match(s, PHONE)) return "phone";
    if (std::regex_match(s, DOM)) return "domain";
    return "username";
}

// which modules answer which kind of query, most useful first
std::vector<std::string> plan_for(const std::string& kind) {
    if (kind == "email") return {"email", "breaches"};
    if (kind == "ip") return {"ip", "asn", "tor"};
    if (kind == "discord") return {"discord"};
    if (kind == "vin") return {"vin"};
    if (kind == "phone") return {"phone"};
    if (kind == "domain") return {"domain", "breaches", "typo"};
    return {"username", "roblox", "minecraft", "tiktok", "activity"};
}

std::string first_value(const Result& r, const std::vector<std::string>& keys) {
    for (auto& k : keys)
        for (auto& f : r.findings)
            if (str::lower(f.key) == str::lower(k) && !f.value.empty()) return f.value;
    return "";
}

// One readable line per module: what it found, in plain words.
std::string summary_line(const std::string& key, const Result& r) {
    auto v = [&](std::initializer_list<const char*> ks) { std::vector<std::string> k(ks.begin(), ks.end()); return first_value(r, k); };
    int hits = r.hits;
    if (key == "username") {
        int verified = 0;
        for (auto& f : r.findings) if (f.section == "Profile probes" && f.hit) verified++;
        std::string name = v({"Most likely name"}), s = "The name is taken on " + std::to_string(verified) + " site" + (verified == 1 ? "" : "s");
        if (!name.empty()) s += "; the profiles most often show the name " + name.substr(0, name.find("  ·"));
        return s + ".";
    }
    if (key == "roblox") {
        if (r.data.is_object() && r.data.value("found", false))
            return "Roblox account " + v({"Username"}) + ", created " + v({"Created"}) + ", " + v({"Friends"}) + " friends" +
                   (r.data.contains("past") && r.data["past"].is_array() && !r.data["past"].empty() ? ", " + std::to_string(r.data["past"].size()) + " past usernames" : "") + ".";
        return "No Roblox account with this name.";
    }
    if (key == "minecraft") return r.data.is_object() && r.data.value("found", false) ? "A Minecraft account uses this name." : "No Minecraft account uses this name.";
    if (key == "tiktok") return r.data.is_object() && r.data.value("found", false) ? "TikTok account found: " + v({"Followers"}) + " followers." : "No public TikTok account with this name.";
    if (key == "activity") {
        for (auto& n : r.notes) if (str::contains(n.second, "No public activity")) return "No public posting activity on Reddit, GitHub or Bluesky.";
    }
    if (key == "activity") return hits ? "Public posting activity found on Reddit, GitHub or Bluesky." : "No public posting activity on Reddit, GitHub or Bluesky.";
    if (key == "email") {
        std::string prov = v({"Mail provider", "Provider type"}), gh = v({"GitHub account"});
        std::string s = "The address is " + (prov.empty() ? std::string("valid") : "hosted by " + prov);
        if (!gh.empty()) s += "; GitHub account " + gh.substr(0, gh.find("  ·")) + " commits with it";
        return s + ".";
    }
    if (key == "breaches") {
        std::set<std::string> names;
        for (auto& f : r.findings) if (f.hit && str::contains(str::lower(f.section), "breach")) names.insert(f.key);
        int n = (int)names.size();
        std::vector<std::string> top(names.begin(), names.end());
        if (top.size() > 4) top.resize(4);
        return n ? "It appears in " + std::to_string(n) + " known breach" + (n == 1 ? "" : "es") + " (" + str::join(top, ", ") + (n > 4 ? " …" : "") + "): see which kinds of data below."
                 : "It is not in any known public breach list.";
    }
    if (key == "ip") {
        std::string c = v({"Country"}), org = v({"Organisation", "ISP"}), ex = v({"Exposure"});
        return "The address is in " + (c.empty() ? std::string("an unknown country") : c) + (org.empty() ? "" : ", run by " + org) + (ex.empty() ? "" : "; exposure " + ex) + ".";
    }
    if (key == "domain") {
        std::string cr = v({"Created"}), tech = v({"Technologies"});
        return "The domain" + (cr.empty() ? std::string() : " was registered " + cr) + (tech.empty() || tech == "none detected" ? "" : ", runs " + tech) + ".";
    }
    if (key == "discord") return "Discord account " + v({"Username"}) + " created " + v({"Created"}) + ".";
    if (key == "phone") return "The number is from " + v({"Country / region"}) + ".";
    if (key == "vin") return v({"Vehicle"}).empty() ? "The VIN could not be decoded." : "The VIN belongs to a " + v({"Vehicle"}) + ".";
    return std::to_string(hits) + " findings.";
}

}   // namespace

ResultPtr multi(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("multi", t);
    std::string kind = kind_of(t);
    auto plan = plan_for(kind);
    std::vector<const Module*> mods;
    for (auto& k : plan) if (auto* m = get(k)) mods.push_back(m);
    std::vector<std::string> names;
    for (auto* m : mods) names.push_back(m->name);
    banner("MultiSearch", t, "looks like " + std::string(kind == "discord" ? "a Discord ID" : kind == "vin" ? "a VIN" : kind == "ip" ? "an IP address" : "a" + std::string(kind == "email" ? "n " : " ") + kind) +
                                 " → " + str::join(names, ", "));
    Opt sub = opt;
    sub.interactive = false;
    std::vector<std::future<ResultPtr>> fut;
    for (auto* m : mods)
        fut.push_back(std::async(std::launch::async, [m, &t, &sub]() -> ResultPtr {
            try { return m->fn(t, sub); }
            catch (const std::exception& e) { auto r = std::make_shared<Result>(m->key, t); r->data = {{"error", e.what()}}; return r; }
            catch (...) { auto r = std::make_shared<Result>(m->key, t); r->data = {{"error", "unknown error"}}; return r; }
        }));
    std::vector<std::pair<const Module*, ResultPtr>> parts;
    {
        Spinner sp("running " + std::to_string(mods.size()) + " modules at once: " + str::join(names, ", "));
        for (size_t i = 0; i < mods.size(); i++) parts.push_back({mods[i], fut[i].get()});
    }
    // the written report first, then every module's findings under its own name
    res->section("Report");
    res->kv("Searched as", kind == "discord" ? "Discord ID" : kind == "vin" ? "vehicle VIN" : kind == "ip" ? "IP address" : kind, ACCENT);
    int found_in = 0;
    json jp = json::array();
    std::vector<std::pair<std::string, std::string>> open_each;
    for (auto& [m, r] : parts) {
        if (!r || (r->data.is_object() && r->data.contains("error"))) { res->kv(m->name, "did not finish" + (r ? ": " + r->data["error"].get<std::string>() : std::string()), WARN); continue; }
        std::string line = summary_line(m->key, *r);
        bool any = r->hits > 0;
        found_in += any;
        res->kv(m->name, line, any ? OK : DIM, "", any);
        open_each.push_back({"Open " + m->name + " on its own", "omnisight://" + m->key + "/" + t});
        jp.push_back({{"key", m->key}, {"name", m->name}, {"hits", r->hits}, {"facts", (int)r->findings.size()}, {"line", line}});
    }
    res->note("Found something in " + std::to_string(found_in) + " of " + std::to_string(parts.size()) + " modules. The links at the bottom open each module on its own.", ACCENT);
    for (auto& [m, r] : parts) {
        if (!r) continue;
        for (auto f : r->findings) {
            if (f.section == "Pivot links") continue;
            f.section = m->name + " · " + f.section;
            res->findings.push_back(f);
            if (f.hit) res->hits++;
        }
        for (size_t i = 0; i < r->notes.size(); i++) {
            if (r->notes[i].second.find("\x1b[") != std::string::npos) continue;   // console picture rows
            res->notes.push_back({m->name + " · " + r->notes[i].first, r->notes[i].second});
            res->note_tones.push_back(i < r->note_tones.size() ? r->note_tones[i] : "");
        }
        for (auto& l : r->links) res->links.push_back(l);
        for (auto& pl : r->places) res->places.push_back(pl);
        if (res->avatar.empty() && !r->avatar.empty()) { res->avatar = r->avatar; res->avatar_from = r->avatar_from; }
    }
    res->pivots(open_each);
    res->data = {{"view", "multi"}, {"kind", kind}, {"parts", jp}, {"found_in", found_in}};
    return res;
}

// ── VIN: what the 17 characters say, decoded by the US vehicle safety agency (NHTSA vPIC, free, no key)
ResultPtr vin(const std::string& in, const Opt&) {
    std::string v = str::upper(str::trim(in));
    v.erase(std::remove_if(v.begin(), v.end(), [](char c) { return c == ' ' || c == '-'; }), v.end());
    auto res = std::make_shared<Result>("vin", v);
    banner("VIN decoder", v, "manufacturer, model, year, engine, plant, recalls");
    res->section("VIN");
    static const std::regex OK17(R"(^[A-HJ-NPR-Z0-9]{17}$)");
    if (!std::regex_match(v, OK17)) {
        res->kv("Valid", "no: a VIN is 17 letters and digits, never I, O or Q", BAD);
        return res;
    }
    // check digit (position 9), required in North America
    static const std::string MAP = "0123456789.ABCDEFGH..JKLMN.P.R..STUVWXYZ";
    auto val = [](char c) -> int {
        if (isdigit((unsigned char)c)) return c - '0';
        static const std::map<char, int> T = {{'A',1},{'B',2},{'C',3},{'D',4},{'E',5},{'F',6},{'G',7},{'H',8},{'J',1},{'K',2},{'L',3},{'M',4},{'N',5},{'P',7},{'R',9},
                                               {'S',2},{'T',3},{'U',4},{'V',5},{'W',6},{'X',7},{'Y',8},{'Z',9}};
        auto it = T.find(c); return it == T.end() ? 0 : it->second;
    };
    static const int W[17] = {8, 7, 6, 5, 4, 3, 2, 10, 0, 9, 8, 7, 6, 5, 4, 3, 2};
    int sum = 0;
    for (int i = 0; i < 17; i++) sum += val(v[i]) * W[i];
    char want = sum % 11 == 10 ? 'X' : char('0' + sum % 11);
    bool na = std::string("12345").find(v[0]) != std::string::npos;
    res->kv("Check digit", v[8] == want ? "correct" : std::string("does not match (expected ") + want + ")" + (na ? ": typo or a fake VIN" : ": normal outside North America"),
            v[8] == want ? OK : na ? BAD : DIM);
    static const std::vector<std::pair<std::string, std::string>> REG = {{"12345", "North America"}, {"J", "Japan"}, {"K", "South Korea"}, {"L", "China"},
        {"S", "United Kingdom"}, {"T", "Switzerland / Czechia / Hungary"}, {"V", "France / Spain / Austria"}, {"W", "Germany"}, {"Y", "Sweden / Finland / Belgium"},
        {"Z", "Italy"}, {"9", "Brazil"}, {"8", "Argentina / Chile"}, {"6", "Australia"}, {"7", "New Zealand"}, {"M", "India / Thailand / Indonesia"},
        {"N", "Turkey / Iran"}, {"R", "Taiwan / UAE"}, {"A", "South Africa"}, {"X", "Russia / Netherlands"}, {"U", "Romania / Denmark"}};
    for (auto& r : REG) if (r.first.find(v[0]) != std::string::npos) { res->kv("Built in (region)", r.second); break; }
    res->kv("Manufacturer code", v.substr(0, 3));
    res->kv("Serial number", v.substr(11));
    json d, rec, cmp;
    {
        Spinner sp("decoding at NHTSA vPIC");
        json j = http::get_json("https://vpic.nhtsa.dot.gov/api/vehicles/DecodeVinValuesExtended/" + v + "?format=json", 20);
        if (j.contains("Results") && j["Results"].is_array() && !j["Results"].empty()) d = j["Results"][0];
    }
    auto S = [&](const char* k) { std::string s = d.is_object() && d.contains(k) && d[k].is_string() ? str::trim(d[k].get<std::string>()) : ""; return s == "Not Applicable" ? "" : s; };
    if (!d.is_object() || S("Make").empty()) {
        res->note(d.is_object() ? "NHTSA could not decode this VIN: " + S("ErrorText") : "NHTSA's decoder did not answer.", WARN);
    } else {
        std::string veh = S("ModelYear") + " " + S("Make") + " " + S("Model") + (S("Trim").empty() ? "" : " " + S("Trim"));
        res->section("Vehicle");
        res->kv("Vehicle", str::trim(veh), OK, "", true);
        res->kv("Make", S("Make")); res->kv("Model", S("Model")); res->kv("Model year", S("ModelYear")); res->kv("Trim", S("Trim")); res->kv("Series", S("Series"));
        res->kv("Body", S("BodyClass")); res->kv("Type", S("VehicleType")); res->kv("Doors", S("Doors"));
        std::string eng = S("DisplacementL").empty() ? "" : S("DisplacementL").substr(0, 3) + " L";
        if (!S("EngineCylinders").empty()) eng += (eng.empty() ? "" : " · ") + S("EngineCylinders") + " cylinders";
        if (!S("EngineHP").empty()) eng += " · " + S("EngineHP") + " hp";
        res->kv("Engine", eng);
        res->kv("Fuel", S("FuelTypePrimary") + (S("ElectrificationLevel").empty() ? "" : " · " + S("ElectrificationLevel")));
        res->kv("Drive", S("DriveType")); res->kv("Transmission", S("TransmissionStyle"));
        res->kv("Manufacturer", S("Manufacturer"));
        std::string plant = S("PlantCity");
        if (!S("PlantState").empty()) plant += (plant.empty() ? "" : ", ") + S("PlantState");
        if (!S("PlantCountry").empty()) plant += (plant.empty() ? "" : ", ") + S("PlantCountry");
        res->kv("Built at", plant);
        if (!S("ErrorCode").empty() && S("ErrorCode") != "0") res->note("NHTSA: " + S("ErrorText"), WARN);
        if (!S("Make").empty() && !S("Model").empty() && !S("ModelYear").empty()) {
            Spinner sp("recalls and complaints for this model");
            std::string qs = "make=" + q(S("Make")) + "&model=" + q(S("Model")) + "&modelYear=" + q(S("ModelYear"));
            auto f1 = std::async(std::launch::async, [&] { return http::get_json("https://api.nhtsa.gov/recalls/recallsByVehicle?" + qs, 20); });
            auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://api.nhtsa.gov/complaints/complaintsByVehicle?" + qs, 20); });
            rec = f1.get(); cmp = f2.get();
        }
        res->section("Recalls (this model and year)");
        if (rec.contains("results") && rec["results"].is_array()) {
            res->kv("Recalls", std::to_string(rec["results"].size()), rec["results"].empty() ? OK : WARN, "", !rec["results"].empty());
            int n = 0;
            for (auto& r : rec["results"]) {
                if (n++ >= 10 || !r.is_object()) break;
                std::string comp = r.value("Component", ""), when = r.value("ReportReceivedDate", "");
                res->kv(comp.empty() ? "Recall" : trunc(comp, 40), trunc(r.value("Summary", ""), 180) + (when.size() >= 10 ? "  (" + when.substr(0, 10) + ")" : ""), TEXT,
                        "https://www.nhtsa.gov/recalls?nhtsaId=" + r.value("NHTSACampaignNumber", ""));
            }
        } else res->note("NHTSA's recall list did not answer (it only covers vehicles sold in the US).");
        if (cmp.contains("count")) res->kv("Owner complaints", std::to_string(cmp.value("count", 0)) + " filed with NHTSA for this model and year");
    }
    res->pivots({{"Google", "https://www.google.com/search?q=%22" + v + "%22"},
                 {"NHTSA recalls by VIN", "https://www.nhtsa.gov/recalls?vin=" + v},
                 {"car.info (Sweden/EU)", "https://www.car.info/en-se/search?q=" + v},
                 {"Stolen check (NICB, US)", "https://www.nicb.org/vincheck"},
                 {"→ Swedish plate module", "omnisight://plate/"}});
    return res;
}

}   // namespace mod
