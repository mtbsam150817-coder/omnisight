// ReconX — recon arsenal: theHarvester, SpiderFoot, Nmap, Wireshark, Shodan, dark web, Netryx geolocation.
// Each module drives the real tool when it is installed and falls back to a built-in engine when it is not.
#include "platform.hpp"
#ifdef _WIN32
#include <shellapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <cstring>
#include <thread>

#include "modules.hpp"
#include "recon.hpp"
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

[[maybe_unused]] static std::string envv(const char* name) {
#ifdef _WIN32
    char* v = nullptr;
    size_t n = 0;
    std::string s;
    if (_dupenv_s(&v, &n, name) == 0 && v) { s = v; free(v); }
    return s;
#else
    return plat::env(name);
#endif
}

// Install hints for the system tools, in this system's terms.
#ifdef _WIN32
static const char* HINT_NMAP = "winget install -e --id Insecure.Nmap";
static const char* HINT_WIRESHARK = "winget install -e --id WiresharkFoundation.Wireshark";
static const char* SETUP_SCRIPT = "setup.bat";
#else
static const char* HINT_NMAP = "Gentoo: emerge --ask net-analyzer/nmap   (others: your package manager)";
static const char* HINT_WIRESHARK = "Gentoo: emerge --ask net-analyzer/wireshark  (USE=\"sharkd\" for the console viewer; join the pcap group to capture)";
static const char* SETUP_SCRIPT = "setup.sh";
#endif

// tools installed by install.bat live next to reconx.exe in tools/
static std::string local_tool(const std::string& rel) {
#ifdef _WIN32
    std::string p = fsx::join(fsx::app_dir(), "tools\\" + rel);
#else
    // the module code names Windows venv paths (venv-x\Scripts\x.exe): here that is venv-x/bin/x
    std::string r = str::replace_all(str::replace_all(rel, "\\Scripts\\", "/bin/"), "\\", "/");
    if (str::ends(str::lower(r), ".exe")) r = r.substr(0, r.size() - 4);
    std::string p = fsx::join(fsx::app_dir(), "tools/" + r);
#endif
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
#ifdef _WIN32
    for (const char* f : {"run.bat", "netryx_hub.py"}) {
#else
    for (const char* f : {"run.sh", "netryx_hub.py"}) {
#endif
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
#ifdef _WIN32
    std::string py = fsx::find_on_path("py");
    if (!py.empty()) return quote(py) + " -3";
    std::string p = fsx::find_on_path("python");
    return p.empty() ? "python" : quote(p);
#else
    std::string p = fsx::find_on_path("python3");
    if (p.empty()) p = fsx::find_on_path("python");
    return p.empty() ? "python3" : quote(p);
#endif
}

static std::string find_holehe();
static std::string find_eyes();
static std::string find_phunter();
static std::string find_holmes();
static std::string find_osintgram();
static std::string find_amass();
static std::string find_reconng();
static std::string find_godseye();

std::vector<ToolInfo> tool_status() {
    return {
        {"Nmap", find_nmap(), HINT_NMAP, "https://github.com/nmap/nmap"},
        {"Wireshark (tshark)", find_tshark(), HINT_WIRESHARK, "https://github.com/wireshark/wireshark"},
        {"theHarvester", find_harvester(), "pip install git+https://github.com/laramies/theHarvester.git", "https://github.com/laramies/theHarvester"},
        {"SpiderFoot", find_spiderfoot(), "git clone https://github.com/smicallef/spiderfoot  &&  pip install -r spiderfoot\\requirements.txt", "https://github.com/smicallef/spiderfoot"},
        {"VoidAccess", find_voidaccess(), "pip install voidaccess", "https://github.com/katrielmoses/voidaccess"},
        {"Netryx Astra V2", find_netryx(), std::string("git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool  then run ") + SETUP_SCRIPT, "https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool"},
        {"holehe", find_holehe(), "pip install holehe", "https://github.com/megadose/holehe"},
        {"Eyes", find_eyes(), "git clone https://github.com/N0rz3/Eyes  &&  pip install -r Eyes\\requirements.txt", "https://github.com/N0rz3/Eyes"},
        {"Phunter", find_phunter(), "git clone https://github.com/N0rz3/Phunter  &&  pip install -r Phunter\\requirements.txt", "https://github.com/N0rz3/Phunter"},
        {"Mr.Holmes", find_holmes(), "git clone https://github.com/Lucksi/Mr.Holmes  &&  pip install -r Mr.Holmes\\requirements.txt", "https://github.com/Lucksi/Mr.Holmes"},
        {"Osintgram", find_osintgram(), "git clone https://github.com/Datalux/Osintgram  &&  pip install -r Osintgram\\requirements.txt", "https://github.com/Datalux/Osintgram"},
        {"OWASP Amass", find_amass(), "release zip from github.com/owasp-amass/amass → tools\\amass", "https://github.com/owasp-amass/amass"},
        {"recon-ng", find_reconng(), "git clone https://github.com/lanmaster53/recon-ng  &&  pip install -r recon-ng\\REQUIREMENTS", "https://github.com/lanmaster53/recon-ng"},
        {"God's Eye View (3D)", find_godseye(), "git clone https://github.com/bilawalsidhu/gods-eye-view  &&  npm ci   (needs Node.js 24/26)", "https://github.com/bilawalsidhu/gods-eye-view"},
        {"HIBP API key", CONF.hibp_key.empty() ? "" : "set", "Settings → H (key from haveibeenpwned.com/API/Key)", "https://haveibeenpwned.com/API/Key"},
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
        res->note("SpiderFoot is a Python app. Install it once, then tell ReconX where sf.py is:", WARN);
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
#ifdef _WIN32
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
#endif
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
            if (select((int)s + 1, nullptr, &wf, &ef, &tv) > 0 && FD_ISSET(s, &wf)) {
#ifdef _WIN32
                int so = 0, sl = sizeof so;
#else
                int so = 0;
                socklen_t sl = sizeof so;
#endif
                getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so, &sl);
                open = so == 0;
            }
            if (open) {
                nb = 0;
                ioctlsocket(s, FIONBIO, &nb);
                set_recv_timeout(s, 1500);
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
        missing_tool(*res, "Nmap", HINT_NMAP);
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

std::string tshark_path() { return find_tshark(); }
std::string capture_path() { return fsx::join(temp_dir(), "capture_" + str::now_stamp() + ".pcapng"); }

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
            res->kv("Install", HINT_WIRESHARK);
            res->note("Or capture with any tool and give ReconX the .pcap/.pcapng file — the built-in analyser reads it.");
            return res;
        }
        std::string out;
        fsx::run(quote(ts) + " -D", out, 30);
        res->section("Interfaces");
        std::map<std::string, std::string> labels;   // number → friendly name
        for (auto& l : str::split(out, '\n')) {
            std::string t = str::trim(l);
            if (t.empty()) continue;
            size_t dot = t.find(". "), par = t.rfind('(');
            std::string num = dot != std::string::npos ? t.substr(0, dot) : "";
            std::string name = par != std::string::npos && t.back() == ')' ? t.substr(par + 1, t.size() - par - 2) : t;
            if (str::is_digits(num)) labels[num] = name;
            bool remote = str::contains(name, "remote capture");
            res->note(acc(pad(num, 3), true) + " " + (remote ? dim(name) : wht(name)), TEXT);
        }
        std::string iface = ask(dim("Interface number (Wi-Fi or Ethernet is usually the one you want):"));
        if (!str::is_digits(iface)) return res;
        if (opt.interactive && console_input()) {   // Wireshark's three panes, live, in this console
            target = fsx::join(temp_dir(), "capture_" + str::now_stamp() + ".pcapng");
            if (wire_view(ts, target, iface, labels.count(iface) ? labels[iface] : "interface " + iface)) {
                if (!fsx::is_file(target)) {
                    res->note("Nothing was captured (Npcap missing or not allowed — try running as administrator).", BAD);
                    return res;
                }
                res->target = target;
                res->kv("Saved capture", target, OK);
                goto analyse;
            }
        }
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
    if (!ts.empty() && opt.interactive && console_input() && !QUIET) wire_view(ts, target, "", "");   // browse it like Wireshark first
analyse:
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
        res->note(std::string("Tip: install Wireshark (") + HINT_WIRESHARK + ") for full tshark dissection + live capture.", FAINT);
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
    rq.headers = {{"Accept", accept}, {"Authorization", "Bearer " + CONF.censys_token}, {"User-Agent", "ReconX"}};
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

// The tool is not installed: run ReconX's own checks for the same question instead of stopping at "set up",
// and keep the install hint at the end.
static ResultPtr builtin_instead(ResultPtr res, const std::string& name, const std::string& repo, const std::string& manual,
                                 const std::string& what, ResultPtr b, const std::string& why = "") {
    if (b) {
        res->findings.insert(res->findings.end(), b->findings.begin(), b->findings.end());
        for (size_t k = 0; k < b->notes.size(); k++) {
            res->notes.push_back(b->notes[k]);
            res->note_tones.push_back(k < b->note_tones.size() ? b->note_tones[k] : "");
        }
        res->links.insert(res->links.end(), b->links.begin(), b->links.end());
        res->places.insert(res->places.end(), b->places.begin(), b->places.end());
        res->hits += b->hits;
        if (res->avatar.empty()) { res->avatar = b->avatar; res->avatar_from = b->avatar_from; }
        if (res->data.is_null()) res->data = b->data;
    }
    res->section("Get more with " + name);
    if (!why.empty()) {
        res->note(why, DIM);
        res->kv("Where", manual);
    } else {
        res->note(name + " is not installed, so ReconX ran its own " + what + " instead. Install " + name +
                  " for its extra checks: home screen → I, then i (installs every tool).", DIM);
        res->kv("Install by hand", manual);
    }
    res->pivots({{name + " on GitHub", repo}});
    return res;
}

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
    if (!key && !ips.empty()) {   // answer from the free sources now; the token adds Censys's own scan data
        builtin_instead(res, "a Censys token", "https://accounts.censys.io/settings/personal-access-tokens", "Settings → Y (free personal access token)", "", ip(ips[0], Opt{"", false}),
                        "No Censys token is set, so this answer comes from ReconX's IP checks and Shodan InternetDB. A free Censys token adds Censys's own service and certificate data.");
    } else if (!key) {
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

// ── People & accounts: HIBP, holehe, Eyes, Phunter, GhostTrack, Mr.Holmes, Osintgram ──
// holehe, Eyes and Phunter run as the real tools and their output becomes findings here.
// Mr.Holmes runs right here in this console; Osintgram's server runs hidden in the background.
// GhostTrack and Have I Been Pwned are built in.

#ifdef _WIN32
static std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring o((size_t)std::max(0, n - 1), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &o[0], n);
    return o;
}
#endif

// the venv's python if install.bat made one, otherwise whatever Python is around
static std::string venv_python(const std::string& venv) {
    std::string v = local_tool(venv + "\\Scripts\\python.exe");
    return v.empty() ? python_cmd() : quote(v);
}

static std::string find_clone(const std::string& folder, const std::string& script) {
    std::string d = local_tool(folder);
    if (d.empty()) return "";
    std::string f = fsx::join(d, script);
    return fsx::is_file(f) ? f : "";
}
static std::string find_holehe() {
    std::string p = local_tool("venv-holehe\\Scripts\\holehe.exe");
    return p.empty() ? fsx::find_on_path("holehe") : p;
}
static std::string find_eyes() { return find_clone("eyes", "eyes.py"); }
static std::string find_phunter() { return find_clone("phunter", "phunter.py"); }
static std::string find_holmes() { return find_clone("mrholmes", "MrHolmes.py"); }
static std::string find_osintgram() { return find_clone("osintgram", "src\\web\\app.py"); }
bool holehe_installed() { return !find_holehe().empty(); }

// tool output → trimmed, colour-free lines
static std::vector<std::string> clean_lines(const std::string& raw) {
    std::vector<std::string> v;
    for (auto& l : str::split(strip_ansi(str::replace_all(raw, "\r", "\n")), '\n')) {
        std::string t = str::trim(l);
        if (!t.empty()) v.push_back(t);
    }
    return v;
}
static std::string drop_prefix(const std::string& s, const char* p) {
    return str::starts(s, p) ? str::trim(s.substr(strlen(p))) : s;
}
static void show_tail(Result& res, const std::string& out, size_t n = 8) {
    auto ls = clean_lines(out);
    for (size_t i = ls.size() > n ? ls.size() - n : 0; i < ls.size(); i++) res.note("  " + ls[i], FAINT);
}

static ResultPtr need_install(ResultPtr res, const std::string& name, const std::string& repo, const std::string& manual) {
    res->section("Setup");
    res->note(name + " is not installed yet.", WARN);
    res->note("Install it with the recon installer: home screen → I, then type i (installs every tool; safe to repeat).", TEXT);
    res->kv("Or by hand", manual);
    res->pivots({{name + " on GitHub", repo}});
    return res;
}

// Run an interactive program right here, in this console: it shares the screen and keyboard,
// asks its own questions, and ReconX carries on when it ends (Ctrl+C stops it).
#ifdef _WIN32
static int run_here(const std::string& title, const std::string& cmd, const std::string& cwd) {
    if (in_app()) {   // the app has no terminal to hand over: the tool opens in a window of its own
        std::string t;
        for (char ch : title) t += isalnum((unsigned char)ch) || ch == ' ' || ch == '-' || ch == '.' ? ch : ' ';
        std::wstring cl = wide("cmd.exe /d /s /k \"title " + t + " && " + cmd + "\"");
        std::wstring wd = wide(cwd);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, &cl[0], nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, wd.empty() ? nullptr : wd.c_str(), &si, &pi)) return -1;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 0;
    }
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    bool got = GetConsoleMode(hin, &mode);
    if (got) SetConsoleMode(hin, ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT | ENABLE_INSERT_MODE | ENABLE_QUICK_EDIT_MODE |
                                     ENABLE_EXTENDED_FLAGS | 0x0200 /*VT input*/);
    int w = width();
    out("");
    out("  " + acc("✿ " + title, true) + dim(" is running here — answer its questions below. Ctrl+C stops it; you come back to ReconX when it ends."));
    out("  " + faint(std::string((size_t)std::max(10, w - 4), '-')));
    std::wstring cl = wide("cmd.exe /d /s /c \"" + cmd + "\"");
    std::wstring wd = wide(cwd);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    DWORD code = (DWORD)-1;
    if (CreateProcessW(nullptr, &cl[0], nullptr, nullptr, FALSE, 0, nullptr, wd.empty() ? nullptr : wd.c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    if (got) SetConsoleMode(hin, mode);
    ui::CANCEL = false;
    flush_keys();
    out("\x1b[0m");
    out("  " + faint(std::string((size_t)std::max(10, w - 4), '-')));
    out("  " + acc("✿ ", true) + dim("Back in ReconX from ") + wht(title) + dim("."));
    return (int)code;
}

// Servers (web apps) run hidden in the background and stop when ReconX closes: every one is
// placed in a job object that ends its whole process tree with ours. Output goes to a log.
static HANDLE server_job() {
    static HANDLE j = [] {
        HANDLE h = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (h) SetInformationJobObject(h, JobObjectExtendedLimitInformation, &li, sizeof li);
        return h;
    }();
    return j;
}
static bool launch_window(const std::string& title, const std::string& cmd, const std::string& cwd) {
    std::string logdir = fsx::join(fsx::app_dir(), "data\\logs");
    fsx::mkdirs(logdir);
    std::string name = title;
    for (auto& ch : name) if (!isalnum((unsigned char)ch)) ch = '_';
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE log = CreateFileW(wide(fsx::join(logdir, name + ".log")).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = si.hStdError = log;
    PROCESS_INFORMATION pi{};
    std::wstring cl = wide("cmd.exe /d /s /c \"" + cmd + "\"");
    std::wstring wd = wide(cwd);
    bool ok = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, wd.empty() ? nullptr : wd.c_str(),
                             &si, &pi);
    if (ok) {
        if (server_job()) AssignProcessToJobObject(server_job(), pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return ok;
}
#else
static int run_here(const std::string& title, const std::string& cmd, const std::string& cwd) {
    if (in_app()) return plat::open_terminal(title, cmd, cwd) ? 0 : -1;   // the app has no terminal to hand over
    int w = width();
    out("");
    out("  " + acc("✿ " + title, true) + dim(" is running here — answer its questions below. Ctrl+C stops it; you come back to ReconX when it ends."));
    out("  " + faint(std::string((size_t)std::max(10, w - 4), '-')));
    int code = plat::run_foreground(cmd, cwd);
    ui::CANCEL = false;
    flush_keys();
    out("\x1b[0m");
    out("  " + faint(std::string((size_t)std::max(10, w - 4), '-')));
    if (code == -1) out("  " + c("Could not start " + title + ".", WARN));
    out("  " + acc("✿ ", true) + dim("Back in ReconX from ") + wht(title) + dim("."));
    return code;
}

// Servers (web apps) run hidden in the background, in their own process group, and are stopped
// when ReconX exits. Output goes to data/logs/<name>.log.
static bool launch_window(const std::string& title, const std::string& cmd, const std::string& cwd) {
    std::string logdir = fsx::join(fsx::app_dir(), "data/logs");
    fsx::mkdirs(logdir);
    std::string name = title;
    for (auto& ch : name) if (!isalnum((unsigned char)ch)) ch = '_';
    return plat::spawn_background(cmd, cwd, fsx::join(logdir, name + ".log"), true) > 0;
}
#endif
static std::string dir_of(const std::string& f) { return f.substr(0, f.find_last_of("\\/")); }

// Google Earth / Maps / Street View for a point
static void map_links(Result& res, const std::string& lat, const std::string& lon, const std::string& what) {
    std::string ll = lat + "," + lon;
    res.link("Google Earth", "https://earth.google.com/web/search/" + ll, what + " in Google Earth");
    res.link("Google Maps", "https://www.google.com/maps/search/?api=1&query=" + ll, what + " on the map");
}

// ── Have I Been Pwned ────────────────────────────────────────────────────────
static http::Resp hibp_get(const std::string& path, bool keyed) {
    http::Req rq;
    rq.url = "https://haveibeenpwned.com/api/v3/" + path;
    rq.headers = {{"User-Agent", "ReconX-OSINT-console"}};
    if (keyed) rq.headers.push_back({"hibp-api-key", CONF.hibp_key});
    rq.timeout = 25;
    rq.limit = 12'000'000;
    http::Resp r = http::request(rq);
    if (r.status == 429) {   // rate limit: wait as told (briefly) and try once more
        int wait = 6;
        std::string ra = r.header("retry-after");
        if (str::is_digits(ra)) wait = std::min(12, std::max(1, std::stoi(ra)));
        std::this_thread::sleep_for(std::chrono::seconds(wait));
        r = http::request(rq);
    }
    return r;
}

static void hibp_breach(Result& res, const json& b) {
    auto s = [&](const char* k) { return b.contains(k) && b[k].is_string() ? b[k].get<std::string>() : std::string(); };
    auto t = [&](const char* k) { return b.contains(k) && b[k].is_boolean() && b[k].get<bool>(); };
    long long n = b.contains("PwnCount") && b["PwnCount"].is_number() ? b["PwnCount"].get<long long>() : 0;
    std::string title = s("Title").empty() ? s("Name") : s("Title");
    res.kv(title, s("BreachDate") + "  ·  " + str::fmt_int(n) + " accounts" + (s("Domain").empty() ? "" : "  ·  " + s("Domain")), WARN,
           "https://haveibeenpwned.com/Breach/" + s("Name"), true);
    std::vector<std::string> dc;
    if (b.contains("DataClasses") && b["DataClasses"].is_array())
        for (auto& d : b["DataClasses"]) if (d.is_string()) dc.push_back(d.get<std::string>());
    bool pw = false;
    for (auto& d : dc) if (str::icontains(d, "password")) pw = true;
    res.kv("  Exposed", str::join(dc, ", "), pw ? BAD : TEXT);
    std::vector<std::string> fl;
    if (!t("IsVerified")) fl.push_back("unverified");
    if (t("IsFabricated")) fl.push_back("likely fabricated");
    if (t("IsSensitive")) fl.push_back("sensitive");
    if (t("IsSpamList")) fl.push_back("spam list");
    if (t("IsMalware")) fl.push_back("malware");
    if (t("IsRetired")) fl.push_back("retired");
    res.kv("  Flags", str::join(fl, ", "), DIM);
    std::string d = str::squash(str::html_unesc(str::strip_tags(s("Description"))));
    if (d.size() > 320) d = d.substr(0, 317) + "…";
    if (!d.empty()) res.note("  " + d, DIM);
}

static std::vector<json> hibp_sorted(const json& arr) {
    std::vector<json> v;
    if (arr.is_array()) for (auto& b : arr) if (b.is_object()) v.push_back(b);
    std::sort(v.begin(), v.end(), [](const json& a, const json& b) { return a.value("BreachDate", "") > b.value("BreachDate", ""); });
    return v;
}

static void hibp_password(Result& res) {
    res.section("Password check (Pwned Passwords)");
    std::string pw = ask_secret(dim("Password to check — typing is hidden; only the first 5 characters of its SHA-1 hash leave this PC:"));
    if (pw.empty()) {
        res.note("No password given.", DIM);
        return;
    }
    std::string h = str::upper(hashing::sha1(pw));
    std::fill(pw.begin(), pw.end(), '\0');
    http::Resp r;
    {
        Spinner sp("asking Pwned Passwords about hash prefix " + h.substr(0, 5));
        r = http::get("https://api.pwnedpasswords.com/range/" + h.substr(0, 5), 20, 4'000'000, {{"Add-Padding", "true"}, {"User-Agent", "ReconX-OSINT-console"}});
    }
    if (!r.ok()) {
        res.note("Pwned Passwords did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").", BAD);
        return;
    }
    long long seen = 0;
    for (auto& line : str::split(r.body, '\n')) {
        size_t c2 = line.find(':');
        if (c2 == std::string::npos) continue;
        if (str::upper(str::trim(line.substr(0, c2))) == h.substr(5)) seen = atoll(line.c_str() + c2 + 1);
    }
    if (seen > 0) {
        res.kv("Result", "seen " + str::fmt_int(seen) + " times in data breaches", BAD, "", true);
        res.note("Do not use this password anywhere. Change it wherever it is used, and turn on two-factor sign-in.", BAD);
    } else {
        res.kv("Result", "not found in any known breach", OK);
        res.note("Not in the breach corpus — that alone does not make it a strong password.", DIM);
    }
    res.note("k-anonymity: only the prefix " + h.substr(0, 5) + " was sent; the match was made on this PC.", FAINT);
}

ResultPtr hibp(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    if (t.empty() && opt.interactive && !QUIET)
        t = str::trim(ask(dim("Email address, domain, or p to check a password:")));
    std::string lt = str::lower(t);
    bool pwmode = lt == "p" || lt == "pw" || lt == "pass" || lt == "password";
    auto res = std::make_shared<Result>("hibp", pwmode ? "password check" : lt);
    bool key = !CONF.hibp_key.empty();
    banner("Have I Been Pwned", pwmode ? "password check" : lt,
           pwmode ? "Pwned Passwords · k-anonymity range API · free"
                  : key ? "breaches and pastes for an email · breaches of a domain"
                        : "domain breaches and password checks are free · email searches need an API key (Settings → H)");
    if (pwmode) {
        if (!opt.interactive) { res->note("The password check needs you at the keyboard.", WARN); return res; }
        hibp_password(*res);
        res->pivots({{"Pwned Passwords", "https://haveibeenpwned.com/Passwords"}});
        return res;
    }
    if (is_email(lt)) {
        if (!key) {   // no paid key: answer from the free breach sources, then say what the key would add
            builtin_instead(res, "an HIBP API key", "https://haveibeenpwned.com/API/Key", "Settings → H (paste the key)", "", breaches(lt, Opt{"", false}),
                            "No Have I Been Pwned key is set, so this answer comes from the free breach sources (breach names and kinds of data only). "
                            "A paid HIBP key adds HIBP's own per-address answer and paste listings.");
        } else {
            http::Resp br, pa;
            {
                Spinner sp("asking Have I Been Pwned about " + lt);
                br = hibp_get("breachedaccount/" + q(lt) + "?truncateResponse=false&includeUnverified=true", true);
                pa = hibp_get("pasteaccount/" + q(lt), true);
            }
            res->section("Breaches");
            if (br.status == 401) res->note("Have I Been Pwned rejected the API key (401). Check it in Settings → H.", BAD);
            else if (br.status == 403) res->note("Have I Been Pwned refused the request (403).", BAD);
            else if (br.status == 429) res->note("Rate-limited by Have I Been Pwned — wait a minute and try again.", WARN);
            else if (br.status == 404) res->kv("Result", "not found in any breach", OK);
            else if (!br.ok()) res->note("Have I Been Pwned did not answer (" + (br.status ? "HTTP " + std::to_string(br.status) : br.error) + ").", BAD);
            else {
                auto v = hibp_sorted(br.js());
                std::set<std::string> all;
                for (auto& b : v) {
                    hibp_breach(*res, b);
                    if (b.contains("DataClasses") && b["DataClasses"].is_array())
                        for (auto& d : b["DataClasses"]) if (d.is_string()) all.insert(d.get<std::string>());
                }
                res->section("Summary");
                res->kv("Breaches", std::to_string(v.size()), v.empty() ? OK : BAD, "", !v.empty());
                if (!v.empty()) res->kv("Span", v.back().value("BreachDate", "") + " → " + v.front().value("BreachDate", ""));
                res->kv("Data exposed", str::join(std::vector<std::string>(all.begin(), all.end()), ", "));
                if (all.count("Passwords")) res->note("Passwords were in at least one breach: change any password reused from those sites.", BAD);
            }
            if (br.status != 401) {
                res->section("Pastes");
                if (pa.status == 404) res->kv("Pastes", "none found", OK);
                else if (pa.ok() && pa.js().is_array()) {
                    int n = 0;
                    for (auto& p : pa.js()) {
                        if (!p.is_object() || ++n > 30) continue;
                        std::string src = p.value("Source", ""), id = p.value("Id", ""), date = p.is_object() && p.contains("Date") && p["Date"].is_string() ? p["Date"].get<std::string>().substr(0, 10) : "";
                        std::string link = src == "Pastebin" ? "https://pastebin.com/" + id : (str::starts(id, "http") ? id : "");
                        std::string ttl = p.contains("Title") && p["Title"].is_string() ? p["Title"].get<std::string>() : "";
                        res->kv(src.empty() ? "Paste" : src, (date.empty() ? "" : date + "  ") + (ttl.empty() ? id : ttl), WARN, link, true);
                    }
                    if (n == 0) res->kv("Pastes", "none found", OK);
                } else if (pa.status) res->note("Paste search: HTTP " + std::to_string(pa.status), DIM);
            }
        }
        std::string dom = lt.substr(lt.find('@') + 1);
        res->pivots({{"Have I Been Pwned", "https://haveibeenpwned.com/"}, {"Breaches at " + dom, "https://haveibeenpwned.com/DomainSearch"}});
        return res;
    }
    std::string dom = str::replace_all(str::replace_all(lt, "https://", ""), "http://", "");
    dom = dom.substr(0, dom.find('/'));
    if (str::starts(dom, "www.")) dom = dom.substr(4);
    if (dom == "latest" || is_domain(dom)) {
        http::Resp r;
        {
            Spinner sp(dom == "latest" ? std::string("fetching the most recently added breach") : "listing breaches of " + dom);
            r = hibp_get(dom == "latest" ? "latestbreach" : "breaches?domain=" + q(dom), false);
        }
        res->section(dom == "latest" ? "Latest breach added" : "Breaches of " + dom);
        if (!r.ok()) res->note("Have I Been Pwned did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ").", BAD);
        else {
            json j = r.js();
            auto v = hibp_sorted(j.is_object() ? json::array({j}) : j);
            for (auto& b : v) hibp_breach(*res, b);
            if (v.empty()) res->kv("Result", "no breach of a site at " + dom + " is listed", OK);
            if (dom != "latest") res->note("This lists breaches of the site itself — not of email addresses that end in " + dom + ".", FAINT);
        }
        res->pivots({{"Have I Been Pwned", "https://haveibeenpwned.com/"}, {"All breached sites", "https://haveibeenpwned.com/PwnedWebsites"}});
        return res;
    }
    res->note("Give an email address, a domain (breaches of that site), latest, or p to check a password.", BAD);
    return res;
}

// ── holehe ───────────────────────────────────────────────────────────────────
ResultPtr holehe(const std::string& in, const Opt&) {
    std::string mail = str::lower(str::trim(in));
    auto res = std::make_shared<Result>("holehe", mail);
    banner("holehe", mail, "which of 120+ sites have an account on this email · github.com/megadose/holehe");
    if (!is_email(mail)) {
        res->note("Give an email address, e.g. someone@example.com", BAD);
        return res;
    }
    std::string hh = find_holehe();
    if (hh.empty()) return builtin_instead(res, "holehe", "https://github.com/megadose/holehe", "pip install holehe", "email account checks", email(mail, Opt{"", false}));
    std::string out;
    int code;
    {
        Spinner sp("holehe is checking 120+ sites for " + mail + " (about a minute)");
        code = fsx::run(quote(hh) + " " + quote(mail) + " --no-color --no-clear", out, 600, temp_dir());
    }
    if (code == -1) {
        res->note("Could not start holehe (" + hh + ").", BAD);
        return res;
    }
    std::vector<std::string> used, rate, errs;
    int notused = 0;
    res->section("Accounts on this email");
    for (auto& l : clean_lines(out)) {
        if (l.size() < 5 || l[0] != '[' || l[2] != ']' || str::contains(l, "Email used,")) continue;
        char k = l[1];
        std::string rest = str::trim(l.substr(3));
        std::string dom = rest.substr(0, rest.find(' '));
        if (k == '+') {
            std::string extra = str::trim(rest.substr(dom.size()));
            if (str::starts(extra, "/ ")) extra = extra.substr(2);
            res->kv(dom, extra.empty() ? "account exists" : "account exists · " + extra, OK, "https://" + dom, true);
            used.push_back(dom);
        } else if (k == '-') notused++;
        else if (k == 'x') rate.push_back(dom);
        else if (k == '!') errs.push_back(dom);
    }
    if (used.empty()) res->note("No site reported an account for this address.", DIM);
    res->section("Summary");
    res->kv("Accounts found", std::to_string(used.size()), used.empty() ? DIM : OK);
    res->kv("Not registered", std::to_string(notused));
    res->kv("Rate-limited", str::join(rate, ", "), WARN);
    if (rate.size() > 10) res->note("Many sites rate-limited this connection — normal after a few runs. Try again later, or through another connection (Settings → 4 proxy).", WARN);
    res->kv("Errors", str::join(errs, ", "), DIM);
    if (used.empty() && notused == 0 && rate.empty()) {
        res->note("holehe gave no results. The end of its output:", WARN);
        show_tail(*res, out);
    }
    res->note("holehe uses each site's sign-up and password-reset checks; the address owner is not notified.", FAINT);
    res->note("Masked recovery emails and phone numbers (ex****@…) come from the sites' own reset pages.", FAINT);
    res->pivots({{"holehe on GitHub", "https://github.com/megadose/holehe"}});
    return res;
}

// ── Eyes ─────────────────────────────────────────────────────────────────────
ResultPtr eyes(const std::string& in, const Opt&) {
    std::string mail = str::lower(str::trim(in));
    auto res = std::make_shared<Result>("eyes", mail);
    banner("Eyes", mail, "email → accounts and profile details · Bitmoji, Duolingo, GitHub, Gravatar, Imgur, Mail.ru, Pastebin, Proton, Instagram, X");
    if (!is_email(mail)) {
        res->note("Give an email address, e.g. someone@example.com", BAD);
        return res;
    }
    std::string ey = find_eyes();
    if (ey.empty()) return builtin_instead(res, "Eyes", "https://github.com/N0rz3/Eyes",
                                           "git clone https://github.com/N0rz3/Eyes  &&  pip install -r Eyes\\requirements.txt", "email account checks", email(mail, Opt{"", false}));
    std::string out;
    int code;
    {
        Spinner sp("Eyes is looking up " + mail);
        code = fsx::run(venv_python("venv-eyes") + " " + quote(ey) + " " + quote(mail), out, 300, dir_of(ey));
    }
    if (code == -1) {
        res->note("Could not start Python for Eyes.", BAD);
        return res;
    }
    static const char* OK_MARK = "\xe2\x9c\x94";               // ✔
    static const char* NO_MARK = "\xe2\x9d\x8c";               // ❌
    static const char* WIP_MARK = "\xf0\x9f\x9a\xa7";          // 🚧
    static const char* BR1 = "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80";   // ├──
    static const char* BR2 = "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80";   // └──
    res->section("Accounts found");
    std::string cur;
    int found = 0, miss = 0;
    std::vector<std::string> errs;
    auto site_of = [](std::string s, const char* mark) {
        s = drop_prefix(s, mark);
        s = drop_prefix(s, "\xef\xb8\x8f");   // emoji variation selector
        return str::trim(s);
    };
    for (auto& l : clean_lines(out)) {
        if (str::starts(l, OK_MARK)) {
            cur = site_of(l, OK_MARK);
            res->kv(cur, "account found", OK, "", true);
            found++;
        } else if (str::starts(l, NO_MARK)) {
            cur.clear();
            miss++;
        } else if (str::starts(l, WIP_MARK)) {
            cur.clear();
            errs.push_back(site_of(l, WIP_MARK));
        } else if (!cur.empty() && (str::starts(l, BR1) || str::starts(l, BR2))) {
            std::string kv = str::trim(l.substr(strlen(BR1)));
            size_t c2 = kv.find(" : ");
            if (c2 == std::string::npos) c2 = kv.find(':');
            std::string k = c2 == std::string::npos ? "Detail" : str::trim(kv.substr(0, c2));
            std::string v = c2 == std::string::npos ? kv : str::trim(kv.substr(c2 + (kv.compare(c2, 3, " : ") == 0 ? 3 : 1)));
            res->kv("  " + k, v, TEXT, str::starts(v, "http") ? v : "");
        }
    }
    if (found == 0) res->note("Eyes found no account for this address.", DIM);
    res->section("Summary");
    res->kv("Accounts found", std::to_string(found), found ? OK : DIM);
    res->kv("Not found", std::to_string(miss));
    res->kv("Could not check", str::join(errs, ", "), DIM);
    if (found == 0 && miss == 0) {
        res->note("Eyes gave no results. The end of its output:", WARN);
        show_tail(*res, out);
    }
    res->note("Eyes is archived by its author; sites change, so some checks may no longer work.", FAINT);
    res->pivots({{"Eyes on GitHub", "https://github.com/N0rz3/Eyes"}});
    return res;
}

// ── Phunter ──────────────────────────────────────────────────────────────────
static void phunter_parse(Result& res, const std::string& out) {
    std::string sec;
    for (auto& raw : clean_lines(out)) {
        std::string l = raw;
        if (str::contains(l, "Phone number:") && str::starts(l, "\xf0\x9f\x93\x9e")) {   // 📞
            res.section("Number");
            res.kv("Phone", str::trim(l.substr(l.find(':') + 1)), WHITE, "", true);
            continue;
        }
        if (str::starts(l, "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80") || str::starts(l, "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80")) {   // └── / ├──
            std::string v = str::trim(l.substr(9));
            size_t c2 = v.find(": ");
            if (c2 != std::string::npos && c2 < 40 && v[0] != '!' && v[0] != '>') {   // "Key: value" detail
                std::string key = v.substr(0, c2);
                res.kv(key, str::trim(v.substr(c2 + 2)), key == "Location" ? ACCENT : TEXT);
                continue;
            }
            bool bad = str::starts(v, "!");
            if (!v.empty() && (v[0] == '!' || v[0] == '>' || v[0] == '-')) v = str::trim(v.substr(1));
            res.kv(sec.empty() ? "Result" : sec, v, bad ? BAD : TEXT, "", bad);
            continue;
        }
        if (l.size() < 4 || l[0] != '[' || l[2] != ']') continue;
        char k = l[1];
        std::string rest = str::trim(l.substr(3));
        if (k == '>') {
            size_t c2 = rest.find(": ");
            if (c2 == std::string::npos) {
                sec = rest;
                res.section(rest);
                continue;
            }
            std::string key = rest.substr(0, c2), v = str::trim(rest.substr(c2 + 2));
            if (str::starts(v, "\xe2\x9c\x94")) v = "yes";
            else if (str::starts(v, "\xe2\x9d\x8c")) v = "no";
            res.kv(key, v, key == "Operator" || str::contains(key, "location") ? ACCENT : TEXT);
        } else if (k == '-' || k == '!')
            res.note(rest, k == '!' ? WARN : DIM);
    }
}

ResultPtr phunter(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    if (t.size() > 1 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    bool file = str::ends(str::lower(t), ".txt") && fsx::is_file(t);
    std::string num;
    if (!file) {
        for (char ch : t) if (isdigit((unsigned char)ch)) num += ch;
        if (str::starts(t, "00")) num = num.substr(2);
        num = "+" + num;
    }
    auto res = std::make_shared<Result>("phunter", file ? t : num);
    banner("Phunter", file ? t : num, "operator · location · reputation · spam reports · Amazon · Pages Blanches · github.com/N0rz3/Phunter");
    if (!file && (num.size() < 8 || (t.find('+') == std::string::npos && !str::starts(t, "00")))) {
        res->note("Give the number with its country code, e.g. +33 6 12 34 56 78 — or a .txt file with one number per line.", BAD);
        return res;
    }
    std::string ph = find_phunter();
    if (ph.empty()) return builtin_instead(res, "Phunter", "https://github.com/N0rz3/Phunter",
                                           "git clone https://github.com/N0rz3/Phunter  &&  pip install -r Phunter\\requirements.txt", "phone lookup", phone(num, Opt{"", false}));
    std::string py = venv_python("venv-phunter"), out;
    int code;
    {
        Spinner sp(file ? "Phunter is checking every number in the file" : "Phunter is looking up " + num);
        code = fsx::run(py + " " + quote(ph) + (file ? " -f " + quote(t) : " -t " + quote(num)), out, file ? 3600 : 300, dir_of(ph));
    }
    if (code == -1) {
        res->note("Could not start Python for Phunter.", BAD);
        return res;
    }
    size_t before = res->findings.size();
    phunter_parse(*res, out);
    if (res->findings.size() == before) {
        res->note("Phunter gave no results. The end of its output:", WARN);
        show_tail(*res, out);
    }
    if (!file && opt.interactive && !QUIET) {
        // these two drive a real browser and ask which one: Phunter asks right here
        std::string v = str::lower(ask(dim(std::string("a check if it is linked to Amazon") +
                                           (str::starts(num, "+33") ? " · p owner in Pages Blanches (France)" : "") + " · Enter skip:")));
        std::string flag = v == "a" ? " -a " : v == "p" && str::starts(num, "+33") ? " -p " : "";
        if (!flag.empty()) {
            if (run_here("Phunter", py + " " + quote(ph) + flag + quote(num), dir_of(ph)) == -1) res->note("Could not start Phunter.", BAD);
        }
    }
    res->pivots({{"Phunter on GitHub", "https://github.com/N0rz3/Phunter"},
                 {"Google", "https://www.google.com/search?q=%22" + q(num) + "%22"}});
    return res;
}

// ── GhostTrack (built in) ────────────────────────────────────────────────────
// IP tracker, "show my IP", phone tracker and username tracker, as in HunxByts/GhostTrack.
static void ghost_ip(Result& res, const std::string& addr) {
    json g;
    {
        Spinner sp("tracking " + addr);
        g = http::get_json("https://ipwho.is/" + addr, 15);
    }
    if (!g.is_object() || !g.value("success", false)) {
        res.note("ipwho.is had nothing for " + addr + (g.is_object() && g.contains("message") ? " (" + g.value("message", "") + ")" : "") + ".", BAD);
        return;
    }
    auto s = [](const json& o, const char* k) -> std::string {
        if (!o.is_object() || !o.contains(k)) return "";
        const json& v = o[k];
        if (v.is_string()) return v.get<std::string>();
        if (v.is_boolean()) return v.get<bool>() ? "yes" : "no";
        if (v.is_number_integer()) return std::to_string(v.get<long long>());
        if (v.is_number()) { char b[32]; snprintf(b, sizeof b, "%.6g", v.get<double>()); return b; }
        return "";
    };
    res.section("IP information");
    res.kv("IP target", addr, WHITE, "", true);
    res.kv("Type", s(g, "type"));
    res.kv("Country", s(g, "country") + (g.contains("flag") ? "  " + s(g["flag"], "emoji") : ""), ACCENT);
    res.kv("Country code", s(g, "country_code"));
    res.kv("City", s(g, "city"), ACCENT);
    res.kv("Region", s(g, "region"));
    res.kv("Region code", s(g, "region_code"));
    res.kv("Postal", s(g, "postal"));
    res.kv("Continent", s(g, "continent") + (s(g, "continent_code").empty() ? "" : " (" + s(g, "continent_code") + ")"));
    res.kv("In the EU", s(g, "is_eu"));
    res.kv("Calling code", s(g, "calling_code").empty() ? "" : "+" + s(g, "calling_code"));
    res.kv("Capital", s(g, "capital"));
    res.kv("Borders", s(g, "borders"));
    std::string lat = s(g, "latitude"), lon = s(g, "longitude");
    if (!lat.empty() && !lon.empty()) res.kv("Coordinates", lat + ", " + lon);
    if (g.contains("connection")) {
        res.section("Network");
        res.kv("ASN", s(g["connection"], "asn").empty() ? "" : "AS" + s(g["connection"], "asn"), ACCENT);
        res.kv("Organisation", s(g["connection"], "org"));
        res.kv("ISP", s(g["connection"], "isp"));
        res.kv("Domain", s(g["connection"], "domain"));
    }
    if (g.contains("timezone")) {
        res.section("Time zone");
        res.kv("Zone", s(g["timezone"], "id"));
        res.kv("Abbreviation", s(g["timezone"], "abbr"));
        res.kv("Daylight saving", s(g["timezone"], "is_dst"));
        res.kv("UTC offset", s(g["timezone"], "utc"));
        res.kv("Local time", s(g["timezone"], "current_time"));
    }
    if (!lat.empty() && !lon.empty()) {
        res.section("Map");
        map_links(res, lat, lon, "Approximate area");
        res.note("IP locations are approximate — usually the provider's city, not a street address.", FAINT);
    }
}

ResultPtr ghosttrack(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    std::string lt = str::lower(t);
    if (t.empty() && opt.interactive && !QUIET) {
        lt = t = str::trim(ask(dim("IP address, phone number (+country code), username, or me for your own IP:")));
    }
    bool me = lt.empty() || lt == "me" || lt == "myip" || lt == "my ip" || lt == "self";
    std::string digits;
    for (char ch : t) if (isdigit((unsigned char)ch)) digits += ch;
    bool phone_like = !me && !is_ip(t) && (t[0] == '+' || str::starts(t, "00")) && digits.size() >= 7 &&
                      t.find_first_not_of("+0123456789 -().") == std::string::npos;
    if (phone_like) return phone(t, opt);   // GhostTrack's phone tracker = number metadata, which the phone module covers
    if (!me && !is_ip(t)) {                  // username tracker
        Opt o = opt;
        if (o.scope.empty()) o.scope = "fast";
        return username(t, o);
    }
    auto res = std::make_shared<Result>("ghosttrack", me ? "your IP" : t);
    banner("GhostTrack", me ? "your public IP" : t, "IP tracker · your IP · phone tracker · username tracker");
    std::string addr = t;
    if (me) {
        json j;
        {
            Spinner sp("finding your public IP");
            j = http::get_json("https://api.ipify.org?format=json", 10);
        }
        addr = j.is_object() ? j.value("ip", "") : "";
        if (addr.empty()) {
            res->note("Could not find your public IP (no answer from ipify.org).", BAD);
            return res;
        }
        res->section("Your IP");
        res->kv("Your IP address", addr, WHITE, "", true);
        res->note("This is the address websites see for you right now (your router's, or your VPN's).", DIM);
    }
    ghost_ip(*res, addr);
    res->pivots({{"GhostTrack on GitHub", "https://github.com/HunxByts/GhostTrack"}, {"ipwho.is", "https://ipwho.is/" + addr},
                 {"AbuseIPDB", "https://www.abuseipdb.com/check/" + addr}});
    return res;
}

// ── Mr.Holmes (runs here) ────────────────────────────────────────────────────
ResultPtr holmes(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("holmes", t.empty() ? "Mr.Holmes" : t);
    banner("Mr.Holmes", t.empty() ? "interactive OSINT console" : t,
           "usernames · phone numbers · domains & IPs · Google/Yandex dorks · people · email · ports · github.com/Lucksi/Mr.Holmes");
    std::string mh = find_holmes();
    if (mh.empty()) {
        if (t.empty()) return need_install(res, "Mr.Holmes", "https://github.com/Lucksi/Mr.Holmes", "git clone https://github.com/Lucksi/Mr.Holmes  &&  pip install -r Mr.Holmes\\requirements.txt");
        return builtin_instead(res, "Mr.Holmes", "https://github.com/Lucksi/Mr.Holmes", "git clone https://github.com/Lucksi/Mr.Holmes  &&  pip install -r Mr.Holmes\\requirements.txt",
                               "username search (500 sites, verified)", username(t, Opt{"", false}));
    }
    res->section("What it does");
    res->kv("Username", "hundreds of social sites, with profile scraping and reports");
    res->kv("Phone", "carrier, location and number-format lookups");
    res->kv("Domain / IP", "WHOIS, DNS, geolocation, ports (WHOIS needs a free whoisxmlapi.com key)");
    res->kv("Dorks", "Google and Yandex dork generators");
    res->kv("Other", "email lookup, person search, proxies, PDF/HTML reports in its GUI folder");
    res->kv("Installed", mh, OK);
    if (!opt.interactive) {
        res->note("Mr.Holmes is menu-driven: open it from the home screen (MH).", DIM);
        return res;
    }
    if (confirm(wht("Start Mr.Holmes") + dim(std::string(in_app() ? " in a window of its own?" : " here?") + " It is menu-driven — pick the search in its menu" +
                                            std::string(t.empty() ? "." : " and enter: " + t)))) {
        if (run_here("Mr.Holmes", venv_python("venv-mrholmes") + " MrHolmes.py", dir_of(mh)) == -1) res->note("Could not start Mr.Holmes.", BAD);
        else res->note("Mr.Holmes saves its reports inside its own folder: " + dir_of(mh), OK);
    }
    res->pivots({{"Mr.Holmes on GitHub", "https://github.com/Lucksi/Mr.Holmes"}, {"Mr.Holmes wiki", "https://github.com/Lucksi/Mr.Holmes/wiki"}});
    return res;
}

// ── Osintgram (background server + browser) ─────────────────────────────────────────
ResultPtr osintgram(const std::string& in, const Opt& opt) {
    std::string t = str::trim(in);
    if (!t.empty() && t[0] == '@') t = t.substr(1);
    auto res = std::make_shared<Result>("osintgram", t.empty() ? "Osintgram" : t);
    banner("Osintgram", t.empty() ? "Instagram OSINT web app" : "@" + t,
           "profile · posts · tagged places on a map · hashtags · captions · comments · likes · github.com/Datalux/Osintgram");
    std::string og = find_osintgram();
    std::string root = og.empty() ? "" : dir_of(dir_of(dir_of(og)));   // …\osintgram\src\web\app.py → …\osintgram
    if (og.empty()) {
        if (t.empty()) return need_install(res, "Osintgram", "https://github.com/Datalux/Osintgram", "git clone https://github.com/Datalux/Osintgram  &&  pip install -r Osintgram\\requirements.txt");
        return builtin_instead(res, "Osintgram", "https://github.com/Datalux/Osintgram", "git clone https://github.com/Datalux/Osintgram  &&  pip install -r Osintgram\\requirements.txt",
                               "Instagram profile reader", platforms("instagram:" + t, Opt{"", false}));
    }
    res->section("What it does");
    res->kv("Target", "an Instagram account you name — public data, or private accounts your login follows");
    res->kv("Reads", "profile, posts, captions, comments, likes, hashtags, tagged users, tagged places (mapped)");
    res->kv("Needs", "a HikerAPI key or an Instagram login — you enter it in Osintgram's own page");
    res->kv("Installed", root, OK);
    res->note("Use a separate Instagram account for this, not your own: Instagram may block accounts that scrape.", WARN);
    const std::string url = "http://127.0.0.1:8000";
    if (!opt.interactive) {
        res->note("Osintgram runs as a local web app: open it from the home screen (OG).", DIM);
        return res;
    }
    auto up = [&] { return http::get(url, 2, 20'000).status > 0; };
    bool running = up(), started = false;
    if (!running && (started = confirm(wht("Start Osintgram") + dim(" (its server runs in the background until you close ReconX)?")))) {
        if (!launch_window("Osintgram server", venv_python("venv-osintgram") + " -m uvicorn src.web.app:app --host 127.0.0.1 --port 8000", root)) {
            res->note("Could not start the Osintgram server.", BAD);
            return res;
        }
        Spinner sp("waiting for Osintgram to start");
        for (int i = 0; i < 40 && !running && !ui::CANCEL; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            running = up();
        }
    }
    if (running) {
        fsx::open_url(url);
        res->link("Osintgram", url, "open in your browser" + (t.empty() ? std::string() : " — search @" + t + " there"));
        res->note("Osintgram is open in your browser.", OK);
    } else if (started)
        res->note("Osintgram did not answer on " + url + " — its log: " + fsx::join(fsx::app_dir(), "data\\logs\\Osintgram_server.log"), WARN);
    std::vector<std::pair<std::string, std::string>> pv = {{"Osintgram on GitHub", "https://github.com/Datalux/Osintgram"}, {"HikerAPI", "https://hikerapi.com/"}};
    if (!t.empty()) pv.insert(pv.begin(), {"Instagram profile", "https://www.instagram.com/" + q(t) + "/"});
    res->pivots(pv);
    return res;
}

// ── Amass · recon-ng · God's Eye View ────────────────────────────────────────
static bool tcp_open(int port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    connect(s, (sockaddr*)&a, sizeof a);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    timeval tv{0, 400000};
    bool ok = select((int)s + 1, nullptr, &w, nullptr, &tv) == 1;
    closesocket(s);
    return ok;
}

static std::string find_amass() {
#ifdef _WIN32
    std::string p = local_tool("amass\\amass_windows_amd64\\amass.exe");
    if (p.empty()) p = local_tool("amass\\amass.exe");
#else
    std::string p = local_tool("amass/amass_linux_amd64/amass");
    if (p.empty()) p = local_tool("amass/amass_linux_arm64/amass");
    if (p.empty()) p = local_tool("amass/amass");
#endif
    return p.empty() ? fsx::find_on_path("amass") : p;
}
static std::string find_reconng() { return find_clone("reconng", "recon-cli"); }
static std::string find_godseye() {
    std::string d = local_tool("godseye");
    return !d.empty() && fsx::is_file(fsx::join(d, "package.json")) && fsx::exists(fsx::join(d, "node_modules")) ? d : "";
}

// ── Amass ────────────────────────────────────────────────────────────────────
// Amass v5 runs a collection engine (a local server on port 4000). ReconX starts it hidden and
// stops it afterwards, unless one was already running.
#ifdef _WIN32
struct AmassEngine {
    HANDLE proc = nullptr;
    bool start(const std::string& exe) {
        if (tcp_open(4000)) return true;
        std::wstring cl = wide(quote(exe) + " engine -silent -nocolor");
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, &cl[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
        CloseHandle(pi.hThread);
        proc = pi.hProcess;
        for (int i = 0; i < 60 && !tcp_open(4000); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
        return tcp_open(4000);
    }
    ~AmassEngine() {
        if (proc) {
            TerminateProcess(proc, 0);
            WaitForSingleObject(proc, 3000);
            CloseHandle(proc);
        }
    }
};

#else
struct AmassEngine {
    long pid = -1;
    bool start(const std::string& exe) {
        if (tcp_open(4000)) return true;
        pid = plat::spawn_background(quote(exe) + " engine -silent -nocolor", "", "", true);
        if (pid < 0) return false;
        for (int i = 0; i < 60 && !tcp_open(4000); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
        return tcp_open(4000);
    }
    ~AmassEngine() {
        if (pid > 0) plat::stop(pid, 3000);
    }
};

#endif
static std::string amass_dir() {
#ifdef _WIN32
    return fsx::join(envv("APPDATA"), "amass");
#else
    return fsx::join(plat::config_home(), "amass");   // Amass's own default on Linux
#endif
}

ResultPtr amass(const std::string& in, const Opt& opt) {
    std::string dom = str::lower(str::trim(in));
    dom = str::replace_all(str::replace_all(dom, "https://", ""), "http://", "");
    dom = dom.substr(0, dom.find('/'));
    if (str::starts(dom, "www.")) dom = dom.substr(4);
    auto res = std::make_shared<Result>("amass", dom);
    banner("OWASP Amass", dom, "in-depth attack-surface mapping · 50+ passive sources · github.com/owasp-amass/amass");
    if (!is_domain(dom)) {
        res->note("Give a domain name, e.g. example.com", BAD);
        return res;
    }
    std::string am = find_amass();
    if (am.empty()) return builtin_instead(res, "Amass", "https://github.com/owasp-amass/amass",
                                           "download amass_windows_amd64.tar.gz from the latest release and unpack it into tools\\amass", "subdomain search (7 certificate and DNS sources)", subdomains(dom, Opt{"", false}));
    int minutes = 3;
    std::string extra;
    if (opt.interactive && !QUIET) {
        std::string v = str::lower(ask(dim("Run time: [1] 3 min quick (default) · [2] 10 min · [3] 30 min thorough:")));
        minutes = v == "2" ? 10 : v == "3" ? 30 : 3;
        std::string m = str::lower(ask(dim("Mode: Enter passive (default, no contact with the target) · b + DNS brute force · a + active (zone transfers, cert grabs):")));
        if (m == "b") extra = " -brute";
        if (m == "a") {
            if (confirm(c("Active mode contacts the target's servers.", WARN) + wht(" Are you authorised to test ") + c(dom, ACCENT) + wht("?")))
                extra = " -active";
            else
                res->note("Not authorised: running passive only.", DIM);
        }
    }
    std::string dir = dir_of(am), out;
    {
        AmassEngine eng;
        bool up;
        {
            Spinner sp("starting the Amass engine");
            up = eng.start(am);
        }
        if (!up) {
            res->note("The Amass engine did not start (port 4000). Is another program using that port?", BAD);
            return res;
        }
        auto t0 = std::chrono::steady_clock::now();
        {
            Spinner sp("Amass is mapping " + dom + " — up to " + std::to_string(minutes) + " min (Ctrl+C stops early and keeps what it found)");
            fsx::run(quote(am) + " enum -d " + dom + extra + " -nocolor -silent -timeout " + std::to_string(std::max(1, minutes / 2)), out, minutes * 60, dir);
        }
        ui::CANCEL = false;
        int el = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        res->section("Run");
        res->kv("Mode", extra.empty() ? "passive" : extra == " -brute" ? "passive + DNS brute force" : "passive + active", TEXT);
        res->kv("Time", std::to_string(el / 60) + " min " + std::to_string(el % 60) + " s");
        {
            Spinner sp("reading the Amass database");
            fsx::run(quote(am) + " subs -d " + dom + " -names -ip -nocolor", out, 120, dir);
        }
    }   // engine stopped here
    std::map<std::string, std::set<std::string>> hosts;
    for (auto& l : clean_lines(out)) {
        auto parts = str::split(l, ' ');
        if (parts.empty()) continue;
        std::string h = str::lower(parts[0]);
        if (!(h == dom || str::ends(h, "." + dom))) continue;
        auto& s = hosts[h];
        for (size_t i = 1; i < parts.size(); i++)
            for (auto& ip2 : str::split(parts[i], ','))
                if (is_ip(str::trim(ip2))) s.insert(str::trim(ip2));
    }
    std::set<std::string> ips;
    res->section("Subdomains (" + std::to_string(hosts.size()) + ")");
    for (auto& h : hosts) {
        ips.insert(h.second.begin(), h.second.end());
        std::vector<std::string> v(h.second.begin(), h.second.end());
        res->kv(h.first, v.empty() ? "no address yet" : str::join(v, ", "), v.empty() ? DIM : TEXT, "https://" + h.first, true);
    }
    if (hosts.empty()) res->note("Amass found no names yet. Try a longer run.", WARN);
    // what is new since the last run of this domain
    std::string tr;
    fsx::run(quote(am) + " track -d " + dom + " -nocolor", tr, 60, dir);
    auto newl = clean_lines(tr);
    if (!newl.empty() && newl.size() < hosts.size()) {
        res->section("New since the previous run");
        for (size_t i = 0; i < newl.size() && i < 40; i++) res->kv("new", newl[i], OK);
    }
    // the D3 graph
    std::string vdir = fsx::join(temp_dir(), "amass_" + dom);
    fsx::mkdirs(vdir);
    std::string vo;
    fsx::run(quote(am) + " viz -d3 -d " + dom + " -dir " + quote(amass_dir()) + " -o " + quote(vdir), vo, 120, dir);
    res->section("Summary");
    res->kv("Names", std::to_string(hosts.size()), hosts.empty() ? DIM : OK);
    res->kv("Unique IPs", std::to_string(ips.size()));
    std::string html = fsx::join(vdir, "amass.html");
    if (fsx::is_file(html)) res->link("Amass graph (D3)", (html.size() && html[0] == '/' ? "file://" : "file:///") + str::replace_all(html, "\\", "/"), "interactive graph of names and addresses");
    res->note("Results are kept in Amass's own database (" + amass_dir() + "), so later runs add to them.", FAINT);
    res->pivots({{"crt.sh", "https://crt.sh/?q=%25." + dom}, {"Amass docs", "https://owasp-amass.github.io/docs/"}});
    return res;
}

// ── recon-ng ─────────────────────────────────────────────────────────────────
// recon-ng is written for Linux paths. Two one-line fixes make its module system work on Windows;
// they are applied to the local copy, marked ReconX-win, and re-applied after updates.
static bool reconng_patch(const std::string& root, std::string& err) {
#ifndef _WIN32
    (void)root;
    (void)err;
    return true;   // recon-ng's own platform: nothing to change
#endif
    std::string f = fsx::join(root, "recon\\core\\base.py"), s = fsx::read(f, 4'000'000);
    if (s.empty()) { err = "recon-ng's base.py is missing"; return false; }
    if (s.find("ReconX-win") != std::string::npos) return true;
    std::string a = "        mod_category = ", w = "    def _write_local_file(self, path, content):\n";
    bool crlf = s.find("\r\n") != std::string::npos;
    std::string nl = crlf ? "\r\n" : "\n";
    if (crlf) w = str::replace_all(w, "\n", "\r\n");
    size_t p1 = s.find(a), p2 = s.find(w);
    if (p1 == std::string::npos || p2 == std::string::npos) { err = "this recon-ng version is laid out differently"; return false; }
    s.insert(p1, "        dirpath = dirpath.replace(chr(92), chr(47))  # ReconX-win: Windows paths" + nl);
    p2 = s.find(w);
    s.insert(p2 + w.size(), "        path = path.replace(chr(47), chr(92))  # ReconX-win: Windows paths" + nl);
    if (!fsx::write(f, s)) { err = "could not write " + f; return false; }
    return true;
}

static const std::vector<std::pair<std::string, std::string>> RECON_MODULES = {
    {"recon/domains-hosts/hackertarget", "HackerTarget host search"},
    {"recon/domains-hosts/certificate_transparency", "certificate transparency (crt.sh)"},
    {"recon/domains-hosts/mx_spf_ip", "mail servers and SPF ranges"},
    {"recon/domains-hosts/threatminer", "ThreatMiner passive DNS"},
    {"recon/domains-contacts/pgp_search", "PGP key servers"},
    {"recon/hosts-hosts/resolve", "resolve every host"},
};

ResultPtr reconng(const std::string& in, const Opt& opt) {
    std::string dom = str::lower(str::trim(in));
    dom = str::replace_all(str::replace_all(dom, "https://", ""), "http://", "");
    dom = dom.substr(0, dom.find('/'));
    if (str::starts(dom, "www.")) dom = dom.substr(4);
    auto res = std::make_shared<Result>("reconng", dom.empty() ? "recon-ng" : dom);
    banner("recon-ng", dom.empty() ? "framework" : dom, "web reconnaissance framework · workspaces · 90+ modules · github.com/lanmaster53/recon-ng");
    std::string cli = find_reconng();
    if (cli.empty()) {
        if (dom.empty() || !is_domain(dom))
            return need_install(res, "recon-ng", "https://github.com/lanmaster53/recon-ng", "git clone https://github.com/lanmaster53/recon-ng  &&  pip install -r recon-ng\\REQUIREMENTS");
        return builtin_instead(res, "recon-ng", "https://github.com/lanmaster53/recon-ng", "git clone https://github.com/lanmaster53/recon-ng  &&  pip install -r recon-ng\\REQUIREMENTS",
                               "subdomain search (7 certificate and DNS sources)", subdomains(dom, Opt{"", false}));
    }
    std::string root = dir_of(cli), py = venv_python("venv-reconng"), err;
    if (!reconng_patch(root, err)) { res->note("Could not prepare recon-ng for Windows: " + err, BAD); return res; }
    std::string base = py + " recon-cli --no-analytics --no-version";
    if (dom.empty() || !is_domain(dom)) {
        if (!dom.empty()) res->note("Give a domain for the automatic run, or leave it blank to open recon-ng.", WARN);
        if (opt.interactive && !QUIET) {
            std::string v = str::lower(ask(dim("c open the recon-ng console · w open recon-web in your browser · Enter back:")));
            if (v == "c") run_here("recon-ng", py + " recon-ng --no-analytics", root);
            if (v == "w" && launch_window("recon-web", py + " recon-web", root)) {
                for (int i = 0; i < 30 && !tcp_open(5000); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
                fsx::open_url("http://127.0.0.1:5000");
                res->note("recon-web runs in the background until you close ReconX.", OK);
            }
        }
        res->pivots({{"recon-ng wiki", "https://github.com/lanmaster53/recon-ng/wiki"}});
        return res;
    }
    // make sure the modules are there (recon-ng installs them into %USERPROFILE%\.recon-ng)
#ifdef _WIN32
    std::string home = envv("USERPROFILE");
#else
    std::string home = plat::home();
#endif
    std::string mods = fsx::join(home, ".recon-ng\\modules"), out;
    std::string inst;
    for (auto& m : RECON_MODULES)
        if (!fsx::is_file(fsx::join(mods, str::replace_all(m.first, "/", "\\") + ".py"))) inst += " -C \"marketplace install " + m.first + "\"";
    if (!fsx::is_file(fsx::join(mods, "reporting\\json.py"))) inst += " -C \"marketplace install reporting/json\"";
    if (!inst.empty()) {
        Spinner sp("installing recon-ng modules from its marketplace (first run only)");
        fsx::run(base + inst, out, 300, root);
    }
    std::string ws = "reconx_" + str::replace_all(str::replace_all(dom, ".", "_"), "-", "_");
    std::string wbase = base + " -w " + ws;
    fsx::run(wbase + " -C \"db insert domains " + dom + "~\"", out, 60, root);
    res->section("Modules");
    for (auto& m : RECON_MODULES) {
        if (ui::CANCEL) break;
        {
            Spinner sp("recon-ng: " + m.second);
            fsx::run(wbase + " -m " + m.first + " -x", out, 300, root);
        }
        std::string summary;
        for (auto& l : clean_lines(out)) {
            if (str::contains(l, " total (")) summary = drop_prefix(l, "[*]");
            if (str::starts(l, "[!]") && summary.empty()) summary = "error: " + drop_prefix(l, "[!]");
        }
        res->kv(m.first.substr(m.first.rfind('/') + 1), summary.empty() ? "nothing new" : summary,
                str::starts(summary, "error") ? DIM : summary.empty() ? DIM : TEXT);
    }
    ui::CANCEL = false;
    std::string jf = fsx::join(temp_dir(), ws + ".json");
#ifdef _WIN32
    DeleteFileW(wide(jf).c_str());
#else
    plat::remove_file(jf);
#endif
    fsx::run(wbase + " -m reporting/json -o \"FILENAME=" + jf + "\" -o TABLES=domains,companies,netblocks,locations,vulnerabilities,ports,hosts,contacts,credentials,leaks,pushpins,profiles,repositories -x",
             out, 120, root);
    json j = json::parse(fsx::read(jf, 50'000'000), nullptr, false);
    if (!j.is_object()) {
        res->note("recon-ng did not write its report. The end of its output:", WARN);
        show_tail(*res, out);
        return res;
    }
    auto arr = [&](const char* k) -> const json& { static const json E = json::array(); return j.contains(k) && j[k].is_array() ? j[k] : E; };
    auto sv = [](const json& o, const char* k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); };
    std::map<std::string, std::set<std::string>> hosts;
    for (auto& h : arr("hosts")) {
        std::string n = str::lower(sv(h, "host"));
        if (n.empty()) continue;
        auto& s = hosts[n];
        if (!sv(h, "ip_address").empty()) s.insert(sv(h, "ip_address"));
    }
    res->section("Hosts (" + std::to_string(hosts.size()) + ")");
    for (auto& h : hosts) {
        std::vector<std::string> v(h.second.begin(), h.second.end());
        res->kv(h.first, v.empty() ? "unresolved" : str::join(v, ", "), v.empty() ? DIM : TEXT, "https://" + h.first, true);
    }
    if (!arr("contacts").empty()) {
        res->section("Contacts");
        for (auto& ct : arr("contacts"))
            res->kv(str::trim(sv(ct, "first_name") + " " + sv(ct, "last_name")), str::trim(sv(ct, "email") + "  " + sv(ct, "title")), ACCENT, "", true);
    }
    for (const char* k : {"netblocks", "ports", "vulnerabilities", "credentials", "leaks", "profiles", "repositories"})
        if (!arr(k).empty()) {
            std::string t = k;
            t[0] = (char)toupper(t[0]);
            res->section(t);
            for (auto& r : arr(k)) {
                std::vector<std::string> parts;
                for (auto it = r.begin(); it != r.end(); ++it)
                    if (it.key() != "module" && it.value().is_string() && !it.value().get<std::string>().empty()) parts.push_back(it.value().get<std::string>());
                if (!parts.empty()) res->kv(t.substr(0, t.size() - 1), str::join(parts, " · "));
            }
        }
    res->note("Workspace " + ws + " keeps these results; open it in the recon-ng console to go further (90+ modules, many need API keys).", FAINT);
    if (opt.interactive && !QUIET) {
        std::string v = str::lower(ask(dim("c continue in the recon-ng console (this workspace) · w recon-web · Enter done:")));
        if (v == "c") run_here("recon-ng (workspace " + ws + ")", py + " recon-ng --no-analytics -w " + ws, root);
        if (v == "w" && launch_window("recon-web", py + " recon-web", root)) {
            for (int i = 0; i < 30 && !tcp_open(5000); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
            fsx::open_url("http://127.0.0.1:5000");
            res->note("recon-web runs in the background until you close ReconX.", OK);
        }
    }
    res->pivots({{"recon-ng wiki", "https://github.com/lanmaster53/recon-ng/wiki"}});
    return res;
}

// ── God's Eye View (the real 3D app) ─────────────────────────────────────────
bool godseye_start(std::string& err) {
    const std::string url = "http://localhost:4173";
    if (tcp_open(4173)) {
        fsx::open_url(url);
        return true;
    }
    std::string root = find_godseye();
    if (root.empty()) {
        err = "God's Eye View is not installed — run the installer (I, then i)";
        return false;
    }
    if (fsx::find_on_path("node").empty()) {
        err = "God's Eye View needs Node.js 24 or 26 — run the installer (I, then i)";
        return false;
    }
    if (!launch_window("God's Eye View", "npm run dev", root)) {
        err = "Could not start God's Eye View";
        return false;
    }
    std::thread([url] {   // open the browser once the dev server answers
        for (int i = 0; i < 90 && !tcp_open(4173); i++) std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (tcp_open(4173)) fsx::open_url(url);
    }).detach();
    return true;
}

ResultPtr godseye(const std::string& in, const Opt& opt) {
    auto res = std::make_shared<Result>("godseye", "God's Eye View");
    banner("God's Eye View", "live 3D globe", "flights · ships · satellites · cameras · weather · in your browser · github.com/bilawalsidhu/gods-eye-view");
    res->section("Two ways to look");
    res->kv("In this console", "the live map (GV): flights, military aircraft, satellites, quakes, events, ships — clickable");
    res->kv("Full 3D", find_godseye().empty() ? "not installed — run the installer (I, then i)" : "installed: " + find_godseye(),
            find_godseye().empty() ? WARN : OK);
    if (in_app()) {   // no menu in the app: open the best view there is
        std::string err;
        if (!find_godseye().empty() && godseye_start(err))
            res->note("God's Eye View (3D) is starting and opens in your browser (http://localhost:4173). It keeps running until you close ReconX.", OK);
        else {
            std::vector<std::string> a = {"--map"};
            if (!str::trim(in).empty()) a.push_back(str::trim(in));
            bool opened = OPEN_CONSOLE && OPEN_CONSOLE(a);
            res->note(opened ? "The live map opened in a window of its own: flights, military aircraft, satellites, quakes and ships. Drag, zoom and click anything."
                             : "Could not open a terminal window for the live map.", opened ? OK : BAD);
            if (!err.empty()) res->note(err, WARN);
            else res->note("For the full 3D globe in your browser, install God's Eye View: Tools & consoles → Install all tools (it needs Node.js).", DIM);
        }
        res->pivots({{"God's Eye View on GitHub", "https://github.com/bilawalsidhu/gods-eye-view"}, {"godseyeview.ai", "https://godseyeview.ai/"}});
        return res;
    }
    if (opt.interactive && !QUIET) {
        std::string v = str::lower(ask(dim("Enter open the console live map · 3 start the full 3D God's Eye View · q back:")));
        if (v == "3") {
            std::string err;
            if (godseye_start(err)) res->note("God's Eye View is starting in the background and opens in your browser (" "http://localhost:4173).", OK);
            else res->note(err, WARN);
        } else
            return livemap(str::trim(in), opt);
    }
    res->pivots({{"God's Eye View on GitHub", "https://github.com/bilawalsidhu/gods-eye-view"}, {"godseyeview.ai", "https://godseyeview.ai/"}});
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
        std::string label;
        {
            Spinner sp("looking up " + target + " on OpenStreetMap");
            have = target.size() >= 3 && place_lookup(target, lat, lon, label);
        }
        if (!have) {
            res->note("Give an image path, an image URL, a place or address, or coordinates like  48.8584, 2.2945", BAD);
            return res;
        }
        res->section("Place");
        res->kv("Found", label, OK, "https://www.openstreetmap.org/?mlat=" + std::to_string(lat) + "&mlon=" + std::to_string(lon) + "#map=16/" + std::to_string(lat) + "/" + std::to_string(lon), true);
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
#ifdef _WIN32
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
#else
            std::string dir = nx.substr(0, nx.find_last_of("\\/"));
            std::string cmd = str::ends(str::lower(nx), ".py") ? python_cmd("netryx\\venv") + " " + quote(nx) : quote(nx);
            plat::open_terminal("Netryx", cmd, dir);
#endif
            res->note("Netryx started in a new window — load the image there" + std::string(data.empty() ? "." : ": " + target), OK);
        }
    } else {
        res->note("Netryx locates photos from what they show (street-level matching, needs a GPU).", DIM);
        res->kv("Install", "git clone https://github.com/sparkyniner/Netryx-Astra-V2-Geolocation-Tool");
        res->kv("Then", std::string("run ") + SETUP_SCRIPT + ", and set its folder in Settings (C) → T tools");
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
