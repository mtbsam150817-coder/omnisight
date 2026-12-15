// ReconX — more platforms for the Platforms module (included by recon.cpp inside namespace mod).
// Every lookup uses only what the platform shows the public: its own public API or the public
// profile page. Contact details (phone, email) are shown only when the account itself publishes
// them, e.g. an Instagram business contact button or a Facebook page's contact info.
namespace {

const std::vector<std::pair<std::string, std::string>> JSONH = {
    {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36"},
    {"Accept", "application/json, text/plain, */*"},
    {"Accept-Language", "en-US,en;q=0.9"}};

std::string meta_of(const std::string& html, const std::string& name) {
    std::string low = str::lower(html.substr(0, 600'000));
    for (const char* qq : {"\"", "'"}) {
        for (const char* attr : {"property=", "name=", "itemprop="}) {
            size_t p = low.find(std::string(attr) + qq + name + qq);
            if (p == npos) continue;
            size_t ts = low.rfind('<', p), te = low.find('>', p);
            if (ts == npos || te == npos) continue;
            std::string tag = html.substr(ts, te - ts), lt = str::lower(tag);
            size_t c = lt.find("content=");
            if (c == npos || c + 9 > tag.size()) continue;
            char qc = tag[c + 8];
            if (qc != '"' && qc != '\'') continue;
            size_t e = tag.find(qc, c + 9);
            if (e == npos) continue;
            return str::squash(str::html_unesc(tag.substr(c + 9, e - c - 9)));
        }
    }
    return "";
}
// The JSON inside <script id="..."> on Next.js and similar pages.
json script_json(const std::string& html, const std::string& id) {
    size_t a = html.find("id=\"" + id + "\"");
    size_t b = a == npos ? npos : html.find('>', a);
    size_t c = b == npos ? npos : html.find("</script>", b);
    if (c == npos) return json();
    return json::parse(html.substr(b + 1, c - b - 1), nullptr, false);
}
// "key":"value" anywhere in a page, JSON-unescaped.
std::string jstr_in(const std::string& body, const std::string& key, size_t from = 0) {
    std::string needle = "\"" + key + "\":\"";
    size_t p = body.find(needle, from);
    if (p == npos) return "";
    p += needle.size();
    size_t e = p;
    while (e < body.size() && body[e] != '"') e += body[e] == '\\' ? 2 : 1;
    json v = json::parse("\"" + body.substr(p, e - p) + "\"", nullptr, false);
    return v.is_string() ? v.get<std::string>() : "";
}
// First object anywhere in j that has key k.
const json* find_key(const json& j, const std::string& k, int depth = 0) {
    if (depth > 40) return nullptr;
    if (j.is_object()) {
        auto it = j.find(k);
        if (it != j.end()) return &*it;
        for (auto& v : j) if (auto r = find_key(v, k, depth + 1)) return r;
    } else if (j.is_array()) {
        for (auto& v : j) if (auto r = find_key(v, k, depth + 1)) return r;
    }
    return nullptr;
}
std::string text_of(const json* j) {   // YouTube-style {simpleText} / {content} / {runs:[{text}]}
    if (!j) return "";
    if (j->is_string()) return j->get<std::string>();
    if (!j->is_object()) return "";
    if (j->contains("simpleText")) return js(*j, "simpleText");
    if (j->contains("content")) return js(*j, "content");
    std::string s;
    if (j->contains("runs") && (*j)["runs"].is_array()) for (auto& r : (*j)["runs"]) s += js(r, "text");
    return s;
}
std::string html_text(const std::string& h) {
    return str::squash(str::html_unesc(str::strip_tags(str::replace_all(str::replace_all(h, "<br>", "\n"), "</p><p>", "\n"))));
}
std::string when(long long t) { return t > 0 ? utc((time_t)t) : ""; }
std::string yesno(bool b) { return b ? "Yes" : "No"; }
std::string pct(long long a, long long all) { return all > 0 ? std::to_string((int)(a * 100.0 / all + 0.5)) + "%" : ""; }
bool is_phone(const std::string& s) {
    int d = 0;
    for (char c : s) {
        if (isdigit((unsigned char)c)) d++;
        else if (!strchr("+ -().", c)) return false;
    }
    return d >= 7 && d <= 15;
}
bool looks_email(const std::string& s) {
    static const std::regex re("^[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}$");
    return s.size() < 120 && std::regex_match(s, re);
}
ResultPtr head(const char* kind, const std::string& title, const std::string& t, const std::string& what) {
    banner(title, t, what);
    return std::make_shared<Result>(kind, t);
}
std::string why_down(const http::Resp& r, const std::string& site) {
    if (r.status == 404) return "";
    if (r.status == 429) return site + " is rate-limiting this connection; try again in a minute.";
    if (r.status == 401 || r.status == 403) return site + " refused the request (HTTP " + std::to_string(r.status) + "); it may need a sign-in from this network.";
    if (!r.status) return site + " did not answer (" + r.error + ").";
    return "";
}

}  // namespace

// ── Chess.com ─────────────────────────────────────────────────────────────────
ResultPtr chesscom(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    if (str::starts(t, "member/")) t = t.substr(7);
    auto res = head("chess", "Chess.com player", t, "username \xe2\x86\x92 ratings, records, joined, last online, clubs");
    if (t.empty()) return not_found(res, "Chess.com", "chess", t, "Give a Chess.com username.");
    std::string base = "https://api.chess.com/pub/player/" + q(t);
    json u, st, clubs, arch, tourn;
    http::Resp ur;
    {
        Spinner sp("api.chess.com");
        auto a = std::async(std::launch::async, [&] { return http::get_json(base + "/stats", 12, JSONH); });
        auto b = std::async(std::launch::async, [&] { return http::get_json(base + "/clubs", 12, JSONH); });
        auto c = std::async(std::launch::async, [&] { return http::get_json(base + "/games/archives", 12, JSONH); });
        auto d = std::async(std::launch::async, [&] { return http::get_json(base + "/tournaments", 12, JSONH); });
        ur = http::get(base, 12, 400'000, JSONH);
        u = ur.ok() ? ur.js() : json();
        st = a.get(), clubs = b.get(), arch = c.get(), tourn = d.get();
    }
    if (js(u, "username").empty()) {
        std::string w = why_down(ur, "Chess.com");
        return not_found(res, "Chess.com", "chess", t, w.empty() ? "No Chess.com player is called " + t + "." : w);
    }
    Profile p{"Chess.com", "chess"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = js(u, "url");
    p.avatar_url = js(u, "avatar");
    if (!js(u, "title").empty()) p.f("Title", js(u, "title"));
    p.f("Name", js(u, "name"));
    p.f("Username", "@" + p.username, p.url);
    p.f("Player ID", num(u.value("player_id", json())));
    std::string cc = js(u, "country");
    if (!cc.empty()) p.f("Country", cc.substr(cc.rfind('/') + 1));
    p.f("Location", js(u, "location"));
    p.f("Joined", day(ji(u, "joined")));
    p.f("Last online", when(ji(u, "last_online")));
    p.f("Followers", num(u.value("followers", json())));
    p.f("Account status", js(u, "status"));
    p.f("League", js(u, "league"));
    if (jb(u, "verified")) p.f("Verified", "Yes");
    if (jb(u, "is_streamer")) p.f("Streamer", js(u, "twitch_url").empty() ? "Yes" : js(u, "twitch_url"), js(u, "twitch_url"));
    if (ji(u, "fide")) p.f("FIDE rating", num(u["fide"]));
    struct M { const char* key; const char* label; };
    long long games = 0;
    for (M m : {M{"chess_rapid", "Rapid"}, M{"chess_blitz", "Blitz"}, M{"chess_bullet", "Bullet"}, M{"chess_daily", "Daily"}, M{"chess960_daily", "Daily 960"}}) {
        const json& g = jo(st, m.key);
        if (!g.is_object()) continue;
        long long cur = ji(jo(g, "last"), "rating"), best = ji(jo(g, "best"), "rating");
        const json& rec = jo(g, "record");
        long long w = ji(rec, "win"), l = ji(rec, "loss"), d = ji(rec, "draw");
        games += w + l + d;
        std::string v = std::to_string(cur);
        if (best) v += " (best " + std::to_string(best) + (ji(jo(g, "best"), "date") ? ", " + day(ji(jo(g, "best"), "date")) : "") + ")";
        if (w + l + d) v += " \xc2\xb7 " + thousands(w) + "W / " + thousands(l) + "L / " + thousands(d) + "D \xc2\xb7 " + pct(w, w + l + d) + " wins";
        p.f(std::string(m.label) + " rating", v, js(jo(g, "best"), "game"));
    }
    if (games) p.f("Rated games", thousands(games));
    if (ji(jo(jo(st, "tactics"), "highest"), "rating")) p.f("Puzzles (highest)", std::to_string(ji(jo(jo(st, "tactics"), "highest"), "rating")));
    if (ji(jo(jo(st, "puzzle_rush"), "best"), "score")) p.f("Puzzle Rush best", std::to_string(ji(jo(jo(st, "puzzle_rush"), "best"), "score")));
    const json& ar = jo(arch, "archives");
    if (ar.is_array() && !ar.empty()) {
        auto ym = [](const json& s) { std::string x = s.is_string() ? s.get<std::string>() : ""; size_t g = x.rfind("/games/"); return g == npos ? x : str::replace_all(x.substr(g + 7), "/", "-"); };
        p.f("Games played", ym(ar.front()) + " \xe2\x86\x92 " + ym(ar.back()) + " (" + std::to_string(ar.size()) + " active months)");
    }
    const json& cl = jo(clubs, "clubs");
    if (cl.is_array() && !cl.empty()) {
        std::vector<std::string> names;
        for (auto& c : cl) if (names.size() < 12 && !js(c, "name").empty()) names.push_back(js(c, "name"));
        p.f("Clubs", std::to_string(cl.size()) + ": " + str::join(names, ", "));
    }
    const json& tf = jo(tourn, "finished");
    if (tf.is_array() && !tf.empty()) p.f("Tournaments", std::to_string(tf.size()) + " finished");
    profile_out(res, p);
    res->pivots({{"Chess.com profile", p.url}, {"Games", "https://www.chess.com/games/archive/" + q(p.username)},
                 {"Lichess same name", "omnisight://platforms/lichess:" + p.username}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Lichess ──────────────────────────────────────────────────────────────────
ResultPtr lichess(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "@/")) t = t.substr(2);
    auto res = head("lichess", "Lichess player", t, "username \xe2\x86\x92 ratings, games, play time, profile");
    if (t.empty()) return not_found(res, "Lichess", "lichess", t, "Give a Lichess username.");
    http::Resp r;
    { Spinner sp("lichess.org"); r = http::get("https://lichess.org/api/user/" + q(t), 12, 400'000, JSONH); }
    json u = r.ok() ? r.js() : json();
    if (js(u, "username").empty()) { std::string w = why_down(r, "Lichess"); return not_found(res, "Lichess", "lichess", t, w.empty() ? "No Lichess player is called " + t + "." : w); }
    Profile p{"Lichess", "lichess"};
    const json& pr = jo(u, "profile");
    p.username = js(u, "username");
    std::string real = js(pr, "realName").empty() ? str::trim(js(pr, "firstName") + " " + js(pr, "lastName")) : js(pr, "realName");
    p.name = real.empty() ? p.username : real;
    p.url = js(u, "url").empty() ? "https://lichess.org/@/" + p.username : js(u, "url");
    p.bio = js(pr, "bio");
    if (!js(u, "title").empty()) p.f("Title", js(u, "title"));
    p.f("Name", real);
    p.f("Username", "@" + p.username, p.url);
    p.f("Country / flag", js(pr, "flag").empty() ? js(pr, "country") : js(pr, "flag"));
    p.f("Location", js(pr, "location"));
    p.f("Created", when(ji(u, "createdAt") / 1000));
    p.f("Last seen", when(ji(u, "seenAt") / 1000));
    if (ji(pr, "fideRating")) p.f("FIDE rating", std::to_string(ji(pr, "fideRating")));
    if (ji(pr, "uscfRating")) p.f("USCF rating", std::to_string(ji(pr, "uscfRating")));
    if (ji(pr, "ecfRating")) p.f("ECF rating", std::to_string(ji(pr, "ecfRating")));
    for (const char* k : {"bullet", "blitz", "rapid", "classical", "correspondence", "chess960", "puzzle"}) {
        const json& g = jo(jo(u, "perfs"), k);
        if (!ji(g, "games")) continue;
        std::string lab = k; lab[0] = (char)toupper(lab[0]);
        p.f(lab + " rating", std::to_string(ji(g, "rating")) + (jb(g, "prov") ? "?" : "") + " \xc2\xb7 " + thousands(ji(g, "games")) + " games");
    }
    const json& c = jo(u, "count");
    if (ji(c, "all")) p.f("Games", thousands(ji(c, "all")) + " \xc2\xb7 " + thousands(ji(c, "win")) + "W / " + thousands(ji(c, "loss")) + "L / " + thousands(ji(c, "draw")) + "D \xc2\xb7 " + pct(ji(c, "win"), ji(c, "all")) + " wins");
    if (ji(jo(u, "playTime"), "total")) p.f("Time played", std::to_string(ji(jo(u, "playTime"), "total") / 3600) + " hours");
    if (jb(u, "patron")) p.f("Patron", "Yes");
    if (jb(u, "verified")) p.f("Verified", "Yes");
    if (jb(u, "tosViolation")) p.f("Marked for ToS violation", "Yes");
    if (jb(u, "disabled")) p.f("Closed", "Yes");
    p.f("Links", str::replace_all(js(pr, "links"), "\r\n", " \xc2\xb7 "));
    profile_out(res, p);
    res->pivots({{"Lichess profile", p.url}, {"Chess.com same name", "omnisight://platforms/chess:" + p.username}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Instagram ────────────────────────────────────────────────────────────────
// web_profile_info is what instagram.com itself loads for a profile. Business and creator accounts
// can publish a contact button (phone, email, address); that public contact info is shown when present.
ResultPtr instagram(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("instagram", "Instagram profile", t, "username \xe2\x86\x92 followers, posts, bio links, public business contact");
    if (t.empty()) return not_found(res, "Instagram", "instagram", t, "Give an Instagram username.");
    std::vector<std::pair<std::string, std::string>> h = JSONH;
    h.push_back({"x-ig-app-id", "936619743392459"});
    h.push_back({"Referer", "https://www.instagram.com/" + t + "/"});
    http::Resp r;
    json u;
    {
        Spinner sp("instagram.com");
        for (const char* host : {"https://i.instagram.com", "https://www.instagram.com"}) {
            r = http::get(std::string(host) + "/api/v1/users/web_profile_info/?username=" + q(t), 15, 3'000'000, h);
            u = jo(jo(r.ok() ? r.js() : json(), "data"), "user");
            if (u.is_object() || r.status == 404) break;
        }
    }
    if (!u.is_object()) {
        // Fall back to the public page's preview tags.
        http::Resp pg = http::get("https://www.instagram.com/" + q(t) + "/", 15, 1'500'000, BROWSER);
        std::string desc = meta_of(pg.body, "og:description"), title = meta_of(pg.body, "og:title");
        if (desc.empty() || r.status == 404) {
            std::string w = why_down(r, "Instagram");
            return not_found(res, "Instagram", "instagram", t, w.empty() ? "No Instagram account is called @" + t + "." : w);
        }
        Profile p{"Instagram", "instagram"};
        p.username = t;
        p.name = title.substr(0, title.find(" (@"));
        p.url = "https://www.instagram.com/" + t + "/";
        p.avatar_url = meta_of(pg.body, "og:image");
        p.f("Username", "@" + t, p.url);
        p.f("Summary", desc.substr(0, desc.find(" - See ")));
        p.f("Note", "Instagram only sent the page preview to this connection, so counts may be rounded.");
        profile_out(res, p);
        return res;
    }
    Profile p{"Instagram", "instagram"};
    p.username = js(u, "username");
    p.name = js(u, "full_name").empty() ? p.username : js(u, "full_name");
    p.url = "https://www.instagram.com/" + p.username + "/";
    p.bio = js(u, "biography");
    p.avatar_url = js(u, "profile_pic_url_hd").empty() ? js(u, "profile_pic_url") : js(u, "profile_pic_url_hd");
    std::string id = js(u, "id");
    p.f("Name", js(u, "full_name"));
    p.f("Username", "@" + p.username, p.url);
    p.f("User ID", id);
    if (!js(u, "fbid").empty()) p.f("Facebook ID (fbid)", js(u, "fbid"));
    p.f("Followers", num(jo(u, "edge_followed_by").value("count", json())));
    p.f("Following", num(jo(u, "edge_follow").value("count", json())));
    p.f("Posts", num(jo(u, "edge_owner_to_timeline_media").value("count", json())));
    if (jo(u, "edge_felix_video_timeline").is_object()) p.f("Videos", num(jo(u, "edge_felix_video_timeline").value("count", json())));
    if (ji(u, "highlight_reel_count")) p.f("Highlights", std::to_string(ji(u, "highlight_reel_count")));
    p.f("Private", yesno(jb(u, "is_private")));
    p.f("Verified", yesno(jb(u, "is_verified")));
    if (jb(u, "is_business_account")) p.f("Account type", "Business");
    else if (jb(u, "is_professional_account")) p.f("Account type", "Creator / professional");
    p.f("Category", js(u, "category_name").empty() ? js(u, "business_category_name") : js(u, "category_name"));
    if (jb(u, "is_joined_recently")) p.f("Joined recently", "Yes");
    if (u.contains("pronouns") && u["pronouns"].is_array() && !u["pronouns"].empty()) {
        std::vector<std::string> pr;
        for (auto& x : u["pronouns"]) if (x.is_string()) pr.push_back(x.get<std::string>());
        p.f("Pronouns", str::join(pr, "/"));
    }
    p.f("Website", js(u, "external_url"), js(u, "external_url"));
    if (u.contains("bio_links") && u["bio_links"].is_array())
        for (auto& l : u["bio_links"]) if (js(l, "url") != js(u, "external_url")) p.f("Bio link", js(l, "url"), js(l, "url"));
    // Public contact button of business/creator accounts.
    std::string phone = js(u, "business_phone_number"), email = js(u, "business_email"), addr;
    json bad = u.value("business_address_json", json());
    if (bad.is_string()) bad = json::parse(bad.get<std::string>(), nullptr, false);
    if (bad.is_object()) addr = str::join(std::vector<std::string>{js(bad, "street_address"), js(bad, "city_name"), js(bad, "zip_code")}, ", ");
    if ((jb(u, "is_business_account") || jb(u, "is_professional_account")) && !id.empty()) {
        std::vector<std::pair<std::string, std::string>> mh = {
            {"User-Agent", "Instagram 309.1.0.41.113 Android (33/13; 420dpi; 1080x2340; samsung; SM-S911B; dm1q; qcom; en_US; 541635890)"},
            {"x-ig-app-id", "567067343352427"}, {"Accept", "application/json"}};
        json info = jo(http::get_json("https://i.instagram.com/api/v1/users/" + id + "/info/", 12, mh), "user");
        if (info.is_object()) {
            std::string pp = js(info, "public_phone_number");
            if (!pp.empty()) phone = (js(info, "public_phone_country_code").empty() ? "" : "+" + js(info, "public_phone_country_code") + " ") + pp;
            if (phone.empty()) phone = js(info, "contact_phone_number");
            if (email.empty()) email = js(info, "public_email");
            std::string a2 = str::join(std::vector<std::string>{js(info, "address_street"), js(info, "city_name"), js(info, "zip")}, ", ");
            if (str::trim(str::replace_all(a2, ",", "")).size()) addr = a2;
            if (!js(info, "whatsapp_number").empty()) p.f("WhatsApp (public)", js(info, "whatsapp_number"));
        }
    }
    addr = str::trim(str::replace_all(str::replace_all(addr, ", , ", ", "), ",,", ","));
    while (!addr.empty() && (addr[0] == ',' || addr[0] == ' ')) addr = addr.substr(1);
    if (!phone.empty()) p.f("Phone (public contact)", phone, "tel:" + str::replace_all(phone, " ", ""));
    if (!email.empty()) p.f("Email (public contact)", email, "mailto:" + email);
    if (!addr.empty() && addr != ",") p.f("Address (public)", addr);
    if (phone.empty() && email.empty() && (jb(u, "is_business_account") || jb(u, "is_professional_account")))
        p.f("Contact", "No public phone or email on this account's contact button.");
    const json& fb = jo(u, "connected_fb_page");
    if (fb.is_object() && !js(fb, "name").empty()) p.f("Linked Facebook page", js(fb, "name"));
    // Latest posts: dates, places, captions.
    const json& edges = jo(jo(u, "edge_owner_to_timeline_media"), "edges");
    if (edges.is_array() && !edges.empty()) {
        long long newest = 0, oldest = 0;
        std::set<std::string> places;
        for (auto& e : edges) {
            const json& n = jo(e, "node");
            long long ts = ji(n, "taken_at_timestamp");
            if (ts) { newest = std::max(newest, ts); oldest = oldest ? std::min(oldest, ts) : ts; }
            if (!js(jo(n, "location"), "name").empty()) places.insert(js(jo(n, "location"), "name"));
        }
        p.f("Latest post", when(newest));
        if (oldest && oldest != newest) p.f("Oldest loaded post", when(oldest));
        if (!places.empty()) p.f("Tagged places", str::join(std::vector<std::string>(places.begin(), places.end()), ", "));
    }
    profile_out(res, p);
    res->pivots({{"Instagram profile", p.url}, {"Picuki-style viewer", "https://imginn.com/" + q(p.username) + "/"},
                 {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── X / Twitter ──────────────────────────────────────────────────────────────
ResultPtr xtwitter(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("x", "X (Twitter) profile", t, "handle \xe2\x86\x92 followers, posts, joined, location, website");
    if (t.empty()) return not_found(res, "X", "x", t, "Give an X (Twitter) handle.");
    http::Resp r;
    { Spinner sp("api.fxtwitter.com"); r = http::get("https://api.fxtwitter.com/" + q(t), 15, 400'000, {{"User-Agent", "ReconX"}}); }
    json u = jo(r.ok() ? r.js() : json(), "user");
    if (js(u, "screen_name").empty()) { std::string w = why_down(r, "X"); return not_found(res, "X", "x", t, w.empty() ? "No X account is called @" + t + " (or it is suspended)." : w); }
    Profile p{"X", "x"};
    p.username = js(u, "screen_name");
    p.name = js(u, "name");
    p.url = "https://x.com/" + p.username;
    p.bio = js(u, "description");
    p.avatar_url = str::replace_all(js(u, "avatar_url"), "_normal.", "_400x400.");
    p.f("Name", p.name);
    p.f("Handle", "@" + p.username, p.url);
    p.f("User ID", js(u, "id"));
    p.f("Joined", js(u, "joined"));
    p.f("Location", js(u, "location"));
    std::string web = js(jo(u, "website"), "url").empty() ? js(u, "url") : js(jo(u, "website"), "url");
    p.f("Website", web, web);
    p.f("Followers", num(u.value("followers", json())));
    p.f("Following", num(u.value("following", json())));
    p.f("Posts", num(u.value("tweets", json())));
    p.f("Likes", num(u.value("likes", json())));
    p.f("Media", num(u.value("media_count", json())));
    const json& v = jo(u, "verification");
    if (jb(v, "verified")) p.f("Verified", js(v, "type").empty() ? "Yes" : js(v, "type"));
    const json& b = jo(u, "birthday");
    if (b.is_object() && ji(b, "month")) p.f("Birthday (public)", (ji(b, "year") ? std::to_string(ji(b, "year")) + "-" : "") + std::to_string(ji(b, "month")) + "-" + std::to_string(ji(b, "day")));
    if (!js(u, "banner_url").empty()) p.f("Banner", "open", js(u, "banner_url"));
    profile_out(res, p);
    res->pivots({{"X profile", p.url}, {"X search: from", "https://x.com/search?q=from%3A" + q(p.username) + "&f=live"},
                 {"X search: mentions", "https://x.com/search?q=%40" + q(p.username) + "&f=live"},
                 {"Wayback", "https://web.archive.org/web/*/twitter.com/" + q(p.username) + "*"}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Reddit ───────────────────────────────────────────────────────────────────
ResultPtr reddit(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    for (const char* pre : {"user/", "u/"}) if (str::starts(t, pre)) t = t.substr(strlen(pre));
    auto res = head("reddit", "Reddit user", t, "username \xe2\x86\x92 karma, created, active subreddits, moderation");
    if (t.empty()) return not_found(res, "Reddit", "reddit", t, "Give a Reddit username.");
    std::vector<std::pair<std::string, std::string>> h = {{"User-Agent", "windows:reconx:4.7 (OSINT profile lookup)"}, {"Accept", "application/json"}};
    std::string base = "https://www.reddit.com/user/" + q(t);
    http::Resp r;
    json comm, posts, mods;
    {
        Spinner sp("reddit.com");
        auto a = std::async(std::launch::async, [&] { return http::get_json(base + "/comments.json?limit=100&raw_json=1", 15, h); });
        auto b = std::async(std::launch::async, [&] { return http::get_json(base + "/submitted.json?limit=100&raw_json=1", 15, h); });
        auto c = std::async(std::launch::async, [&] { return http::get_json(base + "/moderated_subreddits.json", 15, h); });
        r = http::get(base + "/about.json?raw_json=1", 15, 400'000, h);
        comm = a.get(), posts = b.get(), mods = c.get();
        if (!r.ok() && r.status != 404) {   // www refuses some clients; old.reddit serves the same JSON
            std::string ob = "https://old.reddit.com/user/" + q(t);
            r = http::get(ob + "/about.json?raw_json=1", 15, 400'000, h);
            if (r.ok() && !jo(comm, "data").is_object()) comm = http::get_json(ob + "/comments.json?limit=100&raw_json=1", 15, h);
            if (r.ok() && !jo(posts, "data").is_object()) posts = http::get_json(ob + "/submitted.json?limit=100&raw_json=1", 15, h);
        }
    }
    json u = jo(r.ok() ? r.js() : json(), "data");
    if (js(u, "name").empty()) {
        if (jb(u, "is_suspended")) return not_found(res, "Reddit", "reddit", t, "u/" + t + " is suspended.");
        std::string w = why_down(r, "Reddit");
        return not_found(res, "Reddit", "reddit", t, w.empty() ? "No Reddit user is called " + t + "." : w);
    }
    Profile p{"Reddit", "reddit"};
    const json& sr = jo(u, "subreddit");
    p.username = js(u, "name");
    p.name = js(sr, "title").empty() ? p.username : js(sr, "title");
    p.url = "https://www.reddit.com/user/" + p.username + "/";
    p.bio = js(sr, "public_description");
    p.avatar_url = str::replace_all(js(u, "snoovatar_img").empty() ? js(u, "icon_img") : js(u, "snoovatar_img"), "&amp;", "&");
    p.f("Username", "u/" + p.username, p.url);
    p.f("Account ID", "t2_" + js(u, "id"));
    p.f("Created", when(ji(u, "created_utc")));
    p.f("Total karma", num(u.value("total_karma", json())));
    p.f("Post karma", num(u.value("link_karma", json())));
    p.f("Comment karma", num(u.value("comment_karma", json())));
    if (ji(sr, "subscribers")) p.f("Profile followers", num(sr["subscribers"]));
    p.f("Verified email", yesno(jb(u, "has_verified_email")));
    if (jb(u, "is_gold")) p.f("Premium", "Yes");
    if (jb(u, "is_mod")) p.f("Moderator", "Yes");
    if (jb(u, "is_employee")) p.f("Reddit employee", "Yes");
    if (jb(sr, "over_18")) p.f("NSFW profile", "Yes");
    std::map<std::string, int> subs;
    long long last = 0, first = 0;
    int n = 0;
    for (const json* lst : {&comm, &posts})
        if (jo(jo(*lst, "data"), "children").is_array())
            for (auto& ch : (*lst)["data"]["children"]) {
                const json& d = jo(ch, "data");
                subs[js(d, "subreddit")]++;
                long long ts = ji(d, "created_utc");
                if (ts) { last = std::max(last, ts); first = first ? std::min(first, ts) : ts; }
                n++;
            }
    if (n) {
        std::vector<std::pair<int, std::string>> top;
        for (auto& s : subs) if (!s.first.empty()) top.push_back({s.second, s.first});
        std::sort(top.rbegin(), top.rend());
        std::vector<std::string> tops;
        for (auto& s : top) if (tops.size() < 12) tops.push_back("r/" + s.second + " (" + std::to_string(s.first) + ")");
        p.f("Most active in", str::join(tops, ", "));
        p.f("Last activity", when(last));
        // Posting hours (UTC) hint at a time zone.
        std::map<int, int> hours;
        for (const json* lst : {&comm, &posts})
            if (jo(jo(*lst, "data"), "children").is_array())
                for (auto& ch : (*lst)["data"]["children"]) { time_t ts = (time_t)ji(jo(ch, "data"), "created_utc"); if (ts) hours[(int)((ts / 3600) % 24)]++; }
        int quiet = 0, best = 1 << 30;
        for (int s = 0; s < 24; s++) { int sum = 0; for (int k = 0; k < 6; k++) sum += hours[(s + k) % 24]; if (sum < best) best = sum, quiet = s; }
        p.f("Quietest hours (UTC)", std::to_string(quiet) + ":00\xe2\x80\x93" + std::to_string((quiet + 6) % 24) + ":00 \xc2\xb7 likely sleep, from " + std::to_string(n) + " recent posts/comments");
    }
    const json& md = jo(mods, "data");
    if (md.is_array() && !md.empty()) {
        std::vector<std::string> ms;
        for (auto& m : md) if (ms.size() < 15) ms.push_back(js(m, "sr_display_name_prefixed").empty() ? "r/" + js(m, "sr") : js(m, "sr_display_name_prefixed"));
        p.f("Moderates", std::to_string(md.size()) + ": " + str::join(ms, ", "));
    }
    profile_out(res, p);
    res->pivots({{"Reddit profile", p.url}, {"Comments", p.url + "comments/"}, {"Arctic Shift archive", "https://arctic-shift.photon-reddit.com/search?fun=comments_search&author=" + q(p.username)},
                 {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── GitHub ───────────────────────────────────────────────────────────────────
ResultPtr github(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("github", "GitHub user", t, "username \xe2\x86\x92 profile, commit emails, repos, languages, orgs");
    if (t.empty()) return not_found(res, "GitHub", "github", t, "Give a GitHub username.");
    std::vector<std::pair<std::string, std::string>> h = {{"User-Agent", "ReconX"}, {"Accept", "application/vnd.github+json"}};
    std::string base = "https://api.github.com/users/" + q(t);
    http::Resp r;
    json ev, repos, orgs, soc;
    {
        Spinner sp("api.github.com");
        auto a = std::async(std::launch::async, [&] { return http::get_json(base + "/events/public?per_page=100", 15, h); });
        auto b = std::async(std::launch::async, [&] { return http::get_json(base + "/repos?per_page=100&sort=pushed", 15, h); });
        auto c = std::async(std::launch::async, [&] { return http::get_json(base + "/orgs", 12, h); });
        auto d = std::async(std::launch::async, [&] { return http::get_json(base + "/social_accounts", 12, h); });
        r = http::get(base, 12, 400'000, h);
        ev = a.get(), repos = b.get(), orgs = c.get(), soc = d.get();
    }
    json u = r.ok() ? r.js() : json();
    if (js(u, "login").empty()) {
        std::string w = r.status == 403 && r.body.find("rate limit") != npos ? "GitHub's hourly limit for this connection is used up; try again later." : why_down(r, "GitHub");
        return not_found(res, "GitHub", "github", t, w.empty() ? "No GitHub user is called " + t + "." : w);
    }
    Profile p{"GitHub", "github"};
    p.username = js(u, "login");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = js(u, "html_url");
    p.bio = js(u, "bio");
    p.avatar_url = js(u, "avatar_url");
    p.f("Name", js(u, "name"));
    p.f("Username", "@" + p.username, p.url);
    p.f("User ID", num(u.value("id", json())));
    if (js(u, "type") != "User") p.f("Type", js(u, "type"));
    p.f("Company", js(u, "company"));
    p.f("Location", js(u, "location"));
    if (!js(u, "email").empty()) p.f("Email (public)", js(u, "email"), "mailto:" + js(u, "email"));
    std::string blog = js(u, "blog");
    if (!blog.empty()) p.f("Website", blog, blog.find("://") == npos ? "https://" + blog : blog);
    if (!js(u, "twitter_username").empty()) p.f("X / Twitter", "@" + js(u, "twitter_username"), "https://x.com/" + js(u, "twitter_username"));
    if (soc.is_array()) for (auto& s : soc) if (str::lower(js(s, "provider")) != "twitter") p.f("Social (" + js(s, "provider") + ")", js(s, "url"), js(s, "url"));
    if (jb(u, "hireable")) p.f("Hireable", "Yes");
    p.f("Created", day_iso(js(u, "created_at")));
    p.f("Updated", day_iso(js(u, "updated_at")));
    p.f("Followers", num(u.value("followers", json())));
    p.f("Following", num(u.value("following", json())));
    p.f("Public repos", num(u.value("public_repos", json())));
    p.f("Public gists", num(u.value("public_gists", json())));
    // Emails and names from the account's public commits.
    std::map<std::string, std::string> emails;
    std::string last_push;
    if (ev.is_array())
        for (auto& e : ev) {
            if (last_push.empty()) last_push = day_iso(js(e, "created_at"));
            if (js(e, "type") != "PushEvent") continue;
            const json& cs = jo(jo(e, "payload"), "commits");
            if (cs.is_array())
                for (auto& c : cs) {
                    std::string em = js(jo(c, "author"), "email");
                    if (!em.empty() && em.find("noreply") == npos) emails[str::lower(em)] = js(jo(c, "author"), "name");
                }
        }
    for (auto& e : emails) p.f("Email (from commits)", e.first + (e.second.empty() ? "" : "  \xc2\xb7 as " + e.second), "mailto:" + e.first);
    p.f("Last public activity", last_push);
    if (repos.is_array() && !repos.empty()) {
        std::map<std::string, int> langs;
        std::vector<std::pair<long long, std::string>> stars;
        long long forks = 0;
        for (auto& rp : repos) {
            if (!js(rp, "language").empty()) langs[js(rp, "language")]++;
            stars.push_back({ji(rp, "stargazers_count"), js(rp, "name")});
            if (jb(rp, "fork")) forks++;
        }
        std::vector<std::pair<int, std::string>> ls;
        for (auto& l : langs) ls.push_back({l.second, l.first});
        std::sort(ls.rbegin(), ls.rend());
        std::vector<std::string> lv;
        for (auto& l : ls) if (lv.size() < 8) lv.push_back(l.second + " (" + std::to_string(l.first) + ")");
        p.f("Languages", str::join(lv, ", "));
        std::sort(stars.rbegin(), stars.rend());
        std::vector<std::string> sv;
        long long total = 0;
        for (auto& s : stars) { total += s.first; if (sv.size() < 6 && s.first > 0) sv.push_back(s.second + " \xe2\x98\x85" + thousands(s.first)); }
        if (total) p.f("Stars received", thousands(total));
        p.f("Top repos", str::join(sv, ", "));
        if (forks) p.f("Forked repos", std::to_string(forks));
    }
    if (orgs.is_array() && !orgs.empty()) {
        std::vector<std::string> os;
        for (auto& o2 : orgs) os.push_back(js(o2, "login"));
        p.f("Organisations", str::join(os, ", "));
    }
    profile_out(res, p);
    res->pivots({{"GitHub profile", p.url}, {"Commits by this user", "https://github.com/search?q=author%3A" + q(p.username) + "&type=commits"},
                 {"Gists", "https://gist.github.com/" + q(p.username)}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── GitLab ───────────────────────────────────────────────────────────────────
ResultPtr gitlab(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("gitlab", "GitLab user", t, "username \xe2\x86\x92 profile, public email, socials, projects");
    if (t.empty()) return not_found(res, "GitLab", "gitlab", t, "Give a GitLab username.");
    http::Resp lr;
    { Spinner sp("gitlab.com"); lr = http::get("https://gitlab.com/api/v4/users?username=" + q(t), 12, 400'000, JSONH); }
    json list = lr.ok() ? lr.js() : json();
    if (!list.is_array() || list.empty()) { std::string w = why_down(lr, "GitLab"); return not_found(res, "GitLab", "gitlab", t, w.empty() ? "No GitLab user is called " + t + "." : w); }
    std::string id = num(list[0].value("id", json()));
    id = str::replace_all(id, ",", "");
    json u, pr;
    {
        Spinner sp("profile \xc2\xb7 projects");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://gitlab.com/api/v4/users/" + id + "/projects?per_page=100&order_by=last_activity_at", 12, JSONH); });
        u = http::get_json("https://gitlab.com/api/v4/users/" + id, 12, JSONH);
        pr = a.get();
    }
    if (!u.is_object() || js(u, "username").empty()) u = list[0];
    Profile p{"GitLab", "gitlab"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = js(u, "web_url");
    p.bio = js(u, "bio");
    p.avatar_url = js(u, "avatar_url");
    p.f("Name", js(u, "name"));
    p.f("Username", "@" + p.username, p.url);
    p.f("User ID", id);
    p.f("State", js(u, "state"));
    p.f("Created", day_iso(js(u, "created_at")));
    p.f("Job title", js(u, "job_title"));
    p.f("Organisation", js(u, "organization"));
    p.f("Location", js(u, "location"));
    p.f("Pronouns", js(u, "pronouns"));
    if (!js(u, "public_email").empty()) p.f("Email (public)", js(u, "public_email"), "mailto:" + js(u, "public_email"));
    p.f("Website", js(u, "website_url"), js(u, "website_url"));
    if (!js(u, "twitter").empty()) p.f("X / Twitter", js(u, "twitter"), "https://x.com/" + js(u, "twitter"));
    if (!js(u, "linkedin").empty()) p.f("LinkedIn", js(u, "linkedin"), "https://www.linkedin.com/in/" + js(u, "linkedin"));
    p.f("Discord ID", js(u, "discord"));
    p.f("Skype", js(u, "skype"));
    if (u.contains("followers")) p.f("Followers", num(u["followers"]));
    if (u.contains("following")) p.f("Following", num(u["following"]));
    if (jb(u, "bot")) p.f("Bot", "Yes");
    if (pr.is_array() && !pr.empty()) {
        std::vector<std::string> ps;
        for (auto& x : pr) if (ps.size() < 8) ps.push_back(js(x, "name"));
        p.f("Projects", std::to_string(pr.size()) + ": " + str::join(ps, ", "));
        p.f("Last project activity", day_iso(js(pr[0], "last_activity_at")));
    }
    profile_out(res, p);
    res->pivots({{"GitLab profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── YouTube ──────────────────────────────────────────────────────────────────
// The channel page carries its ID; the About panel (country, joined, views, links) comes from
// the same browse call youtube.com makes when you open "more about this channel".
ResultPtr youtube(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    std::string raw = str::trim(unquote(in));
    auto res = head("youtube", "YouTube channel", t, "@handle or channel ID \xe2\x86\x92 subscribers, views, joined, country, links");
    if (t.empty()) return not_found(res, "YouTube", "youtube", t, "Give a YouTube @handle or channel ID.");
    std::string page_url = str::starts(t, "UC") && t.size() == 24 ? "https://www.youtube.com/channel/" + t
                         : raw.find("/c/") != npos ? "https://www.youtube.com/c/" + q(t) : "https://www.youtube.com/@" + q(t);
    std::vector<std::pair<std::string, std::string>> h = BROWSER;
    h.push_back({"Cookie", "CONSENT=YES+cb; SOCS=CAI"});
    http::Resp pg;
    { Spinner sp("youtube.com"); pg = http::get(page_url, 15, 4'000'000, h); }
    std::string cid = jstr_in(pg.body, "externalId");
    if (cid.empty()) cid = jstr_in(pg.body, "channelId");
    if (!pg.ok() || cid.empty()) { std::string w = why_down(pg, "YouTube"); return not_found(res, "YouTube", "youtube", t, w.empty() ? "No YouTube channel is at " + page_url + "." : w); }
    Profile p{"YouTube", "youtube"};
    p.name = meta_of(pg.body, "og:title");
    p.avatar_url = meta_of(pg.body, "og:image");
    p.bio = meta_of(pg.body, "og:description");
    p.url = "https://www.youtube.com/channel/" + cid;
    std::string vanity = jstr_in(pg.body, "vanityChannelUrl");
    p.username = vanity.empty() ? t : vanity.substr(vanity.rfind('/') + 1);
    json about;
    {
        Spinner sp("about panel");
        http::Req rq;
        rq.url = "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false";
        rq.method = "POST";
        rq.body = json{{"context", {{"client", {{"clientName", "WEB"}, {"clientVersion", "2.20241211.01.00"}, {"hl", "en"}, {"gl", "US"}}}}},
                       {"browseId", cid}, {"params", "EgVhYm91dPIGBAoCEgA="}}.dump();
        rq.headers = {{"Content-Type", "application/json"}, {"User-Agent", BROWSER[0].second}, {"Origin", "https://www.youtube.com"}};
        rq.timeout = 15;
        rq.limit = 4'000'000;
        http::Resp ar = http::request(rq);
        json aj = ar.ok() ? ar.js() : json();
        if (const json* a = find_key(aj, "aboutChannelViewModel")) about = *a;
    }
    p.f("Name", p.name);
    p.f("Handle", p.username, "https://www.youtube.com/" + p.username);
    p.f("Channel ID", cid, p.url);
    if (about.is_object()) {
        p.f("Subscribers", text_of(&about["subscriberCountText"]).empty() ? js(about, "subscriberCountText") : text_of(&about["subscriberCountText"]));
        p.f("Videos", js(about, "videoCountText"));
        p.f("Total views", js(about, "viewCountText"));
        p.f("Joined", str::replace_all(text_of(about.contains("joinedDateText") ? &about["joinedDateText"] : nullptr), "Joined ", ""));
        p.f("Country", js(about, "country"));
        if (about.contains("signInForBusinessEmail") || jb(about, "hasBusinessEmail"))
            p.f("Business email", "Listed (YouTube shows it to signed-in viewers after a captcha)", "https://www.youtube.com/channel/" + cid + "/about");
        if (about.contains("links") && about["links"].is_array())
            for (auto& l : about["links"]) {
                const json& vm = jo(l, "channelExternalLinkViewModel");
                std::string title = text_of(vm.contains("title") ? &vm["title"] : nullptr), link = text_of(vm.contains("link") ? &vm["link"] : nullptr);
                if (!link.empty()) p.f("Link: " + (title.empty() ? "site" : title), link, link.find("://") == npos ? "https://" + link : link);
            }
        std::string desc = js(about, "description");
        if (!desc.empty()) p.bio = desc;
    } else {
        static const std::regex subs("([0-9.,]+[KMB]?) subscribers"), vids("([0-9.,]+[KMB]?) videos");
        std::smatch m;
        if (std::regex_search(pg.body, m, subs)) p.f("Subscribers", m[1].str());
        if (std::regex_search(pg.body, m, vids)) p.f("Videos", m[1].str());
    }
    std::string kw = meta_of(pg.body, "keywords");
    if (!kw.empty()) p.f("Keywords", kw.substr(0, 300));
    if (pg.body.find("\"isFamilySafe\":false") != npos) p.f("Family safe", "No");
    profile_out(res, p);
    res->pivots({{"YouTube channel", p.url}, {"Videos", p.url + "/videos"}, {"Social Blade", "https://socialblade.com/youtube/channel/" + cid},
                 {"Channel RSS", "https://www.youtube.com/feeds/videos.xml?channel_id=" + cid}, {"\xe2\x86\x92 Username search", "omnisight://username/" + str::replace_all(p.username, "@", "")}});
    return res;
}

// ── Twitch ───────────────────────────────────────────────────────────────────
ResultPtr twitch(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("twitch", "Twitch channel", t, "username \xe2\x86\x92 followers, created, partner, last stream, socials");
    if (t.empty()) return not_found(res, "Twitch", "twitch", t, "Give a Twitch username.");
    auto gql = [&](const std::string& query) {
        http::Req rq;
        rq.url = "https://gql.twitch.tv/gql";
        rq.method = "POST";
        rq.body = json{{"query", query}}.dump();
        rq.headers = {{"Client-Id", "kimne78kx3ncx6brgo4mv6wki5h1ko"}, {"Content-Type", "application/json"}, {"User-Agent", BROWSER[0].second}};
        rq.timeout = 15;
        rq.limit = 2'000'000;
        return http::request(rq);
    };
    std::string full = "query{user(login:" + json(t).dump() + "){id login displayName description createdAt updatedAt profileImageURL(width:300) "
        "followers{totalCount} roles{isPartner isAffiliate isStaff isSiteAdmin} primaryColorHex "
        "stream{title viewersCount createdAt game{name}} lastBroadcast{startedAt title game{name}} "
        "primaryTeam{displayName name} videos(first:1){totalCount} "
        "channel{socialMedias{name title url}} "
        "panels(hideExtensions:true){... on DefaultPanel{title linkURL}}}}";
    http::Resp r;
    { Spinner sp("gql.twitch.tv"); r = gql(full); }
    json u = jo(jo(r.ok() ? r.js() : json(), "data"), "user");
    if (!u.is_object() && r.ok()) u = jo(jo(gql("query{user(login:" + json(t).dump() + "){id login displayName description createdAt profileImageURL(width:300) followers{totalCount} roles{isPartner isAffiliate}}}").js(), "data"), "user");
    if (!u.is_object() || js(u, "login").empty()) { std::string w = why_down(r, "Twitch"); return not_found(res, "Twitch", "twitch", t, w.empty() ? "No Twitch channel is called " + t + " (or it is banned)." : w); }
    Profile p{"Twitch", "twitch"};
    p.username = js(u, "login");
    p.name = js(u, "displayName").empty() ? p.username : js(u, "displayName");
    p.url = "https://www.twitch.tv/" + p.username;
    p.bio = js(u, "description");
    p.avatar_url = js(u, "profileImageURL");
    p.f("Display name", p.name);
    p.f("Username", p.username, p.url);
    p.f("User ID", js(u, "id"));
    p.f("Created", day_iso(js(u, "createdAt")));
    p.f("Profile updated", day_iso(js(u, "updatedAt")));
    p.f("Followers", num(jo(u, "followers").value("totalCount", json())));
    const json& ro = jo(u, "roles");
    p.f("Status", jb(ro, "isPartner") ? "Partner" : jb(ro, "isAffiliate") ? "Affiliate" : "Regular");
    if (jb(ro, "isStaff")) p.f("Twitch staff", "Yes");
    const json& s = jo(u, "stream");
    if (s.is_object()) p.f("Live now", js(s, "title") + " \xc2\xb7 " + js(jo(s, "game"), "name") + " \xc2\xb7 " + num(s.value("viewersCount", json())) + " viewers", p.url);
    const json& lb = jo(u, "lastBroadcast");
    if (lb.is_object() && !js(lb, "startedAt").empty()) p.f("Last stream", day_iso(js(lb, "startedAt")) + " \xc2\xb7 " + js(lb, "title") + (js(jo(lb, "game"), "name").empty() ? "" : " \xc2\xb7 " + js(jo(lb, "game"), "name")));
    if (jo(u, "videos").is_object()) p.f("Videos", num(jo(u, "videos").value("totalCount", json())));
    p.f("Team", js(jo(u, "primaryTeam"), "displayName"));
    const json& sm = jo(jo(u, "channel"), "socialMedias");
    if (sm.is_array()) for (auto& x : sm) p.f("Social: " + (js(x, "title").empty() ? js(x, "name") : js(x, "title")), js(x, "url"), js(x, "url"));
    const json& pn = jo(u, "panels");
    if (pn.is_array()) for (auto& x : pn) if (!js(x, "linkURL").empty()) p.f("Panel: " + (js(x, "title").empty() ? "link" : js(x, "title")), js(x, "linkURL"), js(x, "linkURL"));
    profile_out(res, p);
    res->pivots({{"Twitch channel", p.url}, {"About", p.url + "/about"}, {"Videos", p.url + "/videos"}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Kick ─────────────────────────────────────────────────────────────────────
ResultPtr kick(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    auto res = head("kick", "Kick channel", t, "username \xe2\x86\x92 followers, socials, verified, last stream");
    if (t.empty()) return not_found(res, "Kick", "kick", t, "Give a Kick username.");
    http::Resp r;
    { Spinner sp("kick.com"); r = http::get("https://kick.com/api/v2/channels/" + q(t), 15, 2'000'000, JSONH); }
    json c = r.ok() ? r.js() : json();
    if (js(c, "slug").empty()) { std::string w = why_down(r, "Kick"); return not_found(res, "Kick", "kick", t, w.empty() ? "No Kick channel is called " + t + "." : w); }
    const json& u = jo(c, "user");
    Profile p{"Kick", "kick"};
    p.username = js(u, "username").empty() ? js(c, "slug") : js(u, "username");
    p.name = p.username;
    p.url = "https://kick.com/" + js(c, "slug");
    p.bio = js(u, "bio");
    p.avatar_url = js(u, "profile_pic");
    p.f("Username", p.username, p.url);
    p.f("Channel ID", num(c.value("id", json())));
    p.f("User ID", num(c.value("user_id", json())));
    p.f("Followers", num(c.contains("followers_count") ? c["followers_count"] : c.value("followersCount", json())));
    p.f("Verified", yesno(c.contains("verified") && !c["verified"].is_null() && c["verified"] != false));
    if (jb(c, "is_banned")) p.f("Banned", "Yes");
    if (jb(c, "subscription_enabled")) p.f("Subscriptions", "On");
    for (const char* k : {"instagram", "twitter", "youtube", "discord", "tiktok", "facebook"})
        if (!js(u, k).empty()) { std::string lab = k; lab[0] = (char)toupper(lab[0]); p.f(lab, js(u, k)); }
    const json& live = jo(c, "livestream");
    if (live.is_object()) p.f("Live now", js(live, "session_title") + " \xc2\xb7 " + num(live.value("viewer_count", json())) + " viewers", p.url);
    const json& prev = jo(c, "previous_livestreams");
    if (prev.is_array() && !prev.empty()) p.f("Last stream", day_iso(js(prev[0], "start_time")) + " \xc2\xb7 " + js(prev[0], "session_title"));
    const json& rc = jo(c, "recent_categories");
    if (rc.is_array() && !rc.empty()) { std::vector<std::string> cs; for (auto& x : rc) if (cs.size() < 6) cs.push_back(js(x, "name")); p.f("Recent categories", str::join(cs, ", ")); }
    profile_out(res, p);
    res->pivots({{"Kick channel", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Bluesky ──────────────────────────────────────────────────────────────────
ResultPtr bluesky(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "profile/")) t = t.substr(8);
    if (!t.empty() && t.find('.') == npos && !str::starts(t, "did:")) t += ".bsky.social";
    auto res = head("bluesky", "Bluesky profile", t, "handle \xe2\x86\x92 followers, posts, created, old handles");
    if (t.empty()) return not_found(res, "Bluesky", "bluesky", t, "Give a Bluesky handle, e.g. jay.bsky.team.");
    http::Resp r;
    { Spinner sp("public.api.bsky.app"); r = http::get("https://public.api.bsky.app/xrpc/app.bsky.actor.getProfile?actor=" + q(t), 12, 400'000, JSONH); }
    json u = r.ok() ? r.js() : json();
    if (js(u, "did").empty()) { std::string w = why_down(r, "Bluesky"); return not_found(res, "Bluesky", "bluesky", t, w.empty() ? "No Bluesky account is " + t + "." : w); }
    std::string did = js(u, "did");
    json audit = str::starts(did, "did:plc:") ? http::get_json("https://plc.directory/" + did + "/log/audit", 12, JSONH) : json();
    Profile p{"Bluesky", "bluesky"};
    p.username = js(u, "handle");
    p.name = js(u, "displayName").empty() ? p.username : js(u, "displayName");
    p.url = "https://bsky.app/profile/" + p.username;
    p.bio = js(u, "description");
    p.avatar_url = js(u, "avatar");
    p.f("Display name", js(u, "displayName"));
    p.f("Handle", "@" + p.username, p.url);
    p.f("DID", did);
    p.f("Created", day_iso(js(u, "createdAt")));
    p.f("Followers", num(u.value("followersCount", json())));
    p.f("Following", num(u.value("followsCount", json())));
    p.f("Posts", num(u.value("postsCount", json())));
    const json& as = jo(u, "associated");
    if (ji(as, "starterPacks")) p.f("Starter packs", std::to_string(ji(as, "starterPacks")));
    if (ji(as, "feedgens")) p.f("Custom feeds", std::to_string(ji(as, "feedgens")));
    if (ji(as, "lists")) p.f("Lists", std::to_string(ji(as, "lists")));
    if (u.contains("labels") && u["labels"].is_array() && !u["labels"].empty()) {
        std::vector<std::string> ls; for (auto& l : u["labels"]) ls.push_back(js(l, "val")); p.f("Labels", str::join(ls, ", "));
    }
    if (audit.is_array()) {
        std::vector<std::string> hs;
        std::string pds;
        for (auto& e : audit) {
            const json& op = jo(e, "operation");
            const json& aka = jo(op, "alsoKnownAs");
            if (aka.is_array()) for (auto& a : aka) { std::string hh = a.is_string() ? str::replace_all(a.get<std::string>(), "at://", "") : ""; if (!hh.empty() && std::find(hs.begin(), hs.end(), hh) == hs.end()) hs.push_back(hh); }
            if (!js(op, "handle").empty() && std::find(hs.begin(), hs.end(), js(op, "handle")) == hs.end()) hs.push_back(js(op, "handle"));
            std::string ep = js(jo(jo(op, "services"), "atproto_pds"), "endpoint");
            if (!ep.empty()) pds = ep;
        }
        if (hs.size() > 1) p.f("Handle history", str::join(hs, " \xe2\x86\x92 "));
        if (!audit.empty()) p.f("Identity created", day_iso(js(audit[0], "createdAt")));
        p.f("Data server (PDS)", pds);
    }
    profile_out(res, p);
    res->pivots({{"Bluesky profile", p.url}, {"Posts search", "https://bsky.app/search?q=from%3A" + q(p.username)}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username.substr(0, p.username.find('.'))}});
    return res;
}

// ── Mastodon ─────────────────────────────────────────────────────────────────
ResultPtr mastodon(const std::string& in, const Opt&) {
    std::string raw = str::trim(unquote(in)), user, inst = "mastodon.social";
    if (raw.find("://") != npos) {   // https://instance/@user
        std::string x = raw.substr(raw.find("://") + 3);
        inst = x.substr(0, x.find('/'));
        user = clean_handle(x.substr(x.find('/') == npos ? x.size() : x.find('/') + 1));
    } else {
        if (!raw.empty() && raw[0] == '@') raw = raw.substr(1);
        size_t at = raw.find('@');
        user = at == npos ? raw : raw.substr(0, at);
        if (at != npos) inst = raw.substr(at + 1);
    }
    auto res = head("mastodon", "Mastodon account", user + "@" + inst, "user@instance \xe2\x86\x92 followers, posts, created, verified links");
    if (user.empty()) return not_found(res, "Mastodon", "mastodon", raw, "Give a Mastodon account, e.g. Gargron or user@instance.");
    http::Resp r;
    { Spinner sp(inst); r = http::get("https://" + inst + "/api/v1/accounts/lookup?acct=" + q(user), 12, 400'000, JSONH); }
    json u = r.ok() ? r.js() : json();
    if (js(u, "id").empty()) { std::string w = why_down(r, inst); return not_found(res, "Mastodon", "mastodon", raw, w.empty() ? "No account " + user + "@" + inst + "." : w); }
    Profile p{"Mastodon", "mastodon"};
    p.username = js(u, "acct").find('@') == npos ? js(u, "acct") + "@" + inst : js(u, "acct");
    p.name = js(u, "display_name").empty() ? js(u, "username") : js(u, "display_name");
    p.url = js(u, "url");
    p.bio = html_text(js(u, "note"));
    p.avatar_url = js(u, "avatar");
    p.f("Display name", js(u, "display_name"));
    p.f("Account", "@" + p.username, p.url);
    p.f("Account ID", js(u, "id"));
    p.f("Created", day_iso(js(u, "created_at")));
    p.f("Last post", js(u, "last_status_at"));
    p.f("Followers", num(u.value("followers_count", json())));
    p.f("Following", num(u.value("following_count", json())));
    p.f("Posts", num(u.value("statuses_count", json())));
    if (jb(u, "locked")) p.f("Locked", "Yes");
    if (jb(u, "bot")) p.f("Bot", "Yes");
    if (u.contains("moved") && u["moved"].is_object()) p.f("Moved to", js(u["moved"], "acct"), js(u["moved"], "url"));
    if (u.contains("fields") && u["fields"].is_array())
        for (auto& f : u["fields"]) {
            std::string v = html_text(js(f, "value"));
            p.f(js(f, "name") + (js(f, "verified_at").empty() ? "" : " \xe2\x9c\x93"), v, v.find("http") == 0 ? v : "");
        }
    profile_out(res, p);
    res->pivots({{"Mastodon profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + js(u, "username")}});
    return res;
}

// ── Telegram ─────────────────────────────────────────────────────────────────
ResultPtr telegram(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "s/")) t = t.substr(2);
    auto res = head("telegram", "Telegram", t, "username \xe2\x86\x92 user, channel or group, members, bio");
    if (t.empty()) return not_found(res, "Telegram", "telegram", t, "Give a Telegram username.");
    http::Resp r;
    { Spinner sp("t.me"); r = http::get("https://t.me/" + q(t), 12, 600'000, BROWSER); }
    std::string title = meta_of(r.body, "og:title"), desc = meta_of(r.body, "og:description"), img = meta_of(r.body, "og:image");
    auto between = [&](const std::string& cls) {
        size_t a = r.body.find("class=\"" + cls);
        if (a == npos) return std::string();
        size_t b = r.body.find('>', a), c = r.body.find("</div>", b);
        return b == npos || c == npos ? std::string() : html_text(r.body.substr(b + 1, c - b - 1));
    };
    std::string extra = between("tgme_page_extra");
    if (!r.ok() || title.empty() || (title.rfind("Telegram: Contact", 0) == 0 && extra.empty())) {
        std::string w = why_down(r, "Telegram");
        return not_found(res, "Telegram", "telegram", t, w.empty() ? "No public Telegram user, channel or group is @" + t + "." : w);
    }
    Profile p{"Telegram", "telegram"};
    p.username = t;
    p.name = title;
    p.url = "https://t.me/" + t;
    p.bio = desc.rfind("You can contact @", 0) == 0 ? "" : desc;
    if (img.find("telegram.org/img/t_logo") == npos) p.avatar_url = img;
    std::string kind = extra.find("subscriber") != npos ? "Channel" : extra.find("member") != npos ? "Group" : "User / bot";
    if (str::lower(t).size() > 3 && str::lower(t).substr(str::lower(t).size() - 3) == "bot") kind = "Bot";
    p.f("Name", title);
    p.f("Username", "@" + t, p.url);
    p.f("Type", kind);
    if (kind == "Channel" || kind == "Group") p.f(kind == "Channel" ? "Subscribers" : "Members", extra);
    else if (!extra.empty() && extra[0] != '@') p.f("Status", extra);
    if (r.body.find("tgme_page_title") != npos && r.body.find("verified-icon") != npos) p.f("Verified", "Yes");
    std::vector<std::pair<std::string, int>> net, sites;   // channels it mentions or forwards, sites it links to
    if (kind == "Channel") {
        http::Resp pv = http::get("https://t.me/s/" + q(t), 12, 2'000'000, BROWSER);
        const std::string& b = pv.body;
        static const std::regex dt("datetime=\"([0-9T:\\-+]+)\"");
        std::vector<std::string> dates;
        for (std::sregex_iterator it(b.begin(), b.end(), dt), e; it != e; ++it) dates.push_back((*it)[1].str());
        if (!dates.empty()) { p.f("Latest post", day_iso(dates.back())); p.f("Posts on preview", std::to_string(dates.size()) + " (from " + day_iso(dates.front()) + ")"); }
        // the newest post number is roughly how many posts the channel has made
        static const std::regex dp("data-post=\"[^\"/]+/([0-9]+)\"");
        long long top = 0;
        for (std::sregex_iterator it(b.begin(), b.end(), dp), e; it != e; ++it) top = std::max(top, std::stoll((*it)[1].str()));
        if (top > 0) p.f("Posts in total (about)", str::fmt_int(top));
        // media counters on the channel card
        static const std::regex ct("counter_value\">([^<]+)</span> <span class=\"counter_type\">([a-z]+)");
        std::vector<std::string> media;
        for (std::sregex_iterator it(b.begin(), b.end(), ct), e; it != e; ++it)
            if ((*it)[2].str() != "subscribers" && (*it)[2].str() != "members") media.push_back((*it)[1].str() + " " + (*it)[2].str());
        if (!media.empty()) p.f("Media shared", str::join(media, " · "));
        // average views per post
        static const std::regex vw("tgme_widget_message_views\">([0-9.]+)([KM]?)<");
        double vsum = 0; int vn = 0;
        for (std::sregex_iterator it(b.begin(), b.end(), vw), e; it != e; ++it) {
            double v = std::atof((*it)[1].str().c_str());
            std::string u = (*it)[2].str();
            vsum += v * (u == "M" ? 1e6 : u == "K" ? 1e3 : 1); vn++;
        }
        if (vn) {
            double avg = vsum / vn;
            char buf[32];
            if (avg >= 1e6) snprintf(buf, sizeof buf, "%.1fM", avg / 1e6); else if (avg >= 1e3) snprintf(buf, sizeof buf, "%.1fK", avg / 1e3); else snprintf(buf, sizeof buf, "%.0f", avg);
            p.f("Views per post", std::string(buf) + " on average (last " + std::to_string(vn) + ")");
        }
        // when it posts: the busiest hours in UTC hint at the owner's time zone
        if (dates.size() >= 6) {
            int hrs[24] = {0};
            for (auto& d : dates) if (d.size() >= 13) hrs[std::atoi(d.substr(11, 2).c_str()) % 24]++;
            int best = 0, bs = -1;
            for (int h = 0; h < 24; h++) { int w = hrs[h] + hrs[(h + 1) % 24] + hrs[(h + 2) % 24]; if (w > bs) { bs = w; best = h; } }
            char buf[64];
            snprintf(buf, sizeof buf, "%02d:00–%02d:00 UTC (%d of %d posts)", best, (best + 3) % 24, bs, (int)dates.size());
            p.f("Busiest posting hours", buf);
        }
        // links inside the posts: other channels (mentions and forwards) and outside sites
        std::map<std::string, int> chn, hosts;
        static const std::regex lk("<a href=\"(https?://[^\"]+)\"");
        std::string me = str::lower(t);
        auto take = [&](const std::string& u0) {
            std::string u = str::html_unesc(u0), h = str::lower(str::host_of(u));
            if (h == "t.me" || h == "telegram.me") {
                size_t s0 = u.find(".me/") + 4, s1 = u.find_first_of("/?#", s0);
                std::string c = u.substr(s0, s1 == std::string::npos ? std::string::npos : s1 - s0), lc = str::lower(c);
                if (!c.empty() && lc != me && lc != "s" && lc != "joinchat" && lc != "addstickers" && lc != "addemoji" && c[0] != '+' &&
                    !(lc.size() > 3 && lc.compare(lc.size() - 3, 3, "bot") == 0)) chn[c]++;
            } else if (!h.empty() && h != "telegram.org") hosts[str::starts(h, "www.") ? h.substr(4) : h]++;
        };
        for (size_t pos = 0; (pos = b.find("class=\"tgme_widget_message_text", pos)) != std::string::npos; pos += 30) {
            size_t end = b.find("</div>", pos);
            if (end == std::string::npos) break;
            std::string part = b.substr(pos, end - pos);
            for (std::sregex_iterator it(part.begin(), part.end(), lk), e2; it != e2; ++it) take((*it)[1].str());
        }
        static const std::regex fw("tgme_widget_message_forwarded_from_name\" href=\"(https?://[^\"]+)\"");
        for (std::sregex_iterator it(b.begin(), b.end(), fw), e2; it != e2; ++it) take((*it)[1].str());
        for (auto& [k, v] : chn) net.push_back({k, v});
        for (auto& [k, v] : hosts) sites.push_back({k, v});
        auto by = [](auto& a, auto& b2) { return a.second > b2.second; };
        std::sort(net.begin(), net.end(), by);
        std::sort(sites.begin(), sites.end(), by);
        if (net.size() > 12) net.resize(12);
        if (sites.size() > 12) sites.resize(12);
    }
    profile_out(res, p);
    if (!net.empty()) {
        res->section("Channel network");
        for (auto& [c, n] : net) res->kv("@" + c, std::to_string(n) + " mention" + (n == 1 ? "" : "s") + " or forward" + (n == 1 ? "" : "s") + " in recent posts", ACCENT, "https://t.me/" + c, true);
        res->note("Channels a channel keeps sharing are often run by the same people or are its partners.", DIM);
    }
    if (!sites.empty()) {
        res->section("Sites linked in posts");
        for (auto& [h, n] : sites) res->kv(h, std::to_string(n) + " link" + (n == 1 ? "" : "s"), TEXT, "https://" + h, false);
    }
    res->pivots({{"Telegram", p.url}, {"Web preview", "https://t.me/s/" + q(t)}, {"\xe2\x86\x92 Username search", "omnisight://username/" + t}});
    return res;
}

// ── Snapchat ─────────────────────────────────────────────────────────────────
ResultPtr snapchat(const std::string& in, const Opt&) {
    std::string t = str::lower(clean_handle(unquote(in)));
    if (str::starts(t, "add/")) t = t.substr(4);
    auto res = head("snapchat", "Snapchat profile", t, "username \xe2\x86\x92 display name, Bitmoji, public profile, subscribers");
    if (t.empty()) return not_found(res, "Snapchat", "snapchat", t, "Give a Snapchat username.");
    http::Resp r;
    { Spinner sp("snapchat.com"); r = http::get("https://www.snapchat.com/add/" + q(t), 15, 3'000'000, BROWSER); }
    json nd = script_json(r.body, "__NEXT_DATA__");
    const json& up = jo(jo(jo(nd, "props"), "pageProps"), "userProfile");
    const json& pub = jo(up, "publicProfileInfo");
    const json& ui = jo(up, "userInfo");
    if (!pub.is_object() && !ui.is_object()) { std::string w = why_down(r, "Snapchat"); return not_found(res, "Snapchat", "snapchat", t, w.empty() ? "No Snapchat account is called " + t + " (or it hides its profile)." : w); }
    Profile p{"Snapchat", "snapchat"};
    p.username = js(pub, "username").empty() ? (js(ui, "username").empty() ? t : js(ui, "username")) : js(pub, "username");
    p.name = js(pub, "title").empty() ? js(ui, "displayName") : js(pub, "title");
    if (p.name.empty()) p.name = p.username;
    p.url = "https://www.snapchat.com/add/" + p.username;
    p.bio = js(pub, "bio");
    p.avatar_url = js(pub, "profilePictureUrl");
    if (p.avatar_url.empty()) p.avatar_url = js(jo(jo(ui, "bitmoji3d"), "avatarImage"), "url");
    if (p.avatar_url.empty()) p.avatar_url = js(jo(ui, "bitmoji3d"), "avatarImage");
    if (p.avatar_url.empty()) p.avatar_url = meta_of(r.body, "og:image");
    p.f("Display name", p.name);
    p.f("Username", p.username, p.url);
    p.f("Public profile", yesno(pub.is_object()));
    if (pub.is_object()) {
        p.f("Subscribers", num(pub.value("subscriberCount", json())));
        p.f("Category", js(pub, "categoryStringId"));
        p.f("Website", js(pub, "websiteUrl"), js(pub, "websiteUrl"));
        p.f("Address (public)", js(pub, "address"));
        if (ji(pub, "creationTimestampMs")) p.f("Profile created", when(ji(pub, "creationTimestampMs") / 1000));
        if (ji(pub, "lastUpdateTimestampMs")) p.f("Last updated", when(ji(pub, "lastUpdateTimestampMs") / 1000));
        if (jb(pub, "hasStory")) p.f("Public story", "Yes");
        if (jb(pub, "isVerified") || ji(pub, "badge")) p.f("Verified", "Yes");
    }
    p.f("Snapcode", "open", js(pub, "snapcodeImageUrl").empty() ? js(ui, "snapcodeImageUrl") : js(pub, "snapcodeImageUrl"));
    const json& rel = jo(jo(jo(nd, "props"), "pageProps"), "relatedAccountsInfo");
    if (rel.is_array() && !rel.empty()) {
        std::vector<std::string> rs;
        for (auto& x : rel) if (rs.size() < 8) rs.push_back(js(jo(x, "publicProfileInfo"), "username"));
        p.f("Related accounts", str::join(rs, ", "));
    }
    profile_out(res, p);
    res->pivots({{"Snapchat profile", p.url}, {"Snap Map", "https://map.snapchat.com/"}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Pinterest ────────────────────────────────────────────────────────────────
ResultPtr pinterest(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("pinterest", "Pinterest profile", t, "username \xe2\x86\x92 followers, pins, boards, created, website");
    if (t.empty()) return not_found(res, "Pinterest", "pinterest", t, "Give a Pinterest username.");
    std::string data = json{{"options", {{"username", t}, {"field_set_key", "profile"}}}, {"context", json::object()}}.dump();
    std::vector<std::pair<std::string, std::string>> h = JSONH;
    h.push_back({"X-Requested-With", "XMLHttpRequest"});
    h.push_back({"X-Pinterest-PWS-Handler", "www/[username].js"});
    http::Resp r;
    { Spinner sp("pinterest.com"); r = http::get("https://www.pinterest.com/resource/UserResource/get/?source_url=%2F" + q(t) + "%2F&data=" + q(data), 15, 2'000'000, h); }
    json u = jo(jo(r.ok() ? r.js() : json(), "resource_response"), "data");
    if (js(u, "username").empty()) { std::string w = why_down(r, "Pinterest"); return not_found(res, "Pinterest", "pinterest", t, w.empty() ? "No Pinterest account is called " + t + "." : w); }
    Profile p{"Pinterest", "pinterest"};
    p.username = js(u, "username");
    p.name = js(u, "full_name").empty() ? p.username : js(u, "full_name");
    p.url = "https://www.pinterest.com/" + p.username + "/";
    p.bio = js(u, "about");
    p.avatar_url = js(u, "image_xlarge_url").empty() ? js(u, "image_large_url") : js(u, "image_xlarge_url");
    p.f("Name", js(u, "full_name"));
    p.f("Username", p.username, p.url);
    p.f("User ID", js(u, "id"));
    p.f("Followers", num(u.value("follower_count", json())));
    p.f("Following", num(u.value("following_count", json())));
    p.f("Pins", num(u.value("pin_count", json())));
    p.f("Boards", num(u.value("board_count", json())));
    if (ji(u, "profile_views") > 0) p.f("Monthly views", num(u["profile_views"]));
    p.f("Created", js(u, "created_at"));
    p.f("Country", js(u, "country"));
    p.f("Location", js(u, "location"));
    p.f("Website", js(u, "website_url"), js(u, "website_url"));
    if (jb(u, "domain_verified")) p.f("Verified website", js(u, "domain_url"));
    if (jb(u, "is_verified_merchant")) p.f("Verified merchant", "Yes");
    if (jb(u, "is_partner")) p.f("Business account", "Yes");
    profile_out(res, p);
    res->pivots({{"Pinterest profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Duolingo ─────────────────────────────────────────────────────────────────
ResultPtr duolingo(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "profile/")) t = t.substr(8);
    auto res = head("duolingo", "Duolingo learner", t, "username \xe2\x86\x92 real name, courses, streak, XP, joined");
    if (t.empty()) return not_found(res, "Duolingo", "duolingo", t, "Give a Duolingo username.");
    http::Resp r;
    { Spinner sp("duolingo.com"); r = http::get("https://www.duolingo.com/2017-06-30/users?username=" + q(t), 12, 2'000'000, JSONH); }
    json us = jo(r.ok() ? r.js() : json(), "users");
    if (!us.is_array() || us.empty()) { std::string w = why_down(r, "Duolingo"); return not_found(res, "Duolingo", "duolingo", t, w.empty() ? "No Duolingo learner is called " + t + "." : w); }
    const json& u = us[0];
    Profile p{"Duolingo", "duolingo"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = "https://www.duolingo.com/profile/" + p.username;
    p.bio = js(u, "bio");
    std::string pic = js(u, "picture");
    if (!pic.empty() && pic.find("defaults") == npos) p.avatar_url = (str::starts(pic, "//") ? "https:" + pic : pic) + "/xlarge";
    p.f("Name", js(u, "name"));
    p.f("Username", p.username, p.url);
    p.f("User ID", num(u.value("id", json())));
    p.f("Joined", day(ji(u, "creationDate")));
    p.f("Streak", num(u.value("streak", json())) + " days");
    const json& cs = jo(jo(u, "streakData"), "currentStreak");
    if (!js(cs, "startDate").empty()) p.f("Streak started", js(cs, "startDate") + " \xc2\xb7 last lesson " + js(cs, "lastExtendedDate"));
    p.f("Total XP", num(u.value("totalXp", json())));
    p.f("Super / Plus", yesno(jb(u, "hasPlus")));
    p.f("Learning from", js(u, "fromLanguage"));
    p.f("Motivation", js(u, "motivation"));
    p.f("Heard of Duolingo from", js(u, "acquisitionSurveyReason"));
    if (u.contains("courses") && u["courses"].is_array()) {
        std::vector<std::pair<long long, std::string>> cv;
        for (auto& c : u["courses"]) cv.push_back({ji(c, "xp"), js(c, "title") + " (" + js(c, "fromLanguage") + "\xe2\x86\x92" + js(c, "learningLanguage") + ", " + thousands(ji(c, "xp")) + " XP)"});
        std::sort(cv.rbegin(), cv.rend());
        std::vector<std::string> s; for (auto& c : cv) s.push_back(c.second);
        p.f("Courses", std::to_string(cv.size()) + ": " + str::join(s, ", "));
    }
    if (u.contains("roles") && u["roles"].is_array() && u["roles"].size() > 1) { std::vector<std::string> rs; for (auto& x : u["roles"]) if (x.is_string()) rs.push_back(x.get<std::string>()); p.f("Roles", str::join(rs, ", ")); }
    profile_out(res, p);
    res->pivots({{"Duolingo profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Linktree ─────────────────────────────────────────────────────────────────
ResultPtr linktree(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("linktree", "Linktree page", t, "username \xe2\x86\x92 every link and social account on the page");
    if (t.empty()) return not_found(res, "Linktree", "linktree", t, "Give a Linktree username.");
    http::Resp r;
    { Spinner sp("linktr.ee"); r = http::get("https://linktr.ee/" + q(t), 15, 3'000'000, BROWSER); }
    json pp = jo(jo(script_json(r.body, "__NEXT_DATA__"), "props"), "pageProps");
    const json& a = jo(pp, "account");
    if (!a.is_object()) { std::string w = why_down(r, "Linktree"); return not_found(res, "Linktree", "linktree", t, w.empty() ? "No Linktree page is called " + t + "." : w); }
    Profile p{"Linktree", "linktree"};
    p.username = js(a, "username").empty() ? t : js(a, "username");
    p.name = js(a, "pageTitle").empty() ? p.username : js(a, "pageTitle");
    p.url = "https://linktr.ee/" + p.username;
    p.bio = js(a, "description");
    p.avatar_url = js(a, "profilePictureUrl");
    p.f("Title", js(a, "pageTitle"));
    p.f("Username", p.username, p.url);
    p.f("Account ID", num(a.value("id", json())));
    if (jb(a, "isVerified") || jb(a, "verified")) p.f("Verified", "Yes");
    p.f("Created", js(a, "createdAt").size() > 9 ? day_iso(js(a, "createdAt")) : day(ji(a, "createdAt") / 1000));
    p.f("Time zone", js(a, "timezone"));
    const json& sl = a.contains("socialLinks") ? a["socialLinks"] : jo(pp, "socialLinks");
    if (sl.is_array()) for (auto& s : sl) p.f("Social: " + str::lower(js(s, "type")), js(s, "url"), js(s, "url"));
    const json& ls = a.contains("links") ? a["links"] : jo(pp, "links");
    if (ls.is_array()) for (auto& l : ls) if (!js(l, "url").empty()) p.f("Link: " + (js(l, "title").empty() ? "untitled" : js(l, "title")), js(l, "url"), js(l, "url"));
    profile_out(res, p);
    res->pivots({{"Linktree page", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Keybase ──────────────────────────────────────────────────────────────────
ResultPtr keybase(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("keybase", "Keybase user", t, "username \xe2\x86\x92 cryptographically proven accounts, PGP key");
    if (t.empty()) return not_found(res, "Keybase", "keybase", t, "Give a Keybase username.");
    json j;
    http::Resp r;
    { Spinner sp("keybase.io"); r = http::get("https://keybase.io/_/api/1.0/user/lookup.json?usernames=" + q(t) + "&fields=basics,profile,proofs_summary,pictures,public_keys", 12, 2'000'000, JSONH); }
    j = r.status ? r.js() : json();
    const json& th = jo(j, "them");
    if (!th.is_array() || th.empty() || !th[0].is_object()) { std::string w = why_down(r, "Keybase"); return not_found(res, "Keybase", "keybase", t, w.empty() ? "No Keybase user is called " + t + "." : w); }
    const json& u = th[0];
    Profile p{"Keybase", "keybase"};
    p.username = js(jo(u, "basics"), "username");
    p.name = js(jo(u, "profile"), "full_name").empty() ? p.username : js(jo(u, "profile"), "full_name");
    p.url = "https://keybase.io/" + p.username;
    p.bio = js(jo(u, "profile"), "bio");
    p.avatar_url = js(jo(jo(u, "pictures"), "primary"), "url");
    p.f("Name", js(jo(u, "profile"), "full_name"));
    p.f("Username", p.username, p.url);
    p.f("Location", js(jo(u, "profile"), "location"));
    p.f("Joined", day(ji(jo(u, "basics"), "ctime")));
    const json& all = jo(jo(u, "proofs_summary"), "all");
    if (all.is_array()) for (auto& pr : all) p.f("Proven: " + js(pr, "proof_type"), js(pr, "nametag"), js(pr, "service_url"));
    std::string fp = js(jo(jo(u, "public_keys"), "primary"), "key_fingerprint");
    if (!fp.empty()) p.f("PGP fingerprint", str::upper(fp), "https://keybase.io/" + p.username + "/pgp_keys.asc");
    profile_out(res, p);
    res->pivots({{"Keybase profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Hacker News ──────────────────────────────────────────────────────────────
ResultPtr hackernews(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (t.find("id=") != npos) t = t.substr(t.find("id=") + 3);
    auto res = head("hackernews", "Hacker News user", t, "username \xe2\x86\x92 karma, created, about, submissions");
    if (t.empty()) return not_found(res, "Hacker News", "hackernews", t, "Give a Hacker News username.");
    json u;
    http::Resp r;
    { Spinner sp("hacker-news.firebaseio.com"); r = http::get("https://hacker-news.firebaseio.com/v0/user/" + q(t) + ".json", 12, 4'000'000, JSONH); }
    u = r.ok() ? r.js() : json();
    if (js(u, "id").empty()) { std::string w = why_down(r, "Hacker News"); return not_found(res, "Hacker News", "hackernews", t, w.empty() ? "No Hacker News user is called " + t + " (names are case-sensitive)." : w); }
    Profile p{"Hacker News", "hackernews"};
    p.username = js(u, "id");
    p.name = p.username;
    p.url = "https://news.ycombinator.com/user?id=" + p.username;
    p.bio = html_text(js(u, "about"));
    p.f("Username", p.username, p.url);
    p.f("Created", day(ji(u, "created")));
    p.f("Karma", num(u.value("karma", json())));
    if (u.contains("submitted") && u["submitted"].is_array()) p.f("Posts + comments", thousands((long long)u["submitted"].size()));
    static const std::regex em("[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}");
    std::smatch m;
    if (std::regex_search(p.bio, m, em)) p.f("Email (in about)", m.str(), "mailto:" + m.str());
    profile_out(res, p);
    res->pivots({{"HN profile", p.url}, {"Comments", "https://news.ycombinator.com/threads?id=" + p.username},
                 {"Algolia search", "https://hn.algolia.com/?type=all&query=author%3A" + q(p.username)}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── DEV Community ────────────────────────────────────────────────────────────
ResultPtr devto(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    auto res = head("dev", "DEV profile", t, "username \xe2\x86\x92 name, joined, GitHub, X, location");
    if (t.empty()) return not_found(res, "DEV", "dev", t, "Give a dev.to username.");
    json u, arts;
    http::Resp r;
    {
        Spinner sp("dev.to");
        auto a = std::async(std::launch::async, [&] { return http::get_json("https://dev.to/api/articles?username=" + q(t) + "&per_page=100", 12, JSONH); });
        r = http::get("https://dev.to/api/users/by_username?url=" + q(t), 12, 400'000, JSONH);
        u = r.ok() ? r.js() : json();
        arts = a.get();
    }
    if (js(u, "username").empty()) { std::string w = why_down(r, "DEV"); return not_found(res, "DEV", "dev", t, w.empty() ? "No dev.to user is called " + t + "." : w); }
    Profile p{"DEV", "dev"};
    p.username = js(u, "username");
    p.name = js(u, "name").empty() ? p.username : js(u, "name");
    p.url = "https://dev.to/" + p.username;
    p.bio = js(u, "summary");
    p.avatar_url = js(u, "profile_image");
    p.f("Name", js(u, "name"));
    p.f("Username", p.username, p.url);
    p.f("User ID", num(u.value("id", json())));
    p.f("Joined", js(u, "joined_at"));
    p.f("Location", js(u, "location"));
    p.f("Website", js(u, "website_url"), js(u, "website_url"));
    if (!js(u, "github_username").empty()) p.f("GitHub", js(u, "github_username"), "https://github.com/" + js(u, "github_username"));
    if (!js(u, "twitter_username").empty()) p.f("X / Twitter", js(u, "twitter_username"), "https://x.com/" + js(u, "twitter_username"));
    if (arts.is_array() && !arts.empty()) { p.f("Articles", std::to_string(arts.size())); p.f("Latest article", js(arts[0], "title") + " \xc2\xb7 " + day_iso(js(arts[0], "published_at")), js(arts[0], "url")); }
    profile_out(res, p);
    res->pivots({{"DEV profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + p.username}});
    return res;
}

// ── Spotify ──────────────────────────────────────────────────────────────────
ResultPtr spotify(const std::string& in, const Opt&) {
    std::string t = clean_handle(unquote(in));
    if (str::starts(t, "user/")) t = t.substr(5);
    auto res = head("spotify", "Spotify user", t, "user ID \xe2\x86\x92 display name, followers, public playlists");
    if (t.empty()) return not_found(res, "Spotify", "spotify", t, "Give a Spotify user ID (from open.spotify.com/user/\xe2\x80\xa6).");
    http::Resp r;
    { Spinner sp("open.spotify.com"); r = http::get("https://open.spotify.com/user/" + q(t), 15, 2'000'000, BROWSER); }
    std::string title = meta_of(r.body, "og:title"), desc = meta_of(r.body, "og:description");
    if (!r.ok() || title.empty() || title == "Spotify") { std::string w = why_down(r, "Spotify"); return not_found(res, "Spotify", "spotify", t, w.empty() ? "No Spotify user has the ID " + t + "." : w); }
    Profile p{"Spotify", "spotify"};
    p.username = t;
    p.name = title;
    p.url = "https://open.spotify.com/user/" + t;
    p.avatar_url = meta_of(r.body, "og:image");
    p.f("Display name", title);
    p.f("User ID", t, p.url);
    p.f("Summary", desc);
    static const std::regex fl("([0-9.,]+[KkMm]?) [Ff]ollowers"), pl("([0-9.,]+) [Pp]ublic [Pp]laylists");
    std::smatch m;
    if (std::regex_search(r.body, m, fl)) p.f("Followers", m[1].str());
    if (std::regex_search(r.body, m, pl)) p.f("Public playlists", m[1].str());
    profile_out(res, p);
    res->pivots({{"Spotify profile", p.url}, {"\xe2\x86\x92 Username search", "omnisight://username/" + t}});
    return res;
}

// ── Facebook public page details ─────────────────────────────────────────────
// For pages (businesses, public figures) facebook.com shows the intro card to logged-out visitors:
// category, likes, and the contact info the page owner chose to publish.
namespace {
void facebook_public(Profile& p, const std::string& url) {
    http::Resp r = http::get(url, 15, 4'000'000, BROWSER);
    if (!r.ok()) return;
    std::string title = meta_of(r.body, "og:title"), desc = meta_of(r.body, "og:description"), img = meta_of(r.body, "og:image");
    if (!title.empty() && title != "Facebook" && title.find("Log in") == npos) p.name = title;
    if (!img.empty()) p.avatar_url = img;
    if (!desc.empty() && desc.find("Log in") == npos) p.f("Summary", desc);
    for (const char* k : {"userID", "pageID", "profile_owner", "delegate_page_id"}) {
        std::string id = jstr_in(r.body, k);
        if (!id.empty() && str::is_digits(id) && id != "0") { p.f("Numeric ID", id, "https://www.facebook.com/profile.php?id=" + id); break; }
    }
    std::string cat = jstr_in(r.body, "category_name");
    if (!cat.empty()) p.f("Category", cat);
    // Contact items on the intro card are plain "text" strings; keep only what is plainly a phone or email.
    std::set<std::string> phones, mails;
    size_t pos = 0;
    while ((pos = r.body.find("\"text\":\"", pos)) != npos && phones.size() + mails.size() < 6) {
        std::string v = jstr_in(r.body, "text", pos);
        pos += 8;
        if (v.size() > 60) continue;
        if (is_phone(v) && v.find_first_of("+(- ") != npos) phones.insert(v);
        else if (looks_email(v)) mails.insert(v);
    }
    for (auto& ph : phones) p.f("Phone (public page)", ph, "tel:" + str::replace_all(str::replace_all(ph, " ", ""), "-", ""));
    for (auto& m : mails) p.f("Email (public page)", m, "mailto:" + m);
    static const std::regex likes("([0-9.,]+[KkMm]?) (likes|followers)");
    std::smatch m;
    if (std::regex_search(desc, m, likes)) p.f(m[2].str() == "likes" ? "Likes" : "Followers", m[1].str());
}
}  // namespace

// ── Breaches for every platform ──────────────────────────────────────────────
// Known breaches of the platform itself (from the HIBP + XposedOrNot catalogues), and, for any email
// the profile shows publicly, the names of breaches that email appears in. Names only, never records.
namespace {
const std::map<std::string, std::vector<std::string>>& platform_domains() {
    static const std::map<std::string, std::vector<std::string>> m = {
        {"Discord", {"discord.com", "discord.gg"}}, {"Roblox", {"roblox.com"}}, {"Minecraft", {"minecraft.net", "mojang.com"}},
        {"TikTok", {"tiktok.com"}}, {"Steam", {"steampowered.com", "steamcommunity.com"}}, {"FiveM", {"fivem.net", "cfx.re"}},
        {"Facebook", {"facebook.com"}}, {"Instagram", {"instagram.com"}}, {"X", {"twitter.com", "x.com"}}, {"Reddit", {"reddit.com"}},
        {"GitHub", {"github.com"}}, {"GitLab", {"gitlab.com"}}, {"YouTube", {"youtube.com"}}, {"Twitch", {"twitch.tv"}}, {"Kick", {"kick.com"}},
        {"Bluesky", {"bsky.app"}}, {"Mastodon", {"mastodon.social"}}, {"Telegram", {"telegram.org", "t.me"}}, {"Snapchat", {"snapchat.com"}},
        {"Pinterest", {"pinterest.com"}}, {"Duolingo", {"duolingo.com"}}, {"Linktree", {"linktr.ee", "linktree.com"}}, {"Keybase", {"keybase.io"}},
        {"Hacker News", {"ycombinator.com"}}, {"DEV", {"dev.to"}}, {"Spotify", {"spotify.com"}}, {"Chess.com", {"chess.com"}}, {"Lichess", {"lichess.org"}},
        {"Hugging Face", {"huggingface.co"}}, {"Codeberg", {"codeberg.org"}}, {"npm", {"npmjs.com"}}, {"Codeforces", {"codeforces.com"}},
        {"LeetCode", {"leetcode.com"}}, {"Speedrun.com", {"speedrun.com"}}, {"Monkeytype", {"monkeytype.com"}}, {"Scratch", {"scratch.mit.edu"}},
        {"OpenStreetMap", {"openstreetmap.org"}}, {"Gravatar", {"gravatar.com"}}, {"Wattpad", {"wattpad.com"}}, {"Mixcloud", {"mixcloud.com"}},
        {"Lobsters", {"lobste.rs"}}, {"Docker Hub", {"docker.com"}}, {"Sketchfab", {"sketchfab.com"}}, {"AniList", {"anilist.co"}},
        {"Wikipedia", {"wikipedia.org", "wikimedia.org"}}, {"TryHackMe", {"tryhackme.com"}}, {"Medium", {"medium.com"}}, {"SoundCloud", {"soundcloud.com"}},
        {"Bitbucket", {"bitbucket.org"}}, {"about.me", {"about.me"}}, {"Untappd", {"untappd.com"}}, {"Flickr", {"flickr.com"}}, {"Vimeo", {"vimeo.com"}},
        {"Pastebin", {"pastebin.com"}}};
    return m;
}
json slim_breach(const json& b) {
    json cl = json::array();
    for (auto& c : b.value("classes", json::array())) if (c.is_string() && cl.size() < 8) cl.push_back(c);
    return {{"name", b.value("name", "")}, {"title", b.value("title", b.value("name", ""))}, {"domain", b.value("domain", "")},
            {"date", b.value("date", "")}, {"count", b.value("count", 0LL)}, {"classes", cl}, {"logo", b.value("logo", "")},
            {"desc", b.value("desc", "")}, {"verified", b.value("verified", true)}};
}
}  // namespace

void attach_breaches(ResultPtr res, const std::string& platform) {
    if (!res || !res->data.is_object()) return;
    auto it = platform_domains().find(platform);
    if (it == platform_domains().end()) return;
    // Public emails the profile shows.
    std::set<std::string> emails;
    if (res->data.contains("fields") && res->data["fields"].is_array())
        for (auto& f : res->data["fields"]) {
            std::string v = js(f, "v");
            v = v.substr(0, v.find(' '));
            if (looks_email(v)) emails.insert(str::lower(v));
        }
    std::vector<std::future<std::pair<std::string, json>>> checks;
    for (auto& e : emails)
        if (checks.size() < 4)
            checks.push_back(std::async(std::launch::async, [e] { return std::make_pair(e, http::get_json("https://api.xposedornot.com/v1/check-email/" + http::q(e), 12, {{"User-Agent", "ReconX"}})); }));
    const json& cat = breach_catalog();
    json site = json::array();
    std::set<std::string> seen;
    std::string pl = str::lower(platform);
    for (auto& b : cat) {
        std::string bd = str::lower(b.value("domain", "")), bn = str::lower(b.value("name", ""));
        bool hit = false;
        for (auto& d : it->second) hit |= !bd.empty() && (bd == d || mod::registrable(bd) == d);
        if (!hit && bd.empty()) hit = bn == pl;
        if (hit && seen.insert(bn).second) site.push_back(slim_breach(b));
    }
    json acct = json::array();
    for (auto& f : checks) {
        auto [email, j] = f.get();
        std::set<std::string> names;
        const json& bl = jo(j, "breaches");
        if (bl.is_array()) for (auto& row : bl) for (auto& n : (row.is_array() ? row : json::array({row}))) if (n.is_string()) names.insert(n.get<std::string>());
        json list = json::array();
        for (auto& n : names) {
            json one = {{"name", n}, {"title", n}, {"domain", ""}, {"date", ""}, {"count", 0}, {"classes", json::array()}};
            for (auto& b : cat) if (str::lower(b.value("name", "")) == str::lower(n)) { one = slim_breach(b); break; }
            list.push_back(one);
        }
        acct.push_back({{"email", email}, {"checked", bl.is_array() || jo(j, "Error").is_string() || j.contains("Error")}, {"breaches", list}});
    }
    res->data["breaches"] = site;
    res->data["breach_domain"] = it->second[0];
    res->data["account_breaches"] = acct;
    res->section("Breaches");
    res->kv(platform + " breaches", site.empty() ? "none known" : std::to_string(site.size()), site.empty() ? OK : WARN, "", !site.empty());
    for (auto& b : site) res->kv(b["title"].get<std::string>(), b["date"].get<std::string>() + (b["count"].get<long long>() ? " \xc2\xb7 " + thousands(b["count"].get<long long>()) + " accounts" : ""), WARN);
    for (auto& a : acct) res->kv(a["email"].get<std::string>(), a["breaches"].empty() ? "in no known breach" : std::to_string(a["breaches"].size()) + " breaches", a["breaches"].empty() ? OK : BAD);
}
