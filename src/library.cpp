// OMNISIGHT v2 — tool library (port of v1 library.py).
#include "library.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <regex>

#include "common.hpp"
#include "http.hpp"

namespace library {

const char* SOURCE_URL = "https://raw.githubusercontent.com/cipher387/osint_stuff_tool_collection/main/README.md";
const char* REPO_URL = "https://github.com/cipher387/osint_stuff_tool_collection";

struct GroupDef {
    const char* key;
    const char* name;
    std::vector<std::string> needles;
};

static const std::vector<GroupDef> GROUPS = {
    {"geo", "Maps & Geolocation", {"social media and photos", "nature", "hydrology", "seafloor", "weather", "culture", "urban and industrial", "sport", "skiing", "football", "basketball", "cricket", "tennis", "tools", "communications, internet", "anomalies", "other", "maps, geolocation"}},
    {"imagery", "Street View & Satellite", {"street view", "maps with street view", "360", "youtube driving", "satellite", "webcams", "ai geolocation"}},
    {"transport", "Transport Tracking", {"aviation", "maritime", "railway", "routes", "transport"}},
    {"conflict", "Conflict & Military", {"politics", "iran", "worldwide events", "military"}},
    {"social", "Social Media", {"social media", "twitter", "youtube", "channels and videos", "deleted and unlisted", "transcript", "comments", "other tools", "tiktok", "protonmail", "facebook", "clubhouse", "linkedin", "xing", "reddit", "onlyfans", "snapchat", "twitch", "fidonet", "4chan", "usenet", "tumblr", "flickr", "spotify", "discord", "mastodon", "yandex", "instagram", "google", "patreon", "pinterest", "github", "wikipedia", "parler", "pornhub", "bluesky", "steam", "minecraft", "xbox", "vk", "office365", "onedrive", "udemy", "duolingo", "soundcloud", "souncloud", "universal"}},
    {"messenger", "Messengers", {"messengers", "telegram", "channels and groups", "bots directories", "maps", "command line/self-hosted", "online tools", "chats analyze", "whatsapp", "wechat", "kik", "slack", "skype"}},
    {"people", "People, Emails & Phones", {"gravatar", "nicknames", "emails", "mbox", "phone numbers", "universal contact", "passwords", "ids", "sock puppets", "imei"}},
    {"web", "Domains, IPs & Websites", {"domain/ip", "subdomains", "cloudfare", "databases of domains", "website traffic", "website technology", "find directories", "website analyze", "favicon", "backlinks", "redirect lookup", "cookies", "url unshorteners", "broken links", "source code", "website's files", "domain/ip/links"}},
    {"pentest", "Pentest, Dorks & IoT", {"dorks", "apk", "wordlists", "bugbounty", "public buckets", "iot"}},
    {"search", "Search Engines, Darkweb & IoT", {"search engines", "open directories", "universal search", "darknet", "tor technical", "command line tools", "pastebin", "filesharing", "duckduckgo", "tools for google"}},
    {"image", "Images, Faces & Video", {"image search", "video search engines", "face search", "clothing", "anime", "stocks", "medecine", "trademarks/brands", "news/fact", "local image", "video search", "image editing", "image analyze", "exif", "face recognition", "font", "video editing"}},
    {"audio", "Audio, Text & Language", {"sound", "text analyze", "language"}},
    {"archive", "Archives & Documents", {"archives", "web archives", "warc", "documents", "epstein", "factchecking", "science", "datasets", "files"}},
    {"business", "Business, Finance & Crypto", {"cryptocurrencies", "nft", "real estate", "company", "advertisment", "adint", "bank", "brand/trademark", "tender", "amazon"}},
    {"data", "Code, Data & Automation", {"code", "searchers, scrapers", "routine", "databases and data", "visualization", "browser analyze", "keywords, trends"}},
    {"toolkit", "Toolkits & Workstations", {"tools collections", "chrome extensions", "collections/online", "command line toolkits", "online os", "virtual machines", "noosint", "web capturing", "developed specifically", "simple web content", "proof & evidence", "my projects", "apps and programs", "movies", "netflix"}},
};

Library::Library(std::string p) : path(std::move(p)) { load(); }

void Library::load() {
    std::string raw = fsx::read(path);
    json d = json::parse(raw.empty() ? "{}" : raw, nullptr, false);
    groups.clear();
    tools.clear();
    if (!d.is_object()) return;
    built = d.value("built", "never");
    if (d.contains("groups") && d["groups"].is_array())
        for (auto& g : d["groups"]) groups.push_back({g.value("key", ""), g.value("name", "")});
    if (d.contains("tools") && d["tools"].is_array())
        for (auto& t : d["tools"]) {
            Tool x;
            x.name = t.value("name", "");
            x.url = t.value("url", "");
            x.desc = t.value("desc", "");
            x.cli = t.value("cli", false);
            if (t.contains("groups")) for (auto& g : t["groups"]) if (g.is_string()) x.groups.push_back(g.get<std::string>());
            if (t.contains("sections")) for (auto& s : t["sections"]) if (s.is_string()) x.sections.push_back(s.get<std::string>());
            if (t.contains("where"))
                for (auto& w : t["where"])
                    if (w.is_array() && w.size() == 2 && w[0].is_string() && w[1].is_string()) x.where.push_back({w[0].get<std::string>(), w[1].get<std::string>()});
            tools.push_back(std::move(x));
        }
}

std::string Library::group_name(const std::string& key) const {
    for (auto& g : groups) if (g.key == key) return g.name;
    return key;
}

std::vector<const Tool*> Library::in_group(const std::string& key) const {
    std::vector<const Tool*> out;
    for (auto& t : tools)
        if (std::find(t.groups.begin(), t.groups.end(), key) != t.groups.end()) out.push_back(&t);
    return out;
}

std::vector<std::pair<std::string, std::vector<const Tool*>>> Library::sections(const std::string& key) const {
    std::map<std::string, std::vector<const Tool*>> secs;
    for (auto& t : tools)
        for (auto& w : t.where)
            if (w.first == key) {
                auto& v = secs[w.second];
                if (std::find(v.begin(), v.end(), &t) == v.end()) v.push_back(&t);
            }
    std::vector<std::pair<std::string, std::vector<const Tool*>>> out(secs.begin(), secs.end());
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.second.size() > b.second.size(); });
    return out;
}

std::vector<const Tool*> Library::search(const std::string& query, const std::string& group, size_t limit) const {
    std::vector<std::string> words;
    for (auto& w : str::split(str::lower(query), ' ')) if (!w.empty()) words.push_back(w);
    std::vector<std::pair<int, const Tool*>> scored;
    for (auto& t : tools) {
        if (!group.empty() && std::find(t.groups.begin(), t.groups.end(), group) == t.groups.end()) continue;
        std::string hn = str::lower(t.name), secs = str::lower(str::join(t.sections, " "));
        std::string hay = hn + " " + str::lower(t.desc) + " " + secs;
        bool all = true;
        int score = 0;
        for (auto& w : words) {
            if (hay.find(w) == std::string::npos) { all = false; break; }
            if (hn.find(w) != std::string::npos) score += 3;
            if (secs.find(w) != std::string::npos) score += 1;
        }
        if (all) scored.push_back({score, &t});
    }
    std::stable_sort(scored.begin(), scored.end(), [](auto& a, auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return str::lower(a.second->name) < str::lower(b.second->name);
    });
    std::vector<const Tool*> out;
    for (auto& s : scored) {
        if (limit && out.size() >= limit) break;
        out.push_back(s.second);
    }
    return out;
}

std::vector<const Tool*> Library::related(const std::vector<std::string>& words, size_t limit) const {
    std::vector<const Tool*> out;
    for (auto& t : tools) {
        std::string secs = str::lower(str::join(t.sections, " "));
        for (auto& w : words)
            if (secs.find(w) != std::string::npos) { out.push_back(&t); break; }
    }
    std::stable_sort(out.begin(), out.end(), [](const Tool* a, const Tool* b) {
        if (a->desc.empty() != b->desc.empty()) return !a->desc.empty();
        return str::lower(a->name) < str::lower(b->name);
    });
    if (limit && out.size() > limit) out.resize(limit);
    return out;
}

// ── README parser ────────────────────────────────────────────────────────────
static std::string clean(std::string t) {
    static const std::regex link(R"(\[([^\]]*)\]\([^)]*\))");
    t = std::regex_replace(t, link, "$1");
    t = str::strip_tags(t);
    t = str::replace_all(str::replace_all(t, "**", ""), "`", "");
    t = str::squash(t);
    while (!t.empty() && (t.back() == ' ' || t.back() == '|')) t.pop_back();
    while (!t.empty() && (t[0] == ' ' || t[0] == '|')) t.erase(0, 1);
    return t;
}

static std::string match_group(const std::string& name) {
    std::string low = str::lower(name), best;
    size_t best_len = 0;
    for (auto& g : GROUPS)
        for (auto& n : g.needles)
            if ((str::starts(low, n) || (n.size() >= 4 && low.find(n) != std::string::npos)) && n.size() > best_len) {
                best = g.key;
                best_len = n.size();
            }
    return best;
}

size_t build(const std::string& readme, const std::string& out_path) {
    static const std::set<std::string> CONTEXT = {"tools", "other", "other tools", "universal", "search engines", "maps", "online tools", "command line tools", "google", "youtube"};
    static const std::regex row(R"(^\|\s*(.+?)\s*\|\s*(.*?)\s*\|?\s*$)");
    static const std::regex lnk(R"(\[([^\]]+)\]\((https?://[^)\s]+)\))");
    static const std::regex head(R"(^(#{1,4})\s*(?:\[[^\]]*\]\([^)]*\))?\s*(.+?)\s*$)");
    std::map<std::string, json> tools;
    std::vector<std::string> order;
    std::map<int, std::string> stack;
    std::string group;
    bool started = false;
    for (auto& raw : str::split(readme, '\n')) {
        std::string line = raw;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::smatch h;
        if (!str::starts(line, "|") && std::regex_match(line, h, head)) {
            int level = (int)h[1].length();
            std::string name = clean(h[2].str());
            if (name.empty()) continue;
            std::string ln = str::lower(name);
            if (ln.find("table of contents") != std::string::npos || ln.find("most important") != std::string::npos) continue;
            started = true;
            for (auto it = stack.begin(); it != stack.end();) it = it->first >= level ? stack.erase(it) : std::next(it);
            stack[level] = name;
            std::string g;
            if (CONTEXT.count(ln) && level >= 3) {
                for (auto it = stack.rbegin(); it != stack.rend(); ++it)
                    if (it->first < level) {
                        g = match_group(it->second);
                        if (!g.empty()) break;
                    }
                if (g.empty()) g = group.empty() ? match_group(name) : group;
            } else {
                g = match_group(name);
                if (g.empty()) g = group;
            }
            group = g.empty() ? "toolkit" : g;
            continue;
        }
        if (!started || !str::starts(line, "|")) continue;
        std::smatch m;
        if (!std::regex_match(line, m, row)) continue;
        std::string first = m[1].str(), desc = m[2].str();
        if (first.find_first_not_of("-: ") == std::string::npos) continue;
        std::smatch l;
        if (!std::regex_search(first, l, lnk)) continue;
        std::string name = l[1].str(), url = l[2].str();
        while (!url.empty() && url.back() == '/') url.pop_back();
        std::vector<std::string> levels;
        for (auto& kv : stack) if (kv.first >= 3) levels.push_back(kv.second);
        if (levels.empty() && !stack.empty()) levels.push_back(stack.rbegin()->second);
        std::string section = str::join(levels, " / ");
        std::string key = str::replace_all(str::replace_all(str::replace_all(str::lower(url), "https://", ""), "http://", ""), "www.", "");
        desc = clean(desc);
        if (tools.count(key)) {
            json& t = tools[key];
            bool hasg = false, hass = false;
            for (auto& x : t["groups"]) if (x == group) hasg = true;
            for (auto& x : t["sections"]) if (x == section) hass = true;
            if (!hasg) t["groups"].push_back(group);
            if (!hass) {
                t["sections"].push_back(section);
                t["where"].push_back({group, section});
            }
            if (desc.size() > t["desc"].get<std::string>().size()) t["desc"] = desc;
        } else {
            std::string ld = str::lower(desc);
            bool cli = key.find("github.com") != std::string::npos || ld.find("#python") != std::string::npos || ld.find("command line") != std::string::npos;
            tools[key] = {{"name", clean(name).substr(0, 60)}, {"url", url}, {"desc", desc}, {"groups", {group}},
                          {"sections", {section}}, {"where", json::array({json::array({group, section})})}, {"cli", cli}};
            order.push_back(key);
        }
    }
    json gl = json::array();
    for (auto& g : GROUPS) gl.push_back({{"key", g.key}, {"name", g.name}});
    json tl = json::array();
    for (auto& k : order) tl.push_back(tools[k]);
    json d = {{"built", str::today()}, {"source", REPO_URL}, {"groups", gl}, {"tools", tl}};
    fsx::write(out_path, d.dump());
    return order.size();
}

}  // namespace library
