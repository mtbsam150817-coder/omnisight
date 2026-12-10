// OMNISIGHT v3 — the case board: the open case as a living link graph, full-screen in the console.
//
// Every search in the case becomes nodes (usernames, emails, domains, IPs, people, places…) joined by
// what links them. The layout is a force simulation, so new findings bloom out of the node they came
// from. Lines are braille dots (8 per cell) for smooth thin edges; nodes and labels are text on top.
// Pick a node and press Enter to search it with the right module: the result joins the case and the
// board grows. The side panel shows the node, the case timeline and notes.
#include "platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

#include "case.hpp"

using namespace ui;

namespace cases {
namespace {

struct Style { const char* glyph; RGB col; const char* name; };
Style style(const std::string& t) {
    static const std::map<std::string, Style> M = {
        {"username", {"\xe2\x97\x8f", {246, 248, 250}, "username"}},   // ●
        {"email", {"\xe2\x97\x86", {255, 121, 176}, "email"}},         // ◆
        {"account", {"\xe2\x97\x89", {143, 227, 212}, "account"}},     // ◉
        {"domain", {"\xe2\x96\xa0", {90, 169, 255}, "domain"}},        // ■
        {"dns", {"\xe2\x96\xaa", {80, 140, 210}, "host"}},             // ▪
        {"ip", {"\xe2\x96\xb2", {255, 190, 70}, "IP"}},                // ▲
        {"url", {"\xe2\x97\x8e", {184, 194, 207}, "URL"}},             // ◎
        {"phone", {"\xe2\x99\xa6", {255, 143, 177}, "phone"}},         // ♦
        {"person", {"\xe2\x98\x85", {255, 255, 255}, "person"}},       // ★
        {"location", {"\xe2\x9c\x9a", {90, 220, 120}, "place"}},       // ✚
        {"org", {"\xe2\x96\xa3", {199, 146, 234}, "organisation"}},    // ▣
        {"cve", {"\xe2\x9c\x96", {255, 95, 95}, "vulnerability"}},     // ✖
        {"exposure", {"\xe2\x9c\x96", {255, 95, 95}, "exposure"}},
        {"wallet", {"\xe2\x97\x88", {247, 147, 26}, "wallet"}},        // ◈
        {"file", {"\xe2\x96\xa4", {154, 165, 177}, "file"}},           // ▤
        {"phrase", {"\xe2\x97\x87", {150, 160, 175}, "text"}},         // ◇
        {"group", {"\xe2\x97\x8d", {255, 210, 120}, "group"}},         // ◍ a folded batch
        {"aircraft", {"\xe2\x9e\xa4", {170, 210, 255}, "aircraft"}},    // ➤
        {"vessel", {"\xe2\x99\x86", {110, 190, 255}, "vessel"}},        // ♆
        {"vehicle", {"\xe2\x96\xac", {230, 200, 120}, "vehicle"}},      // ▬
        {"wifi", {"\xe2\x89\x8b", {140, 230, 200}, "Wi-Fi"}},           // ≋
    };
    auto it = M.find(t);
    return it == M.end() ? M.at("phrase") : it->second;
}

struct Pivot { const char* kind; const char* label; const char* desc; };
std::vector<Pivot> pivots_for(const std::string& t) {
    if (t == "email") return {{"email", "Email lookup", "MX, sites, leaks"}, {"hibp", "Have I Been Pwned", "breaches, pastes"},
                              {"holehe", "holehe", "120+ sites it's signed up to"}, {"eyes", "Eyes", "linked profiles"}, {"pgp", "PGP keys", "public keys, names"}, {"darkweb", "Dark web", "stealer logs, leaks"}};
    if (t == "username") return {{"username", "Username", "Sherlock + Maigret, 3,000+ sites"}, {"ghosttrack", "GhostTrack", "social sites"},
                                 {"darkweb", "Dark web", "stealer logs, leaks"}, {"web", "Web search", "the name anywhere"}};
    if (t == "domain" || t == "dns") return {{"domain", "Domain", "WHOIS, DNS, certificates"}, {"url", "Website", "hosting, tech, exposed files"},
                                             {"harvester", "theHarvester", "hosts, IPs, emails"}, {"shodan", "Shodan", "open ports, CVEs"},
                                             {"censys", "Censys", "services, certificates"}, {"typo", "Lookalike domains", "typosquats"}, {"favicon", "Favicon hash", "same site elsewhere"}, {"dorks", "Dorks", "Google, GitHub"}, {"darkweb", "Dark web", "leaks"}};
    if (t == "ip") return {{"ip", "IP address", "geo, ASN, reverse DNS"}, {"asn", "ASN & BGP", "network owner, prefixes"}, {"shodan", "Shodan", "open ports, CVEs"},
                           {"censys", "Censys", "services, certificates"}, {"tor", "Tor relays", "is it a Tor exit?"}, {"ghosttrack", "GhostTrack", "IP tracker"}};
    if (t == "url" || t == "account") return {{"url", "Website", "hosting, tech, trackers"}, {"web", "Web search", "mentions"}};
    if (t == "phone") return {{"phone", "Phone", "country, operator, hitta.se"}, {"phunter", "Phunter", "phone intel"}, {"ghosttrack", "GhostTrack", "phone tracker"}};
    if (t == "person") return {{"hitta", "hitta.se", "Swedish directory"}, {"web", "Web search", "the name anywhere"}, {"dorks", "Dorks", "Google, GitHub"}};
    if (t == "location") return {{"satview", "Satellite view", "the place from above"}, {"web", "Web search", "the place"}};
    if (t == "wallet") return {{"crypto", "Crypto wallet", "balance, activity"}};
    if (t == "org") return {{"company", "Company", "owners, people, HQ"}, {"sanctions", "Sanctions & PEP", "OFAC, UN"}, {"web", "Web search", "mentions"}};
    if (t == "file") return {{"docmeta", "Document metadata", "authors, software, paths"}, {"image", "Image / File", "EXIF, hashes"}, {"hash", "Hash lookup", "known software"}};
    if (t == "aircraft") return {{"aircraft", "Aircraft", "owner, route, live position"}};
    if (t == "vessel") return {{"ship", "Ship", "flag, live AIS"}};
    if (t == "vehicle") return {{"plate", "Swedish plate", "vehicle, registers"}};
    if (t == "wifi") return {{"wigle", "WiGLE Wi-Fi", "where it was seen"}};
    return {{"web", "Web search", "search the web"}, {"dorks", "Dorks", "Google, GitHub"}};
}

struct Node {
    std::string id, type, label, url;
    double x = 0, y = 0, vx = 0, vy = 0;
    std::vector<int> nb;
    std::vector<std::string> rel;
    bool root = false, pinned = false;
    double born = -10;
};
struct Edge { int a, b; std::string label; };

// web addresses read better without the scheme: github.com/features/copilot
std::string short_label(const Node& n) {
    std::string l = n.label;
    if (n.type != "url" && n.type != "account" && !str::starts(l, "http")) return l;
    for (const char* p : {"https://", "http://"})
        if (str::starts(l, p)) { l = l.substr(std::string(p).size()); break; }
    if (str::starts(l, "www.")) l = l.substr(4);
    while (l.size() > 1 && l.back() == '/') l.pop_back();
    return l;
}

double now_s() {
    static auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

std::string sgr(RGB f, const RGB* b, bool bold) {
    char s[64];
    int n = snprintf(s, sizeof s, "\x1b[0;%s38;2;%d;%d;%dm", bold ? "1;" : "", f.r, f.g, f.b);
    if (b) snprintf(s + n, sizeof s - n, "\x1b[48;2;%d;%d;%dm", b->r, b->g, b->b);
    return s;
}
std::string bgc(RGB c) {
    char b[32];
    snprintf(b, sizeof b, "\x1b[48;2;%d;%d;%dm", c.r, c.g, c.b);
    return b;
}
// cut an ANSI string to w visible columns and pad it to exactly w
std::string fit(const std::string& s, int w) {
    std::string out;
    int vis = 0;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\x1b') {
            size_t j = i + 1;
            if (j < s.size() && s[j] == '[') { j++; while (j < s.size() && !(s[j] >= '@' && s[j] <= '~')) j++; j++; }
            else if (j < s.size() && s[j] == ']') { while (j < s.size() && s[j] != '\x07' && !(s[j] == '\x1b' && j + 1 < s.size() && s[j + 1] == '\\')) j++; j += s[j] == '\x07' ? 1 : 2; }
            out.append(s, i, std::min(j, s.size()) - i);
            i = j;
            continue;
        }
        size_t k = 1;
        unsigned char ch = (unsigned char)s[i];
        if (ch >= 0xF0) k = 4; else if (ch >= 0xE0) k = 3; else if (ch >= 0xC0) k = 2;
        if (vis + 1 > w) break;
        out.append(s, i, k);
        vis++;
        i += k;
    }
    return out + std::string(RESET) + std::string((size_t)std::max(0, w - vis), ' ');
}
// fit() on a solid background: every colour reset keeps the background, padding included
std::string on_bg(const std::string& s, RGB bg, int w) {
    std::string b = bgc(bg), t = fit(s, w), out = b;
    const std::string R = RESET;
    for (size_t i = 0; i < t.size();) {
        if (t.compare(i, R.size(), R) == 0) { out += R + b; i += R.size(); }
        else out += t[i++];
    }
    return out + R;
}
std::vector<std::string> wrap(const std::string& s, int w) {
    std::vector<std::string> out;
    std::string line;
    for (auto& word : str::split(s, ' ')) {
        if (word.empty()) continue;
        if ((int)vlen(line) + 1 + (int)vlen(word) > w && !line.empty()) { out.push_back(line); line.clear(); }
        if ((int)vlen(word) > w) { out.push_back(trunc(word, (size_t)w)); continue; }
        line += (line.empty() ? "" : " ") + word;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}
std::string hhmm(const std::string& iso) { return iso.size() >= 16 ? iso.substr(11, 5) : iso; }
std::string day(const std::string& iso) { return iso.size() >= 10 ? iso.substr(0, 10) : iso; }

struct Cell {
    std::string g = " ";
    RGB f{0, 0, 0}, b{0, 0, 0};
    bool hasb = false, bold = false;
};

struct Board {
    RunFn run;
    ReplayFn replay;
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::map<std::string, int> idx;
    std::string case_name;
    int searches = 0, hits_total = 0;
    std::vector<ResultPtr> results;   // snapshot of the case timeline
    std::vector<Note> notes;
    int sel = -1;
    double camx = 0, camy = 0, zoom = 1.6;
    int W = 120, H = 30, GW = 80, GH = 28, PW = 40;
    int tab = 0, tl_sel = 0, list_top = 0;
    double heat = 0;
    std::string find;
    std::set<int> matches;
    std::string msg;
    double msg_until = 0;
    bool help = false, dirty = true;
    int drag = -1;
    bool panning = false;
    int px0 = 0, py0 = 0;
    double cx0 = 0, cy0 = 0;
    bool moved = false;
    std::mt19937 rng{12345};
    // panel hit-testing: screen row → action
    std::map<int, std::pair<int, int>> panel_rows;   // row → {kind, value}: 1 select node, 2 timeline row, 3 tab
    int menu_open = 0, menu_sel = 0, menu_x = 1, menu_y = 1;
    struct Group { std::string parent, type; std::vector<std::string> members; };
    std::map<std::string, Group> groups;   // group node id → what it holds
    std::set<std::string> expanded;        // "parent|type" groups opened onto the board
    std::vector<Pivot> menu;

    void say(const std::string& m, double secs = 4) { msg = m; msg_until = now_s() + secs; dirty = true; }

    // ── graph from the case ──
    void load(const std::string& grow_from = "") {
        std::map<std::string, std::array<double, 2>> old;
        for (auto& n : nodes) old[n.id] = {n.x, n.y};
        std::string keep = sel >= 0 && sel < (int)nodes.size() ? nodes[(size_t)sel].id : "";
        report::Graph g;
        std::map<std::string, std::array<double, 2>> saved;
        std::set<std::string> hidden, pinned;
        {
            std::lock_guard<std::mutex> lk(mx());
            Case& c = cur();
            g = report::build_graph(c.results, c.links);
            saved = c.pos;
            hidden = c.hidden;
            pinned = c.pinned;
            case_name = c.name;
            results = c.results;
            notes = c.notes;
        }
        searches = (int)results.size();
        hits_total = 0;
        std::set<std::string> roots;
        for (auto& r : results) {
            hits_total += r->hits;
            roots.insert(report::type_of(r->kind, r->target) + ":" + str::lower(str::trim(r->target)));
        }
        // fold big batches: more than GROUP_AT dead-end nodes of one type on one node (145 accounts of
        // a username) become a single group node until it is opened
        {
            const size_t GROUP_AT = 16;
            std::map<std::string, int> deg;
            for (auto& e : g.edges) { deg[e.from]++; deg[e.to]++; }
            std::map<std::string, const report::Node*> byid;
            for (auto& n : g.nodes) byid[n.id] = &n;
            std::map<std::string, std::vector<std::string>> leaves;   // parent|type → leaf ids
            for (auto& e : g.edges)
                for (int side = 0; side < 2; side++) {
                    const std::string& leaf = side ? e.from : e.to;
                    const std::string& par = side ? e.to : e.from;
                    if (deg[leaf] != 1 || deg[par] <= 1 || roots.count(leaf) || hidden.count(leaf)) continue;
                    auto it = byid.find(leaf);
                    if (it != byid.end()) leaves[par + "|" + it->second->type].push_back(leaf);
                }
            std::set<std::string> drop;
            groups.clear();
            for (auto& [key, ids] : leaves) {
                if (ids.size() <= GROUP_AT || expanded.count(key)) continue;
                std::string par = key.substr(0, key.rfind('|')), type = key.substr(key.rfind('|') + 1);
                std::string gid = "group:" + key;
                Group gr;
                gr.parent = par;
                gr.type = type;
                for (auto& id : ids) { drop.insert(id); gr.members.push_back(byid[id]->label); }
                groups[gid] = gr;
                std::string nm = style(type).name;
                g.nodes.push_back({gid, "group", std::to_string(ids.size()) + " " + nm + (nm.back() == 's' ? "" : "s"), ""});
                g.edges.push_back({par, gid, "has"});
            }
            if (!drop.empty()) {
                g.nodes.erase(std::remove_if(g.nodes.begin(), g.nodes.end(), [&](const report::Node& n) { return drop.count(n.id) > 0; }), g.nodes.end());
                g.edges.erase(std::remove_if(g.edges.begin(), g.edges.end(), [&](const report::Edge& e) { return drop.count(e.from) || drop.count(e.to); }), g.edges.end());
            }
        }
        nodes.clear();
        edges.clear();
        idx.clear();
        for (auto& n : g.nodes) {
            if (hidden.count(n.id)) continue;
            Node v;
            v.id = n.id;
            v.type = n.type;
            v.label = n.label;
            v.url = n.url;
            v.root = roots.count(n.id) > 0 || n.type == "group";
            v.pinned = pinned.count(n.id) > 0;
            auto o = old.find(n.id);
            auto s = saved.find(n.id);
            if (o != old.end()) { v.x = o->second[0]; v.y = o->second[1]; }
            else if (s != saved.end()) { v.x = s->second[0]; v.y = s->second[1]; }
            else v.x = v.y = NAN;   // placed below, next to whatever it hangs off
            idx[v.id] = (int)nodes.size();
            nodes.push_back(v);
        }
        std::set<std::pair<int, int>> have;
        auto link = [&](int a, int b, const std::string& label) {
            if (a == b || have.count({std::min(a, b), std::max(a, b)})) return;
            have.insert({std::min(a, b), std::max(a, b)});
            edges.push_back({a, b, label});
            nodes[(size_t)a].nb.push_back(b);
            nodes[(size_t)a].rel.push_back(label);
            nodes[(size_t)b].nb.push_back(a);
            nodes[(size_t)b].rel.push_back(label);
        };
        for (auto& e : g.edges) {
            auto a = idx.find(e.from), b = idx.find(e.to);
            if (a == idx.end() || b == idx.end()) continue;
            link(a->second, b->second, e.label);
        }
        // a site's own address hangs off its domain, so a Website search and a Domain search join up
        for (size_t i = 0; i < nodes.size(); i++) {
            if (nodes[i].type != "url" && nodes[i].type != "account" && nodes[i].type != "dns") continue;
            if (!nodes[i].root && !nodes[i].nb.empty()) continue;   // already hangs off something
            std::string u = nodes[i].type == "dns" ? nodes[i].label : !nodes[i].url.empty() ? nodes[i].url : nodes[i].label;
            std::string host = nodes[i].type == "dns" ? str::lower(u) : str::lower(str::host_of(u));
            if (str::starts(host, "www.")) host = host.substr(4);
            if (host.empty()) continue;
            for (const std::string& d : {host, mod::registrable(host)}) {
                auto f = idx.find("domain:" + d);
                if (f == idx.end() && nodes[i].type != "dns") f = idx.find("dns:" + d);
                if (f != idx.end() && f->second != (int)i) { link((int)i, f->second, "on"); break; }
            }
        }
        // new nodes bloom out of a placed neighbour (or the node that was searched), else out of the middle
        std::uniform_real_distribution<double> U(-1, 1);
        auto gf = idx.find(grow_from);
        bool fresh = old.empty() && saved.empty();
        for (int pass = 0; pass < 4; pass++)
            for (auto& n : nodes) {
                if (!std::isnan(n.x)) continue;
                const Node* from = nullptr;
                for (int k : n.nb)
                    if (!std::isnan(nodes[(size_t)k].x)) { from = &nodes[(size_t)k]; break; }
                if (!from && gf != idx.end() && !std::isnan(nodes[(size_t)gf->second].x)) from = &nodes[(size_t)gf->second];
                if (!from && pass < 3) continue;
                double ox = from ? from->x : 0, oy = from ? from->y : 0;
                double a = U(rng) * 3.14159, r = fresh ? 0.6 + U(rng) * 0.3 : 1.5 + U(rng) * 0.6;
                n.x = ox + std::cos(a) * r;
                n.y = oy + std::sin(a) * r;
                n.born = now_s();
                n.vx = n.vy = 0;
            }
        auto kk = idx.find(keep);
        sel = kk != idx.end() ? kk->second : sel >= (int)nodes.size() ? -1 : sel;
        if (sel < 0 && !nodes.empty()) {   // start on the most connected node
            size_t best = 0;
            for (size_t i = 1; i < nodes.size(); i++) if (nodes[i].nb.size() > nodes[best].nb.size()) best = i;
            sel = (int)best;
        }
        if (!find.empty()) do_find(find);
        dirty = true;
    }

    void save_layout() {
        std::lock_guard<std::mutex> lk(mx());
        Case& c = cur();
        for (auto& n : nodes) c.pos[n.id] = {n.x, n.y};
        c.pinned.clear();
        for (auto& n : nodes) if (n.pinned) c.pinned.insert(n.id);
    }

    // ── force layout ──
    void step() {
        size_t n = nodes.size();
        if (n == 0 || heat < 0.02) { heat = 0; return; }
        const double k = 5.5;
        std::vector<double> fx(n, 0), fy(n, 0);
        for (size_t i = 0; i < n; i++)
            for (size_t j = i + 1; j < n; j++) {
                double dx = nodes[i].x - nodes[j].x, dy = nodes[i].y - nodes[j].y;
                double d2 = dx * dx + dy * dy;
                if (d2 < 0.01) { dx = 0.1 * ((i * 7 + j) % 3 - 1) + 0.05; dy = 0.05; d2 = 0.0125; }
                if (d2 > 900) continue;   // far apart: no push
                double f = k * k / d2;
                fx[i] += dx * f; fy[i] += dy * f;
                fx[j] -= dx * f; fy[j] -= dy * f;
            }
        for (auto& e : edges) {
            Node &a = nodes[(size_t)e.a], &b = nodes[(size_t)e.b];
            double dx = b.x - a.x, dy = b.y - a.y, d = std::sqrt(dx * dx + dy * dy) + 1e-6;
            double f = (d - k) * 0.35;
            fx[(size_t)e.a] += dx / d * f; fy[(size_t)e.a] += dy / d * f;
            fx[(size_t)e.b] -= dx / d * f; fy[(size_t)e.b] -= dy / d * f;
        }
        double lim = 1.6 * heat;
        for (size_t i = 0; i < n; i++) {
            Node& v = nodes[i];
            fx[i] -= v.x * 0.025;   // a gentle pull to the middle keeps islands near
            fy[i] -= v.y * 0.025;
            if (v.pinned || (int)i == drag) continue;
            v.vx = (v.vx + fx[i] * 0.06) * 0.62;
            v.vy = (v.vy + fy[i] * 0.06) * 0.62;
            double sp = std::sqrt(v.vx * v.vx + v.vy * v.vy);
            if (sp > lim) { v.vx *= lim / sp; v.vy *= lim / sp; }
            v.x += v.vx;
            v.y += v.vy;
        }
        heat *= 0.985;
        dirty = true;
    }

    // ── geometry ──
    void layout() {
        int tc, tr;
        term_size(tc, tr);
        W = std::max(60, tc);
        H = std::max(16, tr);
        PW = W >= 110 ? 42 : W >= 92 ? 36 : 0;
        GW = W - PW;
        GH = H - 2;
    }
    double sx(const Node& n) const { return GW / 2.0 + (n.x - camx) * zoom; }
    double sy(const Node& n) const { return 1 + GH / 2.0 + (n.y - camy) * zoom / 2; }
    void fit_view() {
        if (nodes.empty()) return;
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (auto& n : nodes) { x0 = std::min(x0, n.x); x1 = std::max(x1, n.x); y0 = std::min(y0, n.y); y1 = std::max(y1, n.y); }
        camx = (x0 + x1) / 2;
        camy = (y0 + y1) / 2;
        double zx = (GW - 24) / std::max(1.0, x1 - x0), zy = (GH - 4) * 2 / std::max(1.0, y1 - y0);
        zoom = std::max(0.25, std::min(3.5, std::min(zx, zy)));
        dirty = true;
    }
    void center_sel() {
        if (sel < 0) return;
        camx = nodes[(size_t)sel].x;
        camy = nodes[(size_t)sel].y;
        dirty = true;
    }
    bool is_nb(int i) const {
        if (sel < 0) return false;
        for (int k : nodes[(size_t)sel].nb) if (k == i) return true;
        return false;
    }

    void do_find(const std::string& q) {
        find = q;
        matches.clear();
        if (q.empty()) return;
        for (size_t i = 0; i < nodes.size(); i++)
            if (str::icontains(nodes[i].label, q) || str::icontains(nodes[i].url, q) || str::icontains(style(nodes[i].type).name, q)) matches.insert((int)i);
    }

    // ── drawing ──
    void draw() {
        layout();
        double t = now_s();
        std::vector<Cell> cv((size_t)GW * GH);
        auto at = [&](int x, int y) -> Cell* { return x >= 0 && y >= 0 && x < GW && y < GH ? &cv[(size_t)y * GW + x] : nullptr; };
        // background: a faint dot grid, like a plotting board
        RGB grid{38, 24, 33};
        for (int y = 1; y < GH; y += 3)
            for (int x = 2; x < GW; x += 6)
                if (Cell* c = at(x, y)) { c->g = "\xc2\xb7"; c->f = grid; }
        // braille layer
        int BW = GW * 2, BH = GH * 4;
        std::vector<unsigned char> bits((size_t)GW * GH, 0), prio((size_t)GW * GH, 0);
        std::vector<RGB> bcol((size_t)GW * GH, RGB{0, 0, 0});
        static const unsigned char BIT[4][2] = {{0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};
        auto dot = [&](int x, int y, RGB col, unsigned char p) {
            if (x < 0 || y < 0 || x >= BW || y >= BH) return;
            size_t ci = (size_t)(y / 4) * GW + (size_t)(x / 2);
            bits[ci] |= BIT[y % 4][x % 2];
            if (p >= prio[ci]) { prio[ci] = p; bcol[ci] = col; }
        };
        auto line = [&](double x0, double y0, double x1, double y1, RGB col, unsigned char p, int dash) {
            double dx = x1 - x0, dy = y1 - y0;
            int steps = (int)std::max(std::fabs(dx), std::fabs(dy));
            if (steps > 4000) return;
            for (int s = 0; s <= steps; s++) {
                if (dash && (s / dash) % 2) continue;
                double f = steps ? (double)s / steps : 0;
                dot((int)std::lround(x0 + dx * f), (int)std::lround(y0 + dy * f), col, p);
            }
        };
        auto dx_of = [&](const Node& n) { return sx(n) * 2 + 1; };
        auto dy_of = [&](const Node& n) { return (sy(n) - 1) * 4 + 2; };
        for (auto& e : edges) {
            const Node &a = nodes[(size_t)e.a], &b = nodes[(size_t)e.b];
            bool hot = sel >= 0 && (e.a == sel || e.b == sel);
            bool fm = matches.count(e.a) && matches.count(e.b);
            RGB col = hot ? ACCENT : fm ? WARN : lerp(RGB{58, 40, 52}, style(b.type).col, 0.18);
            double fade = std::min(1.0, std::min(t - a.born, t - b.born) / 0.7);
            if (fade < 1) col = lerp(RGB{20, 12, 16}, col, std::max(0.0, fade));
            line(dx_of(a), dy_of(a), dx_of(b), dy_of(b), col, hot ? 3 : fm ? 2 : 1, str::starts(e.label, "searched") ? 2 : 0);
        }
        // a ping ring around the selection
        if (sel >= 0) {
            const Node& s = nodes[(size_t)sel];
            double ph = std::fmod(t, 2.2) / 2.2;
            double r = 2 + ph * 22;
            RGB col = lerp(ACCENT, RGB{20, 12, 16}, ph);
            int segs = (int)(r * 6.3);
            for (int k = 0; k < segs; k++) {
                double a = k * 6.2832 / segs;
                dot((int)(dx_of(s) + std::cos(a) * r), (int)(dy_of(s) + std::sin(a) * r), col, 0);
            }
        }
        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++) {
                size_t i = (size_t)y * GW + x;
                if (!bits[i]) continue;
                int cp = 0x2800 + bits[i];
                char u[4] = {(char)(0xE0 | (cp >> 12)), (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)), 0};
                cv[i].g = u;
                cv[i].f = bcol[i];
            }
        // signals travelling out of the selection along its links
        if (sel >= 0) {
            const Node& s = nodes[(size_t)sel];
            for (size_t k = 0; k < s.nb.size() && k < 24; k++) {
                const Node& o = nodes[(size_t)s.nb[k]];
                double f = std::fmod(t * 0.55 + k * 0.137, 1.0);
                int x = (int)std::lround(sx(s) + (sx(o) - sx(s)) * f), y = (int)std::lround(sy(s) - 1 + (sy(o) - sy(s)) * f);
                if (Cell* c = at(x, y)) { c->g = "\xe2\x80\xa2"; c->f = WHITE; c->bold = true; }
            }
        }
        // nodes, then labels by importance
        std::vector<char> used((size_t)GW * GH, 0);
        std::vector<int> order;
        for (size_t i = 0; i < nodes.size(); i++) order.push_back((int)i);
        auto rank = [&](int i) {
            const Node& n = nodes[(size_t)i];
            return (i == sel ? 1000 : 0) + (matches.count(i) ? 500 : 0) + (is_nb(i) ? 300 : 0) + (n.root ? 120 : 0) + (int)n.nb.size() * 4;
        };
        std::sort(order.begin(), order.end(), [&](int a, int b) { return rank(a) > rank(b); });
        for (int i : order) {
            const Node& n = nodes[(size_t)i];
            int x = (int)std::lround(sx(n)), y = (int)std::lround(sy(n)) - 1;
            Cell* c = at(x, y);
            if (!c) continue;
            Style st = style(n.type);
            double age = t - n.born;
            RGB col = st.col;
            if (age < 0.9) col = lerp(WHITE, col, std::max(0.0, age / 0.9));
            bool dimmed = !find.empty() && !matches.count(i) && i != sel;
            if (dimmed) col = lerp(col, RGB{30, 20, 26}, 0.7);
            c->g = n.pinned && i != sel ? "\xe2\x97\x8b" : st.glyph;
            c->f = col;
            c->bold = true;
            c->hasb = false;
            if (i == sel) {
                double pulse = 0.5 + 0.5 * std::sin(t * 5);
                RGB b = lerp(DEEP, ACCENT, 0.35 + 0.35 * pulse);
                for (int dx = -1; dx <= 1; dx++)
                    if (Cell* p = at(x + dx, y)) {
                        if (dx) { p->g = " "; }
                        p->b = b;
                        p->hasb = true;
                    }
                c->f = WHITE;
            }
            used[(size_t)y * GW + x] = 1;
        }
        int lab_budget = 400;
        for (int i : order) {
            const Node& n = nodes[(size_t)i];
            bool show = i == sel || matches.count(i) || is_nb(i) || n.root || n.nb.size() >= 3 || zoom >= 2.2 || nodes.size() <= 24;
            if (!show || lab_budget-- <= 0) continue;
            int x = (int)std::lround(sx(n)), y = (int)std::lround(sy(n)) - 1;
            if (y < 0 || y >= GH) continue;
            std::string lbl = short_label(n);
            int maxw = i == sel ? 34 : 22;
            lbl = trunc(lbl, (size_t)maxw);
            auto cp = cps(lbl);
            int len = (int)cp.size();
            int lx = x + 2;
            auto free_at = [&](int x0) {
                if (x0 < 0 || x0 + len > GW) return false;
                for (int k = -1; k <= len; k++)
                    if (x0 + k >= 0 && x0 + k < GW && used[(size_t)y * GW + x0 + k]) return false;
                return true;
            };
            if (i != sel && !free_at(lx)) {
                lx = x - 1 - len;
                if (!free_at(lx)) continue;
            }
            if (i == sel) lx = std::max(0, std::min(lx, GW - len));
            Style st = style(n.type);
            RGB col = i == sel ? WHITE : matches.count(i) ? WARN : is_nb(i) ? lerp(st.col, WHITE, 0.25) : lerp(st.col, RGB{90, 70, 82}, n.root ? 0.2 : 0.55);
            if (!find.empty() && !matches.count(i) && i != sel) col = lerp(col, RGB{30, 20, 26}, 0.6);
            for (int k = 0; k < len; k++)
                if (Cell* c = at(lx + k, y)) {
                    c->g = cp[(size_t)k];
                    c->f = col;
                    c->bold = i == sel || n.root;
                    if (i == sel) { c->hasb = true; c->b = RGB{58, 22, 42}; }
                    used[(size_t)y * GW + lx + k] = 1;
                }
        }
        // compose the screen
        std::string o = "\x1b[H";
        o += header_line();
        auto panel = panel_lines();
        for (int y = 0; y < GH; y++) {
            o += "\x1b[" + std::to_string(y + 2) + ";1H";
            std::string last;
            for (int x = 0; x < GW; x++) {
                Cell& c = cv[(size_t)y * GW + x];
                std::string s = sgr(c.f, c.hasb ? &c.b : nullptr, c.bold);
                if (s != last) { o += s; last = s; }
                o += c.g;
            }
            o += RESET;
            if (PW) o += fit(c("\xe2\x94\x82", RGB{60, 36, 50}) + (y < (int)panel.size() ? panel[(size_t)y] : ""), PW);
        }
        o += "\x1b[" + std::to_string(H) + ";1H" + footer_line();
        if (menu_open) o += menu_overlay();
        if (help) o += help_overlay();
        if (nodes.empty()) o += empty_overlay();
        std::lock_guard<std::mutex> g(OUT_MX);
        fputs(o.c_str(), stdout);
        fflush(stdout);
        dirty = false;
    }

    std::string header_line() {
        std::string l = bgc({26, 12, 20}) + " " + acc("\xe2\x9c\xbf CASE BOARD", true) + bgc({26, 12, 20}) + "  " + wht(trunc(case_name, 40), true) + bgc({26, 12, 20}) +
                        dim("   " + std::to_string(nodes.size()) + " nodes \xc2\xb7 " + std::to_string(edges.size()) + " links \xc2\xb7 " + std::to_string(searches) +
                            (searches == 1 ? " search \xc2\xb7 " : " searches \xc2\xb7 ") + std::to_string(hits_total) + " hits");
        std::string right = heat > 0.05 ? c("\xe2\x97\x8c settling", WARN) : c("\xe2\x97\x8f live", OK);
        int pad = W - (int)vlen(l) - (int)vlen(right) - 2;
        return fit(l + bgc({26, 12, 20}) + std::string((size_t)std::max(1, pad), ' ') + right + bgc({26, 12, 20}) + "  ", W);
    }
    std::string footer_line() {
        std::string l;
        if (!msg.empty() && now_s() < msg_until) l = " " + acc("\xe2\x96\xb8 ", true) + wht(msg);
        else if (!find.empty()) l = " " + c("\xe2\x8c\x95 " + find, WARN, true) + dim("  " + std::to_string(matches.size()) + " match" + (matches.size() == 1 ? "" : "es") + " \xc2\xb7 n next \xc2\xb7 Esc clear");
        else
            l = " " + acc("Enter", true) + dim(" search it  ") + acc("\xe2\x86\x90\xe2\x86\x91\xe2\x86\x93\xe2\x86\x92", true) + dim(" move  ") + acc("o", true) + dim(" open  ") +
                acc("a", true) + dim(" note  ") + acc("/", true) + dim(" find  ") + acc("Tab", true) + dim(" panel  ") + acc("f", true) + dim(" fit  ") + acc("p", true) +
                dim(" pin  ") + acc("h", true) + dim(" hide  ") + acc("e", true) + dim(" report  ") + acc("?", true) + dim(" keys  ") + acc("q", true) + dim(" back");
        return fit(bgc({18, 9, 14}) + l, W);
    }

    std::vector<int> sources_of(int i) {
        std::vector<int> out;
        const Node& n = nodes[(size_t)i];
        for (size_t r = 0; r < results.size(); r++) {
            auto& R = *results[r];
            bool hit = report::type_of(R.kind, R.target) + ":" + str::lower(str::trim(R.target)) == n.id;
            if (!hit && n.label.size() >= 3)
                for (auto& f : R.findings)
                    if (str::icontains(f.value, n.label) || (!n.url.empty() && f.url == n.url)) { hit = true; break; }
            if (hit) out.push_back((int)r);
        }
        return out;
    }

    std::vector<std::string> panel_lines() {
        panel_rows.clear();
        std::vector<std::string> L;
        int w = PW - 3;
        auto add = [&](const std::string& s) { L.push_back(" " + s); };
        // tabs
        const char* T[3] = {"Node", "Timeline", "Notes"};
        std::string tabs;
        for (int k = 0; k < 3; k++)
            tabs += k == tab ? bgc({90, 30, 62}) + wht(std::string(" ") + T[k] + " ", true) + RESET + " " : dim(std::string(" ") + T[k] + " ") + " ";
        add(tabs);
        panel_rows[2] = {3, 0};
        {
            std::string bar;
            for (int k = 0; k < w; k++) bar += "\xe2\x94\x80";
            add(faint(bar));
        }
        int row0 = 2;   // screen row (1-based) of panel line 0 is row0; L[k] is screen row k+2
        auto screen_row = [&]() { return (int)L.size() + row0; };
        if (tab == 0) {
            if (sel < 0 || sel >= (int)nodes.size()) { add(dim("No node selected.")); return L; }
            const Node& n = nodes[(size_t)sel];
            Style st = style(n.type);
            add(c(std::string(st.glyph) + " " + str::upper(st.name), st.col, true) + (n.root ? dim("  \xc2\xb7 searched") : "") + (n.pinned ? dim("  \xc2\xb7 pinned") : ""));
            for (auto& l : wrap(n.label, w)) add(wht(l, true));
            if (!n.url.empty() && n.url != n.label) add(href(n.url, faint(trunc(n.url, (size_t)w))));
            add("");
            auto gi = groups.find(n.id);
            if (gi != groups.end()) {   // a folded batch: list what is inside
                add(dim("Enter / double-click ") + acc("opens them on the board", true));
                add("");
                add(acc("\xe2\x96\xb8 ", true) + wht("INSIDE", true) + dim("  " + std::to_string(gi->second.members.size())));
                Style ms = style(gi->second.type);
                int room = std::max(3, GH - (int)L.size() - 2);
                for (size_t k = 0; k < gi->second.members.size() && (int)k < room; k++)
                    add(c(ms.glyph, ms.col) + " " + c(trunc(gi->second.members[k], (size_t)w - 2), TEXT));
                if ((int)gi->second.members.size() > room) add(faint("  +" + std::to_string(gi->second.members.size() - (size_t)room) + " more"));
                return L;
            }
            auto P = pivots_for(n.type);
            add(dim("Enter ") + acc(P[0].label, true) + dim(P.size() > 1 ? "  +" + std::to_string(P.size() - 1) + " more" : ""));
            add("");
            add(acc("\xe2\x96\xb8 ", true) + wht("CONNECTIONS", true) + dim("  " + std::to_string(n.nb.size())));
            int room = GH - (int)L.size() - 9;
            int shown = 0;
            for (size_t k = 0; k < n.nb.size() && shown < std::max(3, room); k++, shown++) {
                const Node& o = nodes[(size_t)n.nb[k]];
                Style os = style(o.type);
                panel_rows[screen_row()] = {1, n.nb[k]};
                add(c(os.glyph, os.col) + " " + c(trunc(short_label(o), (size_t)std::max(8, w - 16)), TEXT) + " " + faint(trunc(n.rel[k], 13)));
            }
            if ((int)n.nb.size() > shown) add(faint("  +" + std::to_string(n.nb.size() - shown) + " more"));
            auto src = sources_of(sel);
            if (!src.empty()) {
                add("");
                add(acc("\xe2\x96\xb8 ", true) + wht("FOUND IN", true));
                for (size_t k = 0; k < src.size() && k < 4; k++) {
                    auto& R = *results[(size_t)src[k]];
                    panel_rows[screen_row()] = {2, src[k]};
                    add(faint(hhmm(R.time)) + " " + acc(trunc(mod::title_of(R.kind), 12)) + " " + c(trunc(R.target, (size_t)std::max(6, w - 20)), TEXT));
                }
            }
            std::vector<const Note*> mine;
            for (auto& nt : notes) if (nt.node == n.id) mine.push_back(&nt);
            if (!mine.empty()) {
                add("");
                add(acc("\xe2\x96\xb8 ", true) + wht("NOTES", true));
                for (auto* nt : mine)
                    for (auto& l : wrap(nt->text, w - 2)) add(c("\xe2\x9d\x9d ", WARN) + c(l, TEXT));
            }
        } else if (tab == 1) {
            if (results.empty()) { add(dim("No searches in this case yet.")); return L; }
            add(dim("Newest first \xc2\xb7 \xe2\x86\x91\xe2\x86\x93 pick \xc2\xb7 Enter replay"));
            int n = (int)results.size();
            tl_sel = std::max(0, std::min(tl_sel, n - 1));
            int vis = GH - (int)L.size() - 1;
            if (tl_sel < list_top) list_top = tl_sel;
            if (tl_sel >= list_top + vis / 2) list_top = tl_sel - vis / 2 + 1;
            list_top = std::max(0, list_top);
            std::string lastday;
            for (int k = list_top; k < n && (int)L.size() < GH - 1; k++) {
                auto& R = *results[(size_t)(n - 1 - k)];
                if (day(R.time) != lastday) { lastday = day(R.time); add(faint("\xe2\x94\x80\xe2\x94\x80 " + lastday)); }
                bool on = k == tl_sel;
                std::string dotc = on ? c("\xe2\x97\x8f", ACCENT, true) : c("\xe2\x97\x8b", DIM);
                panel_rows[screen_row()] = {2, n - 1 - k};
                std::string row = dotc + " " + faint(hhmm(R.time)) + " " + (on ? wht(pad(trunc(mod::title_of(R.kind), 11), 11), true) : acc(pad(trunc(mod::title_of(R.kind), 11), 11))) + " " +
                                  c(std::to_string(R.hits), R.hits ? OK : DIM);
                add(on ? on_bg(row, {48, 18, 34}, w) : row);
                panel_rows[screen_row()] = {2, n - 1 - k};
                add("  " + c("\xe2\x94\x82 ", RGB{70, 40, 58}) + c(trunc(R.target, (size_t)w - 4), on ? WHITE : TEXT));
            }
        } else {
            add(dim("a note on the node · A note on the case"));
            if (notes.empty()) { add(""); add(dim("No notes yet.")); return L; }
            for (int k = (int)notes.size() - 1; k >= 0 && (int)L.size() < GH - 2; k--) {
                auto& nt = notes[(size_t)k];
                add("");
                std::string about = "case";
                auto it = idx.find(nt.node);
                if (it != idx.end()) {
                    const Node& nn = nodes[(size_t)it->second];
                    about = std::string(style(nn.type).glyph) + " " + nn.label;
                    panel_rows[screen_row()] = {1, it->second};
                }
                add(faint(day(nt.time) + " " + hhmm(nt.time)) + "  " + acc(trunc(about, (size_t)w - 18)));
                for (auto& l : wrap(nt.text, w - 2)) add(c("\xe2\x9d\x9d ", WARN) + c(l, TEXT));
            }
        }
        return L;
    }

    std::string box_at(int x, int y, int w, const std::vector<std::string>& rows, const std::string& title) {
        std::string o;
        std::string bar;
        for (int k = 0; k < w - 2; k++) bar += "\xe2\x94\x80";
        RGB bc = ACCENT, bg{20, 10, 16};
        std::string t = title.empty() ? bar : "\xe2\x94\x80 " + title + " " + bar.substr(0, (size_t)std::max(0, w - 5 - (int)vlen(title)) * 3);
        o += "\x1b[" + std::to_string(y) + ";" + std::to_string(x) + "H" + bgc(bg) + c("\xe2\x95\xad" + t + "\xe2\x95\xae", bc);
        for (size_t k = 0; k < rows.size(); k++)
            o += "\x1b[" + std::to_string(y + 1 + (int)k) + ";" + std::to_string(x) + "H" + bgc(bg) + c("\xe2\x94\x82", bc) + on_bg(rows[k], bg, w - 2) + bgc(bg) + c("\xe2\x94\x82", bc);
        o += "\x1b[" + std::to_string(y + 1 + (int)rows.size()) + ";" + std::to_string(x) + "H" + bgc(bg) + c("\xe2\x95\xb0" + bar + "\xe2\x95\xaf", bc) + RESET;
        return o;
    }
    std::string menu_overlay() {
        if (sel < 0) return "";
        const Node& n = nodes[(size_t)sel];
        std::vector<std::string> rows;
        rows.push_back(" " + c(std::string(style(n.type).glyph) + " ", style(n.type).col) + wht(trunc(n.type == "account" && !n.url.empty() ? n.url : n.label, 40), true));
        rows.push_back("");
        for (size_t k = 0; k < menu.size(); k++) {
            bool on = (int)k == menu_sel;
            std::string r = " " + acc(std::to_string(k + 1), true) + "  " + (on ? wht(pad(menu[k].label, 18), true) : c(pad(menu[k].label, 18), TEXT)) + faint(menu[k].desc);
            rows.push_back(on ? on_bg(r, {70, 24, 50}, 56) : r);
        }
        rows.push_back("");
        rows.push_back(" " + dim("Enter / number search  \xc2\xb7  Esc cancel"));
        int w = 58;
        int x = std::max(2, std::min(GW - w, (int)sx(n) - w / 2)), y = std::max(2, std::min(H - (int)rows.size() - 3, (int)sy(n) + 2));
        menu_x = x;
        menu_y = y;
        return box_at(x, y, w, rows, "Search this with");
    }
    std::string help_overlay() {
        std::vector<std::pair<std::string, std::string>> K = {
            {"Enter / double-click", "search the node with a module"}, {"\xe2\x86\x90\xe2\x86\x91\xe2\x86\x93\xe2\x86\x92", "jump to the nearest node that way"},
            {"click / drag", "select / move a node (it stays put)"}, {"drag background", "pan  \xc2\xb7  wheel zooms  \xc2\xb7  + - zoom"},
            {"f  c", "fit everything  \xc2\xb7  centre the selection"}, {"Tab", "Node \xc2\xb7 Timeline \xc2\xb7 Notes"},
            {"o", "open the node's link in the browser"}, {"a  A", "note on the node  \xc2\xb7  note on the case"},
            {"/  n", "find nodes  \xc2\xb7  next match"}, {"p  h  u", "pin  \xc2\xb7  hide  \xc2\xb7  unhide all"}, {"g", "fold opened groups back up"},
            {"r", "replay a search (Timeline)"}, {"Space", "shake the layout"}, {"e", "HTML report of the whole case"}, {"q  Esc", "back"}};
        std::vector<std::string> rows;
        for (auto& [k, v] : K) rows.push_back(" " + acc(pad(k, 22), true) + c(v, TEXT));
        rows.push_back("");
        rows.push_back(" " + dim("any key closes this"));
        int w = 66;
        return box_at(std::max(1, (W - w) / 2), std::max(2, (H - (int)rows.size()) / 2 - 1), w, rows, "Case board keys");
    }
    std::string empty_overlay() {
        std::vector<std::string> rows = {"", "  " + wht("This case is empty.", true), "",
                                         "  " + c("Search anything from the home screen: usernames,", TEXT),
                                         "  " + c("emails, domains, IPs, phone numbers. Every result", TEXT),
                                         "  " + c("lands here and links up with the rest.", TEXT), "",
                                         "  " + dim("q back \xc2\xb7 A add a note to the case"), ""};
        int w = 56;
        return box_at(std::max(1, (GW - w) / 2), std::max(2, (H - 11) / 2), w, rows, case_name);
    }

    // ── interaction ──
    int hit(int mx, int my) {   // 0-based screen cell → node
        int best = -1, bd = 1 << 30;
        for (size_t i = 0; i < nodes.size(); i++) {
            int x = (int)std::lround(sx(nodes[i])), y = (int)std::lround(sy(nodes[i]));
            if (y != my) continue;
            int d = std::abs(mx - x);
            int lab = (int)std::min<size_t>(cps(short_label(nodes[i])).size(), 22);
            if (mx > x && mx <= x + 1 + lab) d = std::min(d, 2);
            if (d <= 2 && d < bd) { bd = d; best = (int)i; }
        }
        return best;
    }
    void move_dir(int ddx, int ddy) {
        if (nodes.empty()) return;
        if (sel < 0) { sel = 0; return; }
        const Node& s = nodes[(size_t)sel];
        int best = -1;
        double bs = 1e18;
        for (size_t i = 0; i < nodes.size(); i++) {
            if ((int)i == sel) continue;
            double vx = nodes[i].x - s.x, vy = nodes[i].y - s.y;
            double along = vx * ddx + vy * ddy, perp = std::fabs(vx * ddy - vy * ddx);
            if (along <= 0.01 || perp > along * 1.8) continue;
            double score = along + perp * 2.2;
            if (score < bs) { bs = score; best = (int)i; }
        }
        if (best >= 0) {
            sel = best;
            double x = sx(nodes[(size_t)sel]), y = sy(nodes[(size_t)sel]);
            if (x < 4 || x > GW - 20 || y < 3 || y > GH - 1) center_sel();
        }
        dirty = true;
    }
    // open a group onto the board, or fold everything back up
    void expand(int i) {
        auto it = groups.find(nodes[(size_t)i].id);
        if (it == groups.end()) return;
        std::string key = it->first.substr(6), parent = it->second.parent;
        size_t n = it->second.members.size();
        expanded.insert(key);
        sel = -1;
        load(parent);
        auto p = idx.find(parent);
        if (p != idx.end()) { sel = p->second; center_sel(); }
        heat = 1;
        say("Opened " + std::to_string(n) + " " + style(it->second.type).name + "s \xc2\xb7 g folds them back");
    }
    void regroup() {
        if (expanded.empty()) { say("Nothing is unfolded"); return; }
        expanded.clear();
        load();
        heat = std::max(heat, 0.5);
        say("Folded the big groups back up");
    }
    void open_menu() {
        if (sel < 0) return;
        if (nodes[(size_t)sel].type == "group") { expand(sel); return; }
        menu = pivots_for(nodes[(size_t)sel].type);
        menu_sel = 0;
        menu_open = 1;
        dirty = true;
    }
    std::string ask_line(HANDLE hin, DWORD mode, const std::string& prompt) {
        SetConsoleMode(hin, mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
        std::string p = "\x1b[" + std::to_string(H) + ";1H" + bgc({30, 12, 22}) + "\x1b[2K " + acc(prompt, true) + bgc({30, 12, 22}) + dim(" \xe2\x96\xb8 ") + bgc({30, 12, 22}) + fg(WHITE) + "\x1b[?25h";
        {
            std::lock_guard<std::mutex> g(OUT_MX);
            fputs(p.c_str(), stdout);
            fflush(stdout);
        }
        std::string q = str::trim(read_line());
        fputs((std::string(RESET) + "\x1b[?25l").c_str(), stdout);
        SetConsoleMode(hin, mode);
        dirty = true;
        return q;
    }
};

}  // namespace

void board(RunFn run, ReplayFn replay) {
    if (!console_input()) return;
    Board B;
    B.run = std::move(run);
    B.replay = std::move(replay);
    B.layout();
    B.load();
    bool any_saved;
    {
        std::lock_guard<std::mutex> lk(mx());
        any_saved = !cur().pos.empty();
    }
    B.heat = any_saved ? 0.25 : 1.0;
    // a fresh case blooms from the middle; let the layout open up a little before fitting
    if (!any_saved) for (int k = 0; k < 60; k++) B.step();
    B.fit_view();
    if (!any_saved) B.heat = 0.8;

    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    GetConsoleMode(hin, &old);
    DWORD mode = ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT;
    auto enter = [&] {
        SetConsoleMode(hin, mode);
        fputs("\x1b[?1049h\x1b[?25l\x1b[2J", stdout);
        fflush(stdout);
    };
    auto leave = [&] {
        fputs("\x1b[0m\x1b[?25h\x1b[?1049l", stdout);
        fflush(stdout);
        SetConsoleMode(hin, old);
    };
    // search the selected node with menu entry k: the console shows the search, then the board
    // comes back and whatever it found blooms out of that node
    auto pivot = [&](int k) {
        B.menu_open = 0;
        if (B.sel < 0 || k < 0 || k >= (int)B.menu.size()) return;
        const Node n0 = B.nodes[(size_t)B.sel];
        std::string target = n0.type == "account" && !n0.url.empty() ? n0.url : n0.label;
        std::string kind = B.menu[(size_t)k].kind;
        B.save_layout();
        save();
        leave();
        size_t before = B.nodes.size();
        try {
            B.run(kind, target, n0.id, n0.label);
        } catch (Back&) {
        }
        ui::CANCEL = false;
        enter();
        B.load(n0.id);
        int grown = (int)B.nodes.size() - (int)before;
        B.heat = grown > 0 ? 0.9 : 0.2;
        B.say(grown > 0 ? "+" + std::to_string(grown) + " new node" + (grown == 1 ? "" : "s") + " from " + mod::title_of(kind)
                        : mod::title_of(kind) + " found nothing new to link");
    };
    enter();
    double last = 0, settle_save = 0;
    bool quit = false;
    while (!quit) {
        double t = now_s();
        bool anim = B.heat > 0.02;
        if (anim) B.step();
        if (anim && B.heat <= 0.02 && settle_save == 0) settle_save = t;
        double gap = anim ? 0.04 : 0.09;   // the ping ring keeps moving even when the layout is still
        if (B.dirty || t - last > gap) { B.draw(); last = now_s(); }
        if (settle_save && t - settle_save > 0.2) { B.save_layout(); save(); settle_save = 0; }
        if (WaitForSingleObject(hin, anim ? 15 : 40) != WAIT_OBJECT_0) continue;
        INPUT_RECORD recs[64];
        DWORD got = 0;
        if (!ReadConsoleInputW(hin, recs, 64, &got)) break;
        for (DWORD i = 0; i < got && !quit; i++) {
            auto& r = recs[i];
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) { fputs("\x1b[2J", stdout); B.dirty = true; continue; }
            if (r.EventType == MOUSE_EVENT) {
                auto& m = r.Event.MouseEvent;
                int mx = m.dwMousePosition.X, my = m.dwMousePosition.Y;
                bool left = m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED;
                if (B.help) { if (left && m.dwEventFlags == 0) B.help = false; B.dirty = true; continue; }
                if (B.menu_open) {
                    if (m.dwEventFlags == MOUSE_MOVED || (m.dwEventFlags == 0 && left)) {
                        int k = my + 1 - (B.menu_y + 3);   // 1-based screen row of the first module line
                        bool inside = mx + 1 >= B.menu_x && mx + 1 < B.menu_x + 58 && k >= 0 && k < (int)B.menu.size();
                        if (inside && B.menu_sel != k) { B.menu_sel = k; B.dirty = true; }
                        if (m.dwEventFlags == 0) {
                            if (inside) pivot(k);
                            else B.menu_open = 0;
                        }
                    }
                    B.dirty = true;
                    continue;
                }
                if (m.dwEventFlags == MOUSE_WHEELED) {
                    if (mx < B.GW) {
                        double f = (short)HIWORD(m.dwButtonState) > 0 ? 1.18 : 1 / 1.18;
                        double wx = B.camx + (mx - B.GW / 2.0) / B.zoom, wy = B.camy + (my - 1 - B.GH / 2.0) * 2 / B.zoom;
                        B.zoom = std::max(0.2, std::min(9.0, B.zoom * f));
                        B.camx = wx - (mx - B.GW / 2.0) / B.zoom;
                        B.camy = wy - (my - 1 - B.GH / 2.0) * 2 / B.zoom;
                    } else if (B.tab == 1) B.tl_sel += (short)HIWORD(m.dwButtonState) > 0 ? -1 : 1;
                    B.dirty = true;
                    continue;
                }
                if (m.dwEventFlags == DOUBLE_CLICK && left && mx < B.GW) {
                    int h = B.hit(mx, my);
                    if (h >= 0) { B.sel = h; B.open_menu(); }
                    continue;
                }
                if (m.dwEventFlags == 0 && left) {   // press
                    if (mx >= B.GW) {
                        auto it = B.panel_rows.find(my + 1);
                        if (my == 1) {   // the tab strip
                            int x = mx - B.GW - 2;
                            B.tab = x < 7 ? 0 : x < 18 ? 1 : 2;
                        } else if (it != B.panel_rows.end()) {
                            if (it->second.first == 1) { B.sel = it->second.second; B.center_sel(); }
                            else if (it->second.first == 2) {
                                int ri = it->second.second;
                                B.tab = 1;
                                B.tl_sel = (int)B.results.size() - 1 - ri;
                                auto& R = *B.results[(size_t)ri];
                                auto f = B.idx.find(report::type_of(R.kind, R.target) + ":" + str::lower(str::trim(R.target)));
                                if (f != B.idx.end()) { B.sel = f->second; B.center_sel(); }
                            }
                        }
                        B.dirty = true;
                        continue;
                    }
                    int h = B.hit(mx, my);
                    B.moved = false;
                    if (h >= 0) { B.sel = h; B.drag = h; }
                    else { B.panning = true; B.px0 = mx; B.py0 = my; B.cx0 = B.camx; B.cy0 = B.camy; }
                    B.dirty = true;
                    continue;
                }
                if (m.dwEventFlags == MOUSE_MOVED) {
                    if (left && B.drag >= 0) {
                        Node& n = B.nodes[(size_t)B.drag];
                        n.x = B.camx + (mx - B.GW / 2.0) / B.zoom;
                        n.y = B.camy + (my - 1 - B.GH / 2.0) * 2 / B.zoom;
                        n.vx = n.vy = 0;
                        B.moved = true;
                        B.heat = std::max(B.heat, 0.35);
                        B.dirty = true;
                    } else if (left && B.panning) {
                        B.camx = B.cx0 - (mx - B.px0) / B.zoom;
                        B.camy = B.cy0 - (my - B.py0) * 2 / B.zoom;
                        B.dirty = true;
                    } else if (!left && (B.drag >= 0 || B.panning)) {
                        if (B.drag >= 0 && B.moved) { B.nodes[(size_t)B.drag].pinned = true; B.save_layout(); save(); }
                        B.drag = -1;
                        B.panning = false;
                    }
                    continue;
                }
                if (!left && (B.drag >= 0 || B.panning)) {
                    if (B.drag >= 0 && B.moved) { B.nodes[(size_t)B.drag].pinned = true; B.save_layout(); save(); }
                    B.drag = -1;
                    B.panning = false;
                }
                continue;
            }
            if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
            WORD vk = r.Event.KeyEvent.wVirtualKeyCode;
            wchar_t ch = r.Event.KeyEvent.uChar.UnicodeChar;
            B.dirty = true;
            if (B.help) { B.help = false; continue; }
            if (B.menu_open) {
                int n = (int)B.menu.size();
                if (vk == VK_ESCAPE || ch == L'q') B.menu_open = 0;
                else if (vk == VK_UP) B.menu_sel = (B.menu_sel + n - 1) % n;
                else if (vk == VK_DOWN) B.menu_sel = (B.menu_sel + 1) % n;
                else if (vk == VK_RETURN || (ch >= L'1' && ch <= L'9' && ch - L'1' < n)) pivot(vk == VK_RETURN ? B.menu_sel : ch - L'1');
                continue;
            }
            if (ch == L'q' || ch == L'Q' || ch == 3) { quit = true; break; }
            if (vk == VK_ESCAPE) {
                if (!B.find.empty()) { B.find.clear(); B.matches.clear(); }
                else quit = true;
                continue;
            }
            if (vk == VK_TAB) { B.tab = (B.tab + 1) % 3; continue; }
            if (B.tab == 1 && (vk == VK_UP || vk == VK_DOWN || vk == VK_RETURN || ch == L'r')) {
                int n = (int)B.results.size();
                if (!n) continue;
                if (vk == VK_UP) B.tl_sel--;
                else if (vk == VK_DOWN) B.tl_sel++;
                B.tl_sel = std::max(0, std::min(B.tl_sel, n - 1));
                auto& R = *B.results[(size_t)(n - 1 - B.tl_sel)];
                auto f = B.idx.find(report::type_of(R.kind, R.target) + ":" + str::lower(str::trim(R.target)));
                if (f != B.idx.end()) { B.sel = f->second; B.center_sel(); }
                if (vk == VK_RETURN || ch == L'r') {
                    leave();
                    try { clear(); B.replay(R); } catch (Back&) {}
                    enter();
                }
                continue;
            }
            if (vk == VK_LEFT) B.move_dir(-1, 0);
            else if (vk == VK_RIGHT) B.move_dir(1, 0);
            else if (vk == VK_UP) B.move_dir(0, -1);
            else if (vk == VK_DOWN) B.move_dir(0, 1);
            else if (vk == VK_RETURN) B.open_menu();
            else if (ch == L'?') B.help = true;
            else if (ch == L'f') B.fit_view();
            else if (ch == L'g') B.regroup();
            else if (ch == L'c') B.center_sel();
            else if (ch == L'+' || ch == L'=') B.zoom = std::min(9.0, B.zoom * 1.2);
            else if (ch == L'-') B.zoom = std::max(0.2, B.zoom / 1.2);
            else if (ch == L' ') {
                std::uniform_real_distribution<double> U(-1, 1);
                for (auto& n : B.nodes) if (!n.pinned) { n.vx += U(B.rng) * 1.5; n.vy += U(B.rng) * 1.5; }
                B.heat = 1;
            } else if (ch == L'o' && B.sel >= 0) {
                const Node& n = B.nodes[(size_t)B.sel];
                std::string u = !n.url.empty() ? n.url : n.type == "domain" || n.type == "dns" ? "https://" + n.label : n.type == "url" ? n.label : "";
                if (n.type == "location") u = "https://earth.google.com/web/search/" + str::urlenc(n.label);
                if (u.empty()) B.say("This node has no link to open — press Enter to search it");
                else { fsx::open_url(u); B.say("Opened " + trunc(u, 60)); }
            } else if ((ch == L'a' || ch == L'A') && (ch == L'A' || B.sel >= 0)) {
                std::string node = ch == L'A' ? "" : B.nodes[(size_t)B.sel].id;
                std::string text = B.ask_line(hin, mode, ch == L'A' ? "Note on the case" : "Note on " + trunc(B.nodes[(size_t)B.sel].label, 30));
                if (!text.empty()) {
                    note(node, text);
                    B.load();
                    B.say("Note saved");
                }
            } else if (ch == L'/') {
                std::string q = B.ask_line(hin, mode, "Find");
                B.do_find(q);
                if (!B.matches.empty()) { B.sel = *B.matches.begin(); B.center_sel(); }
                else if (!q.empty()) B.say("Nothing on the board matches \"" + q + "\"");
            } else if (ch == L'n' && !B.matches.empty()) {
                auto it = B.matches.upper_bound(B.sel);
                B.sel = it == B.matches.end() ? *B.matches.begin() : *it;
                B.center_sel();
            } else if (ch == L'p' && B.sel >= 0) {
                Node& n = B.nodes[(size_t)B.sel];
                n.pinned = !n.pinned;
                B.save_layout();
                save();
                B.say(n.pinned ? "Pinned: it stays where it is" : "Unpinned");
            } else if (ch == L'h' && B.sel >= 0) {
                std::string id = B.nodes[(size_t)B.sel].id, lbl = B.nodes[(size_t)B.sel].label;
                B.save_layout();
                {
                    std::lock_guard<std::mutex> lk(mx());
                    cur().hidden.insert(id);
                }
                save();
                B.sel = -1;
                B.load();
                B.say("Hid " + trunc(lbl, 40) + " \xc2\xb7 u shows hidden nodes again");
            } else if (ch == L'u') {
                size_t n;
                {
                    std::lock_guard<std::mutex> lk(mx());
                    n = cur().hidden.size();
                    cur().hidden.clear();
                }
                save();
                B.load();
                B.heat = std::max(B.heat, 0.4);
                B.say(n ? "Showing " + std::to_string(n) + " hidden node" + (n == 1 ? "" : "s") + " again" : "Nothing is hidden");
            } else if (ch == L'e') {
                std::vector<ResultPtr> rs;
                std::vector<report::Link> lk;
                std::string nm;
                {
                    std::lock_guard<std::mutex> g(mx());
                    rs = cur().results;
                    lk = cur().links;
                }
                if (rs.empty()) B.say("Nothing to report yet");
                else {
                    auto p = report::save(rs, lk, CONF.reports);
                    fsx::open_url(p.first);
                    B.say("Report saved and opened: " + fsx::basename(p.first));
                }
            }
        }
    }
    B.save_layout();
    save();
    leave();
}

}  // namespace cases
