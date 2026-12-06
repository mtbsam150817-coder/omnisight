// OMNISIGHT v2 — recon arsenal: theHarvester, SpiderFoot, Nmap, Wireshark, Shodan, dark web, Netryx geolocation.
// Each module drives the real tool when it is installed and falls back to a built-in engine when it is not.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <mutex>
#include <set>

#include "modules.hpp"
#include "pool.hpp"

using namespace ui;

namespace mod {

static std::string q(const std::string& s) { return http::q(s); }
static std::string quote(const std::string& p) { return "\"" + p + "\""; }

static std::string temp_dir() {
    std::string d = fsx::join(fsx::app_dir(), "data\\tmp");
    fsx::mkdirs(d);
    return d;
}

// ── external tool discovery ──────────────────────────────────────────────────
static std::string first_existing(const std::vector<std::string>& c) {
    for (auto& p : c)
        if (!p.empty() && fsx::is_file(p)) return p;
    return "";
}

static std::string local_appdata() {
    char* v = nullptr;
    size_t n = 0;
    std::string s;
    if (_dupenv_s(&v, &n, "LOCALAPPDATA") == 0 && v) { s = v; free(v); }
    return s;
}

// tools installed by install.bat live next to omnisight.exe in tools/
static std::string local_tool(const std::string& rel) {
    std::string p = fsx::join(fsx::app_dir(), "tools\\" + rel);
    return fsx::exists(p) ? p : "";
}

static std::string find_nmap() {
    std::string p = first_existing({CONF.nmap_path, "C:\\Program Files (x86)\\Nmap\\nmap.exe", "C:\\Program Files\\Nmap\\nmap.exe"});
    return p.empty() ? fsx::find_on_path("nmap") : p;
}
static std::string find_tshark() {
    std::string p = first_existing({CONF.tshark_path, "C:\\Program Files\\Wireshark\\tshark.exe", "C:\\Program Files (x86)\\Wireshark\\tshark.exe"});
    return p.empty() ? fsx::find_on_path("tshark") : p;
}
static std::string find_harvester() {
    if (!CONF.harvester_path.empty() && fsx::is_file(CONF.harvester_path)) return CONF.harvester_path;
    std::string p = local_tool("venv-harvester\\Scripts\\theHarvester.exe");
    if (p.empty()) p = fsx::find_on_path("theHarvester");
    return p.empty() ? fsx::find_on_path("theharvester") : p;
}
static std::string find_voidaccess() {
    if (!CONF.voidaccess_path.empty() && fsx::is_file(CONF.voidaccess_path)) return CONF.voidaccess_path;
    std::string p = local_tool("venv-voidaccess\\Scripts\\voidaccess.exe");
    return p.empty() ? fsx::find_on_path("voidaccess") : p;
}
static std::string find_spiderfoot() {
    std::string p = CONF.spiderfoot_path;
    if (p.empty()) p = local_tool("spiderfoot");
    if (p.empty()) return "";
    if (fsx::is_file(p)) return p;
    std::string sf = fsx::join(p, "sf.py");
    return fsx::is_file(sf) ? sf : "";
}
static std::string find_netryx() {
    std::string p = CONF.netryx_path;
    if (p.empty()) p = local_tool("netryx");
    if (p.empty()) return "";
    if (fsx::is_file(p)) return p;
    for (const char* f : {"run.bat", "netryx_hub.py"}) {
        std::string c = fsx::join(p, f);
        if (fsx::is_file(c)) return c;
    }
    return "";
}
static std::string python_cmd(const std::string& venv = "") {
    if (!CONF.python_path.empty()) return quote(CONF.python_path);
    if (!venv.empty()) {
        std::string v = local_tool(venv + "\\Scripts\\python.exe");
        if (!v.empty()) return quote(v);
    }
    std::string py = fsx::find_on_path("py");
    if (!py.empty()) return quote(py) + " -3";
    std::string p = fsx::find_on_path("python");
    return p.empty() ? "python" : quote(p);
}

std::vector<ToolInfo> tool_status() {
    return {
        {"Nmap", find_nmap(), "winget install -e --id Insecure.Nmap", "https://github.com/nmap/nmap"},
        {"Wireshark (tshark)", find_tshark(), "winget install -e --id WiresharkFoundation.Wireshark", "https://github.com/wireshark/wireshark"},
        {"theHarvester", find_harvester(), "pip install git+https://github.com/laramies/theHarvester.git", "https://github.com/laramies/theHarvester"},
        {"SpiderFoot", find_spiderfoot(), "git clone https://github.com/smicallef/spiderfoot  &&  pip install -r spiderfoot\\requirements.txt", "https://github.com/smicallef/spiderfoot"},
        {"VoidAccess", find_voidaccess(), "pip install voidaccess", "https://github.com/katrielmoses/voidaccess"},
        {"Netryx Astra V2", find_netryx(), "git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool  then run setup.bat", "https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool"},
        {"Shodan API key", CONF.shodan_key.empty() ? "" : "set (" + CONF.shodan_key.substr(0, 4) + "…)", "Settings → K (free key at account.shodan.io)", "https://account.shodan.io/"},
        {"Maltego", "export built in (M)", "https://www.maltego.com/downloads/  → Import Graph from Table / GraphML", "https://www.maltego.com/"},
    };
}

static void missing_tool(Result& res, const std::string& name, const std::string& install) {
    res.note(name + " is not installed — using the built-in engine.", WARN);
    res.note("Install for the full tool:  " + install, FAINT);
}

// ── theHarvester ─────────────────────────────────────────────────────────────
ResultPtr harvester(const std::string& in, const Opt& opt) {
    std::string dom = str::lower(str::trim(in));
    dom = str::replace_all(str::replace_all(dom, "https://", ""), "http://", "");
    dom = dom.substr(0, dom.find('/'));
    if (str::starts(dom, "www.")) dom = dom.substr(4);
    auto res = std::make_shared<Result>("harvester", dom);
    banner("theHarvester", dom, "passive sources: crt.sh · CertSpotter · HackerTarget · urlscan · RapidDNS · Wayback · site crawl");
    if (!is_domain(dom)) {
        res->note("Give a domain name, e.g. example.com", BAD);
        return res;
    }
    std::mutex mx;
    std::map<std::string, std::set<std::string>> host_ips;   // host -> ips
    std::set<std::string> emails, interesting;
    std::map<std::string, std::string> src_state;
    auto add_host = [&](std::string h, const std::string& ipaddr = "") {
        h = str::lower(str::trim(h));
        while (str::starts(h, "*.")) h = h.substr(2);
        while (!h.empty() && h.back() == '.') h.pop_back();
        if (h.empty() || !(h == dom || str::ends(h, "." + dom))) return;
        std::lock_guard<std::mutex> g(mx);
        auto& s = host_ips[h];
        if (!ipaddr.empty() && is_ip(ipaddr)) s.insert(ipaddr);
    };
    auto state = [&](const std::string& src, const std::string& v) { std::lock_guard<std::mutex> g(mx); src_state[src] = v; };
    {
        Spinner sp("harvesting " + dom + " from 7 passive sources");
        Pool p(8);
        p.submit([&] {
            json j = http::get_json("https://crt.sh/?q=%25." + dom + "&output=json", 30);
            if (!j.is_array()) return state("crt.sh", "no answer");
            size_t before = host_ips.size();
            for (auto& row : j)
                for (auto& n : str::split(row.value("name_value", ""), '\n')) add_host(n);
            state("crt.sh", std::to_string(j.size()) + " certificates");
            (void)before;
        });
        p.submit([&] {
            json j = http::get_json("https://api.certspotter.com/v1/issuances?domain=" + dom + "&include_subdomains=true&expand=dns_names", 20);
            if (!j.is_array()) return state("CertSpotter", "no answer / rate-limited");
            for (auto& row : j)
                if (row.contains("dns_names") && row["dns_names"].is_array())
                    for (auto& n : row["dns_names"]) if (n.is_string()) add_host(n.get<std::string>());
            state("CertSpotter", std::to_string(j.size()) + " issuances");
        });
        p.submit([&] {
            auto r = http::get("https://api.hackertarget.com/hostsearch/?q=" + dom, 20);
            if (!r.ok() || r.body.find(',') == std::string::npos) return state("HackerTarget", r.ok() ? str::trim(r.body).substr(0, 40) : "no answer");
            int n = 0;
            for (auto& line : str::split(r.body, '\n')) {
                auto parts = str::split(str::trim(line), ',');
                if (parts.size() >= 2) { add_host(parts[0], parts[1]); n++; }
            }
            state("HackerTarget", std::to_string(n) + " host records");
        });
        p.submit([&] {
            json j = http::get_json("https://urlscan.io/api/v1/search/?q=domain:" + dom + "&size=200", 20);
            if (!j.is_object() || !j.contains("results")) return state("urlscan.io", "no answer");
            int n = 0;
            for (auto& r : j["results"]) {
                if (!r.contains("page") || !r["page"].is_object()) continue;
                add_host(r["page"].value("domain", ""), r["page"].value("ip", ""));
                n++;
            }
            state("urlscan.io", std::to_string(n) + " scans");
        });
        p.submit([&] {
            auto r = http::get("https://rapiddns.io/subdomain/" + dom + "?full=1", 25, 6'000'000);
            if (!r.ok()) return state("RapidDNS", r.status ? "HTTP " + std::to_string(r.status) : r.error);
            int n = 0;
            for (size_t p2 = r.body.find("<td>"); p2 != std::string::npos; p2 = r.body.find("<td>", p2 + 4)) {
                size_t e = r.body.find("</td>", p2);
                if (e == std::string::npos || e - p2 > 300) continue;
                std::string cell = str::trim(str::strip_tags(r.body.substr(p2 + 4, e - p2 - 4)));
                if (str::ends(str::lower(cell), dom)) { add_host(cell); n++; }
            }
            state("RapidDNS", std::to_string(n) + " rows");
        });
        p.submit([&] {
            json j = http::get_json("https://web.archive.org/cdx/search/cdx?url=*." + dom + "/*&output=json&fl=original&collapse=urlkey&limit=4000", 40);
            if (!j.is_array()) return state("Wayback CDX", "no answer");
            static const char* hot[] = {"login", "admin", "signin", "api/", "upload", "backup", ".env", ".git", "config", "dashboard", "wp-admin", ".sql", ".bak"};
            for (size_t i = 1; i < j.size(); i++) {
                if (!j[i].is_array() || j[i].empty() || !j[i][0].is_string()) continue;
                std::string u = j[i][0].get<std::string>();
                add_host(str::host_of(u));
                std::string lu = str::lower(u);
                for (auto* h : hot)
                    if (lu.find(h) != std::string::npos) {
                        std::lock_guard<std::mutex> g(mx);
                        if (interesting.size() < 60) interesting.insert(u);
                        break;
                    }
                for (auto& e : find_emails(str::urldec(u), 5)) {
                    std::lock_guard<std::mutex> g(mx);
                    if (str::ends(str::lower(e), "@" + dom) || str::ends(str::lower(e), "." + dom)) emails.insert(str::lower(e));
                }
            }
            state("Wayback CDX", std::to_string(j.size() ? j.size() - 1 : 0) + " archived URLs");
        });
        p.submit([&] {
            int n = 0;
            for (const char* path : {"", "/contact", "/contact-us", "/about", "/impressum", "/imprint", "/team", "/security.txt", "/.well-known/security.txt"}) {
                auto r = http::get("https://" + dom + path, 8, 600'000);
                if (!r.ok()) continue;
                n++;
                for (auto& e : find_emails(r.body, 50)) {
                    std::string le = str::lower(e);
                    if (str::ends(le, "@" + dom) || str::ends(le, "." + dom)) {
                        std::lock_guard<std::mutex> g(mx);
                        emails.insert(le);
                    }
                }
            }
            state("Site crawl", std::to_string(n) + " pages read");
        });
        p.wait();
        // resolve hosts that have no address yet
        std::vector<std::string> todo;
        for (auto& kv : host_ips) if (kv.second.empty() && todo.size() < 150) todo.push_back(kv.first);
        sp.update("resolving " + std::to_string(todo.size()) + " hosts");
        parallel_for((int)todo.size(), 24, [&](int i) {
            auto a = http::dns(todo[i], "A");
            std::lock_guard<std::mutex> g(mx);
            for (auto& x : a) if (is_ipv4(x)) host_ips[todo[i]].insert(x);
        });
    }
    // optional: the real theHarvester
    std::string th = find_harvester();
    if (!th.empty() && opt.interactive && !QUIET &&
        confirm(wht("theHarvester CLI found.") + dim(" Run it too (all sources, slower)?"))) {
        std::string base = fsx::join(temp_dir(), "harvester_" + str::now_stamp());
        std::string out;
        {
            Spinner sp("theHarvester -d " + dom + " -b all  (Ctrl+C stops)");
            fsx::run(quote(th) + " -d " + dom + " -b all -l 300 -f " + quote(base), out, 900);
        }
        json j = json::parse(fsx::read(base + ".json"), nullptr, false);
        if (j.is_object()) {
            auto list = [&](const char* k) { return j.contains(k) && j[k].is_array() ? j[k] : json::array(); };
            for (auto& e : list("emails")) if (e.is_string()) emails.insert(str::lower(e.get<std::string>()));
            for (auto& h : list("hosts")) if (h.is_string()) {
                auto parts = str::split(h.get<std::string>(), ':');
                add_host(parts[0], parts.size() > 1 ? parts[1] : "");
            }
            for (auto& u : list("interesting_urls")) if (u.is_string()) interesting.insert(u.get<std::string>());
            src_state["theHarvester CLI"] = "merged " + base + ".json";
        } else
            src_state["theHarvester CLI"] = "no JSON output (see " + base + ")";
    } else if (th.empty() && opt.interactive)
        missing_tool(*res, "theHarvester", "pip install git+https://github.com/laramies/theHarvester.git");

    res->section("Sources");
    for (auto& kv : src_state) res->kv(kv.first, kv.second, str::contains(kv.second, "no ") || str::contains(kv.second, "HTTP") ? WARN : TEXT);
    std::map<std::string, int> ipcount;
    for (auto& kv : host_ips) for (auto& i : kv.second) ipcount[i]++;
    res->note(std::to_string(host_ips.size()) + " hosts · " + std::to_string(ipcount.size()) + " IPs · " + std::to_string(emails.size()) +
                  " emails · " + std::to_string(interesting.size()) + " interesting URLs",
              ACCENT);
    res->section("Emails");
    for (auto& e : emails) res->kv("Email", e, OK, "", true);
    if (emails.empty()) res->note("No addresses at " + dom + " in passive sources.");
    res->section("Hosts");
    int shown = 0;
    for (auto& kv : host_ips) {
        std::string ips = str::join(std::vector<std::string>(kv.second.begin(), kv.second.end()), ", ");
        if (shown++ < 60) res->kv("sub", kv.first + (ips.empty() ? "" : "  →  " + ips), kv.second.empty() ? DIM : TEXT);
        else res->findings.push_back({res->sec, "sub", kv.first + (ips.empty() ? "" : "  →  " + ips), "", false});
    }
    if (host_ips.size() > 60) res->note("… " + std::to_string(host_ips.size() - 60) + " more hosts — saved in report");
    res->section("IP addresses");
    std::vector<std::pair<std::string, int>> ipv(ipcount.begin(), ipcount.end());
    std::sort(ipv.begin(), ipv.end(), [](auto& a, auto& b) { return a.second > b.second; });
    int k = 0;
    for (auto& x : ipv) {
        if (k++ < 25) res->kv("IP", x.first + "  (" + std::to_string(x.second) + " hosts)", TEXT, "https://www.shodan.io/host/" + x.first);
        else res->findings.push_back({res->sec, "IP", x.first, "", false});
    }
    if (!interesting.empty()) {
        res->section("Interesting URLs (archive)");
        int n = 0;
        for (auto& u : interesting) if (n++ < 25) res->kv("URL", u, WARN, u);
    }
    res->pivots({{"theHarvester (GitHub)", "https://github.com/laramies/theHarvester"},
                 {"DNSDumpster", "https://dnsdumpster.com/"},
                 {"Hunter.io domain search", "https://hunter.io/search/" + dom},
                 {"Phonebook.cz", "https://phonebook.cz/"},
                 {"→ Dark web exposure", "omnisight://darkweb/" + dom}});
    return res;
}

// ── SpiderFoot ───────────────────────────────────────────────────────────────
ResultPtr spiderfoot(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    auto res = std::make_shared<Result>("spiderfoot", target);
    banner("SpiderFoot", target, "automated OSINT · 200+ modules · github.com/smicallef/spiderfoot");
    std::string sf = find_spiderfoot();
    if (sf.empty()) {
        res->section("Setup");
        res->note("SpiderFoot is a Python app. Install it once, then tell OMNISIGHT where sf.py is:", WARN);
        res->kv("1", "git clone https://github.com/smicallef/spiderfoot");
        res->kv("2", "pip install -r spiderfoot\\requirements.txt");
        res->kv("3", "Settings (C) → T tools → SpiderFoot folder");
        if (opt.interactive && !QUIET) {
            std::string p = ask(dim("Path to the spiderfoot folder now (blank = skip):"));
            if (!p.empty()) {
                if (p.front() == '"') p = p.substr(1, p.size() - 2);
                CONF.spiderfoot_path = p;
                CONF.save();
                sf = find_spiderfoot();
                if (sf.empty()) res->note("sf.py not found in that folder.", BAD);
            }
        }
        if (sf.empty()) {
            res->pivots({{"SpiderFoot on GitHub", "https://github.com/smicallef/spiderfoot"}});
            return res;
        }
    }
    std::string usecase = "passive";
    if (opt.interactive && !QUIET) {
        std::string u = str::lower(ask(dim("Use case: [1] passive (default, no contact with target) · [2] footprint · [3] investigate · [4] all:")));
        usecase = u == "2" ? "footprint" : u == "3" ? "investigate" : u == "4" ? "all" : "passive";
    }
    std::string dir = sf.substr(0, sf.find_last_of("\\/"));
    std::string cmd = python_cmd("venv-spiderfoot") + " " + quote(sf) + " -s " + quote(target) + " -u " + usecase + " -o json -q";
    std::string out;
    int code;
    auto t0 = std::chrono::steady_clock::now();
    {
        Spinner sp("SpiderFoot " + usecase + " scan of " + target + " running — can take minutes (Ctrl+C stops)");
        code = fsx::run(cmd, out, 3600, dir);
    }
    int el = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (code == -1) {
        res->note("Could not start Python. Set the Python path in Settings → T tools.", BAD);
        return res;
    }
    // parse: a JSON array, or one JSON object per line
    std::vector<json> events;
    size_t lb = out.find('[');
    json whole = lb == std::string::npos ? json() : json::parse(out.substr(lb), nullptr, false);
    if (whole.is_array()) for (auto& e : whole) events.push_back(e);
    else
        for (auto& line : str::split(out, '\n')) {
            std::string l = str::trim(line);
            if (l.size() > 2 && l[0] == '{') {
                if (l.back() == ',') l.pop_back();
                json e = json::parse(l, nullptr, false);
                if (e.is_object()) events.push_back(e);
            }
        }
    std::map<std::string, std::vector<std::string>> by_type;
    for (auto& e : events) {
        if (!e.is_object()) continue;
        std::string t = e.value("type", e.value("event_type", "?"));
        std::string d = e.contains("data") ? (e["data"].is_string() ? e["data"].get<std::string>() : e["data"].dump()) : "";
        auto& v = by_type[t];
        if (std::find(v.begin(), v.end(), d) == v.end()) v.push_back(d);
    }
    res->section("Scan");
    res->kv("Use case", usecase);
    res->kv("Events", str::fmt_int(events.size()) + " in " + std::to_string(el) + " s", ACCENT);
    res->kv("Exit code", std::to_string(code), code == 0 ? TEXT : WARN);
    static const std::map<std::string, std::string> KEY = {{"EMAILADDR", "Email"}, {"INTERNET_NAME", "sub"}, {"IP_ADDRESS", "IP"},
                                                          {"USERNAME", "Linked username"}, {"PHONE_NUMBER", "Phone"}, {"HUMAN_NAME", "Name"},
                                                          {"SOCIAL_MEDIA", "Social"}, {"ACCOUNT_EXTERNAL_OWNED", "Account"},
                                                          {"VULNERABILITY_CVE_CRITICAL", "CVE"}, {"VULNERABILITY_CVE_HIGH", "CVE"},
                                                          {"LEAKSITE_CONTENT", "Leak"}, {"DARKNET_MENTION_URL", "Darknet"}};
    for (auto& kv : by_type) {
        res->section(kv.first + " (" + std::to_string(kv.second.size()) + ")");
        auto it = KEY.find(kv.first);
        std::string key = it == KEY.end() ? kv.first.substr(0, 16) : it->second;
        int n = 0;
        for (auto& d : kv.second) {
            std::string v = str::squash(d);
            bool hit = it != KEY.end();
            std::string u = str::starts(v, "http") ? v : "";
            if (n++ < 12) res->kv(key, v, hit ? OK : TEXT, u, hit);
            else res->findings.push_back({res->sec, key, v, u, false});
        }
    }
    if (events.empty()) {
        res->section("Output (no events parsed)");
        auto lines = str::split(out, '\n');
        for (size_t i = lines.size() > 25 ? lines.size() - 25 : 0; i < lines.size(); i++)
            if (!str::trim(lines[i]).empty()) res->kv("sf.py", str::trim(lines[i]), DIM);
    }
    return res;
}

// ── Nmap / built-in port scanner ─────────────────────────────────────────────
static const std::vector<std::pair<int, const char*>> TOP_PORTS = {
    {21, "ftp"}, {22, "ssh"}, {23, "telnet"}, {25, "smtp"}, {53, "dns"}, {80, "http"}, {81, "http-alt"}, {88, "kerberos"},
    {110, "pop3"}, {111, "rpcbind"}, {135, "msrpc"}, {139, "netbios"}, {143, "imap"}, {389, "ldap"}, {443, "https"},
    {445, "smb"}, {465, "smtps"}, {587, "submission"}, {636, "ldaps"}, {873, "rsync"}, {993, "imaps"}, {995, "pop3s"},
    {1080, "socks"}, {1194, "openvpn"}, {1433, "mssql"}, {1521, "oracle"}, {1723, "pptp"}, {1883, "mqtt"}, {2049, "nfs"},
    {2082, "cpanel"}, {2083, "cpanel-ssl"}, {2086, "whm"}, {2087, "whm-ssl"}, {2181, "zookeeper"}, {2375, "docker"},
    {2376, "docker-tls"}, {3000, "http-dev"}, {3128, "squid"}, {3306, "mysql"}, {3389, "rdp"}, {3690, "svn"}, {4443, "https-alt"},
    {4444, "metasploit"}, {5000, "http-alt"}, {5060, "sip"}, {5432, "postgresql"}, {5601, "kibana"}, {5672, "amqp"},
    {5900, "vnc"}, {5984, "couchdb"}, {6379, "redis"}, {6443, "kubernetes"}, {6667, "irc"}, {7001, "weblogic"}, {7443, "https-alt"},
    {8000, "http-alt"}, {8008, "http-alt"}, {8080, "http-proxy"}, {8081, "http-alt"}, {8086, "influxdb"}, {8088, "http-alt"},
    {8443, "https-alt"}, {8888, "http-alt"}, {9000, "http-alt"}, {9042, "cassandra"}, {9090, "prometheus"}, {9092, "kafka"},
    {9200, "elasticsearch"}, {9300, "elasticsearch"}, {9418, "git"}, {9443, "https-alt"}, {10000, "webmin"}, {11211, "memcached"},
    {15672, "rabbitmq"}, {25565, "minecraft"}, {27017, "mongodb"}, {50000, "sap"}};

struct PortHit { int port; std::string service, banner; };

static std::vector<PortHit> builtin_scan(const std::string& host, std::string& resolved, std::string& err, Spinner* sp) {
    std::vector<PortHit> hits;
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    addrinfo hints{}, *ai = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &ai) != 0 || !ai) {
        err = "could not resolve " + host;
        return hits;
    }
    sockaddr_storage addr{};
    int alen = (int)ai->ai_addrlen;
    memcpy(&addr, ai->ai_addr, ai->ai_addrlen);
    int family = ai->ai_family;
    char buf[INET6_ADDRSTRLEN] = {0};
    if (family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in*)&addr)->sin_addr, buf, sizeof buf);
    else inet_ntop(AF_INET6, &((sockaddr_in6*)&addr)->sin6_addr, buf, sizeof buf);
    resolved = buf;
    freeaddrinfo(ai);
    std::mutex mx;
    std::atomic<int> done{0};
    int total = (int)TOP_PORTS.size();
    Pool pool(48);
    for (auto& pp : TOP_PORTS) {
        pool.submit([&, pp] {
            if (ui::CANCEL) { done++; return; }
            SOCKET s = socket(family, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) { done++; return; }
            sockaddr_storage a = addr;
            if (family == AF_INET) ((sockaddr_in*)&a)->sin_port = htons((u_short)pp.first);
            else ((sockaddr_in6*)&a)->sin6_port = htons((u_short)pp.first);
            u_long nb = 1;
            ioctlsocket(s, FIONBIO, &nb);
            connect(s, (sockaddr*)&a, alen);
            fd_set wf, ef;
            FD_ZERO(&wf); FD_ZERO(&ef);
            FD_SET(s, &wf); FD_SET(s, &ef);
            timeval tv{1, 500000};
            bool open = false;
            if (select(0, nullptr, &wf, &ef, &tv) > 0 && FD_ISSET(s, &wf)) {
                int so = 0, sl = sizeof so;
                getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so, &sl);
                open = so == 0;
            }
            if (open) {
                nb = 0;
                ioctlsocket(s, FIONBIO, &nb);
                DWORD to = 1500;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
                std::string service = pp.second;
                if (service.find("http") != std::string::npos && service.find("https") == std::string::npos) {
                    std::string req = "HEAD / HTTP/1.0\r\nHost: " + host + "\r\n\r\n";
                    send(s, req.c_str(), (int)req.size(), 0);
                }
                char b[512];
                int n = recv(s, b, sizeof b - 1, 0);
                std::string banner;
                if (n > 0) {
                    std::string raw(b, n);
                    if (str::starts(raw, "HTTP/")) {
                        size_t sv = str::lower(raw).find("\nserver:");
                        banner = str::trim(raw.substr(0, raw.find('\r')));
                        if (sv != std::string::npos) banner += " · " + str::trim(raw.substr(sv + 8, raw.find('\r', sv + 1) - sv - 8));
                    } else {
                        for (char ch : raw) banner += (ch >= 32 && ch < 127) ? ch : ' ';
                        banner = str::squash(banner).substr(0, 90);
                    }
                }
                std::lock_guard<std::mutex> g(mx);
                hits.push_back({pp.first, service, banner});
            }
            closesocket(s);
            int d = ++done;
            if (sp && d % 8 == 0) sp->update("built-in TCP connect scan · " + std::to_string(d) + "/" + std::to_string(total) + " ports");
        });
    }
    pool.wait();
    std::sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.port < b.port; });
    return hits;
}

static std::string xml_attr(const std::string& tag, const std::string& name) {
    std::string n = " " + name + "=\"";
    size_t p = tag.find(n);
    if (p == std::string::npos) return "";
    p += n.size();
    size_t e = tag.find('"', p);
    return e == std::string::npos ? "" : str::html_unesc(tag.substr(p, e - p));
}
static std::string xml_tag(const std::string& s, const std::string& name, size_t from = 0, size_t* at = nullptr) {
    size_t p = s.find("<" + name + " ", from);
    if (p == std::string::npos) return "";
    size_t e = s.find('>', p);
    if (at) *at = p;
    return e == std::string::npos ? "" : s.substr(p, e - p + 1);
}

ResultPtr nmap(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    target = str::replace_all(str::replace_all(target, "https://", ""), "http://", "");
    target = target.substr(0, target.find('/'));
    auto res = std::make_shared<Result>("nmap", target);
    banner("Nmap", target, "port & service discovery · github.com/nmap/nmap");
    if (!opt.interactive) {
        res->note("Port scans only run when you start them yourself (N on the home screen).", WARN);
        return res;
    }
    outl(box({c("Active scan.", WARN, true) + dim(" This sends packets to the target. Only scan systems you own or"),
              dim("have written permission to test — unauthorised scanning is illegal in many countries.")},
             width(), "Authorisation", WARN, WARN));
    if (!confirm(wht("I am authorised to scan ") + acc(target, true))) {
        res->note("Scan cancelled.", DIM);
        return res;
    }
    std::string nm = find_nmap();
    ui::CANCEL = false;
    if (!nm.empty()) {
        std::string pr = ask(dim("Profile: [1] quick top-100 (default) · [2] top-1000 + versions · [3] all TCP ports · [4] custom flags:"));
        std::string args = "-T4 -F -sV --version-light";
        if (pr == "2") args = "-T4 --top-ports 1000 -sV";
        else if (pr == "3") args = "-T4 -p- -sV --version-light";
        else if (pr == "4") {
            args = ask(dim("nmap flags (target is added for you):"));
            if (args.find_first_of("&|<>^") != std::string::npos) { res->note("Flags may not contain shell characters.", BAD); return res; }
        }
        std::string out;
        int code;
        auto t0 = std::chrono::steady_clock::now();
        {
            Spinner sp("nmap " + args + " " + target + "  (Ctrl+C stops)");
            code = fsx::run(quote(nm) + " " + args + " -oX - " + quote(target), out, 3600);
        }
        int el = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        res->section("Scan");
        res->kv("Engine", "Nmap · " + nm, ACCENT);
        res->kv("Arguments", args);
        res->kv("Duration", std::to_string(el) + " s");
        size_t hp = 0;
        int hosts = 0;
        while ((hp = out.find("<host", hp)) != std::string::npos) {
            if (out.compare(hp, 6, "<hosts") == 0 || out.compare(hp, 10, "<hosthint>") == 0 || out.compare(hp, 10, "<hostnames") == 0) { hp += 5; continue; }
            size_t he = out.find("</host>", hp);
            if (he == std::string::npos) break;
            std::string h = out.substr(hp, he - hp);
            hp = he;
            hosts++;
            res->section("Host " + std::to_string(hosts));
            res->kv("State", xml_attr(xml_tag(h, "status"), "state"), OK);
            size_t a = 0;
            std::string at;
            while (!(at = xml_tag(h, "address", a, &a)).empty()) {
                res->kv("Address", xml_attr(at, "addr") + "  (" + xml_attr(at, "addrtype") + ")" + (xml_attr(at, "vendor").empty() ? "" : " " + xml_attr(at, "vendor")));
                a++;
            }
            a = 0;
            while (!(at = xml_tag(h, "hostname", a, &a)).empty()) { res->kv("Hostname", xml_attr(at, "name")); a++; }
            size_t pp = 0;
            int open = 0;
            while ((pp = h.find("<port ", pp)) != std::string::npos) {
                size_t pe = h.find("</port>", pp);
                std::string ps = h.substr(pp, pe == std::string::npos ? std::string::npos : pe - pp);
                pp += 6;
                std::string ptag = ps.substr(0, ps.find('>') + 1);
                std::string st = xml_attr(xml_tag(ps, "state"), "state");
                if (st != "open" && st != "open|filtered") continue;
                std::string sv = xml_tag(ps, "service");
                std::string desc = xml_attr(sv, "name");
                std::string prod = str::trim(xml_attr(sv, "product") + " " + xml_attr(sv, "version") + " " + xml_attr(sv, "extrainfo"));
                if (!prod.empty()) desc += "  ·  " + prod;
                res->kv(xml_attr(ptag, "portid") + "/" + xml_attr(ptag, "protocol"), desc + (st == "open" ? "" : "  (" + st + ")"), OK, "", true);
                open++;
                size_t sc = 0;
                std::string stag;
                while (!(stag = xml_tag(ps, "script", sc, &sc)).empty()) {
                    res->kv("  " + xml_attr(stag, "id"), str::squash(xml_attr(stag, "output")).substr(0, 160), DIM);
                    sc++;
                }
            }
            if (!open) res->note("No open ports found in this profile.");
            std::string os = xml_tag(h, "osmatch");
            if (!os.empty()) res->kv("OS guess", xml_attr(os, "name") + " (" + xml_attr(os, "accuracy") + "%)", ACCENT);
        }
        std::string fin = xml_tag(out, "finished");
        if (!fin.empty()) res->note(xml_attr(fin, "summary"), DIM);
        if (!hosts) {
            res->note(code == -3 ? "Scan stopped." : "Nmap returned no host data.", WARN);
            for (auto& l : str::split(out, '\n')) if (!str::trim(l).empty() && l.find('<') == std::string::npos) res->kv("nmap", str::trim(l), DIM);
        }
    } else {
        missing_tool(*res, "Nmap", "winget install -e --id Insecure.Nmap");
        std::string resolved, err;
        std::vector<PortHit> hits;
        auto t0 = std::chrono::steady_clock::now();
        {
            Spinner sp("built-in TCP connect scan · " + std::to_string(TOP_PORTS.size()) + " common ports");
            hits = builtin_scan(target, resolved, err, &sp);
        }
        int el = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        res->section("Scan");
        res->kv("Engine", "built-in TCP connect scan (" + std::to_string(TOP_PORTS.size()) + " common ports)", ACCENT);
        if (!err.empty()) { res->note(err, BAD); return res; }
        res->kv("Address", resolved);
        res->kv("Duration", std::to_string(el) + " s");
        res->section("Open ports");
        for (auto& h : hits) res->kv(std::to_string(h.port) + "/tcp", h.service + (h.banner.empty() ? "" : "  ·  " + h.banner), OK, "", true);
        if (hits.empty()) res->note("No open ports among the common set (or the host filters connections).");
        res->note(std::to_string(hits.size()) + " open of " + std::to_string(TOP_PORTS.size()) + " probed", ACCENT);
    }
    res->pivots({{"Shodan host", "https://www.shodan.io/host/" + target}, {"Censys", "https://search.censys.io/hosts/" + target},
                 {"→ Shodan module", "omnisight://shodan/" + target}});
    return res;
}

// ── Wireshark / built-in pcap analyser ───────────────────────────────────────
struct PcapStats {
    long long packets = 0, bytes = 0;
    double t_first = 0, t_last = 0;
    std::map<std::string, long long> proto, talkers, conv, dports, dns, sni, http;
    long long basic_auth = 0, ftp_pop_creds = 0;
    std::string error, format;
};

static unsigned rd16(const unsigned char* p, bool be) { return be ? (p[0] << 8) | p[1] : p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char* p, bool be) {
    return be ? ((unsigned)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3] : p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}

static std::string ip4s(const unsigned char* p) {
    return std::to_string(p[0]) + "." + std::to_string(p[1]) + "." + std::to_string(p[2]) + "." + std::to_string(p[3]);
}
static std::string ip6s(const unsigned char* p) {
    char b[INET6_ADDRSTRLEN];
    inet_ntop(AF_INET6, (void*)p, b, sizeof b);
    return b;
}

static std::string dns_qname(const unsigned char* d, size_t n) {
    if (n < 13) return "";
    std::string name;
    size_t p = 12;
    for (int guard = 0; p < n && guard < 64; guard++) {
        unsigned len = d[p];
        if (len == 0) break;
        if (len & 0xC0 || p + 1 + len > n) return "";
        if (!name.empty()) name += '.';
        name.append((const char*)d + p + 1, len);
        p += 1 + len;
    }
    return str::lower(name);
}

static std::string tls_sni(const unsigned char* d, size_t n) {
    if (n < 43 || d[0] != 0x16 || d[5] != 0x01) return "";
    size_t p = 9 + 2 + 32;   // record(5)+hs hdr(4)+version(2)+random(32)
    if (p >= n) return "";
    p += 1 + d[p];           // session id
    if (p + 2 > n) return "";
    p += 2 + ((d[p] << 8) | d[p + 1]);   // cipher suites
    if (p >= n) return "";
    p += 1 + d[p];           // compression
    if (p + 2 > n) return "";
    size_t end = std::min(n, p + 2 + ((d[p] << 8) | d[p + 1]));
    p += 2;
    while (p + 4 <= end) {
        unsigned type = (d[p] << 8) | d[p + 1], len = (d[p + 2] << 8) | d[p + 3];
        if (type == 0 && p + 9 <= end) {
            unsigned nl = (d[p + 7] << 8) | d[p + 8];
            if (p + 9 + nl <= end) return str::lower(std::string((const char*)d + p + 9, nl));
        }
        p += 4 + len;
    }
    return "";
}

static void pcap_packet(PcapStats& S, int link, const unsigned char* d, size_t n, double ts) {
    S.packets++;
    S.bytes += n;
    if (S.packets == 1) S.t_first = ts;
    S.t_last = ts;
    size_t off = 0;
    unsigned etype = 0;
    if (link == 1) {   // Ethernet
        if (n < 14) return;
        etype = (d[12] << 8) | d[13];
        off = 14;
        while ((etype == 0x8100 || etype == 0x88A8) && off + 4 <= n) { etype = (d[off + 2] << 8) | d[off + 3]; off += 4; }
    } else if (link == 101 || link == 228 || link == 12 || link == 14) {
        etype = n && (d[0] >> 4) == 6 ? 0x86DD : 0x0800;
    } else if (link == 229) {
        etype = 0x86DD;
    } else if (link == 113) {   // Linux cooked
        if (n < 16) return;
        etype = (d[14] << 8) | d[15];
        off = 16;
    } else if (link == 276) {
        if (n < 20) return;
        etype = (d[0] << 8) | d[1];
        off = 20;
    } else if (link == 0 || link == 108) {
        if (n < 4) return;
        unsigned fam = d[0] | (d[1] << 8);
        if (fam > 255) fam = d[3];
        etype = fam == 2 ? 0x0800 : 0x86DD;
        off = 4;
    } else {
        S.proto["link type " + std::to_string(link)]++;
        return;
    }
    if (etype == 0x0806) { S.proto["ARP"]++; return; }
    std::string src, dst;
    unsigned proto = 0;
    size_t l4 = 0, ipend = n;
    if (etype == 0x0800) {
        if (off + 20 > n) return;
        const unsigned char* ip = d + off;
        size_t ihl = (ip[0] & 15) * 4;
        proto = ip[9];
        src = ip4s(ip + 12);
        dst = ip4s(ip + 16);
        l4 = off + ihl;
        size_t tot = (ip[2] << 8) | ip[3];
        if (tot >= ihl) ipend = std::min(n, off + tot);
    } else if (etype == 0x86DD) {
        if (off + 40 > n) return;
        const unsigned char* ip = d + off;
        proto = ip[6];
        src = ip6s(ip + 8);
        dst = ip6s(ip + 24);
        l4 = off + 40;
        S.proto["IPv6"]++;
    } else {
        S.proto["other L3"]++;
        return;
    }
    S.talkers[src] += n;
    S.talkers[dst] += n;
    S.conv[src < dst ? src + "  ↔  " + dst : dst + "  ↔  " + src]++;
    if (proto == 1 || proto == 58) { S.proto["ICMP"]++; return; }
    if (proto != 6 && proto != 17) { S.proto["IP proto " + std::to_string(proto)]++; return; }
    if (l4 + (proto == 6 ? 20 : 8) > ipend) return;
    const unsigned char* t = d + l4;
    unsigned sp = (t[0] << 8) | t[1], dp = (t[2] << 8) | t[3];
    size_t pay = proto == 6 ? l4 + ((t[12] >> 4) * 4) : l4 + 8;
    const unsigned char* pl = d + std::min(pay, ipend);
    size_t pn = pay < ipend ? ipend - pay : 0;
    S.proto[proto == 6 ? "TCP" : "UDP"]++;
    S.dports[std::to_string(std::min(sp, dp)) + (proto == 6 ? "/tcp" : "/udp")]++;
    if (proto == 17 && (dp == 53 || dp == 5353) && pn > 12 && !(pl[2] & 0x80)) {
        std::string qn = dns_qname(pl, pn);
        if (!qn.empty()) S.dns[qn]++;
    }
    if (proto == 6 && pn > 0) {
        std::string sni = tls_sni(pl, pn);
        if (!sni.empty()) S.sni[sni]++;
        static const char* methods[] = {"GET ", "POST ", "PUT ", "HEAD ", "DELETE ", "OPTIONS ", "PATCH "};
        for (auto* m : methods)
            if (pn > strlen(m) && memcmp(pl, m, strlen(m)) == 0) {
                std::string s((const char*)pl, std::min<size_t>(pn, 2048));
                std::string line = s.substr(0, s.find('\r'));
                std::string ls = str::lower(s);
                size_t h = ls.find("\nhost:");
                std::string host = h == std::string::npos ? dst : str::trim(s.substr(h + 6, s.find('\r', h + 1) - h - 6));
                auto parts = str::split(line, ' ');
                S.http[host + (parts.size() > 1 ? parts[1].substr(0, 80) : "")]++;
                if (ls.find("\nauthorization: basic") != std::string::npos) S.basic_auth++;
                break;
            }
        if ((dp == 21 || dp == 110 || dp == 143) && pn > 5 &&
            (memcmp(pl, "PASS ", 5) == 0 || memcmp(pl, "USER ", 5) == 0 || memcmp(pl, "LOGIN", 5) == 0))
            S.ftp_pop_creds++;
    }
}

static PcapStats parse_pcap(const std::string& data) {
    PcapStats S;
    const unsigned char* d = (const unsigned char*)data.data();
    size_t n = data.size();
    if (n < 24) { S.error = "file too small"; return S; }
    unsigned m = rd32(d, false);
    if (m == 0xa1b2c3d4 || m == 0xd4c3b2a1 || m == 0xa1b23c4d || m == 0x4d3cb2a1) {
        bool be = (m == 0xd4c3b2a1 || m == 0x4d3cb2a1);
        bool ns = (m == 0xa1b23c4d || m == 0x4d3cb2a1);
        int link = (int)rd32(d + 20, be);
        S.format = std::string("pcap") + (ns ? " (ns)" : "");
        size_t p = 24;
        while (p + 16 <= n) {
            double ts = rd32(d + p, be) + rd32(d + p + 4, be) / (ns ? 1e9 : 1e6);
            size_t incl = rd32(d + p + 8, be);
            p += 16;
            if (incl > 262144 || p + incl > n) break;
            pcap_packet(S, link, d + p, incl, ts);
            p += incl;
        }
        return S;
    }
    if (m == 0x0A0D0D0A) {
        S.format = "pcapng";
        bool be = false;
        std::vector<int> links;
        size_t p = 0;
        while (p + 12 <= n) {
            unsigned type = rd32(d + p, be);
            if (type == 0x0A0D0D0A) {
                unsigned bom = rd32(d + p + 8, false);
                be = bom == 0x4D3C2B1A;
                links.clear();
            }
            unsigned len = rd32(d + p + 4, be);
            if (len < 12 || p + len > n) break;
            const unsigned char* b = d + p + 8;
            if (type == 1 && len >= 16) links.push_back((int)rd16(b, be));
            else if (type == 6 && len >= 32) {
                unsigned iface = rd32(b, be);
                unsigned long long ts = ((unsigned long long)rd32(b + 4, be) << 32) | rd32(b + 8, be);
                unsigned cap = rd32(b + 12, be);
                if (cap <= len - 32) pcap_packet(S, iface < links.size() ? links[iface] : 1, b + 20, cap, ts / 1e6);
            } else if (type == 3 && len >= 16) {
                pcap_packet(S, links.empty() ? 1 : links[0], b + 4, len - 16, 0);
            }
            p += len;
        }
        return S;
    }
    S.error = "not a pcap or pcapng file";
    return S;
}

template <class M>
static std::vector<std::pair<std::string, long long>> top(const M& m, size_t k) {
    std::vector<std::pair<std::string, long long>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    if (v.size() > k) v.resize(k);
    return v;
}

static std::string human_bytes(long long b) {
    char s[32];
    if (b > 1 << 30) snprintf(s, sizeof s, "%.2f GB", b / 1073741824.0);
    else if (b > 1 << 20) snprintf(s, sizeof s, "%.2f MB", b / 1048576.0);
    else if (b > 1 << 10) snprintf(s, sizeof s, "%.1f KB", b / 1024.0);
    else snprintf(s, sizeof s, "%lld B", b);
    return s;
}

ResultPtr wireshark(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    if (target.size() > 1 && target.front() == '"' && target.back() == '"') target = target.substr(1, target.size() - 2);
    auto res = std::make_shared<Result>("wireshark", target);
    banner("Wireshark", target, "packet capture analysis · github.com/wireshark/wireshark");
    std::string ts = find_tshark();
    std::string lt = str::lower(target);
    if (lt == "live" || lt == "capture" || lt == "l") {
        if (!opt.interactive) return res;
        if (ts.empty()) {
            res->note("Live capture needs Wireshark's tshark + Npcap:", WARN);
            res->kv("Install", "winget install -e --id WiresharkFoundation.Wireshark");
            res->note("Or capture with any tool and give OMNISIGHT the .pcap/.pcapng file — the built-in analyser reads it.");
            return res;
        }
        std::string out;
        fsx::run(quote(ts) + " -D", out, 30);
        res->section("Interfaces");
        for (auto& l : str::split(out, '\n')) if (!str::trim(l).empty()) res->note(str::trim(l), TEXT);
        std::string iface = ask(dim("Interface number:"));
        if (!str::is_digits(iface)) return res;
        std::string secs = ask(dim("Seconds to capture (default 20, max 600):"));
        int s = str::is_digits(secs) ? std::max(1, std::min(600, std::stoi(secs))) : 20;
        target = fsx::join(temp_dir(), "capture_" + str::now_stamp() + ".pcapng");
        {
            Spinner sp("capturing on interface " + iface + " for " + std::to_string(s) + " s (Ctrl+C stops)");
            fsx::run(quote(ts) + " -i " + iface + " -a duration:" + std::to_string(s) + " -w " + quote(target), out, s + 30);
        }
        if (!fsx::is_file(target)) {
            res->note("Capture failed (Npcap missing or not allowed — try running as administrator):", BAD);
            res->note(str::trim(out).substr(0, 300), DIM);
            return res;
        }
        res->target = target;
        res->kv("Saved capture", target, OK);
    }
    if (!fsx::is_file(target)) {
        res->note("Give a .pcap / .pcapng file path, or type  live  for a live capture.", BAD);
        return res;
    }
    std::string data;
    PcapStats S;
    {
        Spinner sp("reading capture");
        data = fsx::read(target, 1'500'000'000);
        S = parse_pcap(data);
    }
    res->section("Capture");
    res->kv("File", fsx::basename(target));
    res->kv("Format", S.format.empty() ? "unknown" : S.format);
    if (!S.error.empty()) { res->note(S.error, BAD); return res; }
    char dur[32];
    snprintf(dur, sizeof dur, "%.1f s", std::max(0.0, S.t_last - S.t_first));
    res->kv("Packets", str::fmt_int(S.packets), ACCENT);
    res->kv("Bytes", human_bytes(S.bytes));
    res->kv("Duration", dur);
    res->section("Protocols");
    for (auto& kv : top(S.proto, 12)) res->kv(kv.first, str::fmt_int(kv.second) + " packets");
    res->section("Top talkers (by bytes)");
    for (auto& kv : top(S.talkers, 10)) res->kv("IP", kv.first + "  ·  " + human_bytes(kv.second), TEXT, is_ip(kv.first) ? "https://www.shodan.io/host/" + kv.first : "");
    res->section("Top conversations");
    for (auto& kv : top(S.conv, 10)) res->kv("Conversation", kv.first + "  ·  " + str::fmt_int(kv.second) + " pkts");
    res->section("Top services (lower port)");
    for (auto& kv : top(S.dports, 12)) res->kv("Port", kv.first + "  ·  " + str::fmt_int(kv.second) + " pkts");
    if (!S.dns.empty()) {
        res->section("DNS queries (" + std::to_string(S.dns.size()) + " names)");
        for (auto& kv : top(S.dns, 25)) res->kv("Domain", kv.first + "  ×" + std::to_string(kv.second), OK, "", true);
    }
    if (!S.sni.empty()) {
        res->section("TLS server names (SNI)");
        for (auto& kv : top(S.sni, 25)) res->kv("SNI", kv.first + "  ×" + std::to_string(kv.second), OK, "", true);
    }
    if (!S.http.empty()) {
        res->section("Cleartext HTTP requests");
        for (auto& kv : top(S.http, 20)) res->kv("HTTP", kv.first + "  ×" + std::to_string(kv.second), WARN, "", true);
    }
    if (S.basic_auth || S.ftp_pop_creds) {
        res->section("Credential exposure");
        if (S.basic_auth) res->kv("Basic auth", std::to_string(S.basic_auth) + " HTTP requests carry cleartext Basic credentials", BAD, "", true);
        if (S.ftp_pop_creds) res->kv("FTP/POP/IMAP", std::to_string(S.ftp_pop_creds) + " cleartext login commands", BAD, "", true);
    }
    if (!ts.empty()) {
        res->section("tshark deep dissection");
        std::string out;
        {
            Spinner sp("tshark protocol hierarchy + credentials");
            fsx::run(quote(ts) + " -r " + quote(target) + " -q -z io,phs", out, 300);
        }
        int n = 0;
        for (auto& l : str::split(out, '\n')) {
            std::string t = str::trim(l);
            if (t.empty() || t[0] == '=' || str::starts(t, "Protocol Hierarchy") || str::starts(t, "Filter:")) continue;
            if (n++ < 30) res->kv("phs", str::squash(l), DIM);
        }
        fsx::run(quote(ts) + " -r " + quote(target) + " -q -z credentials", out, 300);
        for (auto& l : str::split(out, '\n')) {
            std::string t = str::trim(l);
            if (t.empty() || t[0] == '=' || str::starts(t, "Packet") || str::starts(t, "Credentials")) continue;
            res->kv("credential", str::squash(t), BAD, "", true);
        }
        fsx::run(quote(ts) + " -r " + quote(target) + " -T fields -e http.user_agent -Y http.user_agent", out, 300);
        std::set<std::string> uas;
        for (auto& l : str::split(out, '\n')) if (!str::trim(l).empty()) uas.insert(str::trim(l));
        int k = 0;
        for (auto& u : uas) if (k++ < 10) res->kv("User-Agent", u);
    } else if (opt.interactive)
        res->note("Tip: install Wireshark (winget install -e --id WiresharkFoundation.Wireshark) for full tshark dissection + live capture.", FAINT);
    return res;
}

// ── Shodan ───────────────────────────────────────────────────────────────────
ResultPtr shodan(const std::string& in, const Opt&) {
    std::string target = str::lower(str::trim(in));
    target = str::replace_all(str::replace_all(target, "https://", ""), "http://", "");
    target = target.substr(0, target.find('/'));
    auto res = std::make_shared<Result>("shodan", target);
    bool key = !CONF.shodan_key.empty();
    banner("Shodan", target, key ? "Shodan API (your key) + InternetDB" : "InternetDB (keyless) · add a Shodan key in Settings for full banners");
    std::vector<std::string> ips;
    if (is_ip(target)) ips.push_back(target);
    else if (is_domain(target)) {
        for (auto& a : http::dns(target, "A")) if (is_ipv4(a) && ips.size() < 4) ips.push_back(a);
        if (ips.empty()) { res->note("Domain does not resolve to an IPv4 address.", WARN); }
    } else {
        res->note("Give an IP address or a domain.", BAD);
        return res;
    }
    std::vector<json> idb(ips.size()), full(ips.size());
    json dnsj;
    {
        Spinner sp("querying Shodan for " + std::to_string(ips.size()) + " address(es)");
        parallel_for((int)ips.size(), 4, [&](int i) {
            idb[i] = http::get_json("https://internetdb.shodan.io/" + ips[i], 12);
            if (key) full[i] = http::get_json("https://api.shodan.io/shodan/host/" + ips[i] + "?key=" + q(CONF.shodan_key), 20);
        });
        if (key && is_domain(target)) dnsj = http::get_json("https://api.shodan.io/dns/domain/" + target + "?key=" + q(CONF.shodan_key), 20);
    }
    for (size_t i = 0; i < ips.size(); i++) {
        res->section(ips[i]);
        const json& j = idb[i];
        if (j.is_object() && j.contains("ports")) {
            std::vector<std::string> ports;
            for (auto& p : j["ports"]) ports.push_back(std::to_string(p.get<int>()));
            res->kv("Open ports", ports.empty() ? "none seen" : str::join(ports, ", "), ports.empty() ? DIM : OK, "", !ports.empty());
            auto lst = [&](const char* k) {
                std::vector<std::string> v;
                if (j.contains(k) && j[k].is_array()) for (auto& x : j[k]) if (x.is_string()) v.push_back(x.get<std::string>());
                return v;
            };
            for (auto& h : lst("hostnames")) res->kv("Hostname", h);
            auto cpes = lst("cpes");
            if (!cpes.empty()) res->kv("Software", str::join(cpes, ", "), ACCENT);
            auto tags = lst("tags");
            if (!tags.empty()) res->kv("Tags", str::join(tags, ", "), WARN);
            auto vulns = lst("vulns");
            int k = 0;
            for (auto& v : vulns) {
                if (k++ < 25) res->kv("CVE", v, BAD, "https://nvd.nist.gov/vuln/detail/" + v, true);
                else res->findings.push_back({res->sec, "CVE", v, "", true});
            }
            if (vulns.size() > 25) res->note("… " + std::to_string(vulns.size() - 25) + " more CVEs — saved in report", WARN);
        } else
            res->note("Not in Shodan InternetDB (no exposed services seen recently).", DIM);
        const json& f = full[i];
        if (key && f.is_object() && f.contains("error")) res->kv("API", f.value("error", ""), WARN);
        else if (key && f.is_object()) {
            res->kv("Organisation", f.value("org", ""));
            res->kv("ISP", f.value("isp", ""));
            res->kv("ASN", f.value("asn", ""), ACCENT);
            res->kv("OS", f.contains("os") && f["os"].is_string() ? f["os"].get<std::string>() : "");
            res->kv("Location", f.value("city", "") + (f.value("city", "").empty() ? "" : ", ") + f.value("country_name", ""));
            res->kv("Last update", f.value("last_update", "").substr(0, 10));
            if (f.contains("data") && f["data"].is_array())
                for (auto& s : f["data"]) {
                    std::string desc = str::trim(s.value("product", "") + " " + s.value("version", ""));
                    if (s.contains("http") && s["http"].is_object() && s["http"].contains("title") && s["http"]["title"].is_string())
                        desc += (desc.empty() ? "" : " · ") + std::string("title: ") + s["http"]["title"].get<std::string>();
                    if (s.contains("ssl") && s["ssl"].is_object() && s["ssl"].contains("cert") && s["ssl"]["cert"].is_object()) {
                        auto& cs = s["ssl"]["cert"];
                        if (cs.contains("subject") && cs["subject"].is_object() && cs["subject"].contains("CN") && cs["subject"]["CN"].is_string())
                            desc += (desc.empty() ? "" : " · ") + std::string("cert CN ") + cs["subject"]["CN"].get<std::string>();
                    }
                    if (desc.empty()) desc = str::squash(s.value("data", "")).substr(0, 80);
                    res->kv(std::to_string(s.value("port", 0)) + "/" + s.value("transport", "tcp"), desc, OK, "", true);
                }
        }
        res->link("Shodan host page", "https://www.shodan.io/host/" + ips[i]);
    }
    if (dnsj.is_object() && dnsj.contains("subdomains") && dnsj["subdomains"].is_array()) {
        res->section("Subdomains (Shodan DNS)");
        int n = 0;
        for (auto& s : dnsj["subdomains"])
            if (s.is_string() && n++ < 60) res->kv("sub", s.get<std::string>() + "." + target);
    }
    std::vector<std::pair<std::string, std::string>> pv = {{"Shodan search", "https://www.shodan.io/search?query=" + q(is_ip(target) ? "ip:" + target : "hostname:" + target)}};
    if (!key) pv.push_back({"Get a Shodan API key", "https://account.shodan.io/"});
    res->pivots(pv);
    return res;
}

// ── Censys ───────────────────────────────────────────────────────────────────
// Censys Platform API v3. Host, certificate and web-property lookups work on a free account with
// a personal access token (accounts.censys.io → Personal access tokens). Search is paid-only, so
// a domain is resolved here and its addresses are looked up one by one. Each lookup costs one
// credit from the account's monthly allowance, so a domain is capped at three addresses.
namespace {
struct CensysAns {
    int status = 0;
    json res;          // result.resource
    std::string err;   // plain-language reason when it did not work
};

CensysAns censys_get(const std::string& path, const char* accept) {
    http::Req rq;
    rq.url = "https://api.platform.censys.io/v3/global/asset/" + path;
    rq.headers = {{"Accept", accept}, {"Authorization", "Bearer " + CONF.censys_token}, {"User-Agent", "OMNISIGHT"}};
    rq.timeout = 25;
    rq.limit = 8'000'000;
    http::Resp r = http::request(rq);
    CensysAns a;
    a.status = r.status;
    if (r.status == 200) {
        json j = json::parse(r.body, nullptr, false);
        if (j.is_object() && j.contains("result") && j["result"].is_object())
            a.res = j["result"].contains("resource") ? j["result"]["resource"] : j["result"];
        if (!a.res.is_object()) a.err = "Censys answered, but not in the expected format.";
        return a;
    }
    std::string detail;
    json j = json::parse(r.body, nullptr, false);
    if (j.is_object()) {
        if (j.contains("detail") && j["detail"].is_string()) detail = j["detail"].get<std::string>();
        else if (j.contains("message") && j["message"].is_string()) detail = j["message"].get<std::string>();
        else if (j.contains("error") && j["error"].is_string()) detail = j["error"].get<std::string>();
    }
    if (r.status == 0) a.err = "Could not reach Censys (" + r.error + ").";
    else if (r.status == 401) a.err = "Censys rejected the token (401). Check it in Settings → Y.";
    else if (r.status == 403) a.err = "This Censys account is not allowed to use that lookup (403).";
    else if (r.status == 404) a.err = "Censys has no record of it.";
    else if (r.status == 422) a.err = "Censys did not accept that value (422).";
    else if (r.status == 429) a.err = "Censys rate limit or monthly credits used up (429). Try again later.";
    else a.err = "Censys answered HTTP " + std::to_string(r.status) + ".";
    if (!detail.empty() && r.status != 404) a.err += " " + str::squash(detail).substr(0, 160);
    return a;
}

std::string js(const json& o, const char* k) {
    if (!o.is_object() || !o.contains(k)) return "";
    const json& v = o[k];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    if (v.is_number()) return std::to_string(v.get<double>());
    if (v.is_boolean()) return v.get<bool>() ? "yes" : "no";
    return "";
}
const json& jo(const json& o, const char* k) {
    static const json none;
    return o.is_object() && o.contains(k) ? o[k] : none;
}
std::vector<std::string> jlist(const json& v) {
    std::vector<std::string> out;
    if (v.is_array())
        for (auto& x : v)
            if (x.is_string()) out.push_back(x.get<std::string>());
            else if (x.is_object() && x.contains("value") && x["value"].is_string()) out.push_back(x["value"].get<std::string>());
            else if (x.is_object() && x.contains("name") && x["name"].is_string()) out.push_back(x["name"].get<std::string>());
            else if (x.is_object() && x.contains("id") && x["id"].is_string()) out.push_back(x["id"].get<std::string>());   // threats
    return out;
}
std::string software_of(const json& sw) {
    std::vector<std::string> parts;
    if (sw.is_array())
        for (auto& s : sw) {
            std::string t = str::trim(js(s, "vendor") + " " + js(s, "product") + " " + js(s, "version"));
            if (t.empty()) t = js(s, "cpe");
            if (!t.empty() && std::find(parts.begin(), parts.end(), t) == parts.end()) parts.push_back(t);
        }
    return str::join(parts, ", ");
}

void censys_host(Result& res, const std::string& ip) {
    res.section("Censys host " + ip);
    CensysAns a = censys_get("host/" + http::q(ip), "application/vnd.censys.api.v3.host.v1+json");
    if (!a.err.empty()) {
        res.note(a.err, a.status == 404 ? DIM : WARN);
        res.link("Censys host page", "https://platform.censys.io/hosts/" + ip);
        return;
    }
    const json& h = a.res;
    const json& as = jo(h, "autonomous_system");
    if (as.is_object()) {
        std::string asn = js(as, "asn");
        res.kv("ASN", asn.empty() ? "" : "AS" + asn + (js(as, "name").empty() ? "" : " · " + js(as, "name")), ACCENT);
        res.kv("BGP prefix", js(as, "bgp_prefix"));
        res.kv("AS description", js(as, "description"));
    }
    const json& net = jo(jo(h, "whois"), "network");
    if (net.is_object()) res.kv("Network", js(net, "name") + (js(net, "handle").empty() ? "" : " (" + js(net, "handle") + ")"));
    if (net.is_object()) res.kv("Network range", str::join(jlist(jo(net, "cidrs")), ", "));
    const json& org = jo(jo(h, "whois"), "organization");
    if (org.is_object()) res.kv("Organisation", js(org, "name"));
    const json& loc = jo(h, "location");
    if (loc.is_object()) {
        std::vector<std::string> place;
        for (const char* k : {"city", "province", "country"})
            if (!js(loc, k).empty()) place.push_back(js(loc, k));
        res.kv("Location", str::join(place, ", "));
        const json& co = jo(loc, "coordinates");
        if (co.is_object() && co.contains("latitude") && co.contains("longitude") && co["latitude"].is_number() && co["longitude"].is_number()) {
            char ll[64];
            snprintf(ll, sizeof ll, "%.4f, %.4f", co["latitude"].get<double>(), co["longitude"].get<double>());
            res.kv("Coordinates", ll, TEXT, std::string("https://www.openstreetmap.org/?mlat=") + std::to_string(co["latitude"].get<double>()) +
                                                "&mlon=" + std::to_string(co["longitude"].get<double>()) + "#map=11/" +
                                                std::to_string(co["latitude"].get<double>()) + "/" + std::to_string(co["longitude"].get<double>()));
        }
        res.kv("Time zone", js(loc, "timezone"));
    }
    const json& os = jo(h, "operating_system");
    if (os.is_object()) res.kv("Operating system", str::trim(js(os, "vendor") + " " + js(os, "product") + " " + js(os, "version")));
    const json& dns = jo(h, "dns");
    std::vector<std::string> names = jlist(jo(dns, "names"));
    for (auto& n : jlist(jo(jo(dns, "reverse_dns"), "names")))
        if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    size_t shown = 0;
    for (auto& n : names)
        if (shown++ < 20) res.kv("Hostname", n);
    if (names.size() > 20) res.note("… " + std::to_string(names.size() - 20) + " more host names", DIM);
    auto labels = jlist(jo(h, "labels"));
    if (!labels.empty()) res.kv("Labels", str::join(labels, ", "), WARN);

    const json& svcs = jo(h, "services");
    int nsvc = svcs.is_array() ? (int)svcs.size() : 0;
    if (h.contains("service_count") && h["service_count"].is_number_integer()) nsvc = std::max(nsvc, h["service_count"].get<int>());
    res.kv("Services", nsvc ? std::to_string(nsvc) + " seen" : "none seen", nsvc ? OK : DIM, "", nsvc > 0);
    std::vector<std::string> cves;
    if (svcs.is_array())
        for (auto& s : svcs) {
            std::string port = js(s, "port"), tp = js(s, "transport_protocol");
            std::string proto = js(s, "protocol");
            if (proto.empty()) proto = js(s, "service_name");
            std::vector<std::string> d;
            if (!proto.empty()) d.push_back(proto);
            std::string sw = software_of(jo(s, "software"));
            if (!sw.empty()) d.push_back(sw);
            // HTTP title lives under endpoints[].http.html_title on v3 hosts
            const json& eps = jo(s, "endpoints");
            if (eps.is_array())
                for (auto& e : eps) {
                    std::string t = js(jo(e, "http"), "html_title");
                    if (!t.empty()) {
                        d.push_back("title: " + str::squash(t).substr(0, 80));
                        break;
                    }
                }
            const json& cert = jo(s, "cert");
            if (cert.is_object()) {
                std::string sub = js(jo(cert, "parsed"), "subject_dn");
                auto cn = jlist(jo(cert, "names"));
                if (!cn.empty()) d.push_back("cert " + str::join(std::vector<std::string>(cn.begin(), cn.begin() + std::min<size_t>(3, cn.size())), ", "));
                else if (!sub.empty()) d.push_back("cert " + sub);
            }
            if (d.size() <= 1) {
                std::string b = str::squash(js(s, "banner"));
                if (!b.empty()) d.push_back(b.substr(0, 90));
            }
            std::string label = (port.empty() ? "?" : port) + "/" + (tp.empty() ? "tcp" : str::lower(tp));
            res.kv(label, str::join(d, " · "), OK, "", true);
            for (const char* vk : {"vulns", "vulnerabilities"}) {
                const json& vv = jo(s, vk);
                if (vv.is_array())
                    for (auto& v : vv) {
                        std::string id = v.is_string() ? v.get<std::string>() : js(v, "id");
                        if (id.empty()) id = js(v, "cve_id");
                        if (!id.empty() && std::find(cves.begin(), cves.end(), id) == cves.end()) cves.push_back(id);
                    }
            }
            for (auto& t : jlist(jo(s, "threats"))) res.kv("Threat", proto + " " + port + ": " + t, BAD, "", true);
        }
    size_t k = 0;
    for (auto& c : cves) {
        if (k++ < 25) res.kv("CVE", c, BAD, str::starts(c, "CVE-") ? "https://nvd.nist.gov/vuln/detail/" + c : "", true);
        else res.findings.push_back({res.sec, "CVE", c, "", true});
    }
    if (cves.size() > 25) res.note("… " + std::to_string(cves.size() - 25) + " more CVEs — saved in the report", WARN);
    res.link("Censys host page", "https://platform.censys.io/hosts/" + ip);
}

void censys_cert(Result& res, const std::string& sha) {
    res.section("Censys certificate");
    CensysAns a = censys_get("certificate/" + sha, "application/vnd.censys.api.v3.certificate.v1+json");
    if (!a.err.empty()) {
        res.note(a.err, a.status == 404 ? DIM : WARN);
        return;
    }
    const json& c = a.res;
    const json& p = jo(c, "parsed");
    res.kv("Subject", js(p, "subject_dn"), ACCENT);
    res.kv("Issuer", js(p, "issuer_dn"));
    const json& vp = jo(p, "validity_period");
    res.kv("Valid from", js(vp, "not_before"));
    res.kv("Valid until", js(vp, "not_after"));
    res.kv("Serial", js(p, "serial_number"));
    auto names = jlist(jo(c, "names"));
    size_t n = 0;
    for (auto& x : names)
        if (n++ < 40) res.kv("Name", x, TEXT, "", true);
    if (names.size() > 40) res.note("… " + std::to_string(names.size() - 40) + " more names", DIM);
    res.link("Censys certificate page", "https://platform.censys.io/certificates/" + sha);
}
}   // namespace

ResultPtr censys(const std::string& in, const Opt&) {
    std::string target = str::lower(str::trim(in));
    target = str::replace_all(str::replace_all(target, "https://", ""), "http://", "");
    target = target.substr(0, target.find('/'));
    auto res = std::make_shared<Result>("censys", target);
    bool key = !CONF.censys_token.empty();
    banner("Censys", target, key ? "Censys Platform API · host, certificate and service data"
                                 : "no token yet · add a free Censys personal access token in Settings → Y");
    bool sha = target.size() == 64 && target.find_first_not_of("0123456789abcdef") == std::string::npos;
    std::vector<std::string> ips;
    if (is_ip(target)) ips.push_back(target);
    else if (!sha && is_domain(target)) {
        for (auto& a2 : http::dns(target, "A"))
            if (is_ipv4(a2) && ips.size() < 3) ips.push_back(a2);
        if (ips.empty()) res->note("That domain does not resolve to an IPv4 address.", WARN);
    } else if (!sha) {
        res->note("Give an IP address, a domain, or a certificate SHA-256 fingerprint.", BAD);
        return res;
    }
    if (!key) {
        res->section("Set up");
        res->note("Censys needs a personal access token. A free account is enough for host and certificate lookups:", WARN);
        res->note("1. sign up at accounts.censys.io  2. Personal access tokens → create one  3. paste it in Settings → Y", WARN);
        res->link("Create a Censys token", "https://accounts.censys.io/settings/personal-access-tokens");
    } else {
        Spinner sp(sha ? std::string("looking up the certificate on Censys") : "asking Censys about " + std::to_string(ips.size()) + " address(es)");
        if (sha) censys_cert(*res, target);
        for (auto& ip : ips) {
            if (ui::CANCEL) break;
            censys_host(*res, ip);   // one at a time: free accounts allow one request at once
        }
    }
    std::vector<std::pair<std::string, std::string>> pv;
    for (auto& ip : ips) pv.push_back({"Censys: " + ip, "https://platform.censys.io/hosts/" + ip});
    if (!is_ip(target) && !sha) pv.push_back({"Censys search (web)", "https://platform.censys.io/search?q=" + q("web.hostname: \"" + target + "\"")});
    res->pivots(pv);
    return res;
}

// ── Dark web & leaks ─────────────────────────────────────────────────────────
static std::mutex g_tor_mx;
static std::set<std::string> g_tor;
static bool g_tor_loaded = false;

static bool is_tor_exit(const std::string& ipaddr, bool& known) {
    std::lock_guard<std::mutex> g(g_tor_mx);
    if (!g_tor_loaded) {
        auto r = http::get("https://check.torproject.org/torbulkexitlist", 20, 2'000'000);
        if (r.ok()) {
            for (auto& l : str::split(r.body, '\n')) if (!str::trim(l).empty()) g_tor.insert(str::trim(l));
            g_tor_loaded = true;
        }
    }
    known = g_tor_loaded;
    return g_tor.count(ipaddr) > 0;
}

ResultPtr darkweb(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    std::string kind = detect(target);
    if (kind == "url") {
        target = str::host_of(target);
        kind = "domain";
    }
    std::string lt = str::lower(target);
    if (kind == "domain" && str::starts(lt, "www.")) target = target.substr(4), lt = lt.substr(4);
    auto res = std::make_shared<Result>("darkweb", target);
    banner("Dark web & leak exposure", target, "Hudson Rock infostealer intel · ransomware.live · AlienVault OTX · Tor exits · VoidAccess");
    json hr, rw, otx;
    bool tor = false, tor_known = false;
    std::string word = kind == "domain" ? lt.substr(0, lt.find('.')) : lt;
    {
        Spinner sp("searching stealer logs, ransomware leak sites and threat intel");
        Pool p(4);
        const std::string base = "https://cavalier.hudsonrock.com/api/json/v2/osint-tools/";
        if (kind == "email") p.submit([&] { hr = http::get_json(base + "search-by-email?email=" + q(lt), 20); });
        else if (kind == "domain") p.submit([&] { hr = http::get_json(base + "search-by-domain?domain=" + q(lt), 20); });
        else if (kind == "username") p.submit([&] { hr = http::get_json(base + "search-by-username?username=" + q(target), 20); });
        if ((kind == "domain" || kind == "username" || kind == "dorks") && word.size() >= 3)
            p.submit([&] { rw = http::get_json("https://api.ransomware.live/v2/searchvictims/" + q(word), 25); });
        if (kind == "domain") p.submit([&] { otx = http::get_json("https://otx.alienvault.com/api/v1/indicators/domain/" + lt + "/general", 20); });
        if (kind == "ip") {
            p.submit([&] { otx = http::get_json("https://otx.alienvault.com/api/v1/indicators/" + std::string(is_ipv4(target) ? "IPv4/" : "IPv6/") + target + "/general", 20); });
            p.submit([&] { tor = is_tor_exit(target, tor_known); });
        }
        p.wait();
    }
    if (hr.is_object()) {
        res->section("Infostealer exposure (Hudson Rock)");
        std::string msg = hr.value("message", "");
        if (!msg.empty()) res->note(trunc(msg, width() - 8), str::icontains(msg, "not associated") ? OK : WARN);
        if (hr.contains("stealers") && hr["stealers"].is_array()) {
            auto& st = hr["stealers"];
            res->kv("Infected machines", std::to_string(st.size()), st.empty() ? OK : BAD, "", !st.empty());
            int n = 0;
            for (auto& s : st) {
                if (n++ >= 8 || !s.is_object()) break;
                std::string date = s.value("date_compromised", "").substr(0, 10);
                res->kv("Stealer infection", date + " · " + s.value("stealer_family", "?") + " · " + s.value("computer_name", "?") + " · " +
                                                 s.value("operating_system", ""),
                        BAD, "", true);
                std::string mp = str::trim(s.value("malware_path", ""));
                if (!mp.empty()) res->kv("  malware path", mp, DIM);
                if (s.contains("antiviruses") && s["antiviruses"].is_array() && !s["antiviruses"].empty()) {
                    std::vector<std::string> av;
                    for (auto& a : s["antiviruses"]) if (a.is_string()) av.push_back(a.get<std::string>());
                    res->kv("  antivirus", str::join(av, ", "), DIM);
                }
                res->kv("  services", std::to_string(s.value("total_user_services", 0)) + " user · " + std::to_string(s.value("total_corporate_services", 0)) + " corporate credentials", DIM);
            }
        }
        if (hr.contains("employees")) {
            res->kv("Employees hit", str::fmt_int(hr.value("employees", 0)), hr.value("employees", 0) ? BAD : OK, "", hr.value("employees", 0) > 0);
            res->kv("Users hit", str::fmt_int(hr.value("users", 0)), hr.value("users", 0) ? WARN : OK);
            res->kv("Third parties", str::fmt_int(hr.value("third_parties", 0)));
            res->kv("Last employee", hr.value("last_employee_compromised", "").substr(0, 10));
            res->kv("Last user", hr.value("last_user_compromised", "").substr(0, 10));
            if (hr.contains("data") && hr["data"].is_object())
                for (const char* k : {"employees_urls", "clients_urls"}) {
                    if (!hr["data"].contains(k) || !hr["data"][k].is_array()) continue;
                    int n = 0;
                    for (auto& u : hr["data"][k]) {
                        if (n++ >= 6) break;
                        res->kv(std::string(k) == "employees_urls" ? "Employee login" : "Customer login",
                                u.value("url", "") + "  ×" + std::to_string(u.value("occurrence", 0)), WARN);
                    }
                }
            if (hr.contains("stealerFamilies") && hr["stealerFamilies"].is_object()) {
                std::vector<std::string> fam;
                for (auto it = hr["stealerFamilies"].begin(); it != hr["stealerFamilies"].end() && fam.size() < 8; ++it)
                    if (it.key() != "total") fam.push_back(it.key());
                res->kv("Stealer families", str::join(fam, ", "));
            }
        }
    }
    if (rw.is_array()) {
        std::vector<const json*> hits;
        for (auto& v : rw) {
            if (!v.is_object()) continue;
            std::string vic = str::lower(v.value("victim", "") + " " + v.value("domain", ""));
            if (kind == "domain" ? vic.find(lt) != std::string::npos || vic.find(word) != std::string::npos : true) hits.push_back(&v);
        }
        res->section("Ransomware leak sites (ransomware.live)");
        if (hits.empty()) res->note("No ransomware victim posts match.", OK);
        int n = 0;
        for (auto* v : hits) {
            if (n++ >= 12) break;
            std::string when = v->value("attackdate", v->value("discovered", "")).substr(0, 10);
            std::string vd = str::lower(str::host_of(v->value("domain", "")));
            if (vd.empty()) vd = str::lower(v->value("domain", ""));
            if (str::starts(vd, "www.")) vd = vd.substr(4);
            std::string vv = str::lower(v->value("victim", ""));
            bool placeholder = str::starts(lt, "example.");
            bool exact = kind == "domain" && !placeholder &&
                         (vd == lt || str::ends(vd, "." + lt) || vv == lt || str::starts(vv, lt + " ") || str::ends(vv, "." + lt));
            res->kv(exact || kind != "domain" ? "Victim post" : "Name match?", v->value("victim", "?") + " · group " + v->value("group", "?") + " · " + when +
                                       (v->value("country", "").empty() ? "" : " · " + v->value("country", "")),
                    exact || kind != "domain" ? BAD : WARN, "", exact || kind != "domain");
        }
    }
    if (otx.is_object() && otx.contains("pulse_info") && otx["pulse_info"].is_object()) {
        res->section("Threat intel (AlienVault OTX)");
        int cnt = otx["pulse_info"].value("count", 0);
        res->kv("OTX pulses", std::to_string(cnt), cnt ? WARN : OK, "https://otx.alienvault.com/indicator/" + std::string(kind == "ip" ? "ip/" : "domain/") + target, cnt > 0);
        if (otx["pulse_info"].contains("pulses") && otx["pulse_info"]["pulses"].is_array()) {
            int n = 0;
            for (auto& p : otx["pulse_info"]["pulses"]) if (n++ < 8) res->kv("Pulse", p.value("name", ""), DIM);
        }
    }
    if (kind == "ip") {
        res->section("Tor");
        if (tor_known) res->kv("Tor exit node", tor ? "YES — traffic from this IP is Tor" : "no", tor ? WARN : OK, "", tor);
        else res->note("Tor exit list unavailable.", DIM);
    }
    std::string va = find_voidaccess();
    if (!va.empty() && opt.interactive && !QUIET &&
        confirm(wht("VoidAccess found.") + dim(" Run a dark-web investigation for this target (clearnet sources, no Tor)?"))) {
        std::string out;
        {
            Spinner sp("voidaccess investigate (Ctrl+C stops)");
            fsx::run(quote(va) + " investigate " + quote(target) + " --no-llm --no-tor --depth shallow", out, 900);
        }
        res->section("VoidAccess");
        auto lines = str::split(out, '\n');
        int shown = 0;
        for (size_t i = lines.size() > 40 ? lines.size() - 40 : 0; i < lines.size(); i++) {
            std::string l = str::trim(strip_ansi(lines[i]));
            if (l.empty()) continue;
            bool hit = str::icontains(l, "found") || str::icontains(l, ".onion") || str::icontains(l, "leak");
            res->kv("voidaccess", l, hit ? OK : DIM, "", hit && shown++ < 20);
        }
        res->note("Full report: voidaccess export <investigation-id> --format json", FAINT);
    } else if (va.empty() && opt.interactive)
        res->note("Add VoidAccess for Tor/onion crawling:  pip install voidaccess", FAINT);
    std::vector<std::pair<std::string, std::string>> pv = {{"IntelligenceX", "https://intelx.io/?s=" + q(target)},
                                                           {"Ahmia (onion search)", "https://ahmia.fi/search/?q=" + q(target)},
                                                           {"DeHashed", "https://dehashed.com/search?query=" + q(target)},
                                                           {"LeakCheck", "https://leakcheck.io/"},
                                                           {"ransomware.live", "https://www.ransomware.live/search/" + q(word)},
                                                           {"Hudson Rock free tools", "https://www.hudsonrock.com/free-tools"}};
    if (kind == "email") pv.insert(pv.begin(), {"Have I Been Pwned", "https://haveibeenpwned.com/account/" + q(target)});
    res->pivots(pv);
    return res;
}

// ── Geolocation (Netryx + EXIF + reverse geocoding) ─────────────────────────
ResultPtr geolocate(const std::string& in, const Opt& opt) {
    std::string target = str::trim(in);
    if (target.size() > 1 && target.front() == '"' && target.back() == '"') target = target.substr(1, target.size() - 2);
    auto res = std::make_shared<Result>("geolocate", target);
    banner("Geolocate", target, "Netryx Astra V2 · EXIF GPS · reverse geocoding · AI geolocation pivots");
    std::string data;
    std::string lt = str::lower(target);
    bool is_url = str::starts(lt, "http://") || str::starts(lt, "https://");
    // also accept raw coordinates "lat, lon"
    double lat = 0, lon = 0;
    bool have = false;
    if (sscanf(target.c_str(), "%lf , %lf", &lat, &lon) == 2 && std::fabs(lat) <= 90 && std::fabs(lon) <= 180 && target.find('.') != std::string::npos) {
        have = true;
    } else if (is_url) {
        Spinner sp("downloading image");
        auto r = http::get(target, 20, 25'000'000);
        if (r.ok()) data = r.body;
    } else if (fsx::is_file(target))
        data = fsx::read(target, 60'000'000);
    else {
        res->note("Give an image path, an image URL, or coordinates like  48.8584, 2.2945", BAD);
        return res;
    }
    std::string taken;
    if (!data.empty()) {
        res->section("Photo metadata");
        auto ex = exif(data);
        for (auto& kv : ex) {
            if (kv.first == "GPS") {
                if (sscanf(kv.second.c_str(), "%lf , %lf", &lat, &lon) == 2) have = true;
                res->kv("GPS", kv.second, OK, "https://www.google.com/maps?q=" + str::replace_all(kv.second, " ", ""), true);
            } else if (kv.first == "Make" || kv.first == "Model" || kv.first == "Taken" || kv.first == "Altitude" || kv.first == "Lens" ||
                       kv.first == "Software" || kv.first == "UTC offset") {
                res->kv(kv.first, kv.second, kv.first == "Taken" ? ACCENT : TEXT);
                if (kv.first == "Taken") taken = kv.second;
            }
        }
        if (ex.empty()) res->note("No EXIF — metadata stripped. Use the visual geolocation options below.", WARN);
        else if (!have) res->note("EXIF present but no GPS tags.", WARN);
    }
    if (have) {
        char ll[64];
        snprintf(ll, sizeof ll, "%.6f,%.6f", lat, lon);
        json bdc, ph;
        {
            Spinner sp("reverse geocoding");
            auto f1 = std::async(std::launch::async, [&] {
                return http::get_json("https://api.bigdatacloud.net/data/reverse-geocode-client?latitude=" + std::to_string(lat) + "&longitude=" + std::to_string(lon) + "&localityLanguage=en", 12);
            });
            auto f2 = std::async(std::launch::async, [&] { return http::get_json("https://photon.komoot.io/reverse?lat=" + std::to_string(lat) + "&lon=" + std::to_string(lon), 12); });
            bdc = f1.get();
            ph = f2.get();
        }
        res->section("Location");
        res->kv("Coordinates", ll, OK, std::string("https://www.google.com/maps?q=") + ll, true);
        if (ph.is_object() && ph.contains("features") && ph["features"].is_array() && !ph["features"].empty()) {
            auto& p = ph["features"][0]["properties"];
            std::string addr = str::trim(p.value("name", "") + " " + p.value("housenumber", "") + " " + p.value("street", ""));
            res->kv("Nearest place", addr, OK, "", !addr.empty());
            res->kv("District", p.value("district", p.value("locality", "")));
            res->kv("Postcode", p.value("postcode", ""));
        }
        if (bdc.is_object()) {
            res->kv("City", bdc.value("city", bdc.value("locality", "")), OK, "", true);
            res->kv("Region", bdc.value("principalSubdivision", ""));
            res->kv("Country", bdc.value("countryName", ""), ACCENT, "", true);
            res->kv("Plus code", bdc.value("plusCode", ""));
        }
        std::string date = taken.size() >= 10 ? str::replace_all(taken.substr(0, 10), ":", ".") : "";
        res->pivots({{"Google Maps", std::string("https://www.google.com/maps?q=") + ll},
                     {"Google Street View", std::string("https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=") + ll},
                     {"OpenStreetMap", "https://www.openstreetmap.org/?mlat=" + std::to_string(lat) + "&mlon=" + std::to_string(lon) + "#map=18/" + std::to_string(lat) + "/" + std::to_string(lon)},
                     {"Google Earth", std::string("https://earth.google.com/web/search/") + ll},
                     {"Mapillary (street photos)", "https://www.mapillary.com/app/?lat=" + std::to_string(lat) + "&lng=" + std::to_string(lon) + "&z=17"},
                     {"SunCalc (shadows)", std::string("https://www.suncalc.org/#/") + ll + ",17/" + (date.empty() ? "null" : date) + "/null/1/3"},
                     {"Sentinel Hub (satellite)", "https://apps.sentinel-hub.com/eo-browser/?lat=" + std::to_string(lat) + "&lng=" + std::to_string(lon) + "&zoom=15"}});
    }
    res->section("Netryx Astra V2 (AI geolocation)");
    std::string nx = find_netryx();
    if (!nx.empty()) {
        res->kv("Installed", nx, OK);
        if (opt.interactive && !QUIET && confirm(wht("Launch Netryx") + dim(" in its own window (it uses your GPU and its own UI)?"))) {
            std::wstring w;
            std::string dir = nx.substr(0, nx.find_last_of("\\/"));
            int n = MultiByteToWideChar(CP_UTF8, 0, nx.c_str(), -1, nullptr, 0);
            std::wstring wf(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, nx.c_str(), -1, &wf[0], n);
            n = MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, nullptr, 0);
            std::wstring wd(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, &wd[0], n);
            if (str::ends(str::lower(nx), ".py")) {
                std::string py = python_cmd("netryx\\venv");
                std::string args = quote(nx);
                std::string full = "/k " + py + " " + args;
                int m = MultiByteToWideChar(CP_UTF8, 0, full.c_str(), -1, nullptr, 0);
                std::wstring wa(m, 0);
                MultiByteToWideChar(CP_UTF8, 0, full.c_str(), -1, &wa[0], m);
                ShellExecuteW(nullptr, L"open", L"cmd.exe", wa.c_str(), wd.c_str(), SW_SHOWNORMAL);
            } else
                ShellExecuteW(nullptr, L"open", wf.c_str(), nullptr, wd.c_str(), SW_SHOWNORMAL);
            res->note("Netryx started in a new window — load the image there" + std::string(data.empty() ? "." : ": " + target), OK);
        }
    } else {
        res->note("Netryx locates photos from what they show (street-level matching, needs a GPU).", DIM);
        res->kv("Install", "git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool");
        res->kv("Then", "run setup.bat, and set its folder in Settings (C) → T tools");
    }
    std::vector<std::pair<std::string, std::string>> ai = {{"GeoSpy (AI)", "https://geospy.ai/"}, {"Picarta (AI)", "https://picarta.ai/"},
                                                           {"Netryx on GitHub", "https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool"}};
    if (is_url) {
        std::string e = q(target);
        ai.push_back({"Google Lens", "https://lens.google.com/uploadbyurl?url=" + e});
        ai.push_back({"Yandex Images", "https://yandex.com/images/search?rpt=imageview&url=" + e});
        ai.push_back({"Bing Visual", "https://www.bing.com/images/search?view=detailv2&iss=sbi&q=imgurl:" + e});
    } else {
        ai.push_back({"Google Lens (upload)", "https://lens.google.com/"});
        ai.push_back({"Yandex (upload)", "https://yandex.com/images/"});
    }
    res->section("Visual geolocation");
    for (auto& p : ai) res->link(p.first, p.second);
    return res;
}

}  // namespace mod
