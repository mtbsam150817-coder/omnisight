// ReconX 5.1: MultiSearch (one query, every module that fits, and a written summary) and a VIN decoder.
// MultiSearch is the public-data version of the "multi-source search" and "digital footprint" pages
// that lookup panels offer: it only runs ReconX's own modules, which read public sources.
#include "common.hpp"
#include "modules.hpp"
#include "pool.hpp"
#include "vault.hpp"

#include <algorithm>
#include <future>
#include <map>
#include <regex>
#include <set>
#include <thread>
#include <chrono>

using namespace ui;

namespace mod {
using http::q;
namespace m5 {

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
    static const std::regex NAME(R"(^[^\d@:/_.]{2,}( [^\d@:/_.]{1,}){1,3}$)");
    if (s.find(' ') != std::string::npos && std::regex_match(s, NAME)) return "name";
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
    if (kind == "name") return {"name", "sanctions"};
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
    if (key == "name") {
        int people = r.data.is_object() && r.data.contains("people") ? (int)r.data["people"].size() : 0;
        int devs = r.data.is_object() && r.data.contains("github") ? (int)r.data["github"].size() : 0;
        std::string s = people ? std::to_string(people) + " notable " + (people == 1 ? "person" : "people") + " on Wikidata" : "No notable person on Wikidata";
        return s + ", " + std::to_string(devs) + " GitHub account" + (devs == 1 ? "" : "s") + " with this name, plus usernames to try.";
    }
    if (key == "sanctions") return hits ? std::to_string(hits) + " possible match" + (hits == 1 ? "" : "es") + " on sanctions or public-office lists: check the details, many people share a name."
                                        : "Not on the sanctions or public-office lists checked.";
    if (key == "steam") return hits ? "Steam profile found: " + v({"Name", "Persona name", "Profile"}) + "." : "No Steam profile with this name.";
    return hits ? std::to_string(hits) + " findings." : "Nothing found.";
}

}   // namespace m5
using namespace m5;

namespace {

using Parts = std::vector<std::pair<const Module*, ResultPtr>>;

// Runs a set of modules on one target at the same time; a module that throws comes back as an error result.
Parts run_all(const std::string& t, const std::vector<std::string>& plan, const Opt& sub) {
    std::vector<const Module*> mods;
    for (auto& k : plan) if (auto* m = get(k)) mods.push_back(m);
    std::vector<std::future<ResultPtr>> fut;
    for (auto* m : mods)
        fut.push_back(std::async(std::launch::async, [m, t, sub]() -> ResultPtr {
            try { return m->fn(t, sub); }
            catch (const std::exception& e) { auto r = std::make_shared<Result>(m->key, t); r->data = {{"error", e.what()}}; return r; }
            catch (...) { auto r = std::make_shared<Result>(m->key, t); r->data = {{"error", "unknown error"}}; return r; }
        }));
    Parts parts;
    for (size_t i = 0; i < mods.size(); i++) parts.push_back({mods[i], fut[i].get()});
    return parts;
}

bool failed(const ResultPtr& r) { return !r || (r->data.is_object() && r->data.contains("error")); }
std::string error_of(const ResultPtr& r) { return r && r->data.is_object() && r->data.contains("error") && r->data["error"].is_string() ? r->data["error"].get<std::string>() : "no answer"; }

// Copies a module's findings, notes, links and places into the MultiSearch result under a prefix.
void merge(Result& res, const std::string& prefix, const Result& r) {
    for (auto f : r.findings) {
        if (f.section == "Pivot links") continue;
        f.section = prefix + " · " + f.section;
        res.findings.push_back(f);
        if (f.hit) res.hits++;
    }
    for (size_t i = 0; i < r.notes.size(); i++) {
        if (r.notes[i].second.find("\x1b[") != std::string::npos) continue;   // console picture rows
        res.notes.push_back({prefix + " · " + r.notes[i].first, r.notes[i].second});
        res.note_tones.push_back(i < r.note_tones.size() ? r.note_tones[i] : "");
    }
    for (auto& l : r.links) res.links.push_back(l);
    for (auto& pl : r.places) res.places.push_back(pl);
    if (res.avatar.empty() && !r.avatar.empty()) { res.avatar = r.avatar; res.avatar_from = r.avatar_from; }
}

struct Lead { std::string kind, value, from; };

// New identifiers the first round turned up: e-mail addresses and usernames that the modules link to.
std::vector<Lead> leads_of(const Parts& parts, const std::string& target, size_t cap) {
    std::vector<Lead> emails, users;
    std::set<std::string> seen{str::lower(target)};
    auto add = [&](const std::string& kind, std::string v, const std::string& from) {
        v = str::trim(v);
        if (v.empty() || v.size() > 80) return;
        std::string k = str::lower(v);
        if (!seen.insert(k).second) return;
        if (kind == "email") { if (is_email(v)) emails.push_back({kind, v, from}); }
        else if (v.size() >= 3 && v.find(' ') == std::string::npos) users.push_back({kind, v, from});
    };
    for (auto& [m, r] : parts) {
        if (failed(r)) continue;
        for (auto& f : r->findings) {
            for (const char* k : {"email", "username"}) {
                std::string pre = std::string("omnisight://") + k + "/";
                if (str::starts(f.url, pre)) add(k, str::urldec(f.url.substr(pre.size())), m->name);
            }
            if (is_email(f.value)) add("email", f.value, m->name);
        }
    }
    std::vector<Lead> out;
    for (auto& e : emails) if (out.size() < cap) out.push_back(e);
    for (auto& u : users) if (out.size() < cap) out.push_back(u);
    return out;
}

}   // namespace

ResultPtr multi(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("multi", t);
    std::string kind = kind_of(t);
    auto plan = plan_for(kind);
    std::vector<std::string> names;
    for (auto& k : plan) if (auto* m = get(k)) names.push_back(m->name);
    auto article = [](const std::string& k) {
        return k == "discord" ? std::string("a Discord ID") : k == "vin" ? std::string("a VIN") : k == "ip" ? std::string("an IP address")
             : k == "name" ? std::string("a person's name") : (k == "email" ? "an " : "a ") + k;
    };
    banner("MultiSearch", t, "looks like " + article(kind) + " → " + str::join(names, ", ") + ", then follows the leads it finds");
    Opt sub = opt;
    sub.interactive = false;
    Parts parts;
    {
        Spinner sp("round 1: running " + std::to_string(names.size()) + " modules at once: " + str::join(names, ", "));
        parts = run_all(t, plan, sub);
    }
    for (auto& [m, r] : parts) if (!failed(r)) vault::ingest(*r);   // the ReconX Database keeps every lookup
    // round 2, like a recursive lookup engine: every new e-mail or username found above gets its own quick lookups
    auto leads = leads_of(parts, t, 4);
    std::vector<std::pair<Lead, Parts>> round2(leads.size());
    if (!leads.empty()) {
        Spinner sp("round 2: following " + std::to_string(leads.size()) + " lead" + (leads.size() == 1 ? "" : "s") + " found in round 1");
        std::vector<std::future<Parts>> fut;
        for (auto& l : leads)
            fut.push_back(std::async(std::launch::async, [l, sub]() {
                return run_all(l.value, l.kind == "email" ? std::vector<std::string>{"email"} : std::vector<std::string>{"activity", "roblox"}, sub);
            }));
        for (size_t i = 0; i < leads.size(); i++) round2[i] = {leads[i], fut[i].get()};
        for (auto& [l, ps] : round2) for (auto& [m, r] : ps) if (!failed(r)) vault::ingest(*r);
    }
    // the written report first, then every module's findings under its own name
    res->section("Report");
    res->kv("Searched as", kind == "discord" ? "Discord ID" : kind == "vin" ? "vehicle VIN" : kind == "ip" ? "IP address" : kind == "name" ? "person's name" : kind, ACCENT);
    int found_in = 0;
    json jp = json::array();
    std::vector<std::pair<std::string, std::string>> open_each;
    for (auto& [m, r] : parts) {
        if (failed(r)) { res->kv(m->name, "did not finish: " + error_of(r), WARN); continue; }
        std::string line = summary_line(m->key, *r);
        bool any = r->hits > 0;
        found_in += any;
        res->kv(m->name, line, any ? OK : DIM, "", any);
        open_each.push_back({"Open " + m->name + " on its own", "omnisight://" + m->key + "/" + t});
        jp.push_back({{"key", m->key}, {"name", m->name}, {"hits", r->hits}, {"facts", (int)r->findings.size()}, {"line", line}});
    }
    res->note("Found something in " + std::to_string(found_in) + " of " + std::to_string(parts.size()) + " modules. The links at the bottom open each module on its own.", ACCENT);
    json jl = json::array();
    if (!round2.empty()) {
        res->section("Leads followed (round 2)");
        for (auto& [l, ps] : round2) {
            std::vector<std::string> bits;
            int hits = 0;
            for (auto& [m, r] : ps) {
                if (failed(r)) continue;
                hits += r->hits;
                std::string s = summary_line(m->key, *r);
                if (r->hits > 0 || m->key == "email") bits.push_back(s);
            }
            std::string line = bits.empty() ? "Nothing more found." : str::join(bits, " ");
            res->kv((l.kind == "email" ? "✉ " : "@ ") + l.value, line + "  (lead from " + l.from + ")", hits ? OK : DIM, "omnisight://" + l.kind + "/" + l.value, hits > 0);
            jl.push_back({{"kind", l.kind}, {"value", l.value}, {"from", l.from}, {"hits", hits}, {"line", line}});
        }
        res->note("Round 2 followed " + std::to_string(round2.size()) + " new e-mail address" + (round2.size() == 1 ? "" : "es") +
                  " or username" + (round2.size() == 1 ? "" : "s") + " that round 1 found. Leads can belong to other people: check before you connect them.", DIM);
    } else res->note("Round 1 found no new e-mail addresses or usernames to follow.", DIM);
    for (auto& [m, r] : parts) if (!failed(r)) merge(*res, m->name, *r);
    for (auto& [l, ps] : round2)
        for (auto& [m, r] : ps) if (!failed(r) && r->hits > 0) merge(*res, "Lead " + l.value + " · " + m->name, *r);
    res->pivots(open_each);
    res->data = {{"view", "multi"}, {"kind", kind}, {"parts", jp}, {"found_in", found_in}, {"leads", jl}};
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


// ── Name (5.2): a person's full name → public reference records, developer and researcher profiles, handles to try.
// Kryptonite and similar panels offer a "name" lookup over leaked people-search data; this one only reads open,
// published sources: Wikidata (notable people and the accounts they list), GitHub's own name search and ORCID.
namespace {
std::string jstr(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : ""; }
const json& jobj(const json& j, const char* k) { static const json none; return j.is_object() && j.contains(k) ? j[k] : none; }

// first value of a Wikidata claim: a string, an entity id or a date
std::string claim(const json& claims, const char* p) {
    const json& arr = jobj(claims, p);
    if (!arr.is_array() || arr.empty()) return "";
    const json& dv = jobj(jobj(arr[0], "mainsnak"), "datavalue");
    const json& v = jobj(dv, "value");
    if (v.is_string()) return v.get<std::string>();
    if (v.is_object() && v.contains("id")) return jstr(v, "id");
    if (v.is_object() && v.contains("time")) { std::string tm = jstr(v, "time"); return tm.size() > 11 ? tm.substr(1, 10) : tm; }
    return "";
}

// Wikimedia answers 429 to bursts: wait a moment and ask once more
json wd_json(const std::string& url) {
    const std::vector<std::pair<std::string, std::string>> WD = {{"User-Agent", "ReconX-OSINT/5.2 (desktop research app)"}, {"Accept", "application/json"}};
    for (int i = 0; i < 2; i++) {
        http::Resp r = http::get(url, 12, 2'000'000, WD);
        if (r.status == 200) { json j = json::parse(r.body, nullptr, false); return j.is_discarded() ? json() : j; }
        if (r.status != 429) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1800));
    }
    return json();
}

std::vector<std::string> handles_from(const std::vector<std::string>& w) {
    auto low = [](std::string s) { return str::lower(s); };
    std::string f = low(w.front()), l = low(w.back());
    std::vector<std::string> out = {f + l, f + "." + l, f + "_" + l, f.substr(0, 1) + l, f + l.substr(0, 1), l + f};
    for (auto& s : out) s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '-' || c == '\''; }), s.end());
    return out;
}
}   // namespace

ResultPtr name(const std::string& in, const Opt&) {
    std::string t = str::squash(str::trim(in));
    auto res = std::make_shared<Result>("name", t);
    banner("Name search", t, "notable people, developer and researcher profiles, handles to try");
    std::vector<std::string> w = str::split(t, ' ');
    w.erase(std::remove_if(w.begin(), w.end(), [](const std::string& s) { return s.empty(); }), w.end());
    if (w.size() < 2) { res->note("Give a first and a last name, e.g. Ada Lovelace.", WARN); return res; }
    const std::vector<std::pair<std::string, std::string>> GH = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    json wds, ghs, orc;
    {
        Spinner sp("Wikidata · GitHub · ORCID");
        auto a = std::async(std::launch::async, [&] { return wd_json("https://www.wikidata.org/w/api.php?action=wbsearchentities&type=item&language=en&limit=10&format=json&search=" + q(t)); });
        auto b = std::async(std::launch::async, [&] { return http::get_json("https://api.github.com/search/users?per_page=8&q=" + q("fullname:\"" + t + "\""), 12, GH); });
        auto c = std::async(std::launch::async, [&] {
            return http::get_json("https://pub.orcid.org/v3.0/expanded-search/?rows=8&q=" + q("given-names:" + w.front() + " AND family-name:" + w.back()), 12, {{"Accept", "application/json"}});
        });
        wds = a.get(), ghs = b.get(), orc = c.get();
    }
    // Wikidata: keep only people (instance of Q5), then read what their entries publish
    std::vector<std::string> ids;
    std::map<std::string, std::string> wlabel;
    for (auto& s : jobj(wds, "search")) if (!jstr(s, "id").empty()) { ids.push_back(jstr(s, "id")); wlabel[jstr(s, "id")] = jstr(s, "label"); }
    int people = 0;
    json jp = json::array();
    res->section("Notable people (Wikidata)");
    if (!ids.empty()) {
        json ents = jobj(wd_json("https://www.wikidata.org/w/api.php?action=wbgetentities&props=claims%7Cdescriptions%7Csitelinks%2Furls&languages=en&sitefilter=enwiki&format=json&ids=" +
                                            str::join(ids, "%7C")), "entities");
        std::vector<std::string> place_ids;
        for (auto& id : ids) {
            const json& c = jobj(jobj(ents, id.c_str()), "claims");
            if (claim(c, "P31") != "Q5") continue;
            for (const char* p : {"P27", "P19"}) if (!claim(c, p).empty()) place_ids.push_back(claim(c, p));
        }
        std::map<std::string, std::string> label;
        if (!place_ids.empty()) {
            std::sort(place_ids.begin(), place_ids.end());
            place_ids.erase(std::unique(place_ids.begin(), place_ids.end()), place_ids.end());
            if (place_ids.size() > 40) place_ids.resize(40);
            json lj = jobj(wd_json("https://www.wikidata.org/w/api.php?action=wbgetentities&props=labels&languages=en&format=json&ids=" + str::join(place_ids, "%7C")), "entities");
            for (auto& id : place_ids) label[id] = jstr(jobj(jobj(jobj(lj, id.c_str()), "labels"), "en"), "value");
        }
        static const std::vector<std::tuple<const char*, const char*, std::string>> SOC = {
            {"P2037", "GitHub", "https://github.com/"}, {"P2002", "X", "https://x.com/"}, {"P2003", "Instagram", "https://www.instagram.com/"},
            {"P7085", "TikTok", "https://www.tiktok.com/@"}, {"P2013", "Facebook", "https://www.facebook.com/"}, {"P6634", "LinkedIn", "https://www.linkedin.com/in/"},
            {"P2397", "YouTube", "https://www.youtube.com/channel/"}, {"P4033", "Mastodon", ""}, {"P12361", "Bluesky", "https://bsky.app/profile/"}};
        for (auto& id : ids) {
            const json& e = jobj(ents, id.c_str());
            const json& c = jobj(e, "claims");
            if (claim(c, "P31") != "Q5") continue;
            people++;
            std::string desc = jstr(jobj(jobj(e, "descriptions"), "en"), "value"), born = claim(c, "P569"), died = claim(c, "P570");
            std::string from = label[claim(c, "P27")], bplace = label[claim(c, "P19")];
            std::string wiki = jstr(jobj(jobj(e, "sitelinks"), "enwiki"), "url");
            std::string line = desc.empty() ? "no description" : desc;
            if (!born.empty()) line += " · born " + born.substr(0, born.find("-01-01") == 4 || born.find("-00") != std::string::npos ? 4 : 10) + (bplace.empty() ? "" : " in " + bplace);
            if (!died.empty()) line += " · died " + died.substr(0, 4);
            if (!from.empty()) line += " · " + from;
            std::string who = wlabel[id].empty() ? t : wlabel[id];
            res->kv(who + (people == 1 ? " (best match)" : ""), line, people == 1 ? OK : TEXT, "", true);
            res->kv("  " + std::string(wiki.empty() ? "Wikidata" : "Wikipedia"), wiki.empty() ? "wikidata.org/wiki/" + id : wiki.substr(wiki.find("//") + 2), DIM,
                    wiki.empty() ? "https://www.wikidata.org/wiki/" + id : wiki);
            json acc = json::array();
            for (auto& [p, site, base] : SOC) {
                std::string h = claim(c, p);
                if (h.empty()) continue;
                std::string url = base.empty() ? (h.find('@') != std::string::npos ? "https://" + h.substr(h.find('@') + 1) + "/@" + h.substr(0, h.find('@')) : "") : base + h;
                res->kv("  " + std::string(site), "@" + h, ACCENT, url, true);
                if (std::string(site) != "YouTube" && std::string(site) != "Mastodon") res->kv("  → follow", "Run Username on " + h, DIM, "omnisight://username/" + h);
                acc.push_back({{"site", site}, {"handle", h}, {"url", url}});
            }
            std::string web = claim(c, "P856");
            if (!web.empty()) res->kv("  Website", web, TEXT, web);
            jp.push_back({{"id", id}, {"desc", desc}, {"born", born}, {"country", from}, {"wiki", wiki}, {"accounts", acc}});
            if (people >= 6) break;
        }
    }
    if (!people) res->note(wds.is_object() && wds.contains("search") ? "No notable person with this name on Wikidata: most people are not, so this is normal." : "Wikidata did not answer.", DIM);
    // GitHub's own full-name search, then each account's public profile
    res->section("Developers (GitHub name search)");
    std::vector<std::string> logins;
    for (auto& u : jobj(ghs, "items")) if (!jstr(u, "login").empty() && logins.size() < 6) logins.push_back(jstr(u, "login"));
    std::vector<json> gu(logins.size());
    parallel_for((int)logins.size(), 6, [&](int i) { gu[i] = http::get_json("https://api.github.com/users/" + logins[i], 10, GH); });
    for (size_t i = 0; i < logins.size(); i++) {
        std::vector<std::string> bits;
        for (const char* k : {"name", "company", "location", "blog"}) if (!jstr(gu[i], k).empty()) bits.push_back(jstr(gu[i], k));
        if (jstr(gu[i], "created_at").size() >= 4) bits.push_back("since " + jstr(gu[i], "created_at").substr(0, 4));
        res->kv("@" + logins[i], bits.empty() ? "github.com/" + logins[i] : str::join(bits, " · "), OK, "https://github.com/" + logins[i], true);
        res->kv("  → follow", "Run Username on " + logins[i], DIM, "omnisight://username/" + logins[i]);
    }
    long long ghn = jobj(ghs, "total_count").is_number() ? jobj(ghs, "total_count").get<long long>() : -1;
    if (logins.empty()) res->note(ghn < 0 ? "GitHub did not answer (its search allows a few lookups a minute)." : "No GitHub account shows this name.", DIM);
    else if (ghn > (long long)logins.size()) res->note(std::to_string(ghn) + " GitHub accounts show this name; the first " + std::to_string(logins.size()) + " are above.", DIM);
    // ORCID: researchers' public records
    res->section("Researchers (ORCID)");
    int rn = 0;
    for (auto& r : jobj(orc, "expanded-result")) {
        std::string id = jstr(r, "orcid-id"), nm = jstr(r, "given-names") + " " + jstr(r, "family-names");
        std::vector<std::string> inst;
        for (auto& x : jobj(r, "institution-name")) if (x.is_string() && inst.size() < 3) inst.push_back(x.get<std::string>());
        if (id.empty()) continue;
        res->kv(str::trim(nm), inst.empty() ? "ORCID " + id : str::join(inst, " · "), TEXT, "https://orcid.org/" + id, true);
        if (++rn >= 8) break;
    }
    if (!rn) res->note(orc.is_object() && orc.contains("num-found") ? "No ORCID researcher record with this name." : "ORCID did not answer.", DIM);
    // handles people with this name often use
    res->section("Usernames to try");
    for (auto& h : handles_from(w)) res->kv(h, "Run Username on " + h, DIM, "omnisight://username/" + h);
    res->note("These are guesses built from the name, not found accounts. Many people share a name: match a photo, place or job before you connect anything.", DIM);
    std::string qn = q("\"" + t + "\"");
    res->pivots({{"Google (exact name)", "https://www.google.com/search?q=" + qn},
                 {"LinkedIn people", "https://www.google.com/search?q=site%3Alinkedin.com%2Fin+" + qn},
                 {"Facebook people", "https://www.facebook.com/search/people/?q=" + q(t)},
                 {"News", "https://news.google.com/search?q=" + qn},
                 {"→ Sanctions & PEP", "omnisight://sanctions/" + t},
                 {"→ hitta.se (Sweden)", "omnisight://hitta/" + t},
                 {"→ Company officers", "omnisight://company/" + t}});
    res->data = {{"people", jp}, {"github", logins}};
    return res;
}

}   // namespace mod
