// ReconX — case files (data\cases\*.json). The board itself lives in board.cpp.
#include "case.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

using namespace ui;

namespace cases {

namespace {
std::mutex MX;
Case CUR;
bool LOADED = false;

std::string cases_dir() { return fsx::join(fsx::app_dir(), "data\\cases"); }
std::string path_of(const std::string& slug) { return fsx::join(cases_dir(), slug + ".json"); }
std::string current_file() { return fsx::join(cases_dir(), "current.txt"); }

std::string slugify(const std::string& name) {
    std::string s;
    for (unsigned char ch : name) {
        if (std::isalnum(ch)) s += (char)std::tolower(ch);
        else if (!s.empty() && s.back() != '-') s += '-';
        if (s.size() > 40) break;
    }
    while (!s.empty() && s.back() == '-') s.pop_back();
    if (s.empty()) s = "case";
    std::string base = s;
    for (int n = 2; fsx::exists(path_of(s)); n++) s = base + "-" + std::to_string(n);
    return s;
}

std::string pretty_today() {
    static const char* MON[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[48];
    snprintf(b, sizeof b, "Investigation %d %s %d", t.wDay, MON[t.wMonth - 1], t.wYear);
    return b;
}

json result_json(const Result& r) {
    json f = json::array();
    for (auto& x : r.findings) {
        json o = {{"s", x.section}, {"k", x.key}, {"v", x.value}};
        if (!x.url.empty()) o["u"] = x.url;
        if (x.hit) o["h"] = 1;
        f.push_back(o);
    }
    json lk = json::array(), pl = json::array();
    for (auto& l : r.links) lk.push_back({l.first, l.second});
    for (auto& p : r.places) pl.push_back({p.first, p.second});
    json o = {{"kind", r.kind}, {"target", r.target}, {"time", r.time}, {"hits", r.hits}, {"findings", f}, {"links", lk}, {"places", pl}};
    if (!r.data.is_null()) o["data"] = r.data;
    return o;
}

ResultPtr result_from(const json& j) {
    auto r = std::make_shared<Result>(j.value("kind", ""), j.value("target", ""));
    r->time = j.value("time", r->time);
    r->hits = j.value("hits", 0);
    if (j.contains("findings") && j["findings"].is_array())
        for (auto& o : j["findings"])
            r->findings.push_back({o.value("s", ""), o.value("k", ""), o.value("v", ""), o.value("u", ""), o.value("h", 0) != 0});
    auto pairs = [&](const char* key, std::vector<std::pair<std::string, std::string>>& out) {
        if (j.contains(key) && j[key].is_array())
            for (auto& p : j[key])
                if (p.is_array() && p.size() == 2 && p[0].is_string() && p[1].is_string()) out.push_back({p[0].get<std::string>(), p[1].get<std::string>()});
    };
    pairs("links", r->links);
    pairs("places", r->places);
    if (j.contains("data")) r->data = j["data"];
    return r;
}

bool load(const std::string& slug, Case& c) {
    std::string body = fsx::read(path_of(slug));
    if (body.empty()) return false;
    json j = json::parse(body, nullptr, false);
    if (!j.is_object()) return false;
    c = Case{};
    c.slug = slug;
    c.name = j.value("name", slug);
    c.created = j.value("created", "");
    c.updated = j.value("updated", "");
    c.status = j.value("status", "open");
    c.priority = j.value("priority", "medium");
    c.category = j.value("category", "other");
    c.description = j.value("description", "");
    if (j.contains("results"))
        for (auto& r : j["results"]) c.results.push_back(result_from(r));
    if (j.contains("links"))
        for (auto& l : j["links"])
            c.links.push_back({l.value("fk", ""), l.value("f", ""), l.value("tk", ""), l.value("t", ""), l.value("l", "")});
    if (j.contains("notes"))
        for (auto& n : j["notes"]) c.notes.push_back({n.value("time", ""), n.value("node", ""), n.value("text", "")});
    if (j.contains("pos") && j["pos"].is_object())
        for (auto& [k, v] : j["pos"].items())
            if (v.is_array() && v.size() == 2 && v[0].is_number() && v[1].is_number()) c.pos[k] = {v[0].get<double>(), v[1].get<double>()};
    if (j.contains("hidden"))
        for (auto& h : j["hidden"]) if (h.is_string()) c.hidden.insert(h.get<std::string>());
    if (j.contains("pinned"))
        for (auto& h : j["pinned"]) if (h.is_string()) c.pinned.insert(h.get<std::string>());
    return true;
}

void write_case(Case& c) {
    if (c.slug.empty()) return;
    fsx::mkdirs(cases_dir());
    c.updated = str::now_iso();
    json res = json::array(), lk = json::array(), nt = json::array(), pos = json::object();
    for (auto& r : c.results) res.push_back(result_json(*r));
    for (auto& l : c.links) lk.push_back({{"fk", l.from_kind}, {"f", l.from}, {"tk", l.to_kind}, {"t", l.to}, {"l", l.label}});
    for (auto& n : c.notes) nt.push_back({{"time", n.time}, {"node", n.node}, {"text", n.text}});
    for (auto& [k, v] : c.pos) pos[k] = {std::round(v[0] * 100) / 100, std::round(v[1] * 100) / 100};
    json j = {{"omnisight_case", 1}, {"name", c.name}, {"created", c.created}, {"updated", c.updated},
              {"status", c.status}, {"priority", c.priority}, {"category", c.category}, {"description", c.description},
              {"results", res}, {"links", lk}, {"notes", nt}, {"pos", pos}, {"hidden", c.hidden}, {"pinned", c.pinned}};
    std::string tmp = path_of(c.slug) + ".tmp";
    if (fsx::write(tmp, j.dump(1, ' ', false, json::error_handler_t::replace)))
#ifdef _WIN32
        MoveFileExA(tmp.c_str(), path_of(c.slug).c_str(), MOVEFILE_REPLACE_EXISTING);
#else
        plat::rename_file(tmp, path_of(c.slug));
#endif
}

void save_locked() {
    if (CUR.slug.empty()) return;
    write_case(CUR);
    fsx::write(current_file(), CUR.slug);
}

void ensure_locked() {
    if (LOADED) return;
    LOADED = true;
    std::string slug = str::trim(fsx::read(current_file()));
    if (!slug.empty() && load(slug, CUR)) return;
    CUR = Case{};
    CUR.name = pretty_today();
    CUR.slug = slugify(CUR.name);
    CUR.created = str::now_iso();
}
}  // namespace

std::mutex& mx() { return MX; }
std::string dir() { return cases_dir(); }

Case& cur() {
    ensure_locked();
    return CUR;
}

bool has_case() {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    return !CUR.results.empty() || !CUR.notes.empty();
}

void add(ResultPtr r, const std::string& from_node, const std::string& from_label) {
    if (!r || r->target.empty()) return;
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    CUR.results.push_back(r);
    if (!from_node.empty()) {
        size_t c = from_node.find(':');
        std::string type = c == std::string::npos ? "phrase" : from_node.substr(0, c);
        CUR.links.push_back({"@" + type, from_label, r->kind, r->target, "searched · " + r->kind});
    }
    save_locked();
}

void add_links(const std::vector<report::Link>& links) {
    if (links.empty()) return;
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    CUR.links.insert(CUR.links.end(), links.begin(), links.end());
    save_locked();
}

void note(const std::string& node, const std::string& text) {
    if (str::trim(text).empty()) return;
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    CUR.notes.push_back({str::now_iso(), node, str::trim(text)});
    save_locked();
}

void save() {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    if (CUR.results.empty() && CUR.notes.empty() && !fsx::exists(path_of(CUR.slug))) return;   // nothing worth a file yet
    save_locked();
}

std::vector<Info> list() {
    std::vector<Info> out;
    std::vector<std::string> names;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(fsx::join(cases_dir(), "*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do names.push_back(fd.cFileName);
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    for (const std::string& n : plat::list_dir(cases_dir()))
        if (str::ends(n, ".json")) names.push_back(n);
#endif
    {
        for (const std::string& name : names) {
            std::string slug = name.substr(0, name.size() - 5);
            json j = json::parse(fsx::read(path_of(slug)), nullptr, false);
            if (!j.is_object() || !j.contains("omnisight_case")) continue;
            Info i;
            i.slug = slug;
            i.name = j.value("name", slug);
            i.created = j.value("created", "");
            i.updated = j.value("updated", "");
            i.status = j.value("status", "open");
            i.priority = j.value("priority", "medium");
            i.category = j.value("category", "other");
            i.description = j.value("description", "");
            i.haystack = str::lower(i.name + " " + slug + " " + i.description);
            if (j.contains("results") && j["results"].is_array())
                for (auto& r : j["results"]) {
                    std::string k = r.value("kind", ""), t = r.value("target", "");
                    if (!k.empty() && std::find(i.kinds.begin(), i.kinds.end(), k) == i.kinds.end()) i.kinds.push_back(k);
                    if (i.evidence.size() < 4 && !t.empty()) i.evidence.push_back(t);
                    i.haystack += " " + str::lower(t);
                }
            if (j.contains("notes") && j["notes"].is_array())
                for (auto& n : j["notes"]) i.haystack += " " + str::lower(n.value("text", ""));
            if (j.contains("results") && j["results"].is_array()) {
                i.searches = (int)j["results"].size();
                for (auto& r : j["results"]) i.hits += r.value("hits", 0);
            }
            if (j.contains("notes") && j["notes"].is_array()) i.notes = (int)j["notes"].size();
            out.push_back(i);
        }
    }
    {
        std::lock_guard<std::mutex> g(MX);   // the open case, even before its first save
        ensure_locked();
        if (std::none_of(out.begin(), out.end(), [](const Info& i) { return i.slug == CUR.slug; })) {
            Info i;
            i.slug = CUR.slug;
            i.name = CUR.name;
            i.created = CUR.created;
            i.updated = CUR.updated.empty() ? CUR.created : CUR.updated;
            i.searches = (int)CUR.results.size();
            i.status = CUR.status;
            i.priority = CUR.priority;
            i.category = CUR.category;
            i.description = CUR.description;
            i.haystack = str::lower(i.name + " " + i.slug);
            out.push_back(i);
        }
    }
    std::sort(out.begin(), out.end(), [](const Info& a, const Info& b) { return a.updated > b.updated; });
    return out;
}

bool open(const std::string& slug) {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    if (slug == CUR.slug) return true;
    Case c;
    if (!load(slug, c)) return false;
    CUR = std::move(c);
    fsx::mkdirs(cases_dir());
    fsx::write(current_file(), CUR.slug);
    return true;
}

std::string create(const std::string& name) {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    CUR = Case{};
    CUR.name = str::trim(name).empty() ? pretty_today() : str::trim(name);
    CUR.slug = slugify(CUR.name);
    CUR.created = str::now_iso();
    save_locked();
    return CUR.slug;
}

bool rename(const std::string& name) {
    if (str::trim(name).empty()) return false;
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    CUR.name = str::trim(name);
    save_locked();
    return true;
}

bool remove(const std::string& slug) {
    std::string from = path_of(slug);
    if (!fsx::exists(from)) return false;
    std::string bin = fsx::join(cases_dir(), "deleted");
    fsx::mkdirs(bin);
    std::string to = fsx::join(bin, slug + "-" + str::now_stamp() + ".json");
#ifdef _WIN32
    if (!MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) return false;
#else
    if (!plat::rename_file(from, to)) return false;
#endif
    std::lock_guard<std::mutex> g(MX);
    if (CUR.slug == slug) {   // the open case went: start a fresh one
        LOADED = true;
        CUR = Case{};
        CUR.name = pretty_today();
        CUR.slug = slugify(CUR.name);
        CUR.created = str::now_iso();
#ifdef _WIN32
        DeleteFileA(current_file().c_str());
#else
        plat::remove_file(current_file());
#endif
    }
    return true;
}

std::string current_slug() {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    return CUR.slug;
}

bool peek(const std::string& slug, Case& out) {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    if (slug.empty() || slug == CUR.slug) {
        out = CUR;
        return true;
    }
    return load(slug, out);
}

bool edit(const std::string& slug, const std::function<void(Case&)>& fn) {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    if (slug.empty() || slug == CUR.slug) {
        fn(CUR);
        save_locked();
        return true;
    }
    Case c;
    if (!load(slug, c)) return false;
    fn(c);
    write_case(c);
    return true;
}

std::string summary() {
    std::lock_guard<std::mutex> g(MX);
    ensure_locked();
    int hits = 0;
    for (auto& r : CUR.results) hits += r->hits;
    return CUR.name + " · " + std::to_string(CUR.results.size()) + (CUR.results.size() == 1 ? " search · " : " searches · ") + std::to_string(hits) + " hits";
}

}  // namespace cases
