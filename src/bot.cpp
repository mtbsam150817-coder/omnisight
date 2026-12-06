// OMNISIGHT v2 — search-everything bot (port of v1 engine.py + new recon sources).
#include "bot.hpp"

#include <algorithm>
#include <chrono>
#include <future>
#include <regex>
#include <thread>

#include "anim.hpp"
#include "data_tables.hpp"
#include "report.hpp"

using namespace ui;

namespace bot {

Cfg CFG;

static const std::map<std::string, std::vector<std::string>> PLAN = {
    {"username", {"username", "web"}},
    {"email", {"email", "hibp", "holehe", "darkweb", "web"}},
    {"phone", {"phone", "web"}},
    {"domain", {"domain", "url", "harvester", "darkweb", "web"}},
    {"ip", {"ip", "shodan", "censys", "darkweb"}},
    {"url", {"url"}},
    {"crypto", {"crypto", "web"}},
    {"image", {"image"}},
    {"name", {"web", "dorks"}},
};
static const std::map<std::string, std::string> ICON = {{"username", "@"}, {"email", "✉"}, {"phone", "☏"}, {"domain", "◎"}, {"ip", "⌖"},
                                                        {"url", "⇢"}, {"crypto", "₿"}, {"image", "▣"}, {"name", "☺"}};

static std::set<std::string> noise() {
    std::set<std::string> s = {"github.com", "gitlab.com", "google.com", "twitter.com", "x.com", "facebook.com", "instagram.com",
                               "linkedin.com", "youtube.com", "youtu.be", "wikipedia.org", "medium.com", "keybase.io", "t.me",
                               "reddit.com", "tiktok.com", "cloudflare.com", "amazonaws.com", "microsoft.com", "apple.com", "linktr.ee",
                               "about.me", "bsky.app", "mastodon.social", "discord.gg", "discord.com", "github.io", "gravatar.com",
                               "wordpress.com", "blogspot.com", "substack.com", "patreon.com", "twitch.tv", "pinterest.com", "tumblr.com",
                               "akamaitechnologies.com", "googleusercontent.com", "1e100.net", "fastly.net", "cloudfront.net",
                               "example.com", "w3.org", "schema.org", "shodan.io", "akamaiedge.net", "azurewebsites.net"};
    s.insert(tables::FREE_MAIL.begin(), tables::FREE_MAIL.end());
    s.insert(tables::DISPOSABLE.begin(), tables::DISPOSABLE.end());
    return s;
}
static const std::set<std::string>& noise_set() { static const std::set<std::string> s = noise(); return s; }
#define NOISE noise_set()
static const std::set<std::string> GENERIC_LOCAL = {"info", "admin", "contact", "support", "hello", "sales", "noreply", "no-reply", "mail",
                                                    "office", "team", "help", "webmaster", "postmaster", "abuse", "security", "privacy",
                                                    "press", "jobs", "hr", "billing", "marketing", "root", "user", "test", "me", "hi"};
static const std::vector<std::string> JUNK_EMAIL = {"sentry", "wixpress", "example.", "@2x", ".png", ".jpg", ".svg", ".webp", ".gif",
                                                    "domain.com", "email.com", "yourname", "u003e"};
static const std::set<std::string> SOCIAL_SKIP = {"share", "sharer", "intent", "home", "login", "signup", "hashtag", "explore", "search",
                                                  "watch", "channel", "c", "user", "in", "company", "pages", "groups", "status", "p", "reel",
                                                  "embed", "plugins", "dialog", "tr", "about", "privacy", "legal", "terms", "orgs",
                                                  "sponsors", "features", "topics", "sharer.php", "share.php", "intent.php"};
static const std::set<std::string> HIGHLIGHT = {"Country / region", "Mail provider", "Provider type", "Created", "Age", "Organisation", "ISP",
                                                "Country", "City", "Reverse DNS", "Technologies", "Unique names", "First archived", "Balance",
                                                "Transactions", "Title", "GitHub company", "GitHub location", "GitHub created", "Chain",
                                                "Deliverable", "Calling code", "Location", "Repos/followers", "Keybase location", "Notice",
                                                "Open ports", "Software", "Infected machines", "Employees hit", "OTX pulses", "Tor exit node"};

static bool email_ok(const std::string& e) {
    std::string l = str::lower(e);
    if (!mod::is_email(l) || l.find("noreply") != std::string::npos) return false;
    for (auto& j : JUNK_EMAIL) if (l.find(j) != std::string::npos) return false;
    return true;
}

static double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ── live feed with a spinner status line ─────────────────────────────────────
class Live {
public:
    void start() {
        std::lock_guard<std::mutex> g(OUT_MX);
        fputs(HIDE, stdout);
        t_ = std::thread([this] {
            static const char* FR[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
            int i = 0;
            while (!stop_) {
                std::string st;
                {
                    std::lock_guard<std::mutex> g(mx_);
                    st = status_;
                }
                {
                    std::lock_guard<std::mutex> g(OUT_MX);
                    std::string s = "\r  " + acc(FR[i % 10]) + " " + dim(trunc(st, width() - 8)) + "\x1b[K";
                    fputs(s.c_str(), stdout);
                    fflush(stdout);
                }
                i++;
                std::this_thread::sleep_for(std::chrono::milliseconds(90));
            }
        });
    }
    void stop() {
        stop_ = true;
        if (t_.joinable()) t_.join();
        std::lock_guard<std::mutex> g(OUT_MX);
        fputs("\r\x1b[K", stdout);
        fputs(SHOW, stdout);
        fflush(stdout);
    }
    void status(const std::string& s) {
        std::lock_guard<std::mutex> g(mx_);
        status_ = s;
    }
    void line(const std::string& s = "") {
        std::lock_guard<std::mutex> g(OUT_MX);
        std::string o = "\r\x1b[K" + s + "\n";
        fputs(o.c_str(), stdout);
        fflush(stdout);
    }

private:
    std::thread t_;
    std::mutex mx_;
    std::string status_;
    std::atomic<bool> stop_{false};
};

static Live* g_live = nullptr;
static void live_line(const std::string& s) {
    if (g_live) g_live->line(s);
}

// ── investigation ────────────────────────────────────────────────────────────
Investigation::Investigation(std::string s) : seed(str::trim(s)), started(now_s()) {}

Entity* Investigation::add(const std::string& kind, const std::string& value_in, int depth, const std::string& via, Entity* parent) {
    std::string value = str::trim(value_in);
    if (value.empty()) return nullptr;
    std::string v = str::lower(value);
    while (!v.empty() && v.back() == '/') v.pop_back();
    std::string key = kind + "|" + v;
    if (seen_.count(key) || (int)entities.size() >= CFG.max_entities || depth > CFG.depth) return nullptr;
    seen_.insert(key);
    auto e = std::make_unique<Entity>();
    e->kind = kind;
    e->value = value;
    e->depth = depth;
    e->via = via;
    e->parent = parent;
    e->id = (int)entities.size() + 1;
    Entity* raw = e.get();
    entities.push_back(std::move(e));
    queue_.push_back(raw);
    if (parent)
        live_line("      " + wht("↳ queued ") + dim(pad(kind, 9)) + c(trunc(value, 50), TEXT) + faint("  via " + via));
    return raw;
}

void Investigation::pivots(Entity* ent, const Result& res) {
    int d = ent->depth + 1;
    if (d > CFG.depth) return;
    int a_count = 0, added = 0, host_pivots = 0;
    auto add_c = [&](const std::string& k, const std::string& v, const std::string& via) {
        if (added >= 8) return;
        if (add(k, v, d, via, ent)) added++;
    };
    static const std::regex user_rx(R"(^[A-Za-z0-9._\-]{3,40}$)");
    for (auto& f : res.findings) {
        const std::string &k = f.key, &v = f.value, &url = f.url;
        if ((k == "GitHub email" || k == "Commit email" || k == "Email") && email_ok(v)) add_c("email", str::lower(v), k);
        else if (k == "Website" && !url.empty()) {
            std::string host = mod::registrable(str::host_of(url));
            if (!host.empty() && !NOISE.count(host)) add_c("domain", host, "profile website");
        } else if (k == "Linked username" && str::lower(v) != str::lower(ent->value) && std::regex_match(v, user_rx))
            add_c("username", v, "account linked to " + ent->kind);
        else if (k == "Twitter / X") add_c("username", v, "linked X account");
        else if (str::starts(k, "Proof: ")) {
            std::string pt = k.substr(7);
            if (pt == "dns" || pt == "generic_web_site" || pt == "https" || pt == "http" || pt == "web") {
                std::string host = mod::registrable(v);
                if (!NOISE.count(host)) add_c("domain", host, "keybase proof");
            } else if (!v.empty() && str::lower(v) != str::lower(ent->value))
                add_c("username", v, "keybase " + pt + " proof");
        } else if ((k == "GitHub name" || k == "Keybase name") && str::trim(v).find(' ') != std::string::npos && ent->depth == 0 && CFG.web)
            add_c("name", str::trim(v), str::lower(k));
        else if (k == "Social" && !url.empty()) {
            size_t s = url.find("://");
            size_t p = s == std::string::npos ? std::string::npos : url.find('/', s + 3);
            if (p != std::string::npos) {
                std::string path = url.substr(p + 1);
                std::string first = path.substr(0, path.find_first_of("/?#"));
                while (!first.empty() && first[0] == '@') first.erase(0, 1);
                if (!first.empty() && !SOCIAL_SKIP.count(str::lower(first)) && std::regex_match(first, user_rx) &&
                    str::lower(first) != str::lower(ent->value))
                    add_c("username", first, "social link on site");
            }
        } else if (res.kind == "domain" && k == "A" && a_count < 2 && mod::is_ipv4(v)) {
            a_count++;
            add_c("ip", v, "A record");
        } else if (res.kind == "ip" && k == "Reverse DNS" && v != "none" && !v.empty()) {
            std::string host = mod::registrable(str::split(v, ',')[0]);
            static const std::regex dyn(R"(\d+[-.]\d+[-.]\d+)");
            if (!host.empty() && !NOISE.count(host) && !std::regex_search(v, dyn)) add_c("domain", host, "reverse DNS");
        } else if (res.kind == "shodan" && k == "Hostname" && host_pivots < 1) {
            std::string host = mod::registrable(v);
            if (!host.empty() && !NOISE.count(host) && mod::is_domain(host)) {
                host_pivots++;
                add_c("domain", host, "Shodan hostname");
            }
        }
    }
    if (ent->kind == "email" && res.kind == "email") {
        std::string l = str::lower(ent->value);
        size_t at = l.find('@');
        std::string local = l.substr(0, at), dom = l.substr(at + 1);
        if (!NOISE.count(dom)) add_c("domain", dom, "email domain");
        std::string base = local.substr(0, local.find('+'));
        if (base.size() >= 4 && !GENERIC_LOCAL.count(base)) add_c("username", base, "email local part");
    }
}

std::vector<ResultPtr> Investigation::run_entity(Entity* ent) {
    std::vector<std::pair<std::string, std::string>> jobs;
    auto it = PLAN.find(ent->kind);
    if (it != PLAN.end())
        for (auto& m : it->second) {
            if (m == "web" && (!CFG.web || ent->depth > 1)) continue;
            if (m == "harvester" && ent->depth > 0) continue;   // heavy: seed domain only
            if (m == "darkweb" && ent->depth > 1) continue;
            if (m == "censys" && CONF.censys_token.empty()) continue;
            if (m == "hibp" && CONF.hibp_key.empty()) continue;            // email searches need the person's own key
            if (m == "holehe" && (ent->depth > 1 || !mod::holehe_installed())) continue;   // spends credits: only with the person's own token
            jobs.push_back({m, (m == "url" && ent->kind == "domain") ? "https://" + ent->value : ent->value});
        }
    if (ent->kind == "domain" && CFG.web && ent->depth <= 1) jobs.push_back({"web", "@" + ent->value});
    std::vector<std::future<ResultPtr>> futs;
    for (auto& j : jobs) {
        const mod::Module* m = mod::get(j.first);
        if (!m) continue;
        mod::Opt o;
        o.interactive = false;
        if (j.first == "username" && ent->depth > 0) o.scope = "fast";
        std::string target = j.second, key = j.first;
        futs.push_back(std::async(std::launch::async, [m, o, target, key]() -> ResultPtr {
            try {
                return m->fn(target, o);
            } catch (const std::exception& e) {
                auto r = std::make_shared<Result>(key, target);
                r->findings.push_back({"Error", "error", e.what(), "", false});
                return r;
            } catch (...) {
                auto r = std::make_shared<Result>(key, target);
                r->findings.push_back({"Error", "error", "module failed", "", false});
                return r;
            }
        }));
    }
    std::vector<ResultPtr> out;
    for (auto& f : futs) out.push_back(f.get());
    return out;
}

void Investigation::report_entity(Entity* ent, const std::vector<ResultPtr>& results) {
    ent->results = results;
    ent->hits = 0;
    for (auto& r : results) ent->hits += r->hits;
    auto ic = ICON.count(ent->kind) ? ICON.at(ent->kind) : "•";
    live_line("");
    live_line(acc(" " + ic + " ", true) + acc(pad(str::upper(ent->kind), 9), true) + wht(trunc(ent->value, 48), true) +
              dim("  depth " + std::to_string(ent->depth) + " · " + std::to_string(ent->hits) + " hits"));
    std::set<std::string> shown_keys;
    for (auto& r : results) {
        std::vector<const Finding*> lines;
        for (auto& f : r->findings) {
            if (!(f.hit || HIGHLIGHT.count(f.key))) continue;
            if (str::starts(f.url, "omnisight://")) continue;
            std::string sig = f.key + "\x1f" + f.value + "\x1f" + f.url;
            if (shown_keys.count(sig) || (!f.url.empty() && shown_keys.count(f.url))) continue;
            shown_keys.insert(sig);
            if (!f.url.empty()) shown_keys.insert(f.url);
            lines.push_back(&f);
        }
        if (lines.empty()) continue;
        live_line("    " + faint("── " + str::lower(mod::title_of(r->kind)) + " ────────"));
        size_t cap = r->kind == "username" ? 30 : 12, shown = 0;
        for (auto* f : lines) {
            if (shown >= cap) {
                live_line("      " + faint("+ " + std::to_string(lines.size() - shown) + " more in full results"));
                break;
            }
            RGB col = f->hit ? OK : (f->key == "Notice" ? WARN : TEXT);
            if (f->hit && (f->key == "CVE" || f->key == "Stealer infection" || f->key == "Victim post")) col = BAD;
            std::string mark = f->hit ? c("✓", col) : faint("·");
            live_line("      " + mark + " " + dim(pad(trunc(f->key, 16), 17)) + c(trunc(f->value, width() - 30), col));
            shown++;
        }
    }
}

void Investigation::run() {
    clear();
    int w = width();
    auto eye = anim::eye_lines();
    std::string kind = mod::detect(seed);
    if (kind == "file") kind = "image";
    if (kind == "dorks") kind = "name";
    outl(box({eye[1] + "   " + acc("OMNISIGHT BOT", true) + dim("  ›  searching everything"),
              eye[2] + "   " + dim("Seed    ") + wht(seed, true) + dim("  (" + (kind.empty() ? "?" : kind) + ")"),
              eye[3] + "   " + dim("Auto-pivot depth " + std::to_string(CFG.depth) + " · up to " + std::to_string(CFG.max_entities) +
                                   " identifiers · Ctrl+C stops")},
             w));
    if (kind.empty()) {
        out("  " + c("Couldn't recognise that input.", BAD));
        return;
    }
    started = now_s();
    ui::CANCEL = false;
    Live live;
    g_live = &live;
    add(kind, seed, 0);
    QUIET = true;
    live.start();
    struct Run { Entity* e; std::future<std::vector<ResultPtr>> f; };
    std::vector<Run> running;
    while ((!queue_.empty() && !ui::CANCEL) || !running.empty()) {
        while (!queue_.empty() && !ui::CANCEL && (int)running.size() < CFG.parallel) {
            Entity* e = queue_.front();
            queue_.erase(queue_.begin());
            running.push_back({e, std::async(std::launch::async, [this, e] { return run_entity(e); })});
        }
        std::vector<std::string> names;
        for (auto& r : running) names.push_back(r.e->kind + " " + trunc(r.e->value, 22));
        int done = (int)entities.size() - (int)running.size() - (int)queue_.size();
        live.status(std::to_string(done) + " done · " + std::to_string(running.size()) + " running · " + std::to_string(queue_.size()) +
                    " queued  —  " + str::join(names, ", ") + (ui::CANCEL ? "  (stopping…)" : ""));
        for (size_t i = 0; i < running.size();) {
            if (running[i].f.wait_for(std::chrono::milliseconds(running.size() == 1 ? 300 : 150)) == std::future_status::ready) {
                Entity* e = running[i].e;
                auto res = running[i].f.get();
                running.erase(running.begin() + i);
                report_entity(e, res);
                if (!ui::CANCEL)
                    for (auto& r : e->results) pivots(e, *r);
            } else
                i++;
        }
    }
    if (ui::CANCEL) live.line("  " + c("Stopped — showing what was found so far.", WARN));
    QUIET = false;
    live.stop();
    g_live = nullptr;
    ui::CANCEL = false;
}

std::vector<ResultPtr> Investigation::all_results() const {
    std::vector<ResultPtr> out;
    for (auto& e : entities) out.insert(out.end(), e->results.begin(), e->results.end());
    return out;
}

std::vector<report::Link> Investigation::links() const {
    std::vector<report::Link> out;
    for (auto& e : entities)
        if (e->parent) out.push_back({e->parent->kind, e->parent->value, e->kind, e->value, e->via});
    return out;
}

std::map<std::string, std::vector<std::string>> Investigation::profile() const {
    std::map<std::string, std::vector<std::string>> P;
    auto put = [&](const std::string& k, const std::string& v) {
        if (v.empty()) return;
        auto& L = P[k];
        if (std::find(L.begin(), L.end(), v) == L.end()) L.push_back(v);
    };
    static const std::map<std::string, std::string> KIND = {{"username", "Usernames"}, {"email", "Emails"}, {"phone", "Phones"},
                                                            {"domain", "Domains"}, {"ip", "IPs"}, {"crypto", "Wallets"},
                                                            {"name", "Names"}, {"url", "Websites"}, {"image", "Files"}};
    for (auto& e : entities) {
        put(KIND.count(e->kind) ? KIND.at(e->kind) : "Websites", e->value);
        for (auto& r : e->results)
            for (auto& f : r->findings) {
                const std::string &k = f.key, &v = f.value;
                if (r->kind == "username" && f.hit && !f.url.empty() && f.section == "Profile probes") put("Accounts", k + ": " + f.url);
                else if (k == "GitHub name" || k == "Keybase name" || k == "Display name") put("Names", v);
                else if (k == "GitHub location" || k == "Keybase location" || (k == "Location" && r->kind != "shodan")) put("Locations", v);
                else if ((k == "Email" || k == "GitHub email" || k == "Commit email") && email_ok(v)) put("Emails", str::lower(v));
                else if (k == "Website") put("Websites", v);
                else if (str::starts(k, "Proof: ") || k == "Twitter / X") put("Accounts", str::replace_all(k, "Proof: ", "") + ": " + v);
                else if (k == "Stealer infection" || k == "Victim post" || (k == "Infected machines" && v != "0")) put("Exposure", k + ": " + v);
                else if (k == "CVE") put("Vulnerabilities", v);
                else if (k == "Open ports" && v != "none seen") put("Services", r->target + ": " + v);
            }
    }
    return P;
}

void Investigation::summary() const {
    int w = width();
    int hits = 0;
    for (auto& e : entities) hits += e->hits;
    int el = (int)(now_s() - started);
    auto P = profile();
    static const std::vector<std::string> ORDER = {"Names", "Usernames", "Emails", "Phones", "Locations", "Accounts", "Websites", "Domains",
                                                   "IPs", "Services", "Vulnerabilities", "Exposure", "Wallets", "Files"};
    std::vector<std::string> rows;
    for (auto& k : ORDER) {
        auto it = P.find(k);
        if (it == P.end() || it->second.empty()) continue;
        size_t limit = k == "Accounts" ? 14 : 6;
        bool first = true;
        for (size_t i = 0; i < it->second.size() && i < limit; i++) {
            RGB col = (k == "Exposure" || k == "Vulnerabilities") ? BAD : TEXT;
            rows.push_back((first ? acc(pad(k, 15)) : std::string(15, ' ')) + " " + c(trunc(it->second[i], w - 22), col));
            first = false;
        }
        if (it->second.size() > limit) rows.push_back(std::string(16, ' ') + faint("+ " + std::to_string(it->second.size() - limit) + " more"));
    }
    if (rows.empty()) rows.push_back(dim("Nothing solid found."));
    out("");
    outl(box(rows, w,
             "Identity profile · " + std::to_string(entities.size()) + " identifiers · " + std::to_string(hits) + " hits · " +
                 std::to_string(el) + "s",
             ACCENT, ACCENT));
    std::vector<std::string> trows;
    char hdr[160];
    snprintf(hdr, sizeof hdr, "  #  %-9s %-46s %5s  %s", "Type", "Identifier", "Hits", "Found via");
    trows.push_back(dim(hdr));
    for (auto& e : entities) {
        char n[8], h[16];
        snprintf(n, sizeof n, "%3d", e->id);
        snprintf(h, sizeof h, "%6d", e->hits);
        std::string via = e->parent ? e->via + " ← #" + std::to_string(e->parent->id) : "seed";
        trows.push_back(acc(n) + "  " + wht(pad(e->kind, 9)) + " " + c(pad(trunc(e->value, 46), 46), TEXT) + c(h, e->hits ? OK : DIM) +
                        "  " + dim(trunc(via, std::max(10, w - 78))));
    }
    outl(box(trows, w, "Investigation map"));
}

}  // namespace bot
