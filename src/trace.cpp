// ReconX 5.3: Identity trace, a recursive lookup engine.
//
// How engines like this work (SpiderFoot's event bus, Maltego transforms, Maigret's recursive search, the
// "identity trace" panels): every lookup is a function from one typed identifier (email, username, domain, IP …)
// to new typed identifiers. The engine keeps a graph, puts each new identifier in a queue, and runs the lookups
// that fit its type until it runs out of new identifiers, depth or budget. Two things keep it useful instead of
// exploding: deduplication (an identifier is looked up once, however many paths reach it) and confidence (each
// hop multiplies a trust weight, so guesses and weak matches are shown but not followed). Here every hop also
// writes what it found into the local ReconX Database, and the database is asked whether an identifier was
// seen in earlier searches, which links today's trace to past ones.
#include "common.hpp"
#include "modules.hpp"
#include "vault.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <future>
#include <map>
#include <set>

using namespace ui;

namespace mod {
namespace m5 {
std::string kind_of(const std::string& t);
std::string summary_line(const std::string& key, const Result& r);
}

namespace {

struct Node {
    int id = 0, parent = -1, depth = 0;
    std::string kind, value, via, how;
    double conf = 1.0;
    bool expand = true, ran = false;
    std::vector<std::string> lines;   // what its lookups found, in plain words
    int hits = 0, facts = 0;
    std::vector<std::string> mods;
    std::vector<vault::Seen> before;
};
struct Edge { int from, to; std::string via, how; double w; };

std::vector<std::string> plan(const std::string& kind, int depth) {
    if (depth == 0) {
        if (kind == "email") return {"email", "breaches"};
        if (kind == "username") return {"username", "roblox", "minecraft", "tiktok", "activity"};
        if (kind == "domain") return {"domain", "breaches"};
        if (kind == "name") return {"name"};
    }
    if (kind == "email") return {"email"};
    if (kind == "username") return {"activity", "roblox"};
    if (kind == "discord" || kind == "domain" || kind == "ip" || kind == "phone" || kind == "roblox" || kind == "minecraft" ||
        kind == "tiktok" || kind == "steam" || kind == "vin")
        return {kind};
    return {};
}

// How much an identifier found in this part of a result can be trusted to belong to the same person.
double weight(const Finding& f) {
    std::string s = str::lower(f.section), k = str::lower(f.key);
    for (const char* bad : {"to try", "variant", "pivot", "footprint", "report", "lead "})
        if (str::contains(s, bad)) return 0;
    if (str::contains(k, "old username") || str::contains(s, "past") || str::contains(k, "previous")) return 0.9;
    if (str::contains(s, "offline intel")) return f.hit ? 0.9 : 0;   // Wikidata lists these as the same person's official accounts
    if (str::contains(k, "github account")) return 0.85;
    if (f.tone == "bad") return 0.3;
    if (str::contains(s, "lead") || str::contains(s, "linked") || str::contains(s, "identity") || str::contains(s, "contacts")) return 0.75;
    if (str::contains(s, "notable")) return 0.7;
    if (str::contains(s, "developers") || str::contains(s, "researchers")) return 0.45;
    if (str::contains(s, "public code")) return f.hit ? 0.8 : 0.4;   // commits: only the account with the most commits is marked as a hit
    return 0.6;
}

// IDs and tokens that sit in profile links (channel IDs, share codes) are not usernames anyone uses
bool looks_random(const std::string& v) {
    if (v.size() < 8 || str::is_digits(v)) return false;
    int up = 0, lo = 0, sw = 0;
    for (size_t i = 0; i < v.size(); i++) {
        bool u = isupper((unsigned char)v[i]), l = islower((unsigned char)v[i]);
        up += u; lo += l;
        if (i && (u && islower((unsigned char)v[i - 1]))) sw++;
    }
    return up >= 4 && lo >= 3 && sw >= 3;
}

const char* kind_word(const std::string& k) {
    return k == "email" ? "Email" : k == "username" ? "Username" : k == "domain" ? "Domain" : k == "ip" ? "IP" : k == "phone" ? "Phone"
         : k == "discord" ? "Discord" : k == "roblox" ? "Roblox" : k == "minecraft" ? "Minecraft" : k == "tiktok" ? "TikTok"
         : k == "steam" ? "Steam" : k == "name" ? "Name" : "Identifier";
}

}   // namespace

ResultPtr trace(const std::string& in, const Opt& opt) {
    auto t0 = std::chrono::steady_clock::now();
    long long started = (long long)std::time(nullptr);
    std::string t = str::trim(in);
    auto res = std::make_shared<Result>("trace", t);
    std::string kind = m5::kind_of(t);
    banner("Identity trace", t, "recursive: lookups → new identifiers → their lookups, with confidence and sources");
    const int MAX_DEPTH = 2, MAX_RUNS = 16, PER_NODE = 8;
    const double FOLLOW = 0.45;
    Opt sub = opt;
    sub.interactive = false;

    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::map<std::string, int> index;   // kind:value → node
    auto norm = [](const std::string& k, const std::string& v) { return k + ":" + str::lower(str::trim(v)); };
    nodes.push_back({});
    nodes[0].kind = kind; nodes[0].value = t; nodes[0].how = "start";
    index[norm(kind, t)] = 0;

    auto add = [&](int from, const std::string& k, const std::string& v, double w, const std::string& via, const std::string& how, bool expand) {
        std::string key = norm(k, v);
        double c = nodes[from].conf * w;
        auto it = index.find(key);
        if (it != index.end()) {   // reached again by another path: independent evidence makes it stronger
            int id = it->second;
            if (id == from) return;
            for (auto& e : edges) if (e.from == from && e.to == id) return;
            edges.push_back({from, id, via, how, w});
            if (id != 0) nodes[id].conf = std::min(0.99, 1 - (1 - nodes[id].conf) * (1 - c));
            return;
        }
        Node n;
        n.id = (int)nodes.size(); n.parent = from; n.depth = nodes[from].depth + 1;
        n.kind = k; n.value = v; n.via = via; n.how = how; n.conf = c; n.expand = expand;
        index[key] = n.id;
        nodes.push_back(n);
        edges.push_back({from, n.id, via, how, w});
    };

    int runs = 0;
    std::vector<std::pair<std::string, ResultPtr>> root_parts;
    for (int depth = 0; depth <= MAX_DEPTH; depth++) {
        std::vector<int> todo;
        for (auto& n : nodes)
            if (n.depth == depth && !n.ran && n.expand && (n.id == 0 || n.conf >= FOLLOW) && !plan(n.kind, depth).empty()) todo.push_back(n.id);
        std::sort(todo.begin(), todo.end(), [&](int a, int b) { return nodes[a].conf > nodes[b].conf; });
        if (depth > 0 && (int)todo.size() > MAX_RUNS - runs) todo.resize(std::max(0, MAX_RUNS - runs));
        if (todo.empty()) break;
        runs += depth > 0 ? (int)todo.size() : 0;
        std::vector<std::future<std::vector<std::pair<std::string, ResultPtr>>>> fut;
        {
            Spinner sp("round " + std::to_string(depth + 1) + ": " + std::to_string(todo.size()) + " identifier" + (todo.size() == 1 ? "" : "s"));
            for (int id : todo) {
                std::string v = nodes[id].value;
                auto mods = plan(nodes[id].kind, depth);
                fut.push_back(std::async(std::launch::async, [v, mods, sub]() {
                    std::vector<std::future<ResultPtr>> f2;
                    for (auto& k : mods)
                        f2.push_back(std::async(std::launch::async, [k, v, sub]() -> ResultPtr {
                            auto* m = get(k);
                            if (!m) return nullptr;
                            try { return m->fn(v, sub); } catch (...) { return nullptr; }
                        }));
                    std::vector<std::pair<std::string, ResultPtr>> out;
                    for (size_t i = 0; i < mods.size(); i++) out.push_back({mods[i], f2[i].get()});
                    return out;
                }));
            }
            for (size_t i = 0; i < todo.size(); i++) {
                int id = todo[i];
                auto parts = fut[i].get();
                nodes[id].ran = true;
                nodes[id].before = vault::about(nodes[id].kind, nodes[id].value, 6, started);
                std::vector<std::tuple<double, std::string, std::string, std::string, std::string>> found;   // w, kind, value, via, how
                for (auto& [k, r] : parts) {
                    if (!r) continue;
                    vault::ingest(*r);
                    if (depth == 0) root_parts.push_back({k, r});
                    nodes[id].mods.push_back(k);
                    nodes[id].hits += r->hits;
                    nodes[id].facts += (int)r->findings.size();
                    if (r->hits > 0 || k == "email" || k == "name") nodes[id].lines.push_back(m5::summary_line(k, *r));
                    std::string mname = get(k) ? get(k)->name : k;
                    for (auto& f : r->findings) {
                        std::string v;
                        std::string ik = vault::ident_kind(f, v);
                        // a personal website a profile links to is worth a domain lookup
                        if (ik.empty() && str::starts(f.url, "http") && str::contains(str::lower(f.section), "lead")) {
                            std::string h = str::lower(str::host_of(f.url));
                            if (str::starts(h, "www.")) h = h.substr(4);
                            static const std::set<std::string> BIG = {"google.com", "youtube.com", "facebook.com", "linkedin.com", "wikipedia.org", "apple.com",
                                "spotify.com", "discord.gg", "discord.com", "patreon.com", "paypal.me", "amazon.com", "github.io", "linktr.ee", "bit.ly"};
                            if (!h.empty() && !BIG.count(h) && h.find('.') != std::string::npos) { ik = "domain"; v = h; }
                        }
                        if (ik.empty() || ik == "name") continue;
                        bool platform = ik == "tiktok" || ik == "steam" || ik == "minecraft" || ik == "roblox";
                        if (platform && ik == k) continue;   // a profile pointing at itself
                        if (platform && str::lower(v) == str::lower(nodes[id].value)) continue;   // the same handle on another site: already covered
                        if (looks_random(v)) continue;
                        double w = weight(f);
                        if (w <= 0) continue;
                        found.push_back({w, ik, v, mname, f.section + (f.key.empty() ? "" : ": " + f.key)});
                    }
                }
                std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return std::get<0>(a) > std::get<0>(b); });
                std::set<std::string> took;
                for (auto& [w, ik, v, via, how] : found) {
                    if (!took.insert(norm(ik, v)).second) continue;
                    if ((int)took.size() > PER_NODE) break;
                    add(id, ik, v, w, via, how, true);
                }
                // earlier searches in the ReconX Database that turned up this identifier
                for (auto& b : nodes[id].before) {
                    if (str::lower(b.target) == str::lower(nodes[id].value)) continue;
                    std::string bk = m5::kind_of(b.target);
                    if (bk == "name") continue;
                    add(id, bk, b.target, 0.55, "ReconX Database", "earlier " + b.module + " search of " + b.target, false);
                }
            }
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    // ── the report
    std::vector<int> order;
    for (auto& n : nodes) if (n.id) order.push_back(n.id);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return nodes[a].conf > nodes[b].conf; });
    int strong = 0;
    for (int id : order) strong += nodes[id].conf >= 0.6;
    res->section("Identity trace");
    res->kv("Started from", std::string(kind_word(kind)) + " " + t, ACCENT);
    res->kv("Identifiers found", std::to_string(order.size()) + " (" + std::to_string(strong) + " strong)", order.empty() ? DIM : OK, "", !order.empty());
    res->kv("Lookups run", std::to_string(runs + 1) + " identifiers looked up, " + std::to_string(MAX_DEPTH + 1) + " rounds at most");
    char tb[32];
    snprintf(tb, sizeof tb, "%.0f s", secs);
    res->kv("Time", tb);
    if (!nodes[0].lines.empty()) res->kv("About " + t, str::join(nodes[0].lines, " "), TEXT);
    if (!order.empty()) {
        res->section("Identifiers (strongest first)");
        for (int id : order) {
            auto& n = nodes[id];
            std::vector<std::string> path;
            for (int p = id; p >= 0; p = nodes[p].parent) path.push_back(nodes[p].value);
            std::reverse(path.begin(), path.end());
            std::string line = std::to_string((int)(n.conf * 100 + 0.5)) + "% · via " + n.via + " · " + str::join(path, " → ");
            if (!n.lines.empty()) line += " · " + str::join(n.lines, " ");
            else if (!n.ran) line += n.conf < FOLLOW ? " · not followed (weak link)" : !n.expand ? " · from your database" : " · not followed (budget)";
            res->kv(std::string(kind_word(n.kind)) + " " + n.value, line, n.conf >= 0.6 ? OK : n.conf >= FOLLOW ? TEXT : DIM, "omnisight://" + n.kind + "/" + n.value, n.conf >= 0.6);
        }
        res->section("How they connect");
        for (auto& e : edges)
            res->kv(nodes[e.from].value + " → " + nodes[e.to].value, e.via + " · " + e.how, DIM);
    } else res->note("No new identifiers turned up. Try the email address or username the person uses most.", DIM);
    std::vector<std::string> past;
    for (auto& b : nodes[0].before) past.push_back(b.module + " search of " + b.target);
    if (!past.empty()) {
        res->section("Seen before in your ReconX Database");
        for (auto& p : past) res->kv("Earlier", p, ACCENT);
    }
    res->note("Confidence multiplies along each path: a link the profile itself publishes counts more than a name match. Only links of " +
              std::to_string((int)(FOLLOW * 100)) + "% or more are followed. Check strong links by hand before you rely on them.", DIM);
    // the first round's own findings, so the trace is complete on its own
    for (auto& [k, r] : root_parts)
        for (auto f : r->findings) {
            if (f.section == "Pivot links") continue;
            f.section = (get(k) ? get(k)->name : k) + " · " + f.section;
            res->findings.push_back(f);
            if (f.hit) res->hits++;
        }
    json jn = json::array(), je = json::array();
    for (auto& n : nodes)
        jn.push_back({{"id", n.id}, {"kind", n.kind}, {"value", n.value}, {"depth", n.depth}, {"conf", n.conf}, {"parent", n.parent},
                      {"via", n.via}, {"ran", n.ran}, {"hits", n.hits}, {"line", str::join(n.lines, " ")}, {"before", (int)n.before.size()}});
    for (auto& e : edges) je.push_back({{"from", e.from}, {"to", e.to}, {"via", e.via}, {"how", e.how}, {"w", e.w}});
    res->data = {{"view", "trace"}, {"nodes", jn}, {"edges", je}, {"runs", runs + 1}, {"secs", secs}, {"kind", kind}};
    res->pivots({{"→ MultiSearch", "omnisight://multi/" + t}});
    return res;
}

}   // namespace mod
