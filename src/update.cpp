// ReconX — self-update.
//
// A release is described by a small JSON manifest:
//     { "version": "2.1.0", "url": "https://…/reconx.exe",
//       "sha256": "…", "notes": "what changed" }
//
// The source can also be a GitHub repository as "owner/repo", in which case the latest
// release is read from the API and the hash comes from an reconx.exe.sha256 asset
// published beside the binary.
//
// Two rules are never relaxed: the download must come over HTTPS, and its SHA-256 must
// match what the manifest says before anything is written over the installed program.
#include "update.hpp"

#include "platform.hpp"

#include <atomic>
#include <cctype>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "common.hpp"
#include "http.hpp"
#include "modules.hpp"

namespace upd {
namespace {

std::mutex g_mx;
std::mutex g_install_mx;             // one install at a time: the background check and
                                     // a hand-typed /upgrade must never swap the exe at once
std::string g_ready;                 // version installed, waiting for a restart
std::atomic<bool> g_running{false};

std::string app(const std::string& rel) { return fsx::join(fsx::app_dir(), rel); }
std::string state_path() { return app("data\\update_state.json"); }

#ifdef _WIN32
std::string exe_path() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    if (!n || n >= MAX_PATH * 2) return "";
    int need = WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)need, '\0');
    WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, &s[0], need, nullptr, nullptr);
    return s;
}

std::wstring wide(const std::string& s) {
    int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)(need > 0 ? need - 1 : 0), L'\0');
    if (need > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], need);
    return w;
}

#endif

std::vector<int> parts(const std::string& v) {
    std::vector<int> out;
    std::string cur;
    for (char ch : v) {
        if (isdigit((unsigned char)ch))
            cur += ch;
        else if (!cur.empty()) {
            out.push_back(atoi(cur.c_str()));
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(atoi(cur.c_str()));
    while (out.size() < 3) out.push_back(0);
    return out;
}

[[maybe_unused]] std::string hex_sha256(const std::string& data) {
    std::string raw = hashing::sha256(data);
    if (raw.size() == 64) return str::lower(raw);   // already hex
    static const char* H = "0123456789abcdef";
    std::string out;
    for (unsigned char ch : raw) {
        out += H[ch >> 4];
        out += H[ch & 15];
    }
    return out;
}

// The release file this build updates itself from.
#ifdef _WIN32
const char* const ASSET = "reconx.exe";
const char* const OLD_ASSET = "omnisight" ".exe";   // releases from before the rename (split so renames leave it alone)
#else
const char* const ASSET = "reconx-linux-x86_64";
const char* const OLD_ASSET = "omnisight-linux-x86_64";
#endif

// Pull a release out of the GitHub API answer.
bool from_github(const std::string& repo, Release& out, std::string& err) {
    std::vector<std::pair<std::string, std::string>> h{{"Accept", "application/vnd.github+json"},
                                                       {"User-Agent", "ReconX-updater"}};
    json j = http::get_json("https://api.github.com/repos/" + repo + "/releases/latest", 15, h);
    if (!j.is_object() || !j.contains("tag_name") || !j["tag_name"].is_string()) {
        err = "no release found for " + repo;
        return false;
    }
    out.version = j["tag_name"].get<std::string>();
    if (!out.version.empty() && (out.version[0] == 'v' || out.version[0] == 'V')) out.version.erase(0, 1);
    if (j.contains("body") && j["body"].is_string()) out.notes = str::squash(j["body"].get<std::string>());
    std::string sha_url;
    if (j.contains("assets") && j["assets"].is_array())
        for (const auto& a : j["assets"]) {
            if (!a.is_object() || !a.contains("name") || !a["name"].is_string()) continue;
            if (!a.contains("browser_download_url") || !a["browser_download_url"].is_string()) continue;
            std::string name = str::lower(a["name"].get<std::string>()), link = a["browser_download_url"].get<std::string>();
            if (name == ASSET || (name == OLD_ASSET && out.url.empty())) out.url = link;
            if (name == std::string(ASSET) + ".sha256" || (name == std::string(OLD_ASSET) + ".sha256" && sha_url.empty())) sha_url = link;
        }
    if (out.url.empty()) {
        err = "the latest release of " + repo + " has no " + ASSET + " asset";
        return false;
    }
    if (!sha_url.empty()) {
        http::Resp r = http::get(sha_url, 15, 4096);
        if (r.ok()) {
            std::string t = str::trim(r.body);
            size_t sp = t.find_first_of(" \t\r\n");
            out.sha256 = str::lower(sp == std::string::npos ? t : t.substr(0, sp));
        }
    }
    return true;
}

bool from_manifest(const std::string& url, Release& out, std::string& err) {
    http::Resp r = http::get(url, 15, 1'000'000);
    if (!r.ok()) {
        err = "could not read the update manifest (" + (r.status ? std::to_string(r.status) : r.error) + ")";
        return false;
    }
    return parse_manifest(r.body, url, out, err);
}

long long now_s() { return (long long)time(nullptr); }

}   // namespace

bool parse_manifest(const std::string& body, const std::string& base_url, Release& out, std::string& err) {
    err.clear();
    out = Release{};
    json j = json::parse(body, nullptr, false);
    if (!j.is_object()) {
        err = "the update manifest is not valid JSON";
        return false;
    }
    auto S = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
    out.version = str::trim(S("version"));
    out.url = str::trim(S("url"));
    out.sha256 = str::lower(str::trim(S("sha256")));
    out.notes = str::squash(S("notes"));
    if (out.version.empty() || out.url.empty()) {
        err = "the update manifest is missing version or url";
        return false;
    }
    if (out.url.find("://") == std::string::npos) out.url = http::urljoin(base_url, out.url);
    return true;
}

std::string source() { return str::trim(CONF.update_url); }

bool newer(const std::string& a, const std::string& b) {
    std::vector<int> x = parts(a), y = parts(b);
    for (size_t i = 0; i < 3; i++)
        if (x[i] != y[i]) return x[i] > y[i];
    return false;
}

bool check(Release& out, std::string& err) {
    err.clear();
    std::string src = source();
    if (src.empty()) {
        err = "no update source is configured (Settings → update source)";
        return false;
    }
    out = Release{};
    bool got = src.find("://") == std::string::npos ? from_github(src, out, err) : from_manifest(src, out, err);
    if (!got) return false;
    if (!str::starts(str::lower(out.url), "https://")) {
        err = "the release is not served over HTTPS — refusing it";
        return false;
    }
    return true;
}

#ifndef _WIN32
// Linux: a copy the user owns (a release download or a source checkout) swaps itself like the
// Windows build does. A copy installed by the package manager (/usr/bin, owned by root) is
// left to the package manager.
bool self_updatable(std::string& why) {
    std::string self = plat::self_exe();
    if (self.empty()) { why = "could not locate the running program"; return false; }
    size_t sl = self.find_last_of('/');
    std::string dir = sl == std::string::npos ? "." : self.substr(0, sl);
    if (access(self.c_str(), W_OK) != 0 || access(dir.c_str(), W_OK) != 0) {
        why = "this copy is installed by your package manager, so update it there (Gentoo: emerge --sync, then emerge -u net-analyzer/reconx)";
        return false;
    }
    return true;
}

bool install(const Release& r, std::string& err) {
    err.clear();
    std::lock_guard<std::mutex> one_at_a_time(g_install_mx);
    if (ready() == r.version) return true;
    if (!self_updatable(err)) return false;
    if (r.empty()) { err = "nothing to install"; return false; }
    if (!str::starts(str::lower(r.url), "https://")) { err = "refusing a download that is not HTTPS"; return false; }
    if (r.sha256.size() != 64) { err = "the release publishes no SHA-256, so the download cannot be verified"; return false; }
    http::Resp got = http::get(r.url, 120, 160'000'000);
    if (!got.ok()) { err = "download failed (" + (got.status ? std::to_string(got.status) : got.error) + ")"; return false; }
    if (got.body.size() < 200'000 || got.body.compare(0, 4, "\x7f" "ELF") != 0) { err = "the download is not a Linux program"; return false; }
    if (hex_sha256(got.body) != r.sha256) { err = "the download did not match its published SHA-256 \xe2\x80\x94 discarded"; return false; }
    std::string self = plat::self_exe(), staged = self + ".new";
    if (!fsx::write(staged, got.body)) { err = "could not write " + staged + " (is the folder writable?)"; return false; }
    chmod(staged.c_str(), 0755);
    // rename() replaces the file atomically; the running program keeps its old copy until it exits.
    if (rename(staged.c_str(), self.c_str()) != 0) {
        unlink(staged.c_str());
        err = "could not put the new program in place";
        return false;
    }
    {
        std::lock_guard<std::mutex> g(g_mx);
        g_ready = r.version;
    }
    fsx::write(state_path(), json{{"checked", now_s()}, {"installed", r.version}, {"notes", r.notes}}.dump(2));
    return true;
}

void sweep() {
    std::string self = plat::self_exe();
    if (!self.empty()) unlink((self + ".new").c_str());
    std::string raw = fsx::read(state_path(), 100'000);
    json j = json::parse(raw.empty() ? "{}" : raw, nullptr, false);
    if (!j.is_object() || !j.contains("installed") || !j["installed"].is_string()) return;
    if (!newer(j["installed"].get<std::string>(), OMNISIGHT_VERSION)) {
        j.erase("installed");
        fsx::write(state_path(), j.dump(2));
    }
}
#else
bool install(const Release& r, std::string& err) {
    err.clear();
    std::lock_guard<std::mutex> one_at_a_time(g_install_mx);
    if (ready() == r.version) return true;   // the background check already fetched this one
    if (r.empty()) {
        err = "nothing to install";
        return false;
    }
    if (!str::starts(str::lower(r.url), "https://")) {
        err = "refusing a download that is not HTTPS";
        return false;
    }
    if (r.sha256.size() != 64) {
        err = "the release publishes no SHA-256, so the download cannot be verified";
        return false;
    }
    http::Resp got = http::get(r.url, 120, 160'000'000);
    if (!got.ok()) {
        err = "download failed (" + (got.status ? std::to_string(got.status) : got.error) + ")";
        return false;
    }
    if (got.body.size() < 200'000 || got.body.compare(0, 2, "MZ") != 0) {
        err = "the download is not a Windows program";
        return false;
    }
    if (hex_sha256(got.body) != r.sha256) {
        err = "the download did not match its published SHA-256 — discarded";
        return false;
    }

    std::string self = exe_path();
    if (self.empty()) {
        err = "could not locate the running program";
        return false;
    }
    std::string staged = self + ".new", old = self + ".old";
    if (!fsx::write(staged, got.body)) {
        err = "could not write " + staged + " (is the folder writable?)";
        return false;
    }
    // Windows will not overwrite a running exe, but it will rename one out of the way.
    DeleteFileW(wide(old).c_str());
    if (!MoveFileExW(wide(self).c_str(), wide(old).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        // the previous .old may still be held open; park this one under a free name instead
        old = self + ".old" + std::to_string((long long)GetTickCount64());
        if (!MoveFileExW(wide(self).c_str(), wide(old).c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(wide(staged).c_str());
            err = "could not move the current program aside";
            return false;
        }
    }
    if (!MoveFileExW(wide(staged).c_str(), wide(self).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(wide(old).c_str(), wide(self).c_str(), MOVEFILE_REPLACE_EXISTING);   // put it back
        DeleteFileW(wide(staged).c_str());
        err = "could not put the new program in place";
        return false;
    }
    {
        std::lock_guard<std::mutex> g(g_mx);
        g_ready = r.version;
    }
    fsx::write(state_path(), json{{"checked", now_s()}, {"installed", r.version}, {"notes", r.notes}}.dump(2));
    return true;
}

void sweep() {
    std::string self = exe_path();
    if (!self.empty()) {
        DeleteFileW(wide(self + ".old").c_str());
        DeleteFileW(wide(self + ".new").c_str());
        WIN32_FIND_DATAW f;   // and any uniquely-named leftovers from a busy swap
        HANDLE h = FindFirstFileW(wide(self + ".old*").c_str(), &f);
        if (h != INVALID_HANDLE_VALUE) {
            size_t slash = self.find_last_of("\\/");
            std::wstring dir = wide(slash == std::string::npos ? "." : self.substr(0, slash));
            do DeleteFileW((dir + L"\\" + f.cFileName).c_str());
            while (FindNextFileW(h, &f));
            FindClose(h);
        }
    }
    std::string raw = fsx::read(state_path(), 100'000);
    json j = json::parse(raw.empty() ? "{}" : raw, nullptr, false);
    if (!j.is_object() || !j.contains("installed") || !j["installed"].is_string()) return;
    // the staged build is the one running now: stop announcing it
    if (!newer(j["installed"].get<std::string>(), OMNISIGHT_VERSION)) {
        j.erase("installed");
        fsx::write(state_path(), j.dump(2));
    }
}

#endif

std::string ready() {
    std::lock_guard<std::mutex> g(g_mx);
    return g_ready;
}

void begin_background_check() {
#ifndef _WIN32
    { std::string why; if (!self_updatable(why)) return; }   // package-managed copy: see install()
#endif
    if (!CONF.auto_update || source().empty()) return;
    if (g_running.exchange(true)) return;
    std::thread([] {
        std::string raw = fsx::read(state_path(), 100'000);
        json j = json::parse(raw.empty() ? "{}" : raw, nullptr, false);
        long long last = j.is_object() && j.contains("checked") && j["checked"].is_number_integer()
                             ? j["checked"].get<long long>()
                             : 0;
        if (now_s() - last < 6 * 3600) return;   // at most four looks a day
        Release r;
        std::string err;
        if (!check(r, err) || !newer(r.version, OMNISIGHT_VERSION)) {
            if (!j.is_object()) j = json::object();
            j["checked"] = now_s();
            fsx::write(state_path(), j.dump(2));
            return;
        }
        install(r, err);   // quiet either way: this must never interrupt a search
    }).detach();
}

}   // namespace upd
