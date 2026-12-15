// ReconX 5.8 — 26 more platforms for the Platforms module (included by recon.cpp after social.inc, inside namespace mod).
// Same rules as social.inc: only what each platform shows the public, through its own public API or public profile page.
namespace {

const std::vector<std::pair<std::string, std::string>> OPENH = {
    {"User-Agent", "ReconX-OSINT/5.8 (desktop research app)"}, {"Accept", "application/json"}};

json post_json(const std::string& url, const json& body, int timeout = 12) {
    http::Req rq;
    rq.url = url;
    rq.method = "POST";
    rq.body = body.dump();
    rq.headers = {{"Content-Type", "application/json"}, {"Accept", "application/json"}, {"User-Agent", JSONH[0].second}};
    rq.timeout = timeout;
    rq.limit = 3'000'000;
    http::Resp r = http::request(rq);
    return r.ok() ? r.js() : json();
}
const json& jv(const json& j, const char* k) {   // j[k] without throwing on null or non-objects
    static const json nul;
    if (j.is_object()) { auto it = j.find(k); if (it != j.end()) return *it; }
    return nul;
}
std::string jn(const json& j, const char* k) { return j.is_object() && j.contains(k) ? num(j[k]) : ""; }
std::string ts_day(long long ms_or_s) {
    if (ms_or_s <= 0) return "";
    if (ms_or_s > 100'000'000'000LL) ms_or_s /= 1000;
    return day((time_t)ms_or_s);
}
std::string strip_tags(const std::string& h) {
    std::string o;
    bool in = false;
    for (char c : h) { if (c == '<') in = true; else if (c == '>') in = false; else if (!in) o += c; }
    o = str::replace_all(o, "&amp;", "&"); o = str::replace_all(o, "&lt;", "<"); o = str::replace_all(o, "&gt;", ">");
    o = str::replace_all(o, "&quot;", "\""); o = str::replace_all(o, "&#39;", "'"); o = str::replace_all(o, "&nbsp;", " ");
    return str::trim(o);
}
// coordinates -> "Town, Region, Country" (OpenStreetMap Nominatim, one request)
std::string reverse_place(double la, double lo) {
    char u[200];
    snprintf(u, sizeof u, "https://nominatim.openstreetmap.org/reverse?format=jsonv2&zoom=10&lat=%.5f&lon=%.5f", la, lo);
    json j = http::get_json(u, 10, OPENH);
    const json& a = jv(j, "address");
    std::vector<std::string> v;
    for (const char* k : {"city", "town", "village", "municipality", "county"}) if (!js(a, k).empty()) { v.push_back(js(a, k)); break; }
    if (!js(a, "state").empty()) v.push_back(js(a, "state"));
    if (!js(a, "country").empty()) v.push_back(js(a, "country"));
    return str::join(v, ", ");
}
ResultPtr done(ResultPtr res, Profile& p, std::vector<std::pair<std::string, std::string>> piv) {
    profile_out(res, p);
    piv.push_back({"\xe2\x86\x92 Username search", "omnisight://username/" + p.username});
    res->pivots(piv);
    return res;
}

// A profile page that only has Open Graph tags: about.me, Untappd, Flickr, Vimeo, Pastebin.
ResultPtr og_profile(const char* kind, const std::string& site, const std::string& t, const std::string& url, const std::string& generic_title,
                     const std::string& what) {
    auto res = head(kind, site + " profile", t, what);
    if (t.empty()) return not_found(res, site, kind, t, "Give a " + site + " username.");
    http::Resp r;
    { Spinner sp(site); r = http::get(url, 15, 2'500'000, BROWSER); }
    std::string title = meta_of(r.body, "og:title"), desc = meta_of(r.body, "og:description");
    if (desc.empty()) desc = meta_of(r.body, "description");
    if (desc.find("Pastebin.com is the number one paste tool") != npos) desc.clear();
    if (!r.ok() || title.empty() || (!generic_title.empty() && str::lower(title) == str::lower(generic_title)) || title.find("Page Not Found") != npos || title.find("404") != npos) {
        std::string w = why_down(r, site);
        return not_found(res, site, kind, t, w.empty() ? "No " + site + " account is called " + t + "." : w);
    }
    Profile p{site, kind};
    p.username = t;
    for (const char* cut : {" on about.me", "'s Pastebin - Pastebin.com", " | Flickr", " on Vimeo", " | Untappd"}) {
        size_t c = title.find(cut);
        if (c != npos) title = title.substr(0, c);
    }
    p.name = title;
    p.url = r.url.empty() ? url : r.url;
    p.avatar_url = meta_of(r.body, "og:image");
    p.f("Name", title);
    p.f("Username", t, p.url);
    p.f("About", desc);
    return done(res, p, {{site + " profile", p.url}});
}

}  // namespace

// ── Hugging Face ─────────────────────────────────────────────────────────────
ResultPtr huggingface(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("huggingface", "Hugging Face profile", t, "username \xe2\x86\x92 name, models, datasets, organisations");
    if (t.empty()) return not_found(res, "Hugging Face", "huggingface", t, "Give a Hugging Face username.");
    http::Resp r;
    { Spinner sp("huggingface.co"); r = http::get("https://huggingface.co/api/users/" + q(t) + "/overview", 12, 1'000'000, OPENH); }
    json u = r.ok() ? r.js() : json();
    if (!u.is_object() || !u.contains("numModels")) { std::string w = why_down(r, "Hugging Face"); return not_found(res, "Hugging Face", "huggingface", t, w.empty() ? "No Hugging Face user is called " + t + "." : w); }
    Profile p{"Hugging Face", "huggingface"};
    p.username = js(u, "user").empty() ? t : js(u, "user");
    p.name = js(u, "fullname").empty() ? p.username : js(u, "fullname");
    p.url = "https://huggingface.co/" + p.username;
    p.avatar_url = js(u, "avatarUrl");
    if (str::starts(p.avatar_url, "/")) p.avatar_url = "https://huggingface.co" + p.avatar_url;
    p.f("Name", js(u, "fullname"));
    p.f("Username", p.username, p.url);
    p.f("Joined", day_iso(js(u, "createdAt")));
    p.f("Models", jn(u, "numModels"), p.url + "?models=1");
    p.f("Datasets", jn(u, "numDatasets"));
    p.f("Spaces (apps)", jn(u, "numSpaces"));
    p.f("Papers", jn(u, "numPapers"));
    p.f("Followers", jn(u, "numFollowers"));
    p.f("Following", jn(u, "numFollowing"));
    if (u.value("isPro", false)) p.f("Plan", "PRO");
    std::vector<std::string> orgs;
    if (u.contains("orgs") && u["orgs"].is_array())
        for (auto& o : u["orgs"]) if (orgs.size() < 12) orgs.push_back(js(o, "fullname").empty() ? js(o, "name") : js(o, "fullname"));
    if (!orgs.empty()) p.f("Organisations", str::join(orgs, ", "));
    if (u.contains("details")) p.bio = js(u, "details");
    return done(res, p, {{"Hugging Face profile", p.url}});
}

// ── Codeberg (Forgejo) ───────────────────────────────────────────────────────
ResultPtr codeberg(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("codeberg", "Codeberg profile", t, "username \xe2\x86\x92 name, joined, website, repositories, languages");
    if (t.empty()) return not_found(res, "Codeberg", "codeberg", t, "Give a Codeberg username.");
    http::Resp r;
    json repos;
    {
        Spinner sp("codeberg.org");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://codeberg.org/api/v1/users/" + q(t) + "/repos?limit=50", 12, OPENH); });
        r = http::get("https://codeberg.org/api/v1/users/" + q(t), 12, 400'000, OPENH);
        repos = a.get();
    }
    json u = r.ok() ? r.js() : json();
    if (js(u, "login").empty()) { std::string w = why_down(r, "Codeberg"); return not_found(res, "Codeberg", "codeberg", t, w.empty() ? "No Codeberg user is called " + t + "." : w); }
    Profile p{"Codeberg", "codeberg"};
    p.username = js(u, "login");
    p.name = js(u, "full_name").empty() ? p.username : js(u, "full_name");
    p.url = "https://codeberg.org/" + p.username;
    p.avatar_url = js(u, "avatar_url");
    p.bio = js(u, "description");
    p.f("Name", js(u, "full_name"));
    p.f("Username", p.username, p.url);
    p.f("User ID", jn(u, "id"));
    p.f("Joined", day_iso(js(u, "created")));
    p.f("Location", js(u, "location"));
    p.f("Pronouns", js(u, "pronouns"));
    p.f("Website", js(u, "website"), js(u, "website"));
    std::string em = js(u, "email");
    if (!em.empty() && em.find("noreply") == npos) p.f("Public e-mail", em, "omnisight://email/" + em);
    p.f("Followers", jn(u, "followers_count"));
    p.f("Following", jn(u, "following_count"));
    if (repos.is_array() && !repos.empty()) {
        std::map<std::string, int> langs;
        for (auto& x : repos) if (!js(x, "language").empty()) langs[js(x, "language")]++;
        std::vector<std::pair<std::string, int>> lv(langs.begin(), langs.end());
        std::sort(lv.begin(), lv.end(), [](auto& a, auto& b) { return a.second > b.second; });
        std::vector<std::string> ls;
        for (auto& [l, c] : lv) if (ls.size() < 6) ls.push_back(l + " (" + std::to_string(c) + ")");
        p.f("Repositories", std::to_string(repos.size()) + (repos.size() >= 50 ? "+" : ""));
        if (!ls.empty()) p.f("Languages", str::join(ls, ", "));
        p.f("Latest repository", js(repos[0], "full_name") + " \xc2\xb7 " + day_iso(js(repos[0], "updated_at")), js(repos[0], "html_url"));
    }
    return done(res, p, {{"Codeberg profile", p.url}});
}

// ── npm ──────────────────────────────────────────────────────────────────────
ResultPtr npm(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("npm", "npm maintainer", t, "username \xe2\x86\x92 published packages, newest release");
    if (t.empty()) return not_found(res, "npm", "npm", t, "Give an npm username.");
    json j;
    { Spinner sp("registry.npmjs.org"); j = http::get_json("https://registry.npmjs.org/-/v1/search?text=maintainer:" + q(t) + "&size=100", 15, OPENH); }
    long long total = ji(j, "total");
    if (!total || !j.contains("objects") || !j["objects"].is_array()) return not_found(res, "npm", "npm", t, "No npm user called " + t + " maintains any package.");
    Profile p{"npm", "npm"};
    p.username = t;
    p.name = t;
    p.url = "https://www.npmjs.com/~" + t;
    p.f("Username", t, p.url);
    p.f("Packages maintained", str::fmt_int(total));
    std::string newest, newest_pkg;
    std::vector<std::pair<double, std::string>> pop;
    bool mail_shown = false;
    for (auto& o : j["objects"]) {
        const json& pk = jv(o, "package");
        std::string d = js(pk, "date");
        if (d > newest) { newest = d; newest_pkg = js(pk, "name"); }
        double dl = 0;
        if (o.contains("downloads") && o["downloads"].is_object()) dl = o["downloads"].value("monthly", 0.0);
        else if (o.contains("score") && o["score"].is_object()) dl = o["score"].value("final", 0.0);
        pop.push_back({dl, js(pk, "name")});
        const json& pub = jv(pk, "publisher");
        if (!mail_shown && js(pub, "username") == t && !js(pub, "email").empty()) {
            p.f("E-mail (published in npm package metadata)", js(pub, "email"), "omnisight://email/" + js(pub, "email"));
            mail_shown = true;
        }
    }
    std::sort(pop.rbegin(), pop.rend());
    std::vector<std::string> top;
    for (auto& [s, n] : pop) if (top.size() < 10) top.push_back(n);
    p.f("Top packages", str::join(top, ", "));
    if (!newest.empty()) p.f("Newest release", newest_pkg + " \xc2\xb7 " + day_iso(newest), "https://www.npmjs.com/package/" + newest_pkg);
    return done(res, p, {{"npm profile", p.url}});
}

// ── Codeforces ───────────────────────────────────────────────────────────────
ResultPtr codeforces(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("codeforces", "Codeforces profile", t, "handle \xe2\x86\x92 name, country, city, organisation, rating");
    if (t.empty()) return not_found(res, "Codeforces", "codeforces", t, "Give a Codeforces handle.");
    json j;
    { Spinner sp("codeforces.com"); j = http::get_json("https://codeforces.com/api/user.info?handles=" + q(t), 12, OPENH); }
    if (js(j, "status") != "OK" || !j["result"].is_array() || j["result"].empty()) return not_found(res, "Codeforces", "codeforces", t, "No Codeforces user is called " + t + ".");
    const json& u = j["result"][0];
    Profile p{"Codeforces", "codeforces"};
    p.username = js(u, "handle");
    std::string nm = str::trim(js(u, "firstName") + " " + js(u, "lastName"));
    p.name = nm.empty() ? p.username : nm;
    p.url = "https://codeforces.com/profile/" + p.username;
    p.avatar_url = js(u, "titlePhoto");
    p.f("Name", nm);
    p.f("Handle", p.username, p.url);
    std::string where = js(u, "city") + (js(u, "city").empty() || js(u, "country").empty() ? "" : ", ") + js(u, "country");
    p.f("Location", where);
    p.f("Organisation", js(u, "organization"));
    if (!js(u, "rating").empty()) p.f("Rating", js(u, "rating") + " \xc2\xb7 " + js(u, "rank") + " (best " + js(u, "maxRating") + " \xc2\xb7 " + js(u, "maxRank") + ")");
    p.f("Friend of", jn(u, "friendOfCount"));
    p.f("Contribution", js(u, "contribution"));
    p.f("Registered", ts_day(ji(u, "registrationTimeSeconds")));
    p.f("Last online", ts_day(ji(u, "lastOnlineTimeSeconds")));
    return done(res, p, {{"Codeforces profile", p.url}});
}

// ── LeetCode ─────────────────────────────────────────────────────────────────
ResultPtr leetcode(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("leetcode", "LeetCode profile", t, "username \xe2\x86\x92 name, country, company, school, links, problems solved");
    if (t.empty()) return not_found(res, "LeetCode", "leetcode", t, "Give a LeetCode username.");
    json j;
    {
        Spinner sp("leetcode.com");
        j = post_json("https://leetcode.com/graphql", {{"query", "query($u:String!){matchedUser(username:$u){username githubUrl twitterUrl linkedinUrl profile{realName userAvatar countryName ranking aboutMe websites company school skillTags reputation}submitStats{acSubmissionNum{difficulty count}}}}"},
                                                       {"variables", {{"u", t}}}});
    }
    const json* u = find_key(j, "matchedUser");
    if (!u || !u->is_object()) return not_found(res, "LeetCode", "leetcode", t, "No LeetCode user is called " + t + ".");
    const json& pr = jv(*u, "profile");
    Profile p{"LeetCode", "leetcode"};
    p.username = js(*u, "username");
    p.name = js(pr, "realName").empty() ? p.username : js(pr, "realName");
    p.url = "https://leetcode.com/u/" + p.username + "/";
    p.avatar_url = js(pr, "userAvatar");
    p.bio = js(pr, "aboutMe");
    p.f("Name", js(pr, "realName"));
    p.f("Username", p.username, p.url);
    p.f("Country", js(pr, "countryName"));
    p.f("Company", js(pr, "company"));
    p.f("School", js(pr, "school"));
    p.f("Global ranking", jn(pr, "ranking"));
    if (pr.contains("websites") && pr["websites"].is_array())
        for (auto& w : pr["websites"]) if (w.is_string()) p.f("Website", w.get<std::string>(), w.get<std::string>());
    p.f("GitHub", js(*u, "githubUrl"), js(*u, "githubUrl"));
    p.f("X / Twitter", js(*u, "twitterUrl"), js(*u, "twitterUrl"));
    p.f("LinkedIn", js(*u, "linkedinUrl"), js(*u, "linkedinUrl"));
    if (const json* ac = find_key(*u, "acSubmissionNum"); ac && ac->is_array()) {
        std::vector<std::string> v;
        for (auto& x : *ac) v.push_back(js(x, "difficulty") + " " + jn(x, "count"));
        p.f("Problems solved", str::join(v, " \xc2\xb7 "));
    }
    return done(res, p, {{"LeetCode profile", p.url}});
}

// ── Speedrun.com ─────────────────────────────────────────────────────────────
ResultPtr speedrun(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("speedrun", "Speedrun.com profile", t, "username \xe2\x86\x92 country, region, linked channels, games run");
    if (t.empty()) return not_found(res, "Speedrun.com", "speedrun", t, "Give a Speedrun.com username.");
    json j;
    { Spinner sp("speedrun.com"); j = http::get_json("https://www.speedrun.com/api/v1/users/" + q(t), 12, OPENH); }
    const json& u = jv(j, "data");
    if (js(u, "id").empty()) return not_found(res, "Speedrun.com", "speedrun", t, "No Speedrun.com user is called " + t + ".");
    Profile p{"Speedrun.com", "speedrun"};
    p.username = u.contains("names") ? js(u["names"], "international") : t;
    p.name = p.username;
    p.url = js(u, "weblink");
    if (u.contains("assets") && u["assets"].is_object() && u["assets"].contains("image")) p.avatar_url = js(u["assets"]["image"], "uri");
    p.f("Username", p.username, p.url);
    p.f("User ID", js(u, "id"));
    p.f("Joined", day_iso(js(u, "signup")));
    if (u.contains("location") && u["location"].is_object()) {
        const json& l = u["location"];
        std::string reg = l.contains("region") && l["region"].is_object() ? js(l["region"]["names"], "international") : "";
        std::string co = l.contains("country") && l["country"].is_object() ? js(l["country"]["names"], "international") : "";
        p.f("Location", reg.empty() ? co : reg);
    }
    p.f("Pronouns", js(u, "pronouns"));
    for (auto [k, label] : std::vector<std::pair<const char*, const char*>>{{"twitch", "Twitch"}, {"youtube", "YouTube"}, {"twitter", "X / Twitter"}, {"speedrunslive", "SpeedRunsLive"}})
        if (u.contains(k) && u[k].is_object()) p.f(label, js(u[k], "uri"), js(u[k], "uri"));
    json pb;
    { Spinner sp("personal bests"); pb = http::get_json("https://www.speedrun.com/api/v1/users/" + js(u, "id") + "/personal-bests?embed=game", 12, OPENH); }
    if (pb.contains("data") && pb["data"].is_array() && !pb["data"].empty()) {
        std::vector<std::string> games;
        for (auto& x : pb["data"]) {
            std::string g = x.contains("game") && x["game"].contains("data") ? js(x["game"]["data"]["names"], "international") : "";
            if (!g.empty() && std::find(games.begin(), games.end(), g) == games.end() && games.size() < 10) games.push_back(g);
        }
        p.f("Personal bests", std::to_string(pb["data"].size()));
        p.f("Games", str::join(games, ", "));
    }
    return done(res, p, {{"Speedrun.com profile", p.url}});
}

// ── Monkeytype ───────────────────────────────────────────────────────────────
ResultPtr monkeytype(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("monkeytype", "Monkeytype profile", t, "username \xe2\x86\x92 typing speed, tests, keyboard, linked accounts");
    if (t.empty()) return not_found(res, "Monkeytype", "monkeytype", t, "Give a Monkeytype username.");
    json j;
    { Spinner sp("monkeytype.com"); j = http::get_json("https://api.monkeytype.com/users/" + q(t) + "/profile", 12, OPENH); }
    const json& u = jv(j, "data");
    if (js(u, "name").empty()) return not_found(res, "Monkeytype", "monkeytype", t, "No Monkeytype user is called " + t + ".");
    Profile p{"Monkeytype", "monkeytype"};
    p.username = js(u, "name");
    p.name = p.username;
    p.url = "https://monkeytype.com/profile/" + p.username;
    p.f("Username", p.username, p.url);
    p.f("Joined", ts_day(ji(u, "addedAt")));
    if (u.contains("typingStats")) {
        const json& s = u["typingStats"];
        p.f("Tests completed", jn(s, "completedTests") + " of " + jn(s, "startedTests") + " started");
        double secs = s.value("timeTyping", 0.0);
        if (secs > 0) p.f("Time typing", std::to_string((long long)(secs / 3600)) + " hours");
    }
    if (u.contains("personalBests") && u["personalBests"].contains("time")) {
        std::vector<std::string> v;
        for (const char* k : {"15", "30", "60", "120"}) {
            const json& a = u["personalBests"]["time"].value(k, json());
            double best = 0;
            if (a.is_array()) for (auto& x : a) best = std::max(best, x.value("wpm", 0.0));
            if (best > 0) v.push_back(std::string(k) + "s: " + std::to_string((int)best) + " wpm");
        }
        p.f("Best speed", str::join(v, " \xc2\xb7 "));
    }
    p.f("Level XP", jn(u, "xp"));
    p.f("Streak", jn(u, "streak").empty() ? "" : jn(u, "streak") + " days");
    if (u.contains("details") && u["details"].is_object()) {
        const json& d = u["details"];
        p.bio = js(d, "bio");
        p.f("Keyboard", js(d, "keyboard"));
        if (d.contains("socialProfiles") && d["socialProfiles"].is_object()) {
            const json& sp = d["socialProfiles"];
            if (!js(sp, "github").empty()) p.f("GitHub", js(sp, "github"), "https://github.com/" + js(sp, "github"));
            if (!js(sp, "twitter").empty()) p.f("X / Twitter", js(sp, "twitter"), "https://x.com/" + js(sp, "twitter"));
            p.f("Website", js(sp, "website"), js(sp, "website"));
        }
    }
    return done(res, p, {{"Monkeytype profile", p.url}});
}

// ── Scratch ──────────────────────────────────────────────────────────────────
ResultPtr scratch(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("scratch", "Scratch profile", t, "username \xe2\x86\x92 joined, country, about me, projects");
    if (t.empty()) return not_found(res, "Scratch", "scratch", t, "Give a Scratch username.");
    json u, pr;
    {
        Spinner sp("scratch.mit.edu");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://api.scratch.mit.edu/users/" + q(t) + "/projects?limit=40", 12, OPENH); });
        u = http::get_json("https://api.scratch.mit.edu/users/" + q(t), 12, OPENH);
        pr = a.get();
    }
    if (js(u, "username").empty()) return not_found(res, "Scratch", "scratch", t, "No Scratch user is called " + t + ".");
    const json& pf = jv(u, "profile");
    Profile p{"Scratch", "scratch"};
    p.username = js(u, "username");
    p.name = p.username;
    p.url = "https://scratch.mit.edu/users/" + p.username + "/";
    if (pf.contains("images")) p.avatar_url = js(pf["images"], "90x90");
    p.bio = js(pf, "bio");
    p.f("Username", p.username, p.url);
    p.f("User ID", jn(u, "id"));
    if (u.contains("history")) p.f("Joined", day_iso(js(u["history"], "joined")));
    p.f("Country", js(pf, "country"));
    p.f("What I'm working on", js(pf, "status"));
    if (u.value("scratchteam", false)) p.f("Scratch Team", "yes (staff)");
    if (pr.is_array() && !pr.empty()) {
        p.f("Shared projects", std::to_string(pr.size()) + (pr.size() >= 40 ? "+" : ""));
        p.f("Latest project", js(pr[0], "title"), "https://scratch.mit.edu/projects/" + jn(pr[0], "id") + "/");
    }
    return done(res, p, {{"Scratch profile", p.url}});
}

// ── OpenStreetMap: who maps where ────────────────────────────────────────────
ResultPtr openstreetmap(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    if (!t.empty() && t[0] == '@') t = t.substr(1);
    auto res = head("osm", "OpenStreetMap mapper", t, "username \xe2\x86\x92 account, edits, the areas they map, editors, active hours");
    if (t.empty()) return not_found(res, "OpenStreetMap", "osm", t, "Give an OpenStreetMap username.");
    json cs;
    { Spinner sp("openstreetmap.org"); cs = http::get_json("https://api.openstreetmap.org/api/0.6/changesets.json?display_name=" + q(t) + "&limit=100", 15, OPENH); }
    if (!cs.contains("changesets") || !cs["changesets"].is_array() || cs["changesets"].empty())
        return not_found(res, "OpenStreetMap", "osm", t, "No OpenStreetMap mapper called " + t + " has public edits.");
    auto& list = cs["changesets"];
    std::string uid = jn(list[0], "uid");
    json ud;
    { Spinner sp("user details"); ud = http::get_json("https://api.openstreetmap.org/api/0.6/user/" + uid + ".json", 12, OPENH); }
    const json& u = jv(ud, "user");
    Profile p{"OpenStreetMap", "osm"};
    p.username = js(list[0], "user");
    p.name = p.username;
    p.url = "https://www.openstreetmap.org/user/" + q(p.username);
    if (u.contains("img") && u["img"].is_object()) p.avatar_url = js(u["img"], "href");
    p.bio = js(u, "description");
    p.f("Username", p.username, p.url);
    p.f("User ID", uid);
    p.f("Account created", day_iso(js(u, "account_created")));
    if (u.contains("changesets")) p.f("Edit sessions (changesets)", jn(u["changesets"], "count"));
    if (u.contains("traces")) p.f("GPS traces", jn(u["traces"], "count"));
    std::map<std::string, int> editors;
    std::map<std::string, std::pair<int, std::pair<double, double>>> areas;
    std::vector<std::string> times;
    for (auto& c : list) {
        if (c.contains("tags") && c["tags"].is_object()) {
            std::string ed = js(c["tags"], "created_by");
            ed = ed.substr(0, ed.find(' '));
            if (!ed.empty()) editors[ed]++;
        }
        times.push_back(js(c, "created_at"));
        if (!c.contains("min_lat") || !c["min_lat"].is_number()) continue;
        double la = (c["min_lat"].get<double>() + c["max_lat"].get<double>()) / 2, lo = (c["min_lon"].get<double>() + c["max_lon"].get<double>()) / 2;
        if (std::fabs(c["max_lat"].get<double>() - c["min_lat"].get<double>()) > 1.0) continue;   // huge boxes say nothing about where
        char key[48];
        snprintf(key, sizeof key, "%.1f,%.1f", std::round(la * 10) / 10, std::round(lo * 10) / 10);
        auto& a = areas[key];
        a.first++;
        a.second = {la, lo};
    }
    p.f("Latest edit", day_iso(js(list[0], "created_at")) + " \xc2\xb7 " + js(jv(list[0], "tags"), "comment"), "https://www.openstreetmap.org/changeset/" + jn(list[0], "id"));
    std::vector<std::string> ev;
    for (auto& [e, n] : editors) ev.push_back(e + " (" + std::to_string(n) + ")");
    p.f("Editors used", str::join(ev, ", "));
    std::vector<std::pair<std::string, std::pair<int, std::pair<double, double>>>> av(areas.begin(), areas.end());
    std::sort(av.begin(), av.end(), [](auto& a, auto& b) { return a.second.first > b.second.first; });
    std::vector<std::pair<std::string, std::string>> pl;
    std::vector<std::tuple<std::string, int, std::string>> merged;   // label, edits, lat,lon
    for (size_t i = 0; i < av.size() && i < 8; i++) {
        double la = av[i].second.second.first, lo = av[i].second.second.second;
        char ll[64];
        snprintf(ll, sizeof ll, "%.4f,%.4f", la, lo);
        std::string label = i < 4 ? reverse_place(la, lo) : "";
        if (label.empty()) label = ll;
        bool same = false;
        for (auto& m : merged) if (std::get<0>(m) == label) { std::get<1>(m) += av[i].second.first; same = true; }
        if (!same) merged.push_back({label, av[i].second.first, ll});
    }
    for (size_t i = 0; i < merged.size() && i < 5; i++) {
        auto& [label, n, ll] = merged[i];
        p.f(i == 0 ? "Maps most around" : "Also maps around", label + " \xc2\xb7 " + std::to_string(n) + " of the last " + std::to_string(list.size()) + " edits",
            "https://www.openstreetmap.org/#map=13/" + str::replace_all(ll, ",", "/"));
        pl.push_back({"OSM edits: " + label, ll});
    }
    if (!times.empty()) {
        int hours[24] = {0};
        for (auto& tm : times) if (tm.size() >= 13) hours[std::atoi(tm.substr(11, 2).c_str()) % 24]++;
        int best = 0;
        for (int h = 0; h < 24; h++) if (hours[h] > hours[best]) best = h;
        p.f("Busiest hour (UTC)", std::to_string(best) + ":00 \xc2\xb7 " + std::to_string(hours[best]) + " of " + std::to_string(times.size()) + " edits");
    }
    profile_out(res, p);
    for (auto& x : pl) res->places.push_back(x);
    if (!pl.empty()) res->note("Mappers mostly edit near home, work or places they travel: the busiest area is a strong location hint, not proof.", DIM);
    res->pivots({{"OSM profile", p.url}, {"Edit history", "https://www.openstreetmap.org/user/" + q(p.username) + "/history"}, {"HDYC statistics", "https://hdyc.neis-one.org/?" + q(p.username)}});
    return res;
}

// ── Gravatar ─────────────────────────────────────────────────────────────────
ResultPtr gravatar(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("gravatar", "Gravatar profile", t, "username \xe2\x86\x92 name, job, company, location, verified accounts");
    if (t.empty()) return not_found(res, "Gravatar", "gravatar", t, "Give a Gravatar username.");
    http::Resp r;
    { Spinner sp("gravatar.com"); r = http::get("https://api.gravatar.com/v3/profiles/" + q(t), 12, 400'000, OPENH); }
    json u = r.ok() ? r.js() : json();
    if (js(u, "profile_url").empty()) { std::string w = why_down(r, "Gravatar"); return not_found(res, "Gravatar", "gravatar", t, w.empty() ? "No Gravatar profile is called " + t + "." : w); }
    Profile p{"Gravatar", "gravatar"};
    p.username = t;
    p.name = js(u, "display_name").empty() ? t : js(u, "display_name");
    p.url = js(u, "profile_url");
    p.avatar_url = js(u, "avatar_url") + "?s=400";
    p.bio = js(u, "description");
    p.f("Name", js(u, "display_name"));
    p.f("Profile", p.url, p.url);
    p.f("Job", js(u, "job_title"));
    p.f("Company", js(u, "company"));
    p.f("Location", js(u, "location"), js(u, "location").empty() ? "" : "omnisight://satview/" + http::q(js(u, "location")));
    p.f("Pronouns", js(u, "pronouns"));
    p.f("Avatar hash", js(u, "hash"));
    if (u.contains("verified_accounts") && u["verified_accounts"].is_array())
        for (auto& a : u["verified_accounts"]) if (!a.value("is_hidden", false)) p.f("Verified " + js(a, "service_label"), js(a, "url"), js(a, "url"));
    return done(res, p, {{"Gravatar profile", p.url}});
}

// ── Wattpad ──────────────────────────────────────────────────────────────────
ResultPtr wattpad(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("wattpad", "Wattpad profile", t, "username \xe2\x86\x92 name, joined, location, stories, linked accounts");
    if (t.empty()) return not_found(res, "Wattpad", "wattpad", t, "Give a Wattpad username.");
    json u;
    {
        Spinner sp("wattpad.com");
        u = http::get_json("https://www.wattpad.com/api/v3/users/" + q(t) + "?fields=username,name,avatar,description,createDate,location,numStoriesPublished,numFollowers,numFollowing,numLists,website,facebook,twitter,verified,gender,isPrivate",
                           12, BROWSER);
    }
    if (js(u, "username").empty()) return not_found(res, "Wattpad", "wattpad", t, "No Wattpad user is called " + t + ".");
    Profile p{"Wattpad", "wattpad"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = "https://www.wattpad.com/user/" + p.username;
    p.avatar_url = js(u, "avatar");
    p.bio = strip_tags(js(u, "description"));
    p.f("Name", js(u, "name"));
    p.f("Username", p.username, p.url);
    p.f("Joined", day_iso(js(u, "createDate")));
    p.f("Location", js(u, "location"));
    p.f("Stories published", jn(u, "numStoriesPublished"));
    p.f("Followers", jn(u, "numFollowers"));
    p.f("Following", jn(u, "numFollowing"));
    p.f("Website", js(u, "website"), js(u, "website"));
    if (!js(u, "facebook").empty()) p.f("Facebook", js(u, "facebook"), "https://facebook.com/" + js(u, "facebook"));
    if (!js(u, "twitter").empty()) p.f("X / Twitter", js(u, "twitter"), "https://x.com/" + js(u, "twitter"));
    if (u.value("verified", false)) p.f("Verified", "yes");
    if (u.value("isPrivate", false)) p.f("Private", "yes");
    return done(res, p, {{"Wattpad profile", p.url}});
}

// ── Mixcloud ─────────────────────────────────────────────────────────────────
ResultPtr mixcloud(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("mixcloud", "Mixcloud profile", t, "username \xe2\x86\x92 name, city, country, bio, uploads");
    if (t.empty()) return not_found(res, "Mixcloud", "mixcloud", t, "Give a Mixcloud username.");
    json u;
    { Spinner sp("mixcloud.com"); u = http::get_json("https://api.mixcloud.com/" + q(t) + "/?metadata=0", 12, OPENH); }
    if (js(u, "username").empty()) return not_found(res, "Mixcloud", "mixcloud", t, "No Mixcloud user is called " + t + ".");
    Profile p{"Mixcloud", "mixcloud"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = js(u, "url");
    if (u.contains("pictures")) p.avatar_url = js(u["pictures"], "large");
    p.bio = js(u, "biog");
    p.f("Name", js(u, "name"));
    p.f("Username", p.username, p.url);
    p.f("Location", js(u, "city") + (js(u, "city").empty() || js(u, "country").empty() ? "" : ", ") + js(u, "country"));
    p.f("Joined", day_iso(js(u, "created_time")));
    p.f("Uploads", jn(u, "cloudcast_count"));
    p.f("Followers", jn(u, "follower_count"));
    p.f("Following", jn(u, "following_count"));
    if (u.value("is_pro", false)) p.f("Plan", "Pro");
    return done(res, p, {{"Mixcloud profile", p.url}});
}

// ── Lobsters ─────────────────────────────────────────────────────────────────
ResultPtr lobsters(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("lobsters", "Lobsters profile", t, "username \xe2\x86\x92 joined, karma, invited by, linked accounts");
    if (t.empty()) return not_found(res, "Lobsters", "lobsters", t, "Give a Lobsters username.");
    json u;
    { Spinner sp("lobste.rs"); u = http::get_json("https://lobste.rs/~" + q(t) + ".json", 12, OPENH); }
    if (js(u, "username").empty()) return not_found(res, "Lobsters", "lobsters", t, "No Lobsters user is called " + t + ".");
    Profile p{"Lobsters", "lobsters"};
    p.username = js(u, "username");
    p.name = p.username;
    p.url = "https://lobste.rs/~" + p.username;
    p.avatar_url = js(u, "avatar_url");
    if (str::starts(p.avatar_url, "/")) p.avatar_url = "https://lobste.rs" + p.avatar_url;
    p.bio = strip_tags(js(u, "about"));
    p.f("Username", p.username, p.url);
    p.f("Joined", day_iso(js(u, "created_at")));
    p.f("Karma", jn(u, "karma"));
    if (!js(u, "invited_by_user").empty()) p.f("Invited by", js(u, "invited_by_user"), "https://lobste.rs/~" + js(u, "invited_by_user"));
    if (!js(u, "github_username").empty()) p.f("GitHub", js(u, "github_username"), "https://github.com/" + js(u, "github_username"));
    if (!js(u, "mastodon_username").empty()) p.f("Mastodon", js(u, "mastodon_username") + "@" + js(u, "mastodon_instance"));
    if (u.value("is_admin", false) || u.value("is_moderator", false)) p.f("Role", u.value("is_admin", false) ? "admin" : "moderator");
    return done(res, p, {{"Lobsters profile", p.url}});
}

// ── Docker Hub ───────────────────────────────────────────────────────────────
ResultPtr dockerhub(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("docker", "Docker Hub account", t, "username \xe2\x86\x92 name, company, location, joined, images and pulls");
    if (t.empty()) return not_found(res, "Docker Hub", "docker", t, "Give a Docker Hub username or organisation.");
    json u, rp;
    {
        Spinner sp("hub.docker.com");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://hub.docker.com/v2/repositories/" + q(t) + "/?page_size=100&ordering=-pull_count", 15, OPENH); });
        u = http::get_json("https://hub.docker.com/v2/users/" + q(t) + "/", 12, OPENH);
        if (js(u, "id").empty()) u = http::get_json("https://hub.docker.com/v2/orgs/" + q(t) + "/", 12, OPENH);
        rp = a.get();
    }
    if (js(u, "id").empty()) return not_found(res, "Docker Hub", "docker", t, "No Docker Hub account is called " + t + ".");
    Profile p{"Docker Hub", "docker"};
    p.username = js(u, "username").empty() ? js(u, "orgname") : js(u, "username");
    if (p.username.empty()) p.username = t;
    p.name = js(u, "full_name").empty() ? p.username : js(u, "full_name");
    p.url = "https://hub.docker.com/u/" + p.username;
    p.avatar_url = js(u, "gravatar_url");
    p.f("Name", js(u, "full_name"));
    p.f("Username", p.username, p.url);
    p.f("Type", js(u, "type"));
    p.f("Company", js(u, "company"));
    p.f("Location", js(u, "location"));
    p.f("Website", js(u, "profile_url"), js(u, "profile_url"));
    p.f("Joined", day_iso(js(u, "date_joined")));
    if (rp.contains("results") && rp["results"].is_array() && !rp["results"].empty()) {
        long long pulls = 0;
        std::vector<std::string> top;
        for (auto& x : rp["results"]) { pulls += ji(x, "pull_count"); if (top.size() < 8) top.push_back(js(x, "name")); }
        p.f("Images", jn(rp, "count"));
        p.f("Total pulls", str::fmt_int(pulls) + (ji(rp, "count") > 100 ? "+" : ""));
        p.f("Most pulled", str::join(top, ", "));
        p.f("Last updated image", js(rp["results"][0], "name") + " \xc2\xb7 " + day_iso(js(rp["results"][0], "last_updated")));
    }
    return done(res, p, {{"Docker Hub profile", p.url}});
}

// ── Sketchfab ────────────────────────────────────────────────────────────────
ResultPtr sketchfab(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("sketchfab", "Sketchfab profile", t, "username \xe2\x86\x92 name, location, 3D models, followers, links");
    if (t.empty()) return not_found(res, "Sketchfab", "sketchfab", t, "Give a Sketchfab username.");
    json j;
    { Spinner sp("sketchfab.com"); j = http::get_json("https://api.sketchfab.com/v3/users?username=" + q(t), 12, OPENH); }
    const json* u = nullptr;
    if (j.contains("results") && j["results"].is_array())
        for (auto& x : j["results"]) if (str::lower(js(x, "username")) == str::lower(t)) { u = &x; break; }
    if (!u) return not_found(res, "Sketchfab", "sketchfab", t, "No Sketchfab user is called " + t + ".");
    Profile p{"Sketchfab", "sketchfab"};
    p.username = js(*u, "username");
    p.name = js(*u, "displayName").empty() ? p.username : js(*u, "displayName");
    p.url = js(*u, "profileUrl");
    if (u->contains("avatar") && (*u)["avatar"].contains("images") && (*u)["avatar"]["images"].is_array() && !(*u)["avatar"]["images"].empty())
        p.avatar_url = js((*u)["avatar"]["images"].back(), "url");
    p.bio = js(*u, "biography");
    p.f("Name", js(*u, "displayName"));
    p.f("Username", p.username, p.url);
    p.f("Account", js(*u, "account"));
    p.f("Location", js(*u, "city") + (js(*u, "city").empty() || js(*u, "country").empty() ? "" : ", ") + js(*u, "country"));
    p.f("Joined", day_iso(js(*u, "dateJoined")));
    p.f("3D models", jn(*u, "modelCount"));
    p.f("Followers", jn(*u, "followerCount"));
    p.f("Website", js(*u, "website"), js(*u, "website"));
    for (auto [k, label] : std::vector<std::pair<const char*, const char*>>{{"twitterUsername", "X / Twitter"}, {"facebookUsername", "Facebook"}, {"linkedinUsername", "LinkedIn"},
                                                                             {"instagramUsername", "Instagram"}, {"artstationUsername", "ArtStation"}, {"youtubeUsername", "YouTube"}})
        p.f(label, js(*u, k));
    return done(res, p, {{"Sketchfab profile", p.url}});
}

// ── AniList ──────────────────────────────────────────────────────────────────
ResultPtr anilist(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("anilist", "AniList profile", t, "username \xe2\x86\x92 joined, about, anime and manga stats, favourites");
    if (t.empty()) return not_found(res, "AniList", "anilist", t, "Give an AniList username.");
    json j;
    {
        Spinner sp("anilist.co");
        j = post_json("https://graphql.anilist.co", {{"query", "query($n:String){User(name:$n){id name about createdAt updatedAt siteUrl avatar{large} statistics{anime{count minutesWatched meanScore} manga{count chaptersRead}} favourites{anime{nodes{title{romaji}}} characters{nodes{name{full}}}}}}"},
                                                      {"variables", {{"n", t}}}});
    }
    const json* u = find_key(j, "User");
    if (!u || !u->is_object() || js(*u, "name").empty()) return not_found(res, "AniList", "anilist", t, "No AniList user is called " + t + ".");
    Profile p{"AniList", "anilist"};
    p.username = js(*u, "name");
    p.name = p.username;
    p.url = js(*u, "siteUrl");
    if (u->contains("avatar") && (*u)["avatar"].is_object()) p.avatar_url = js((*u)["avatar"], "large");
    p.bio = strip_tags(js(*u, "about"));
    p.f("Username", p.username, p.url);
    p.f("User ID", jn(*u, "id"));
    p.f("Joined", ts_day(ji(*u, "createdAt")));
    p.f("Last active", ts_day(ji(*u, "updatedAt")));
    if (const json* st = find_key(*u, "statistics")) {
        const json& a = jv(*st, "anime");
        const json& m = jv(*st, "manga");
        if (!jn(a, "count").empty()) p.f("Anime", jn(a, "count") + " titles \xc2\xb7 " + std::to_string(ji(a, "minutesWatched") / 1440) + " days watched");
        if (!jn(m, "count").empty()) p.f("Manga", jn(m, "count") + " titles \xc2\xb7 " + jn(m, "chaptersRead") + " chapters");
    }
    if (const json* fa = find_key(*u, "favourites")) {
        std::vector<std::string> v;
        if (fa->contains("anime") && (*fa)["anime"].contains("nodes"))
            for (auto& n : (*fa)["anime"]["nodes"]) if (v.size() < 6) v.push_back(js(jv(n, "title"), "romaji"));
        p.f("Favourite anime", str::join(v, ", "));
    }
    return done(res, p, {{"AniList profile", p.url}});
}

// ── Wikipedia / Wikimedia (one global account) ───────────────────────────────
ResultPtr wikipedia(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    if (str::starts(str::lower(t), "user:")) t = t.substr(5);
    auto res = head("wikipedia", "Wikipedia editor", t, "username \xe2\x86\x92 global account, home wiki, edits per wiki, groups, joined");
    if (t.empty()) return not_found(res, "Wikipedia", "wikipedia", t, "Give a Wikipedia username.");
    http::Resp r;
    {
        Spinner sp("meta.wikimedia.org");
        r = http::get("https://meta.wikimedia.org/w/api.php?action=query&meta=globaluserinfo&guiuser=" + q(t) + "&guiprop=merged%7Ceditcount%7Cgroups&format=json&formatversion=2",
                      15, 2'000'000, OPENH);
    }
    json j = r.ok() ? r.js() : json();
    const json* g = find_key(j, "globaluserinfo");
    if (!g || g->contains("missing") || js(*g, "name").empty()) { std::string w = why_down(r, "Wikimedia"); return not_found(res, "Wikipedia", "wikipedia", t, w.empty() ? "No Wikimedia account is called " + t + "." : w); }
    Profile p{"Wikipedia", "wikipedia"};
    p.username = js(*g, "name");
    p.name = p.username;
    std::string home = js(*g, "home");
    p.url = "https://meta.wikimedia.org/wiki/Special:CentralAuth/" + q(p.username);
    p.f("Username", p.username, "https://en.wikipedia.org/wiki/User:" + q(p.username));
    p.f("Global account since", day_iso(js(*g, "registration")));
    p.f("Home wiki", home);
    p.f("Total edits", jn(*g, "editcount"));
    if (g->contains("groups") && (*g)["groups"].is_array() && !(*g)["groups"].empty()) {
        std::vector<std::string> v;
        for (auto& x : (*g)["groups"]) if (x.is_string()) v.push_back(x.get<std::string>());
        p.f("Global groups", str::join(v, ", "));
    }
    if (g->contains("merged") && (*g)["merged"].is_array()) {
        std::vector<std::pair<long long, std::string>> w;
        for (auto& m : (*g)["merged"]) if (ji(m, "editcount") > 0) w.push_back({ji(m, "editcount"), js(m, "wiki")});
        std::sort(w.rbegin(), w.rend());
        p.f("Wikis with an account", std::to_string((*g)["merged"].size()));
        std::vector<std::string> top;
        for (auto& [n, wk] : w) if (top.size() < 8) top.push_back(wk + " (" + str::fmt_int(n) + ")");
        p.f("Most edits on", str::join(top, ", "));
    }
    return done(res, p, {{"CentralAuth", p.url}, {"Contributions (English)", "https://en.wikipedia.org/wiki/Special:Contributions/" + q(p.username)},
                         {"XTools edit counter", "https://xtools.wmcloud.org/ec/en.wikipedia.org/" + q(p.username)}});
}

// ── TryHackMe ────────────────────────────────────────────────────────────────
ResultPtr tryhackme(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("tryhackme", "TryHackMe profile", t, "username \xe2\x86\x92 rank, level, rooms, badges, country, links");
    if (t.empty()) return not_found(res, "TryHackMe", "tryhackme", t, "Give a TryHackMe username.");
    http::Resp r;
    { Spinner sp("tryhackme.com"); r = http::get("https://tryhackme.com/api/v2/public-profile?username=" + q(t), 12, 600'000, JSONH); }
    json j = r.ok() ? r.js() : json();
    const json& u = jv(j, "data");
    if (js(u, "username").empty()) { std::string w = why_down(r, "TryHackMe"); return not_found(res, "TryHackMe", "tryhackme", t, w.empty() ? "No TryHackMe user is called " + t + "." : w); }
    Profile p{"TryHackMe", "tryhackme"};
    p.username = js(u, "username");
    p.name = p.username;
    p.url = "https://tryhackme.com/p/" + p.username;
    p.avatar_url = js(u, "avatar");
    p.bio = js(u, "about");
    p.f("Username", p.username, p.url);
    p.f("Rank", jn(u, "rank"));
    p.f("Level", jn(u, "level"));
    p.f("Rooms completed", jn(u, "completedRoomsNumber"));
    p.f("Badges", jn(u, "badgesNumber"));
    p.f("Country", str::upper(js(u, "country")));
    p.f("Joined", day_iso(js(u, "dateSignUp")));
    if (!js(u, "githubUsername").empty()) p.f("GitHub", js(u, "githubUsername"), "https://github.com/" + js(u, "githubUsername"));
    if (!js(u, "linkedInUsername").empty()) p.f("LinkedIn", js(u, "linkedInUsername"), "https://www.linkedin.com/in/" + js(u, "linkedInUsername"));
    if (!js(u, "twitterUsername").empty()) p.f("X / Twitter", js(u, "twitterUsername"), "https://x.com/" + js(u, "twitterUsername"));
    p.f("Website", js(u, "personalWebsite"), js(u, "personalWebsite"));
    return done(res, p, {{"TryHackMe profile", p.url}});
}

// ── Medium ───────────────────────────────────────────────────────────────────
ResultPtr medium(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("medium", "Medium writer", t, "username \xe2\x86\x92 name, latest stories and their topics");
    if (t.empty()) return not_found(res, "Medium", "medium", t, "Give a Medium username.");
    http::Resp r;
    { Spinner sp("medium.com"); r = http::get("https://medium.com/feed/@" + q(t), 12, 2'000'000, BROWSER); }
    static const std::regex TITLE(R"(<title><!\[CDATA\[(.*?)\]\]></title>)"), DATE(R"(<pubDate>(.*?)</pubDate>)"), CAT(R"(<category><!\[CDATA\[(.*?)\]\]></category>)"),
        LINK(R"(<link>(https://medium\.com/[^<]+)</link>)"), IMG(R"(<url>(https://[^<]+)</url>)");
    std::smatch m;
    if (!r.ok() || !std::regex_search(r.body, m, TITLE)) { std::string w = why_down(r, "Medium"); return not_found(res, "Medium", "medium", t, w.empty() ? "No Medium writer is called @" + t + "." : w); }
    std::string ch = m[1].str();
    Profile p{"Medium", "medium"};
    p.username = t;
    p.name = str::starts(ch, "Stories by ") ? ch.substr(11, ch.find(" on Medium") - 11) : ch;
    p.url = "https://medium.com/@" + t;
    if (std::regex_search(r.body, m, IMG)) p.avatar_url = m[1].str();
    p.f("Name", p.name);
    p.f("Username", "@" + t, p.url);
    std::vector<std::string> titles, dates;
    std::map<std::string, int> cats;
    for (auto it = std::sregex_iterator(r.body.begin(), r.body.end(), TITLE); it != std::sregex_iterator(); ++it) titles.push_back((*it)[1].str());
    for (auto it = std::sregex_iterator(r.body.begin(), r.body.end(), DATE); it != std::sregex_iterator(); ++it) dates.push_back((*it)[1].str());
    for (auto it = std::sregex_iterator(r.body.begin(), r.body.end(), CAT); it != std::sregex_iterator(); ++it) cats[(*it)[1].str()]++;
    if (titles.size() > 1) {
        p.f("Recent stories", std::to_string(titles.size() - 1));
        p.f("Latest story", titles[1] + (dates.empty() ? "" : " \xc2\xb7 " + dates[0].substr(0, 16)));
    }
    std::vector<std::pair<int, std::string>> cv;
    for (auto& [c, n] : cats) cv.push_back({n, c});
    std::sort(cv.rbegin(), cv.rend());
    std::vector<std::string> top;
    for (auto& [n, c] : cv) if (top.size() < 8) top.push_back(c);
    p.f("Writes about", str::join(top, ", "));
    return done(res, p, {{"Medium profile", p.url}});
}

// ── SoundCloud ───────────────────────────────────────────────────────────────
ResultPtr soundcloud(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("soundcloud", "SoundCloud profile", t, "username \xe2\x86\x92 name, city, country, tracks, followers, joined");
    if (t.empty()) return not_found(res, "SoundCloud", "soundcloud", t, "Give a SoundCloud username.");
    http::Resp r;
    { Spinner sp("soundcloud.com"); r = http::get("https://soundcloud.com/" + q(t), 15, 3'000'000, BROWSER); }
    json u;
    size_t a = r.body.find("window.__sc_hydration = ");
    if (a != npos) {
        size_t s0 = a + 24, e = r.body.find(";</script>", s0);
        json h = json::parse(r.body.substr(s0, e == npos ? std::string::npos : e - s0), nullptr, false);
        if (h.is_array()) for (auto& x : h) if (js(x, "hydratable") == "user") u = jv(x, "data");
    }
    if (js(u, "permalink").empty()) { std::string w = why_down(r, "SoundCloud"); return not_found(res, "SoundCloud", "soundcloud", t, w.empty() ? "No SoundCloud user is called " + t + "." : w); }
    Profile p{"SoundCloud", "soundcloud"};
    p.username = js(u, "permalink");
    p.name = js(u, "full_name").empty() ? js(u, "username") : js(u, "full_name");
    p.url = js(u, "permalink_url");
    p.avatar_url = str::replace_all(js(u, "avatar_url"), "-large.", "-t500x500.");
    p.bio = js(u, "description");
    p.f("Name", js(u, "full_name"));
    p.f("Display name", js(u, "username"));
    p.f("Username", p.username, p.url);
    p.f("User ID", jn(u, "id"));
    p.f("Location", js(u, "city") + (js(u, "city").empty() || js(u, "country_code").empty() ? "" : ", ") + js(u, "country_code"));
    p.f("Joined", day_iso(js(u, "created_at")));
    p.f("Tracks", jn(u, "track_count"));
    p.f("Playlists", jn(u, "playlist_count"));
    p.f("Followers", jn(u, "followers_count"));
    p.f("Following", jn(u, "followings_count"));
    p.f("Likes", jn(u, "likes_count"));
    if (u.value("verified", false)) p.f("Verified", "yes");
    return done(res, p, {{"SoundCloud profile", p.url}});
}

// ── Bitbucket ────────────────────────────────────────────────────────────────
ResultPtr bitbucket(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("bitbucket", "Bitbucket workspace", t, "workspace \xe2\x86\x92 name, public repositories, languages");
    if (t.empty()) return not_found(res, "Bitbucket", "bitbucket", t, "Give a Bitbucket workspace or username.");
    json w, rp;
    {
        Spinner sp("bitbucket.org");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://api.bitbucket.org/2.0/repositories/" + q(t) + "?pagelen=50&sort=-updated_on", 15, OPENH); });
        w = http::get_json("https://api.bitbucket.org/2.0/workspaces/" + q(t), 12, OPENH);
        rp = a.get();
    }
    if (js(w, "slug").empty()) return not_found(res, "Bitbucket", "bitbucket", t, "No Bitbucket workspace is called " + t + ".");
    Profile p{"Bitbucket", "bitbucket"};
    p.username = js(w, "slug");
    p.name = js(w, "name").empty() ? p.username : js(w, "name");
    p.url = "https://bitbucket.org/" + p.username + "/";
    p.f("Name", js(w, "name"));
    p.f("Workspace", p.username, p.url);
    p.f("Created", day_iso(js(w, "created_on")));
    if (rp.contains("values") && rp["values"].is_array() && !rp["values"].empty()) {
        std::map<std::string, int> langs;
        for (auto& x : rp["values"]) if (!js(x, "language").empty()) langs[js(x, "language")]++;
        std::vector<std::string> ls;
        for (auto& [l, c] : langs) ls.push_back(l + " (" + std::to_string(c) + ")");
        p.f("Public repositories", jn(rp, "size").empty() ? std::to_string(rp["values"].size()) : jn(rp, "size"));
        p.f("Languages", str::join(ls, ", "));
        p.f("Latest repository", js(rp["values"][0], "full_name") + " \xc2\xb7 " + day_iso(js(rp["values"][0], "updated_on")), "https://bitbucket.org/" + js(rp["values"][0], "full_name"));
    }
    return done(res, p, {{"Bitbucket workspace", p.url}});
}

// ── Open Graph-only profiles ─────────────────────────────────────────────────
ResultPtr aboutme(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    return og_profile("aboutme", "about.me", t, "https://about.me/" + q(t), "about.me", "username \xe2\x86\x92 name, headline, location");
}
ResultPtr untappd(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    return og_profile("untappd", "Untappd", t, "https://untappd.com/user/" + q(t), "Untappd", "username \xe2\x86\x92 name, check-in activity");
}
ResultPtr flickr(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    return og_profile("flickr", "Flickr", t, "https://www.flickr.com/people/" + q(t) + "/", "", "username \xe2\x86\x92 name, about, photos (check their location data)");
}
ResultPtr vimeo(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    return og_profile("vimeo", "Vimeo", t, "https://vimeo.com/" + q(t), "", "username \xe2\x86\x92 name, about, videos");
}
ResultPtr pastebin(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    return og_profile("pastebin", "Pastebin", t, "https://pastebin.com/u/" + q(t), "Pastebin.com", "username \xe2\x86\x92 public pastes");
}
