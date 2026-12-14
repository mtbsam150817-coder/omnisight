// ReconX 5.6 — deep modules (included by recon.cpp inside namespace mod, after social.inc):
//   subdomains: certificate transparency + passive DNS sources, live check, hosting, takeover hints
//   github_deep: a GitHub account investigated: commit identities, time zone, keys, orgs, links
//   fediverse:   Bluesky (DID history, verification, network) and Mastodon/ActivityPub accounts
// (intel.hpp is included at the top of recon.cpp)

namespace {

// ── small shared bits ────────────────────────────────────────────────────────
std::string hours_text(const std::array<int, 24>& h, int total) {   // "most active 18–23 (62%)"
    if (total < 5) return "";
    int best = 0, bs = 0;
    for (int s = 0; s < 24; s++) {   // the busiest 6-hour window
        int sum = 0;
        for (int k = 0; k < 6; k++) sum += h[(s + k) % 24];
        if (sum > best) { best = sum; bs = s; }
    }
    char buf[96];
    snprintf(buf, sizeof buf, "%02d:00–%02d:00 (%d%% of %d)", bs, (bs + 6) % 24, best * 100 / total, total);
    return buf;
}
std::string hours_bar(const std::array<int, 24>& h) {   // a 24-character sparkline
    static const char* B[] = {"\xe2\x96\x81", "\xe2\x96\x82", "\xe2\x96\x83", "\xe2\x96\x84", "\xe2\x96\x85", "\xe2\x96\x86", "\xe2\x96\x87", "\xe2\x96\x88"};
    int mx = *std::max_element(h.begin(), h.end());
    if (!mx) return "";
    std::string s;
    for (int v : h) s += v ? B[std::min(7, v * 8 / (mx + 1))] : " ";
    return s;
}
int hour_of_iso(const std::string& s) { return s.size() >= 13 && isdigit((unsigned char)s[11]) ? atoi(s.substr(11, 2).c_str()) : -1; }
std::string top_list(const std::map<std::string, int>& m, size_t n, const char* sep = ", ") {
    std::vector<std::pair<int, std::string>> v;
    for (auto& [k, c] : m) v.push_back({c, k});
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    std::vector<std::string> out;
    for (auto& [c, k] : v) { if (out.size() >= n) break; out.push_back(k + (c > 1 ? " (" + std::to_string(c) + ")" : "")); }
    return str::join(out, sep);
}
std::string host_of_url(std::string u) {
    size_t p = u.find("://");
    if (p == npos) return "";
    u = u.substr(p + 3);
    u = u.substr(0, u.find_first_of("/?#:"));
    u = str::lower(u);
    return str::starts(u, "www.") ? u.substr(4) : u;
}
// UTC offset → where people with that offset usually are (a hint, not a fact)
std::string offset_region(int mins) {
    static const std::map<int, const char*> R = {
        {-600, "Hawaii"}, {-540, "Alaska"}, {-480, "US/Canada Pacific"}, {-420, "US Mountain / Pacific summer"}, {-360, "US Central / Mountain summer, Mexico"},
        {-300, "US Eastern / Central summer, Colombia, Peru"}, {-240, "US Eastern summer, Atlantic Canada, Venezuela, Chile"}, {-180, "Brazil, Argentina"},
        {-120, "South Georgia, Greenland summer"}, {-60, "Azores, Cape Verde"}, {0, "UK, Ireland, Portugal (winter), Iceland, West Africa, or a computer set to UTC"},
        {60, "Central Europe (winter), UK/Ireland/Portugal summer, West/Central Africa"}, {120, "Central Europe summer, Eastern Europe winter, South Africa, Egypt"},
        {180, "Eastern Europe summer, Moscow, Turkey, East Africa, Saudi Arabia"}, {210, "Iran"}, {240, "UAE, Oman, Caucasus"}, {270, "Afghanistan"},
        {300, "Pakistan, Uzbekistan"}, {330, "India, Sri Lanka"}, {345, "Nepal"}, {360, "Bangladesh, Kazakhstan"}, {420, "Thailand, Vietnam, Indonesia (west)"},
        {480, "China, Singapore, Philippines, Western Australia, Taiwan, Hong Kong"}, {540, "Japan, Korea"}, {570, "South Australia (winter)"},
        {600, "Eastern Australia (winter), Vladivostok"}, {630, "South Australia (summer)"}, {660, "Eastern Australia (summer)"}, {720, "New Zealand (winter)"},
        {780, "New Zealand (summer)"}};
    auto it = R.find(mins);
    return it == R.end() ? "" : it->second;
}
std::string offset_str(int mins) {
    char b[16];
    snprintf(b, sizeof b, "UTC%c%02d:%02d", mins < 0 ? '-' : '+', std::abs(mins) / 60, std::abs(mins) % 60);
    return b;
}
std::string ssh_fingerprint(const std::string& line) {   // "ssh-ed25519 AAAA… comment" → "SHA256:…"
    auto parts = str::split(str::trim(line), ' ');
    if (parts.size() < 2) return "";
    std::string b = parts[1];
    for (auto& c : b) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    while (!b.empty() && b.back() == '=') b.pop_back();
    std::string blob = hashing::b64url_decode(b);
    if (blob.empty()) return "";
    std::string hex = hashing::sha256(blob), raw;   // hex → bytes → base64, like ssh-keygen -l
    for (size_t i = 0; i + 1 < hex.size(); i += 2) raw += (char)std::stoi(hex.substr(i, 2), nullptr, 16);
    std::string fp = hashing::b64_encode(raw);
    while (!fp.empty() && fp.back() == '=') fp.pop_back();
    return "SHA256:" + fp;
}

// ═════════════════════════════════════════════════════════════════════════════
// Subdomains
// ═════════════════════════════════════════════════════════════════════════════
struct Sub {
    std::set<std::string> src;
    std::string first, last, issuer;   // certificate dates (not_before of the oldest, not_after of the newest)
    std::vector<std::string> ips, cname;
    bool resolved = false, live = false, nx = false;
    std::string owner, city, cloud, takeover;
    std::vector<std::string> tags;
};

// CNAME targets that can be claimed by someone else when the service account is gone
// (after EdOverflow/can-i-take-over-xyz). `nx` = the dangling target simply does not resolve;
// `body` = the service answers with this text for unclaimed names.
struct Takeover { const char* suffix; const char* service; const char* body; };
const Takeover TAKEOVERS[] = {
    {".github.io", "GitHub Pages", "There isn't a GitHub Pages site here"},
    {".herokuapp.com", "Heroku", "No such app"}, {".herokudns.com", "Heroku", "No such app"},
    {".s3.amazonaws.com", "AWS S3", "NoSuchBucket"}, {".s3-website", "AWS S3", "NoSuchBucket"},
    {".azurewebsites.net", "Azure App Service", ""}, {".cloudapp.net", "Azure", ""}, {".cloudapp.azure.com", "Azure", ""},
    {".trafficmanager.net", "Azure Traffic Manager", ""}, {".blob.core.windows.net", "Azure Storage", "The specified resource does not exist"},
    {".azureedge.net", "Azure CDN", ""}, {".azure-api.net", "Azure API Management", ""}, {".azurefd.net", "Azure Front Door", ""},
    {".myshopify.com", "Shopify", "Sorry, this shop is currently unavailable"}, {".fastly.net", "Fastly", "Fastly error: unknown domain"},
    {".pantheonsite.io", "Pantheon", "The gods are wise"}, {".domains.tumblr.com", "Tumblr", "Whatever you were looking for doesn't currently exist at this address"},
    {".surge.sh", "Surge.sh", "project not found"}, {".bitbucket.io", "Bitbucket", "Repository not found"},
    {".zendesk.com", "Zendesk", "Help Center Closed"}, {".readme.io", "ReadMe", "Project doesnt exist... yet!"},
    {".helpscoutdocs.com", "Help Scout", "No settings were found for this company"}, {".ghost.io", "Ghost", "Site unavailable"},
    {".wordpress.com", "WordPress.com", "Do you want to register"}, {".strikinglydns.com", "Strikingly", "PAGE NOT FOUND"},
    {".ngrok.io", "ngrok", "Tunnel"}, {".launchrock.com", "LaunchRock", "It looks like you may have taken a wrong turn"},
    {".kinsta.cloud", "Kinsta", "No Site For Domain"}, {".canny.io", "Canny", "Company Not Found"}, {".short.gy", "Short.io", "Link does not exist"},
    {".webflow.io", "Webflow", "The page you are looking for doesn't exist or has been moved"}, {".netlify.app", "Netlify", "Not Found - Request ID"},
    {".unbouncepages.com", "Unbounce", "The requested URL was not found on this server"}, {".agilecrm.com", "Agile CRM", "Sorry, this page is no longer available"},
    {".furyns.com", "Gemfury", "404: This page could not be found"}, {".elasticbeanstalk.com", "AWS Elastic Beanstalk", ""},
};

const std::vector<std::pair<std::regex, const char*>>& sub_tags() {
    static const std::vector<std::pair<std::regex, const char*>> T = [] {
        std::vector<std::pair<std::regex, const char*>> v;
        auto add = [&](const char* rx, const char* tag) { v.push_back({std::regex(rx, std::regex::icase), tag}); };
        add(R"((^|[.-])(dev|develop|development|devel)\d*([.-]|$))", "development");
        add(R"((^|[.-])(stag|staging|stage|preprod|pre-prod|uat|qa|test|testing|sandbox|demo|beta|alpha|canary)\d*([.-]|$))", "test / staging");
        add(R"((^|[.-])(admin|administrator|panel|cpanel|whm|plesk|manage|manager|dashboard|backend|cms|wp-admin)\d*([.-]|$))", "admin panel");
        add(R"((^|[.-])(vpn|remote|citrix|rdp|rdweb|gateway|gw|sslvpn|anyconnect|globalprotect|fortigate|pulse)\d*([.-]|$))", "remote access");
        add(R"((^|[.-])(sso|auth|login|signin|idp|adfs|okta|identity|accounts?|oauth|keycloak)\d*([.-]|$))", "login / SSO");
        add(R"((^|[.-])(mail|smtp|imap|pop3?|mx|webmail|owa|exchange|autodiscover|outlook)\d*([.-]|$))", "mail");
        add(R"((^|[.-])(jenkins|gitlab|git|svn|jira|confluence|bitbucket|ci|cd|build|artifactory|nexus|sonar|sonarqube|teamcity|drone|argo|harbor|registry)\d*([.-]|$))", "dev tooling");
        add(R"((^|[.-])(grafana|kibana|prometheus|elastic|elasticsearch|splunk|zabbix|nagios|monitor|monitoring|status|metrics|logs?)\d*([.-]|$))", "monitoring");
        add(R"((^|[.-])(db|database|sql|mysql|postgres|pg|mongo|redis|phpmyadmin|adminer)\d*([.-]|$))", "database");
        add(R"((^|[.-])(backup|bak|old|legacy|archive|temp|tmp)\d*([.-]|$))", "old / backup");
        add(R"((^|[.-])(internal|intranet|corp|private|priv|local|lan|office)\d*([.-]|$))", "internal");
        add(R"((^|[.-])(api|apis|graphql|rest|ws|gateway-api)\d*([.-]|$))", "API");
        add(R"((^|[.-])(ftp|sftp|files?|upload|uploads|share|cdn|static|assets|media|img|s3)\d*([.-]|$))", "files / CDN");
        return v;
    }();
    return T;
}

bool private_ip(const std::string& ip) {   // RFC 1918, CGNAT, loopback, link-local, reserved
    unsigned a, b, c, d;
    if (sscanf(ip.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return ip.rfind("fd", 0) == 0 || ip.rfind("fc", 0) == 0 || ip == "::1";
    return a == 10 || a == 127 || a == 0 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 100 && b >= 64 && b <= 127) ||
           (a == 169 && b == 254) || a >= 240;
}
int tag_weight(const std::string& t) {
    static const std::map<std::string, int> W = {{"admin panel", 9}, {"remote access", 9}, {"database", 9}, {"dev tooling", 8}, {"internal", 8}, {"old / backup", 7},
                                                 {"monitoring", 7}, {"development", 6}, {"test / staging", 6}, {"login / SSO", 5}, {"API", 3}, {"mail", 2}, {"files / CDN", 1}};
    auto it = W.find(t);
    return it == W.end() ? 0 : it->second;
}

struct DohAns { bool ok = false, nx = false; std::vector<std::string> a, cname; };
DohAns doh_a(const std::string& name) {
    DohAns r;
    for (const char* base : {"https://cloudflare-dns.com/dns-query?", "https://dns.google/resolve?"}) {
        json j = http::get_json(std::string(base) + "name=" + q(name) + "&type=A", 8, {{"Accept", "application/dns-json"}});
        if (!j.is_object() || !j.contains("Status")) continue;
        r.ok = true;
        r.nx = j.value("Status", 0) == 3;
        if (j.contains("Answer") && j["Answer"].is_array())
            for (auto& a : j["Answer"]) {
                int t = a.value("type", 0);
                std::string d = a.contains("data") && a["data"].is_string() ? a["data"].get<std::string>() : "";
                while (!d.empty() && d.back() == '.') d.pop_back();
                if (t == 1) r.a.push_back(d);
                else if (t == 5) r.cname.push_back(str::lower(d));
            }
        return r;
    }
    return r;
}

}   // namespace

ResultPtr subdomains(const std::string& in, const Opt&) {
    std::string t = str::lower(str::trim(unquote(in)));
    if (t.find("://") != npos) t = host_of_url(t);
    while (!t.empty() && (t.back() == '.' || t.back() == '/')) t.pop_back();
    if (str::starts(t, "*.")) t = t.substr(2);
    if (str::starts(t, "www.")) t = t.substr(4);
    std::string dom = t;
    auto res = std::make_shared<Result>("subdomains", dom);
    banner("Subdomains", dom, "certificate logs + passive DNS \xc2\xb7 live check \xc2\xb7 hosting \xc2\xb7 takeover hints");
    if (!is_domain(dom)) { res->note("Give a domain, e.g. example.com.", BAD); return res; }
    if (dom != registrable(dom)) res->note("Searching under " + dom + ". For the whole organisation, search " + registrable(dom) + ".", DIM);

    std::map<std::string, Sub> subs;
    std::mutex mx;
    std::vector<std::pair<std::string, std::string>> state;   // source, outcome
    auto valid = [&](std::string h) -> std::string {
        h = str::lower(str::trim(h));
        while (!h.empty() && (h.back() == '.' || h.back() == ',')) h.pop_back();
        while (str::starts(h, "*.")) h = h.substr(2);
        if (h.size() > 253 || h.size() <= dom.size()) return h == dom ? h : "";
        if (!str::ends(h, "." + dom)) return "";
        for (char c : h) if (!(isalnum((unsigned char)c) || c == '-' || c == '.' || c == '_')) return "";
        if (h.find("..") != npos) return "";
        return h;
    };
    auto put = [&](const std::string& raw, const std::string& src, const std::string& nb = "", const std::string& na = "", const std::string& iss = "") {
        std::string h = valid(raw);
        if (h.empty()) return;
        std::lock_guard<std::mutex> g(mx);
        Sub& s = subs[h];
        s.src.insert(src);
        if (!nb.empty() && (s.first.empty() || nb < s.first)) s.first = nb.substr(0, 10);
        if (!na.empty() && na > s.last) { s.last = na.substr(0, 10); if (!iss.empty()) s.issuer = iss; }
    };
    auto say = [&](const std::string& src, const std::string& what) { std::lock_guard<std::mutex> g(mx); state.push_back({src, what}); };
    {
        Spinner sp("crt.sh \xc2\xb7 CertSpotter \xc2\xb7 HackerTarget \xc2\xb7 urlscan \xc2\xb7 subdomain.center \xc2\xb7 RapidDNS \xc2\xb7 Wayback");
        Pool p(7);
        p.submit([&] {   // certificate transparency: every TLS certificate ever logged for the domain
            // crt.sh is often overloaded: one patient try, then a retry only while the whole source stays under about 50 s
            auto t0 = std::chrono::steady_clock::now();
            auto spent = [&] { return (int)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count(); };
            http::Resp r = http::get("https://crt.sh/json?q=" + q(dom), 35, 40'000'000, JSONH);
            for (int tries = 0; tries < 2 && !r.ok() && spent() < 30; tries++) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                r = http::get(tries ? "https://crt.sh/json?q=" + q(dom) : "https://crt.sh/?q=%25." + q(dom) + "&output=json", std::max(8, 48 - spent()), 40'000'000, JSONH);
            }
            json j = r.ok() ? r.js() : json();
            if (!j.is_array()) return say("crt.sh", r.status ? "answered " + std::to_string(r.status) : "no answer (it is often slow)");
            std::set<std::string> n;
            for (auto& c : j) {
                std::string iss = js(c, "issuer_name");
                size_t o = iss.find("O=");
                if (o != npos) iss = iss.substr(o + 2, iss.find(',', o) - o - 2);
                for (auto& h : str::split(js(c, "name_value"), '\n')) { put(h, "crt.sh", js(c, "not_before"), js(c, "not_after"), iss); n.insert(h); }
                put(js(c, "common_name"), "crt.sh", js(c, "not_before"), js(c, "not_after"), iss);
            }
            say("crt.sh", std::to_string(j.size()) + " certificates");
        });
        p.submit([&] {
            std::string after;
            size_t n = 0;
            for (int page = 0; page < 4; page++) {
                json j = http::get_json("https://api.certspotter.com/v1/issuances?domain=" + q(dom) + "&include_subdomains=true&expand=dns_names&expand=issuer" +
                                        (after.empty() ? "" : "&after=" + after), 20, JSONH);
                if (!j.is_array()) { if (!page) return say("CertSpotter", "no answer (hourly limit?)"); break; }
                for (auto& c : j) {
                    std::string iss = js(jo(c, "issuer"), "friendly_name");
                    if (iss.empty()) iss = js(jo(c, "issuer"), "name");
                    if (c.contains("dns_names") && c["dns_names"].is_array())
                        for (auto& h : c["dns_names"]) if (h.is_string()) put(h.get<std::string>(), "CertSpotter", js(c, "not_before"), js(c, "not_after"), iss);
                    after = js(c, "id");
                }
                n += j.size();
                if (j.size() < 100) break;
            }
            say("CertSpotter", std::to_string(n) + " certificates");
        });
        p.submit([&] {   // passive DNS with current addresses
            http::Resp r = http::get("https://api.hackertarget.com/hostsearch/?q=" + q(dom), 25);
            if (!r.ok() || r.body.find("API count exceeded") != npos || r.body.find("error") == 0) return say("HackerTarget", r.ok() ? "daily free limit used up" : "no answer");
            int n = 0;
            for (auto& l : str::split(r.body, '\n')) { auto f = str::split(l, ','); if (!f.empty() && !f[0].empty()) { put(f[0], "HackerTarget"); n++; } }
            say("HackerTarget", std::to_string(n) + " names");
        });
        p.submit([&] {   // pages people scanned on urlscan.io
            json j = http::get_json("https://urlscan.io/api/v1/search/?q=domain:" + q(dom) + "&size=1000", 25, JSONH);
            if (!j.is_object()) return say("urlscan.io", "no answer");
            int n = 0;
            if (j.contains("results") && j["results"].is_array())
                for (auto& x : j["results"]) { put(js(jo(x, "page"), "domain"), "urlscan.io"); put(js(jo(x, "task"), "domain"), "urlscan.io"); n++; }
            say("urlscan.io", std::to_string(n) + " scans");
        });
        p.submit([&] {
            json j = http::get_json("https://api.subdomain.center/?domain=" + q(dom), 30, JSONH);
            if (!j.is_array()) return say("subdomain.center", "no answer");
            for (auto& h : j) if (h.is_string()) put(h.get<std::string>(), "subdomain.center");
            say("subdomain.center", std::to_string(j.size()) + " names");
        });
        p.submit([&] {
            http::Resp r = http::get("https://rapiddns.io/subdomain/" + q(dom) + "?full=1", 30, 8'000'000);
            if (!r.ok()) return say("RapidDNS", "no answer");
            static const std::regex TD(R"(<td>([a-zA-Z0-9_.-]+)</td>)");
            int n = 0;
            for (auto it = std::sregex_iterator(r.body.begin(), r.body.end(), TD); it != std::sregex_iterator(); ++it) { put((*it)[1].str(), "RapidDNS"); n++; }
            say("RapidDNS", std::to_string(n) + " rows");
        });
        p.submit([&] {   // hosts the Internet Archive ever saved
            http::Resp r = http::get("https://web.archive.org/cdx/search/cdx?url=*." + q(dom) + "&fl=original&collapse=urlkey&limit=20000", 40, 12'000'000);
            if (!r.ok()) return say("Wayback Machine", "no answer");
            std::set<std::string> hs;
            for (auto& l : str::split(r.body, '\n')) { std::string h = host_of_url(str::trim(l)); if (!h.empty()) hs.insert(h); }
            for (auto& h : hs) put(h, "Wayback Machine");
            say("Wayback Machine", std::to_string(hs.size()) + " hosts in archived links");
        });
        p.wait();
    }
    subs.erase(dom);
    if (subs.empty()) {
        res->section("Sources");
        for (auto& [s, w] : state) res->kv(s, w, DIM);
        res->note("No subdomains found in public sources. Small or new domains often have none.", DIM);
        return res;
    }
    // wildcard DNS: a made-up name resolving means "resolves" proves nothing
    std::set<std::string> wild;
    {
        DohAns w = doh_a("zq" + std::to_string(time(nullptr) % 100000) + "x7." + dom);
        for (auto& a : w.a) wild.insert(a);
    }
    // check names: the ones seen by most sources and with the newest certificates first
    std::vector<std::string> names;
    for (auto& [h, s] : subs) names.push_back(h);
    std::stable_sort(names.begin(), names.end(), [&](auto& a, auto& b) {
        auto& x = subs[a]; auto& y = subs[b];
        if (x.src.size() != y.src.size()) return x.src.size() > y.src.size();
        return x.last > y.last;
    });
    const size_t CHECK = 700;
    size_t nchk = std::min(names.size(), CHECK);
    {
        Spinner sp("checking " + std::to_string(nchk) + " names in DNS");
        parallel_for((int)nchk, 40, [&](int i) {
            DohAns a = doh_a(names[i]);
            std::lock_guard<std::mutex> g(mx);
            Sub& s = subs[names[i]];
            s.resolved = a.ok;
            s.nx = a.nx;
            s.ips = a.a;
            s.cname = a.cname;
            bool only_wild = !a.a.empty() && std::all_of(a.a.begin(), a.a.end(), [&](auto& ip) { return wild.count(ip) > 0; }) && a.cname.empty();
            s.live = !a.a.empty() && !only_wild;
        });
    }
    // hosting owners (offline Intel database), tags, takeover hints
    std::map<std::string, json> owner;
    std::vector<std::string> tk_check;
    for (auto& h : names) {
        Sub& s = subs[h];
        for (auto& ip : s.ips) if (!owner.count(ip) && !private_ip(ip)) owner[ip] = ::intel::ip_brief(ip);
        if (!s.ips.empty() && private_ip(s.ips[0])) { s.owner = "private network"; s.tags.push_back("internal IP"); }
        else if (!s.ips.empty()) {
            const json& o = owner[s.ips[0]];
            s.owner = o.value("org", "");
            s.city = o.value("city", "");
            s.cloud = o.value("cloud", "");
        }
        std::string label = h.substr(0, h.size() - dom.size() - 1);
        for (auto& [rx, tag] : sub_tags()) if (std::regex_search(label, rx)) s.tags.push_back(tag);
        for (auto& c : s.cname)
            for (auto& tk : TAKEOVERS)
                if (c.find(tk.suffix) != npos) {
                    if (s.ips.empty() && s.resolved) s.takeover = std::string(tk.service) + ": " + h + " points to " + c + ", which no longer resolves";
                    else if (*tk.body) tk_check.push_back(h);
                }
    }
    if (tk_check.size() > 30) tk_check.resize(30);
    parallel_for((int)tk_check.size(), 10, [&](int i) {
        const std::string& h = tk_check[i];
        http::Resp r = http::get("https://" + h + "/", 10, 200'000);
        if (!r.status) r = http::get("http://" + h + "/", 10, 200'000);
        std::lock_guard<std::mutex> g(mx);
        Sub& s = subs[h];
        for (auto& c : s.cname)
            for (auto& tk : TAKEOVERS)
                if (c.find(tk.suffix) != npos && *tk.body && r.body.find(tk.body) != npos)
                    s.takeover = std::string(tk.service) + ": " + h + " → " + c + " shows \"" + tk.body + "\" (unclaimed)";
    });

    // ── output ──
    int live = 0, dead = 0;
    std::string oldest;
    std::map<std::string, int> hosting, srcs;
    for (auto& [h, s] : subs) {
        if (s.live) live++;
        else if (s.resolved) dead++;
        if (!s.first.empty() && (oldest.empty() || s.first < oldest)) oldest = s.first;
        if (s.live) hosting[!s.cloud.empty() ? s.cloud.substr(0, s.cloud.find(" (")) : !s.owner.empty() ? s.owner : "unknown network"]++;
        for (auto& x : s.src) srcs[x]++;
    }
    res->section("Summary");
    res->kv("Subdomains found", thousands((long long)subs.size()) + " unique names from " + std::to_string(srcs.size()) + " sources", WHITE, "", true);
    res->kv("Live now", std::to_string(live) + " resolve in DNS" + (nchk < subs.size() ? " (checked the " + std::to_string(nchk) + " best-sourced names)" : ""), live ? OK : DIM);
    res->kv("Gone", std::to_string(dead) + " no longer resolve: old projects, history", DIM);
    if (!wild.empty()) res->kv("Wildcard DNS", "*." + dom + " answers for any name (" + str::join(std::vector<std::string>(wild.begin(), wild.end()), ", ") + "): those are ignored", WARN);
    if (!oldest.empty()) res->kv("Oldest certificate seen", oldest);
    int leaks = 0;
    for (auto& [h, s] : subs) if (!s.ips.empty() && private_ip(s.ips[0])) leaks++;
    if (leaks) res->kv("Internal names in public DNS", std::to_string(leaks) + " names point at private addresses (10.x, 172.16–31.x, 192.168.x): they reveal internal hosts and network layout", WARN, "", true);

    std::vector<std::string> tk;
    for (auto& h : names) if (!subs[h].takeover.empty()) tk.push_back(h);
    if (!tk.empty()) {
        res->section("Possible subdomain takeover");
        for (auto& h : tk) res->kv(h, subs[h].takeover, BAD, "https://github.com/EdOverflow/can-i-take-over-xyz", true);
        res->note("A name that points at a deleted cloud resource can be claimed by anyone, who then serves content on the organisation's domain. Confirm by hand before reporting it to the owner.", WARN);
    }
    std::vector<std::string> look;
    for (auto& h : names) if (subs[h].live && !subs[h].tags.empty()) look.push_back(h);
    auto score = [&](const std::string& h) { int m = 0; for (auto& tg : subs[h].tags) m = std::max(m, tag_weight(tg) + (tg == "internal IP" ? 10 : 0)); return m; };
    std::stable_sort(look.begin(), look.end(), [&](auto& a, auto& b) { return score(a) > score(b); });
    if (!look.empty()) {
        res->section("Worth a look (" + std::to_string(look.size()) + ")");
        size_t shown = 0;
        for (auto& h : look) {
            if (shown++ >= 60) break;
            auto& s = subs[h];
            res->kv(h, str::join(s.tags, ", ") + " \xc2\xb7 " + (s.ips.empty() ? "" : s.ips[0]) + (s.owner.empty() ? "" : " \xc2\xb7 " + s.owner), score(h) >= 6 ? WARN : TEXT, "https://" + h, true);
        }
    }
    res->section("Live subdomains (" + std::to_string(live) + ")");
    size_t shown = 0;
    for (auto& h : names) {
        auto& s = subs[h];
        if (!s.live) continue;
        if (shown++ >= 250) { res->note("+" + std::to_string(live - 250) + " more live names in the data.", DIM); break; }
        std::string v = str::join(std::vector<std::string>(s.ips.begin(), s.ips.begin() + std::min<size_t>(3, s.ips.size())), ", ");
        if (!s.cname.empty()) v += " \xc2\xb7 via " + s.cname.back();
        if (!s.cloud.empty()) v += " \xc2\xb7 " + s.cloud.substr(0, s.cloud.find(" ("));
        else if (!s.owner.empty()) v += " \xc2\xb7 " + s.owner;
        if (!s.first.empty()) v += " \xc2\xb7 cert since " + s.first;
        res->kv(h, v, TEXT, "https://" + h, true);
    }
    if (!hosting.empty()) {
        res->section("Where it is hosted");
        std::vector<std::pair<int, std::string>> hv;
        for (auto& [k, n] : hosting) hv.push_back({n, k});
        std::sort(hv.rbegin(), hv.rend());
        for (size_t i = 0; i < hv.size() && i < 14; i++) res->kv(hv[i].second, std::to_string(hv[i].first) + " live subdomain" + (hv[i].first == 1 ? "" : "s"));
    }
    std::vector<std::string> gone;
    for (auto& h : names) if (!subs[h].live && subs[h].resolved) gone.push_back(h);
    if (!gone.empty()) {
        res->section("Historic, no longer in DNS (" + std::to_string(gone.size()) + ")");
        for (size_t i = 0; i < gone.size() && i < 120; i++) {
            auto& s = subs[gone[i]];
            res->kv(gone[i], (s.first.empty() ? "seen in " : "cert " + s.first + (s.last.empty() ? "" : " → " + s.last) + " \xc2\xb7 seen in ") + str::join(std::vector<std::string>(s.src.begin(), s.src.end()), ", "), DIM,
                    "https://web.archive.org/web/*/" + gone[i] + "*");
        }
    }
    res->section("Sources");
    for (auto& [s, w] : state) res->kv(s, w + (srcs.count(s) ? " \xc2\xb7 " + std::to_string(srcs[s]) + " unique names" : ""), srcs.count(s) ? TEXT : DIM);
    // structured rows for the app's table view
    json rows = json::array();
    for (auto& h : names) {
        auto& s = subs[h];
        rows.push_back({{"host", h}, {"live", s.live}, {"checked", s.resolved}, {"ips", s.ips}, {"cname", s.cname.empty() ? std::string() : s.cname.back()}, {"owner", s.owner}, {"cloud", s.cloud},
                        {"city", s.city}, {"first", s.first}, {"last", s.last}, {"issuer", s.issuer}, {"tags", s.tags}, {"takeover", s.takeover},
                        {"sources", std::vector<std::string>(s.src.begin(), s.src.end())}});
    }
    res->data = {{"view", "subdomains"}, {"domain", dom}, {"rows", rows}, {"wildcard", !wild.empty()}, {"live", live}, {"total", subs.size()}};
    res->pivots({{"crt.sh", "https://crt.sh/?q=%25." + dom}, {"Domain module", "omnisight://domain/" + dom}, {"Lookalike domains", "omnisight://typo/" + dom},
                 {"Wayback history", "omnisight://wayback/" + dom}});
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// GitHub investigation
// ═════════════════════════════════════════════════════════════════════════════
ResultPtr github_deep(const std::string& in, const Opt&) {
    std::string raw = str::trim(unquote(in));
    std::vector<std::pair<std::string, std::string>> H = {{"User-Agent", "ReconX"}, {"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    // RECONX_GH_TEST points every GitHub host at a local test server (offline tests only)
    const char* tb = getenv("RECONX_GH_TEST");
    std::string API = tb ? std::string(tb) + "/api" : "https://api.github.com", WEB = tb ? std::string(tb) + "/web" : "https://github.com",
                RAW = tb ? std::string(tb) + "/raw" : "https://raw.githubusercontent.com";
    auto api = [&](const std::string& path, int to = 15) { return http::get(API + path, to, 3'000'000, H); };
    std::string t = raw;
    if (t.find("github.com/") != npos) { t = t.substr(t.find("github.com/") + 11); t = t.substr(0, t.find_first_of("/?#")); }
    if (!t.empty() && t[0] == '@') t = t.substr(1);
    auto res = std::make_shared<Result>("github", t);
    banner("GitHub investigation", t, "profile \xc2\xb7 commit identities \xc2\xb7 time zone \xc2\xb7 keys \xc2\xb7 orgs \xc2\xb7 linked accounts");
    if (t.empty()) { res->note("Give a GitHub username, profile link or e-mail address.", BAD); return res; }
    auto limited = [&](const http::Resp& r) { return r.status == 403 || r.status == 429; };
    // an e-mail: find the account that commits with it (or shows it publicly)
    if (is_email(t)) {
        Spinner sp("api.github.com search");
        http::Resp a = api("/search/commits?q=author-email:" + q(t) + "&per_page=20&sort=author-date");
        http::Resp b = api("/search/users?q=" + q(t) + "+in:email");
        std::map<std::string, int> logins;
        if (a.ok()) for (auto& it : jo(a.js(), "items")) { std::string l = js(jo(it, "author"), "login"); if (!l.empty()) logins[l]++; }
        if (b.ok()) for (auto& it : jo(b.js(), "items")) logins[js(it, "login")] += 5;
        res->section("Accounts using " + t);
        if (logins.empty()) {
            res->kv("Result", limited(a) || limited(b) ? "GitHub's search limit is used up; try again in a minute" : "no GitHub account commits with or shows this address", DIM);
            return res;
        }
        std::string best;
        int bn = 0;
        for (auto& [l, n] : logins) { res->kv(l, std::to_string(n) + (n == 1 ? " match" : " matches"), ACCENT, "omnisight://github/" + l, true); if (n > bn) { bn = n; best = l; } }
        res->note("Investigating " + best + " below.", DIM);
        t = best;
        res->target = raw + " \xe2\x86\x92 " + t;
    }
    http::Resp ur;
    { Spinner sp("api.github.com"); ur = api("/users/" + q(t), 12); }
    json u = ur.ok() ? ur.js() : json();
    if (js(u, "login").empty()) {
        res->note(limited(ur) ? "GitHub's hourly limit for this connection (60 calls) is used up. Try again later." : ur.status == 404 ? "No GitHub account is called " + t + "." : "GitHub did not answer.", BAD);
        return res;
    }
    std::string login = js(u, "login"), base = "/users/" + q(login);
    long long uid = ji(u, "id");
    json repos, orgs, soc, gpg, gists, ev;
    std::string sshkeys, readme;
    {
        Spinner sp("repositories \xc2\xb7 organisations \xc2\xb7 keys \xc2\xb7 gists \xc2\xb7 events");
        Pool p(8);
        p.submit([&] { repos = api(base + "/repos?per_page=100&sort=pushed&type=owner").js(); });
        p.submit([&] { orgs = api(base + "/orgs").js(); });
        p.submit([&] { soc = api(base + "/social_accounts").js(); });
        p.submit([&] { gpg = api(base + "/gpg_keys").js(); });
        p.submit([&] { gists = api(base + "/gists?per_page=30").js(); });
        p.submit([&] { ev = api(base + "/events/public?per_page=100").js(); });
        p.submit([&] { http::Resp r = http::get(WEB + "/" + q(login) + ".keys", 12, 200'000); if (r.ok()) sshkeys = r.body; });
        p.submit([&] {
            http::Resp r = http::get(RAW + "/" + q(login) + "/" + q(login) + "/HEAD/README.md", 12, 300'000);
            if (r.ok()) readme = r.body;
        });
        p.wait();
    }
    // commits in the account's own recent repositories: name + address used, and (from .patch) the clock offset
    struct Ident { std::set<std::string> names; int n = 0; std::string first, last; };
    std::map<std::string, Ident> ids;
    std::map<int, int> offsets;
    std::array<int, 24> hours{};
    std::array<int, 7> wdays{};
    int stamped = 0;
    std::vector<std::pair<std::string, std::string>> shas;   // repo, sha
    std::vector<std::string> own;
    if (repos.is_array())
        for (auto& r : repos) if (!jb(r, "fork") && own.size() < 6) own.push_back(js(r, "name"));
    std::mutex mx;
    auto note_ident = [&](std::string em, const std::string& nm, const std::string& date, bool count = true) {
        em = str::lower(str::trim(em));
        if (em.empty() || em == "noreply@github.com") return;
        std::lock_guard<std::mutex> g(mx);
        Ident& id = ids[em];
        if (!nm.empty()) id.names.insert(nm);
        if (count) id.n++;
        if (!date.empty()) { if (id.first.empty() || date < id.first) id.first = date.substr(0, 10); if (date.substr(0, 10) > id.last) id.last = date.substr(0, 10); }
    };
    {
        Spinner sp("commits in " + std::to_string(own.size()) + " repositories");
        parallel_for((int)own.size(), 6, [&](int i) {
            json c = api("/repos/" + q(login) + "/" + q(own[i]) + "/commits?author=" + q(login) + "&per_page=30").js();
            if (!c.is_array()) return;
            for (auto& x : c) {
                const json& cm = jo(x, "commit");
                note_ident(js(jo(cm, "author"), "email"), js(jo(cm, "author"), "name"), js(jo(cm, "author"), "date"));
                std::string ce = js(jo(cm, "committer"), "email");
                if (ce != js(jo(cm, "author"), "email")) note_ident(ce, js(jo(cm, "committer"), "name"), js(jo(cm, "committer"), "date"));
                std::lock_guard<std::mutex> g(mx);
                if (shas.size() < 40) shas.push_back({own[i], js(x, "sha")});
            }
        });
        if (ev.is_array())   // older event payloads still carry commit authors
            for (auto& e : ev)
                if (js(e, "type") == "PushEvent")
                    for (auto& c : jo(jo(e, "payload"), "commits")) note_ident(js(jo(c, "author"), "email"), js(jo(c, "author"), "name"), js(e, "created_at"));
        // .patch files keep the author's own clock: "Date: Tue, 3 Jan 2023 21:14:02 +0100"
        if (shas.size() > 24) { std::vector<std::pair<std::string, std::string>> pick; for (size_t i = 0; i < shas.size(); i += shas.size() / 24 + 1) pick.push_back(shas[i]); shas = pick; }
        parallel_for((int)shas.size(), 8, [&](int i) {
            http::Resp r = http::get(WEB + "/" + q(login) + "/" + q(shas[i].first) + "/commit/" + shas[i].second + ".patch", 12, 64'000);
            if (!r.ok()) return;
            static const std::regex D(R"(\nDate: \w{3}, (\d{1,2}) \w{3} \d{4} (\d{2}):(\d{2}):\d{2} ([+-])(\d{2})(\d{2}))");
            static const std::regex F(R"(^From: (.*?) <([^>]+)>)", std::regex::multiline);
            std::smatch m;
            std::string head = r.body.substr(0, 4000);
            if (std::regex_search(head, m, D)) {
                int off = (atoi(m[5].str().c_str()) * 60 + atoi(m[6].str().c_str())) * (m[4].str() == "-" ? -1 : 1);
                std::lock_guard<std::mutex> g(mx);
                offsets[off]++;
                hours[atoi(m[2].str().c_str()) % 24]++;
                stamped++;
            }
            static const std::regex W(R"(\nDate: (\w{3}),)");
            if (std::regex_search(head, m, W)) {
                static const std::map<std::string, int> WD = {{"Mon", 0}, {"Tue", 1}, {"Wed", 2}, {"Thu", 3}, {"Fri", 4}, {"Sat", 5}, {"Sun", 6}};
                std::lock_guard<std::mutex> g(mx);
                if (WD.count(m[1].str())) wdays[WD.at(m[1].str())]++;
            }
            if (std::regex_search(head, m, F)) note_ident(m[2].str(), m[1].str(), std::string(), false);
        });
    }

    // ── account ──
    res->section("GitHub account");
    res->kv("Name", js(u, "name").empty() ? login : js(u, "name"), WHITE, js(u, "html_url"), true);
    res->kv("Username", "@" + login, TEXT, js(u, "html_url"));
    res->kv("Account ID", std::to_string(uid) + " \xc2\xb7 private commit address " + std::to_string(uid) + "+" + login + "@users.noreply.github.com", DIM);
    if (js(u, "type") != "User") res->kv("Type", js(u, "type"), WARN);
    res->kv("Created", day_iso(js(u, "created_at")) + " \xc2\xb7 profile last changed " + day_iso(js(u, "updated_at")));
    if (!js(u, "bio").empty()) res->kv("Bio", js(u, "bio"));
    if (!js(u, "company").empty()) res->kv("Company", js(u, "company"), ACCENT, "", true);
    if (!js(u, "location").empty()) res->kv("Location (self-described)", js(u, "location"), ACCENT, "", true);
    if (!js(u, "email").empty()) res->kv("Public e-mail", js(u, "email"), ACCENT, "omnisight://email/" + js(u, "email"), true);
    std::string blog = js(u, "blog");
    if (!blog.empty()) res->kv("Website", blog, ACCENT, blog.find("://") == npos ? "https://" + blog : blog, true);
    if (jb(u, "hireable")) res->kv("Hireable", "yes");
    res->kv("Followers / following", num(u.value("followers", json())) + " / " + num(u.value("following", json())));
    res->kv("Public repos / gists", num(u.value("public_repos", json())) + " / " + num(u.value("public_gists", json())));

    // ── identities ──
    std::set<std::string> pivot_emails, pivot_domains;
    if (!ids.empty()) {
        res->section("Identities in commits (" + std::to_string(ids.size()) + ")");
        std::vector<std::pair<int, std::string>> order;
        for (auto& [e, id] : ids) order.push_back({id.n, e});
        std::sort(order.rbegin(), order.rend());
        for (auto& [n, e] : order) {
            auto& id = ids[e];
            bool noreply = e.find("noreply") != npos;
            std::string d = e.substr(e.find('@') + 1);
            std::string kind = noreply ? "GitHub's private address" : free_mail(d) ? "personal mailbox" : "own / work domain: " + d;
            std::string v = kind + (id.names.empty() ? "" : " \xc2\xb7 as " + str::join(std::vector<std::string>(id.names.begin(), id.names.end()), ", ")) +
                            (n ? " \xc2\xb7 " + std::to_string(n) + " commit" + (n == 1 ? "" : "s") : "") + (id.first.empty() ? "" : " \xc2\xb7 " + id.first + (id.last != id.first ? " → " + id.last : ""));
            res->kv(e, v, noreply ? DIM : ACCENT, noreply ? "" : "omnisight://email/" + e, !noreply);
            if (!noreply) { pivot_emails.insert(e); if (!free_mail(d)) pivot_domains.insert(d); }
        }
        res->note("The address in a commit is whatever the person's git was set up with. It is very often their real personal or work address.", DIM);
    }

    // ── time zone ──
    if (stamped) {
        res->section("Time zone and working hours");
        std::vector<std::pair<int, int>> ov;
        for (auto& [o, n] : offsets) ov.push_back({n, o});
        std::sort(ov.rbegin(), ov.rend());
        for (size_t i = 0; i < ov.size() && i < 4; i++) {
            std::string reg = offset_region(ov[i].second);
            res->kv(offset_str(ov[i].second), std::to_string(ov[i].first) + " of " + std::to_string(stamped) + " sampled commits" + (reg.empty() ? "" : " \xc2\xb7 " + reg), i == 0 ? ACCENT : TEXT, "", i == 0);
        }
        if (ov.size() >= 2 && std::abs(ov[0].second - ov[1].second) == 60) res->kv("Daylight saving", "two offsets one hour apart: a region that changes clocks in summer", DIM);
        std::string ht = hours_text(hours, stamped);
        if (!ht.empty()) res->kv("Usual hours (their own clock)", ht + "  " + hours_bar(hours));
        int we = wdays[5] + wdays[6], wk = 0;
        for (int i = 0; i < 7; i++) wk += wdays[i];
        if (wk >= 5) res->kv("Weekends", std::to_string(we * 100 / wk) + "% of commits on Saturday or Sunday" + (we * 100 / wk < 12 ? ": looks like work hours" : we * 100 / wk > 40 ? ": a hobby rhythm" : ""));
        res->note("Read from the commits' own timestamps. It shows the clock of the computer that made them, which is usually where the person lives.", DIM);
    }

    // ── keys ──
    auto keys = str::split(str::trim(sshkeys), '\n');
    bool anykey = gpg.is_array() && !gpg.empty();
    for (auto& k : keys) anykey |= !str::trim(k).empty();
    if (anykey) {
        res->section("Keys");
        if (gpg.is_array())
            for (auto& k : gpg) {
                std::vector<std::string> em;
                for (auto& e : jo(k, "emails")) { em.push_back(js(e, "email") + (jb(e, "verified") ? " \xe2\x9c\x93" : "")); if (jb(e, "verified")) pivot_emails.insert(str::lower(js(e, "email"))); }
                res->kv("GPG key " + js(k, "key_id"), "created " + day_iso(js(k, "created_at")) + (js(k, "expires_at").empty() ? "" : " \xc2\xb7 expires " + day_iso(js(k, "expires_at"))) +
                        (em.empty() ? "" : " \xc2\xb7 " + str::join(em, ", ")), ACCENT, "https://keys.openpgp.org/search?q=" + js(k, "key_id"), !em.empty());
            }
        int ks = 0;
        for (auto& k : keys) {
            k = str::trim(k);
            if (k.empty() || ks >= 12) continue;
            ks++;
            res->kv("SSH key", k.substr(0, k.find(' ')) + " \xc2\xb7 " + ssh_fingerprint(k), TEXT, "https://github.com/" + login + ".keys");
        }
        res->note("The same SSH key fingerprint on another account (GitLab, a server's authorized_keys) means the same person or computer.", DIM);
    }

    // ── organisations, linked accounts ──
    std::vector<std::pair<std::string, std::string>> links;
    if (soc.is_array()) for (auto& s : soc) links.push_back({js(s, "provider"), js(s, "url")});
    if (!js(u, "twitter_username").empty()) links.push_back({"twitter", "https://x.com/" + js(u, "twitter_username")});
    if (!readme.empty()) {
        static const std::regex L(R"((https?://[^\s)\]"'<>]+))");
        std::set<std::string> seen;
        for (auto it = std::sregex_iterator(readme.begin(), readme.end(), L); it != std::sregex_iterator(); ++it) {
            std::string url = (*it)[1].str();
            std::string h = host_of_url(url);
            static const std::set<std::string> SKIP = {"github.com", "raw.githubusercontent.com", "img.shields.io", "github-readme-stats.vercel.app", "camo.githubusercontent.com",
                                                       "komarev.com", "skillicons.dev", "cdn.jsdelivr.net", "readme-typing-svg.demolab.com", "user-images.githubusercontent.com",
                                                       "github-profile-trophy.vercel.app", "streak-stats.demolab.com", "capsule-render.vercel.app", "visitor-badge.laobi.icu", "badges.pufler.dev"};
            if (h.empty() || SKIP.count(h) || !seen.insert(h + url.substr(0, 60)).second || links.size() > 30) continue;
            links.push_back({"profile README", url});
        }
        for (auto& e : find_emails(readme, 10)) { pivot_emails.insert(str::lower(e)); links.push_back({"e-mail in README", "mailto:" + e}); }
    }
    if ((orgs.is_array() && !orgs.empty()) || !links.empty()) {
        res->section("Organisations and linked accounts");
        if (orgs.is_array()) for (auto& o : orgs) res->kv("Organisation", js(o, "login") + (js(o, "description").empty() ? "" : " \xc2\xb7 " + js(o, "description")), ACCENT, "https://github.com/" + js(o, "login"), true);
        for (auto& [k, v] : links) res->kv(k, str::starts(v, "mailto:") ? v.substr(7) : v, ACCENT, v, true);
    }

    // ── repositories ──
    if (repos.is_array() && !repos.empty()) {
        std::map<std::string, int> langs, topics;
        std::vector<std::pair<long long, std::string>> stars;
        int forks = 0;
        std::set<std::string> homes;
        for (auto& r : repos) {
            if (jb(r, "fork")) { forks++; continue; }
            if (!js(r, "language").empty()) langs[js(r, "language")]++;
            for (auto& tp : jo(r, "topics")) if (tp.is_string()) topics[tp.get<std::string>()]++;
            stars.push_back({ji(r, "stargazers_count"), js(r, "name")});
            std::string hp = host_of_url(js(r, "homepage"));
            if (!hp.empty() && !str::ends(hp, "github.io")) homes.insert(hp);
        }
        res->section("Repositories");
        res->kv("Own / forks", std::to_string((int)repos.size() - forks) + " own \xc2\xb7 " + std::to_string(forks) + " forks (of the 100 most recently pushed)");
        if (!langs.empty()) res->kv("Languages", top_list(langs, 8));
        if (!topics.empty()) res->kv("Topics", top_list(topics, 12));
        std::sort(stars.rbegin(), stars.rend());
        for (size_t i = 0; i < stars.size() && i < 6; i++)
            if (stars[i].first > 0) res->kv("\xe2\x98\x85 " + thousands(stars[i].first), stars[i].second, TEXT, "https://github.com/" + login + "/" + stars[i].second);
        res->kv("Last push", day_iso(js(repos[0], "pushed_at")) + " \xc2\xb7 " + js(repos[0], "name"), TEXT, js(repos[0], "html_url"));
        for (auto& h : homes) { res->kv("Project website", h, ACCENT, "omnisight://domain/" + h, true); pivot_domains.insert(registrable(h)); }
    }
    if (gists.is_array() && !gists.empty()) {
        res->section("Gists (" + std::to_string(gists.size()) + ")");
        for (size_t i = 0; i < gists.size() && i < 8; i++) {
            std::string d = js(gists[i], "description");
            std::vector<std::string> fs;
            for (auto& [fn, _] : jo(gists[i], "files").items()) fs.push_back(fn);
            res->kv(day_iso(js(gists[i], "created_at")), (d.empty() ? str::join(fs, ", ") : d), TEXT, js(gists[i], "html_url"));
        }
    }
    if (ev.is_array() && !ev.empty()) {
        std::map<std::string, int> kinds, repos_touched;
        std::array<int, 24> eh{};
        for (auto& e : ev) {
            std::string k = js(e, "type");
            if (str::ends(k, "Event")) k = k.substr(0, k.size() - 5);
            kinds[k]++;
            repos_touched[js(jo(e, "repo"), "name")]++;
            int h = hour_of_iso(js(e, "created_at"));
            if (h >= 0) eh[h]++;
        }
        res->section("Recent public activity (" + std::to_string(ev.size()) + " events)");
        res->kv("Latest", day_iso(js(ev[0], "created_at")));
        res->kv("What", top_list(kinds, 8));
        res->kv("Where", top_list(repos_touched, 6));
        std::string ht = hours_text(eh, (int)ev.size());
        if (!ht.empty()) res->kv("Active hours (UTC)", ht + "  " + hours_bar(eh));
    }
    std::vector<std::pair<std::string, std::string>> pv = {{"GitHub profile", js(u, "html_url")}, {"\xe2\x86\x92 Username search", "omnisight://username/" + login},
                                                           {"\xe2\x86\x92 Identity trace", "omnisight://trace/" + login}};
    for (auto& e : pivot_emails) if (pv.size() < 10) pv.push_back({"\xe2\x86\x92 " + e, "omnisight://email/" + e});
    for (auto& d : pivot_domains) if (pv.size() < 13) pv.push_back({"\xe2\x86\x92 " + d, "omnisight://domain/" + d});
    res->pivots(pv);
    std::string av = fetch_image(js(u, "avatar_url"), 2'000'000);
    if (!av.empty()) { res->avatar = av; res->avatar_from = "GitHub avatar"; }
    res->note("Uses GitHub's public API without a key: about 15 of the 60 calls an hour per connection.", DIM);
    return res;
}

// ═════════════════════════════════════════════════════════════════════════════
// Fediverse & Bluesky
// ═════════════════════════════════════════════════════════════════════════════
namespace {
const char* BIG_INSTANCES[] = {"mastodon.social", "mastodon.online", "mstdn.social", "mas.to", "mastodon.world", "infosec.exchange", "fosstodon.org",
                               "hachyderm.io", "techhub.social", "universeodon.com", "mastodon.art", "social.vivaldi.net"};

void post_stats(Result& r, const std::vector<std::string>& times, const std::map<std::string, int>& langs, const std::map<std::string, int>& apps,
                const std::map<std::string, int>& mentions, const std::map<std::string, int>& tags, const std::map<std::string, int>& domains,
                const std::string& mention_prefix) {
    if (times.empty()) return;
    std::array<int, 24> h{};
    for (auto& t : times) { int x = hour_of_iso(t); if (x >= 0) h[x]++; }
    r.kv("Posts sampled", std::to_string(times.size()) + " \xc2\xb7 newest " + day_iso(times.front()) + " \xc2\xb7 oldest " + day_iso(times.back()));
    std::string ht = hours_text(h, (int)times.size());
    if (!ht.empty()) r.kv("Active hours (UTC)", ht + "  " + hours_bar(h));
    if (!langs.empty()) r.kv("Languages", top_list(langs, 5));
    if (!apps.empty()) r.kv("Posting apps", top_list(apps, 5));
    if (!tags.empty()) r.kv("Hashtags", top_list(tags, 10));
    if (!domains.empty()) r.kv("Links to", top_list(domains, 10));
    if (!mentions.empty()) {
        std::vector<std::pair<int, std::string>> v;
        for (auto& [k, c] : mentions) v.push_back({c, k});
        std::sort(v.rbegin(), v.rend());
        for (size_t i = 0; i < v.size() && i < 8; i++)
            r.kv("Talks with", v[i].second + " \xc2\xb7 " + std::to_string(v[i].first) + "\xc3\x97", ACCENT, mention_prefix.empty() ? "" : mention_prefix + http::q(v[i].second), i < 3);
    }
}

// a profile link → the best module for it
std::string link_pivot(const std::string& url) {
    std::string h = host_of_url(url), path = url.substr(url.find(h) + h.size());
    std::string first = path.size() > 1 ? path.substr(1, path.find_first_of("/?#", 1) - 1) : "";
    if (!first.empty() && first[0] == '@') first = first.substr(1);
    if (h == "github.com" && !first.empty()) return "gh:" + first;
    if (h == "bsky.app") { size_t p = url.find("/profile/"); if (p != npos) return "fedi:" + url.substr(p + 9, url.find('/', p + 9) - p - 9); }
    static const std::set<std::string> PLAT = {"x.com", "twitter.com", "instagram.com", "youtube.com", "linkedin.com", "facebook.com", "tiktok.com", "twitch.tv",
                                               "reddit.com", "t.me", "threads.net", "keybase.io", "gitlab.com", "patreon.com", "ko-fi.com", "medium.com", "linktr.ee"};
    if (PLAT.count(registrable(h))) return first.empty() ? "" : "user:" + first;
    return "domain:" + registrable(h);
}

bool bluesky_deep(Result& r, std::string actor, std::set<std::string>& pivots) {
    http::Resp pr = http::get("https://public.api.bsky.app/xrpc/app.bsky.actor.getProfile?actor=" + q(actor), 12, 400'000, JSONH);
    json u = pr.ok() ? pr.js() : json();
    std::string did = js(u, "did");
    if (did.empty()) return false;
    std::string handle = js(u, "handle");
    json audit, feed, lists, didweb;
    {
        Pool p(3);
        p.submit([&] { if (str::starts(did, "did:plc:")) audit = http::get_json("https://plc.directory/" + did + "/log/audit", 15, JSONH);
                       else if (str::starts(did, "did:web:")) didweb = http::get_json("https://" + did.substr(8) + "/.well-known/did.json", 12, JSONH); });
        p.submit([&] { feed = http::get_json("https://public.api.bsky.app/xrpc/app.bsky.feed.getAuthorFeed?limit=100&filter=posts_with_replies&actor=" + q(did), 20, JSONH); });
        p.submit([&] { lists = http::get_json("https://public.api.bsky.app/xrpc/app.bsky.graph.getLists?limit=50&actor=" + q(did), 12, JSONH); });
        p.wait();
    }
    r.section("Bluesky account");
    r.kv("Name", js(u, "displayName").empty() ? handle : js(u, "displayName"), WHITE, "https://bsky.app/profile/" + handle, true);
    r.kv("Handle", "@" + handle, TEXT, "https://bsky.app/profile/" + handle);
    r.kv("DID (permanent ID)", did, DIM);
    r.kv("Created", day_iso(js(u, "createdAt")));
    r.kv("Followers / following / posts", num(u.value("followersCount", json())) + " / " + num(u.value("followsCount", json())) + " / " + num(u.value("postsCount", json())));
    if (!js(u, "description").empty()) r.kv("Bio", js(u, "description"));
    const json& ver = jo(u, "verification");
    if (js(ver, "verifiedStatus") == "valid") {
        std::vector<std::string> by;
        for (auto& v : jo(ver, "verifications")) if (jb(v, "isValid")) by.push_back(js(v, "issuerDisplayName").empty() ? js(v, "issuerHandle") : js(v, "issuerDisplayName"));
        r.kv("Verified", "blue check from " + str::join(by, ", "), OK, "", true);
    }
    if (js(ver, "trustedVerifierStatus") == "valid") r.kv("Trusted verifier", "this account can verify others", OK);
    if (u.contains("labels") && u["labels"].is_array() && !u["labels"].empty()) {
        std::vector<std::string> ls;
        for (auto& l : u["labels"]) ls.push_back(js(l, "val"));
        r.kv("Moderation labels", str::join(ls, ", "), WARN);
    }
    if (str::ends(handle, ".ap.brid.gy")) r.kv("Bridged", "a fediverse account mirrored into Bluesky by Bridgy Fed", WARN);
    else if (!str::ends(handle, ".bsky.social")) {
        r.kv("Own domain", handle + ": proving it needs control of the domain's DNS or website", ACCENT, "omnisight://domain/" + registrable(handle), true);
        pivots.insert("domain:" + registrable(handle));
    }
    // DID history: every handle, data server and key change, with dates
    if (audit.is_array() && !audit.empty()) {
        r.section("Identity history (PLC directory)");
        { std::string c = js(audit[0], "createdAt"); if (c.size() >= 16) c = c.substr(0, 10) + " " + c.substr(11, 5) + " UTC"; r.kv("Identity created", c); }
        std::string ph, ppds;
        int keyc = 0;
        for (auto& e : audit) {
            if (jb(e, "nullified")) continue;
            const json& op = jo(e, "operation");
            std::string when = js(e, "createdAt").substr(0, 10);
            std::string h = js(op, "handle");
            const json& aka = jo(op, "alsoKnownAs");
            if (h.empty() && aka.is_array() && !aka.empty() && aka[0].is_string()) h = str::replace_all(aka[0].get<std::string>(), "at://", "");
            std::string pds = js(jo(jo(op, "services"), "atproto_pds"), "endpoint");
            if (pds.empty()) pds = js(op, "service");
            if (!h.empty() && h != ph) { r.kv(when, (ph.empty() ? "handle @" : "handle changed to @") + h, ph.empty() ? TEXT : ACCENT, "", !ph.empty()); if (!ph.empty()) pivots.insert("old:" + ph); ph = h; }
            if (!pds.empty() && pds != ppds) { r.kv(when, (ppds.empty() ? "data server " : "moved data to ") + host_of_url(pds), str::ends(host_of_url(pds), "bsky.network") || host_of_url(pds) == "bsky.social" ? DIM : ACCENT); ppds = pds; }
            if (js(op, "type") == "plc_tombstone") r.kv(when, "identity deleted", BAD);
            keyc++;
        }
        if (!ppds.empty() && !str::ends(host_of_url(ppds), "bsky.network") && host_of_url(ppds) != "bsky.social")
            r.kv("Self-hosted data", host_of_url(ppds) + " is not Bluesky's own server: the person (or their group) runs it", ACCENT, "omnisight://domain/" + registrable(host_of_url(ppds)), true);
        r.note("Old handles stay in the public PLC log forever, even after a rename.", DIM);
    }
    if (lists.is_object() && jo(lists, "lists").is_array() && !jo(lists, "lists").empty()) {
        r.section("Lists made");
        for (auto& l : jo(lists, "lists")) r.kv(js(l, "purpose").find("modlist") != npos ? "Moderation list" : "List", js(l, "name") + (js(l, "description").empty() ? "" : " \xc2\xb7 " + js(l, "description").substr(0, 120)));
    }
    if (feed.is_object() && jo(feed, "feed").is_array()) {
        std::vector<std::string> times;
        std::map<std::string, int> langs, mentions, tags, domains, apps;
        std::map<std::string, std::string> did_handle;
        for (auto& it : jo(feed, "feed")) {
            const json& post = jo(it, "post");
            if (js(jo(post, "author"), "did") != did) continue;
            const json& rec = jo(post, "record");
            times.push_back(js(rec, "createdAt"));
            for (auto& l : jo(rec, "langs")) if (l.is_string()) langs[l.get<std::string>()]++;
            if (!js(rec, "via").empty()) apps[js(rec, "via")]++;
            for (auto& f : jo(rec, "facets"))
                for (auto& ft : jo(f, "features")) {
                    std::string ty = js(ft, "$type");
                    if (str::ends(ty, "#mention")) mentions[js(ft, "did")]++;
                    else if (str::ends(ty, "#tag")) tags["#" + js(ft, "tag")]++;
                    else if (str::ends(ty, "#link")) { std::string h = host_of_url(js(ft, "uri")); if (!h.empty() && h != "bsky.app") domains[h]++; }
                }
            const json& parent = jo(jo(it, "reply"), "parent");
            std::string pd = js(jo(parent, "author"), "did");
            if (!pd.empty() && pd != did) { mentions[pd]++; did_handle[pd] = js(jo(parent, "author"), "handle"); }
        }
        std::map<std::string, int> by_handle;   // replace DIDs with handles
        std::vector<std::string> unknown;
        for (auto& [d, n] : mentions) if (!did_handle.count(d)) unknown.push_back(d);
        std::sort(unknown.begin(), unknown.end(), [&](auto& a, auto& b) { return mentions[a] > mentions[b]; });
        if (unknown.size() > 25) unknown.resize(25);
        if (!unknown.empty()) {
            std::string qs;
            for (auto& d : unknown) qs += (qs.empty() ? "" : "&") + std::string("actors=") + q(d);
            json pp = http::get_json("https://public.api.bsky.app/xrpc/app.bsky.actor.getProfiles?" + qs, 12, JSONH);
            for (auto& p : jo(pp, "profiles")) did_handle[js(p, "did")] = js(p, "handle");
        }
        for (auto& [d, n] : mentions) by_handle[did_handle.count(d) ? did_handle[d] : d] += n;
        if (!times.empty()) {
            r.section("Posting pattern");
            post_stats(r, times, langs, apps, by_handle, tags, domains, "omnisight://fedi/");
        }
    }
    pivots.insert("user:" + handle.substr(0, handle.find('.')));
    std::string av = fetch_image(js(u, "avatar"), 2'000'000);
    if (!av.empty() && r.avatar.empty()) { r.avatar = av; r.avatar_from = "Bluesky avatar"; }
    return true;
}

bool mastodon_deep(Result& r, const std::string& user, const std::string& host, std::set<std::string>& pivots) {
    // WebFinger works for any ActivityPub server (Mastodon, Misskey, Pleroma, Pixelfed …)
    json wf = http::get_json("https://" + host + "/.well-known/webfinger?resource=acct:" + q(user + "@" + host), 10, JSONH);
    std::string profile, self;
    for (auto& l : jo(wf, "links")) {
        if (js(l, "rel") == "http://webfinger.net/rel/profile-page") profile = js(l, "href");
        if (js(l, "rel") == "self") self = js(l, "href");
    }
    std::string acct_host = host;
    std::string subj = js(wf, "subject");
    if (str::starts(subj, "acct:") && subj.find('@') != npos) acct_host = subj.substr(subj.find('@') + 1);   // the canonical server
    std::string api_host = self.empty() ? host : host_of_url(self);
    if (api_host.empty()) api_host = host;
    http::Resp lr = http::get("https://" + api_host + "/api/v1/accounts/lookup?acct=" + q(user), 12, 400'000, JSONH);
    json a = lr.ok() ? lr.js() : json();
    if (js(a, "id").empty() && profile.empty()) return false;
    json sts, feat, inst, ni;
    if (!js(a, "id").empty()) {
        Pool p(4);
        p.submit([&] { sts = http::get_json("https://" + api_host + "/api/v1/accounts/" + js(a, "id") + "/statuses?limit=40", 15, JSONH); });
        p.submit([&] { feat = http::get_json("https://" + api_host + "/api/v1/accounts/" + js(a, "id") + "/featured_tags", 10, JSONH); });
        p.submit([&] { inst = http::get_json("https://" + api_host + "/api/v2/instance", 10, JSONH); });
        p.submit([&] { json l = http::get_json("https://" + api_host + "/.well-known/nodeinfo", 10, JSONH);
                       for (auto& x : jo(l, "links")) { ni = http::get_json(js(x, "href"), 10, JSONH); break; } });
        p.wait();
    }
    std::string acct = (js(a, "username").empty() ? user : js(a, "username")) + "@" + acct_host;
    r.section("Fediverse account @" + acct);
    if (js(a, "id").empty()) {
        r.kv("Account", "@" + acct + " exists (WebFinger answered) but its server has no Mastodon API", TEXT, profile, true);
        return true;
    }
    r.kv("Name", js(a, "display_name").empty() ? js(a, "username") : js(a, "display_name"), WHITE, js(a, "url"), true);
    r.kv("Account", "@" + acct, TEXT, js(a, "url"));
    r.kv("Created", day_iso(js(a, "created_at")) + (js(a, "last_status_at").empty() ? "" : " \xc2\xb7 last post " + js(a, "last_status_at")));
    r.kv("Followers / following / posts", num(a.value("followers_count", json())) + " / " + num(a.value("following_count", json())) + " / " + num(a.value("statuses_count", json())));
    if (!js(a, "note").empty()) r.kv("Bio", html_text(js(a, "note")));
    if (jb(a, "bot")) r.kv("Bot", "marked as an automated account", WARN);
    if (jb(a, "group")) r.kv("Group", "a group account");
    if (jb(a, "locked")) r.kv("Locked", "approves followers by hand");
    if (a.contains("discoverable") && !jb(a, "discoverable", true)) r.kv("Discoverable", "opted out of profile directories", DIM);
    if (jb(a, "noindex")) r.kv("Search engines", "asks not to be indexed", DIM);
    if (a.contains("moved") && a["moved"].is_object()) { r.kv("Moved to", "@" + js(a["moved"], "acct"), WARN, js(a["moved"], "url"), true); pivots.insert("fedi:" + js(a["moved"], "acct")); }
    for (auto& ro : jo(a, "roles")) if (!js(ro, "name").empty()) r.kv("Server role", js(ro, "name"), ACCENT);
    bool anyf = false;
    for (auto& f : jo(a, "fields")) {
        if (!anyf) { r.section("Profile links"); anyf = true; }
        std::string v = html_text(js(f, "value"));
        bool ver = !js(f, "verified_at").empty();
        std::string url = v.find("http") == 0 ? v : (v.find('.') != npos && v.find(' ') == npos ? "https://" + v : "");
        r.kv(js(f, "name"), v + (ver ? "  \xe2\x9c\x93 verified " + day_iso(js(f, "verified_at")) + ": that page links back to this account" : ""), ver ? OK : TEXT, url, ver);
        if (ver && !url.empty()) pivots.insert(link_pivot(url));
    }
    if (feat.is_array() && !feat.empty()) {
        std::vector<std::string> ft;
        for (auto& x : feat) ft.push_back("#" + js(x, "name"));
        r.kv("Featured hashtags", str::join(ft, " "));
    }
    if (sts.is_array() && !sts.empty()) {
        std::vector<std::string> times;
        std::map<std::string, int> langs, apps, mentions, tags, domains, boosted;
        for (auto& s : sts) {
            const json& rb = jo(s, "reblog");
            if (rb.is_object() && !rb.empty()) { boosted["@" + js(jo(rb, "account"), "acct")]++; continue; }
            times.push_back(js(s, "created_at"));
            if (!js(s, "language").empty()) langs[js(s, "language")]++;
            if (!js(jo(s, "application"), "name").empty()) apps[js(jo(s, "application"), "name")]++;
            for (auto& m : jo(s, "mentions")) mentions["@" + (js(m, "acct").find('@') == npos ? js(m, "acct") + "@" + acct_host : js(m, "acct"))]++;
            for (auto& tg : jo(s, "tags")) tags["#" + js(tg, "name")]++;
            const json& card = jo(s, "card");
            std::string h = host_of_url(js(card, "url"));
            if (!h.empty()) domains[h]++;
        }
        r.section("Posting pattern");
        post_stats(r, times, langs, apps, mentions, tags, domains, "omnisight://fedi/");
        if (!boosted.empty()) r.kv("Boosts most", top_list(boosted, 6));
    }
    if (inst.is_object() && !js(inst, "domain").empty()) {
        r.section("Server " + js(inst, "domain"));
        std::string sw = js(jo(ni, "software"), "name"), ver = js(jo(ni, "software"), "version");
        r.kv("Server", js(inst, "title") + (sw.empty() ? "" : " \xc2\xb7 " + sw + " " + ver));
        long long users = ji(jo(jo(inst, "usage"), "users"), "active_month");
        if (users) r.kv("Active users this month", thousands(users) + (users < 50 ? ": a small server, often run by the person or their circle" : ""), users < 50 ? ACCENT : TEXT);
        const json& ct = jo(inst, "contact");
        if (!js(ct, "email").empty()) r.kv("Admin contact", js(ct, "email"), TEXT, "mailto:" + js(ct, "email"));
        if (!js(jo(ct, "account"), "acct").empty()) r.kv("Admin account", "@" + js(jo(ct, "account"), "acct") + "@" + js(inst, "domain"), TEXT, js(jo(ct, "account"), "url"));
        if (users && users < 50) pivots.insert("domain:" + registrable(js(inst, "domain")));
    }
    pivots.insert("user:" + user);
    std::string av = fetch_image(js(a, "avatar_static"), 2'000'000);
    if (!av.empty() && r.avatar.empty()) { r.avatar = av; r.avatar_from = "Fediverse avatar"; }
    return true;
}
}   // namespace

ResultPtr fediverse(const std::string& in, const Opt&) {
    std::string t = str::trim(unquote(in));
    auto res = std::make_shared<Result>("fedi", t);
    banner("Fediverse & Bluesky", t, "Bluesky DID history \xc2\xb7 verification \xc2\xb7 Mastodon / ActivityPub \xc2\xb7 verified links \xc2\xb7 network");
    if (t.empty()) { res->note("Give @user@server, a Bluesky handle (name.bsky.social or a domain), a profile link, or a plain username to look everywhere.", BAD); return res; }
    std::string user, host, bsky;
    std::string lt = str::lower(t);
    if (lt.find("bsky.app/profile/") != npos) bsky = t.substr(lt.find("bsky.app/profile/") + 17), bsky = bsky.substr(0, bsky.find('/'));
    else if (str::starts(lt, "did:")) bsky = t;
    else if (lt.find("://") != npos) {   // https://server/@user
        host = host_of_url(lt);
        std::string path = t.substr(t.find("://") + 3);
        path = path.substr(path.find('/') == npos ? path.size() : path.find('/') + 1);
        if (!path.empty() && path[0] == '@') path = path.substr(1);
        if (str::starts(path, "users/")) path = path.substr(6);
        user = path.substr(0, path.find_first_of("/?#"));
        if (user.find('@') != npos) { host = user.substr(user.find('@') + 1); user = user.substr(0, user.find('@')); }
    } else {
        std::string x = t[0] == '@' ? t.substr(1) : t;
        size_t at = x.find('@');
        if (at != npos) { user = x.substr(0, at); host = str::lower(x.substr(at + 1)); }
        else if (x.find('.') != npos) bsky = x;   // a Bluesky handle (also a domain)
        else user = x;                            // a bare name: look everywhere
    }
    std::set<std::string> pv;
    int found = 0;
    {
        Spinner sp("Bluesky \xc2\xb7 PLC directory \xc2\xb7 WebFinger \xc2\xb7 Mastodon servers");
        if (!bsky.empty()) found += bluesky_deep(*res, bsky, pv);
        else if (!host.empty()) found += mastodon_deep(*res, user, host, pv);
        else {
            // a bare username: Bluesky's default handle plus the biggest Mastodon servers, in parallel
            std::vector<std::string> hits;
            std::mutex m;
            parallel_for((int)std::size(BIG_INSTANCES), 12, [&](int i) {
                http::Resp r = http::get("https://" + std::string(BIG_INSTANCES[i]) + "/api/v1/accounts/lookup?acct=" + q(user), 10, 300'000, JSONH);
                if (r.ok() && !js(r.js(), "id").empty() && js(r.js(), "acct").find('@') == npos) { std::lock_guard<std::mutex> g(m); hits.push_back(BIG_INSTANCES[i]); }
            });
            found += bluesky_deep(*res, user + ".bsky.social", pv);
            std::sort(hits.begin(), hits.end());
            for (size_t i = 0; i < hits.size() && i < 4; i++) found += mastodon_deep(*res, user, hits[i], pv);
            if (hits.size() > 4) { res->section("Also on"); for (size_t i = 4; i < hits.size(); i++) res->kv(hits[i], "@" + user + "@" + hits[i], TEXT, "https://" + hits[i] + "/@" + user, true); }
            res->note("A plain name was checked on Bluesky (" + user + ".bsky.social) and on " + std::to_string(std::size(BIG_INSTANCES)) +
                      " of the biggest Mastodon servers. The same name on two servers is not always the same person: compare the profiles.", DIM);
        }
    }
    if (!found) { res->note("No Bluesky or fediverse account found for " + t + ".", BAD); return res; }
    std::vector<std::pair<std::string, std::string>> pivots;
    for (auto& p : pv) {
        if (str::starts(p, "user:") && p.size() > 5) pivots.push_back({"\xe2\x86\x92 Username search " + p.substr(5), "omnisight://username/" + p.substr(5)});
        else if (str::starts(p, "domain:")) pivots.push_back({"\xe2\x86\x92 " + p.substr(7), "omnisight://domain/" + p.substr(7)});
        else if (str::starts(p, "fedi:")) pivots.push_back({"\xe2\x86\x92 @" + p.substr(5), "omnisight://fedi/" + http::q(p.substr(5))});
        else if (str::starts(p, "gh:")) pivots.push_back({"\xe2\x86\x92 GitHub " + p.substr(3), "omnisight://github/" + p.substr(3)});
        else if (str::starts(p, "old:")) pivots.push_back({"\xe2\x86\x92 old handle " + p.substr(4), "omnisight://username/" + p.substr(4, p.find('.', 4) - 4)});
    }
    res->pivots(pivots);
    return res;
}
