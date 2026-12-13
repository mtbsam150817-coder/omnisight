// ReconX — all-in-one OSINT console for cmd / PowerShell / Windows Terminal.
//   reconx.exe              (intro animation, then the console)
//   reconx.exe --no-intro
#include "platform.hpp"
#ifndef _WIN32
#include <sys/stat.h>
#include <cstring>
#endif

#ifdef _WIN32
#include <shellapi.h>
#endif
#ifdef _WIN32
#include <shlobj.h>
#endif
#ifdef _WIN32
#include <shobjidl.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "anim.hpp"
#include "bot.hpp"
#include "case.hpp"
#include "common.hpp"
#include "http.hpp"
#include "library.hpp"
#include "lookup.hpp"
#include "modules.hpp"
#include "report.hpp"
#include "update.hpp"

using namespace ui;

static const char* VERSION = OMNISIGHT_VERSION;

#ifdef _WIN32
static void set_clipboard(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0 || !OpenClipboard(nullptr)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n * sizeof(wchar_t));
    if (h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, p, n);
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}

#else
static void set_clipboard(const std::string& s) { plat::clipboard_set(s); }
#endif

// ── app shortcuts ────────────────────────────────────────────────────────────
// "ReconX" in the Start menu (so Windows search finds it) and on the desktop, with the
// app's own icon. Clicking one opens the desktop window. Made once on first run; after that the
// person decides (Settings → L), so a shortcut they delete stays deleted.
#ifdef _WIN32
namespace shortcuts {
static std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}
static std::vector<std::wstring> paths() {
    std::vector<std::wstring> v;
    std::wstring a = known(FOLDERID_Programs), b = known(FOLDERID_Desktop);
    if (!a.empty()) v.push_back(a + L"\\ReconX.lnk");
    if (!b.empty()) v.push_back(b + L"\\ReconX.lnk");
    return v;
}
static bool make() {
    wchar_t self[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    if (!n || n >= MAX_PATH * 2) return false;
    std::wstring exe(self, n), dir = exe.substr(0, exe.find_last_of(L"\\/"));
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = true;
    for (const std::wstring& lnk : paths()) {
        IShellLinkW* sl = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
            ok = false;
            continue;
        }
        sl->SetPath(exe.c_str());
        sl->SetWorkingDirectory(dir.c_str());
        sl->SetIconLocation(exe.c_str(), 0);
        sl->SetDescription(L"ReconX - OSINT desktop app");
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            if (FAILED(pf->Save(lnk.c_str(), TRUE))) ok = false;
            pf->Release();
        } else
            ok = false;
        sl->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}
static void remove() {
    for (const std::wstring& lnk : paths()) DeleteFileW(lnk.c_str());
}
static void first_run(bool from_window = false) {
    if (CONF.shortcuts_made || !CONF.shortcuts || (!from_window && !console_input())) return;   // a person, not a script
    make();
    CONF.shortcuts_made = true;
    CONF.save();
}
}  // namespace shortcuts
#else
// Linux: an entry in the desktop's application menu (~/.local/share/applications), the same
// way the Start menu shortcut works on Windows. A packaged install ships its own, so a copy
// under /usr makes none.
#include "gui_icon.hpp"
namespace shortcuts {
static std::string path() { return plat::data_home() + "/applications/reconx.desktop"; }
static bool make() {
    std::string exe = plat::self_exe();
    if (str::starts(exe, "/usr/")) return true;
    std::string dir = exe.substr(0, exe.find_last_of('/'));
    std::string esc;   // the Exec key quotes with "…" and escapes \ " ` $
    for (char ch : exe) {
        if (ch == '"' || ch == '`' || ch == '$' || ch == '\\') esc += '\\';
        esc += ch;
    }
    fsx::mkdirs(plat::data_home() + "/applications");
    std::string icon_dir = plat::data_home() + "/icons/hicolor/128x128/apps";
    fsx::mkdirs(icon_dir);
    fsx::write(icon_dir + "/reconx.png", std::string((const char*)ICON_PNG, sizeof ICON_PNG));
    return fsx::write(path(), "[Desktop Entry]\nType=Application\nName=ReconX\nGenericName=OSINT Toolkit\n"
                              "Comment=Beginner-friendly OSINT desktop app\nExec=\"" + esc + "\"\nPath=" + dir +
                              "\nIcon=" + icon_dir + "/reconx.png\nTerminal=false\nStartupWMClass=reconx\n"
                              "Categories=Network;Security;\nKeywords=osint;recon;\nActions=Console;\n\n"
                              "[Desktop Action Console]\nName=ReconX console\nExec=\"" + esc + "\" --cli\nTerminal=true\n");
}
static void remove() { plat::remove_file(path()); }
static void first_run(bool from_window = false) {
    if (CONF.shortcuts_made || !CONF.shortcuts || (!from_window && !console_input())) return;   // a person, not a script
    make();
    CONF.shortcuts_made = true;
    CONF.save();
}
}  // namespace shortcuts
#endif

// ── first-run setup ──────────────────────────────────────────────────────────
// A copy downloaded on its own from GitHub is just reconx.exe. On its first start it fetches
// the search databases it needs, then offers to install the recon arsenal (Nmap, Wireshark,
// theHarvester, SpiderFoot …). The installer script travels inside the exe as a resource, so it
// works without install.bat sitting next to it.
namespace setup {
#ifndef _WIN32
static std::string installer_text() { return plat::resource("install.sh"); }
static const char* INSTALLER = "install.sh";
#else
static const char* INSTALLER = "install.bat";
static std::string installer_text() {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!r) return "";
    HGLOBAL g = LoadResource(nullptr, r);
    DWORD n = SizeofResource(nullptr, r);
    const char* p = g ? (const char*)LockResource(g) : nullptr;
    return p && n ? std::string(p, n) : std::string();
}
#endif

// Write install.bat next to the program (refreshing an older copy) and start it in its own
// window, so ReconX stays usable while the tools install.
// ── background install ───────────────────────────────────────────────────────
// On the first start the installer runs hidden while the intro plays, writing to
// data\install.log. Only Windows' own UAC prompts and the Nmap + Npcap installer (Npcap's
// licence wants clicks; it comes last) show up. It keeps going if ReconX is closed.
#ifdef _WIN32
static HANDLE BG_PROC = nullptr;
#else
static long BG_PROC = 0;   // the background installer's process id
#endif
static std::string install_log() { return fsx::join(fsx::app_dir(), "data\\install.log"); }

#ifdef _WIN32
static std::wstring wstr(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring o((size_t)std::max(0, n - 1), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &o[0], n);
    return o;
}

#endif

static bool write_installer(std::string& bat, std::string& err) {
    bat = fsx::join(fsx::app_dir(), INSTALLER);
    std::string text = installer_text();
    if (text.empty() && !fsx::is_file(bat)) {
        err = "the installer is missing from this build";
        return false;
    }
    if (!text.empty() && fsx::read(bat, 1'000'000) != text && !fsx::write(bat, text)) {
        err = "could not write " + bat + " (is the folder writable?)";
        return false;
    }
#ifndef _WIN32
    chmod(bat.c_str(), 0755);
#endif
    return true;
}

// Seconds since the log was last written, or -1 when there is none.
static long long log_age() {
#ifndef _WIN32
    return plat::file_age_seconds(install_log());
#else
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(wstr(install_log()).c_str(), GetFileExInfoStandard, &a)) return -1;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto q = [](FILETIME f) { return ((long long)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    return (q(now) - q(a.ftLastWriteTime)) / 10'000'000;
#endif
}

static std::string log_tail() {
    std::string s = fsx::read(install_log(), 4'000'000);
    return s.size() > 200'000 ? s.substr(s.size() - 200'000) : s;
}

// A hidden installer is running: ours, or one an earlier session started that is still writing.
static bool bg_running() {
#ifdef _WIN32
    if (BG_PROC) return WaitForSingleObject(BG_PROC, 0) == WAIT_TIMEOUT;
#else
    if (BG_PROC) return plat::running(BG_PROC);
#endif
    long long age = log_age();
    return age >= 0 && age < 20 * 60 && log_tail().find("[DONE]") == std::string::npos;
}

static bool start_background_install(std::string& err) {
    if (bg_running()) return true;
    std::string bat;
    if (!write_installer(bat, err)) return false;
#ifdef _WIN32
    fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE log = CreateFileW(wstr(install_log()).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (log == INVALID_HANDLE_VALUE || nul == INVALID_HANDLE_VALUE) {
        if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        err = "could not write " + install_log();
        return false;
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = log;
    si.hStdError = log;
    std::wstring cmd = L"cmd.exe /d /s /c \"\"" + wstr(bat) + L"\" /auto /quiet\"";
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr,
                             wstr(fsx::app_dir()).c_str(), &si, &pi);
    CloseHandle(log);
    CloseHandle(nul);
    if (!ok) {
        err = "Windows would not start the installer";
        return false;
    }
    CloseHandle(pi.hThread);
    BG_PROC = pi.hProcess;
    return true;
}
#else
    fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
    // keeps going if ReconX closes (not stopped with it); system packages it cannot install
    // without a password are listed in the log with the emerge line to run
    long pid = plat::spawn_background("/bin/sh \"" + bat + "\" --auto --quiet", fsx::app_dir(), install_log(), false);
    if (pid < 0) {
        err = "could not start the installer";
        return false;
    }
    BG_PROC = pid;
    return true;
}

#endif

static size_t count(const std::string& s, const std::string& what) {
    size_t n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) n++;
    return n;
}

// One short line for the status bar and the intro: what the installer is doing, or how it ended.
// Empty when no background install has ever run.
std::string install_progress() {
    if (!BG_PROC && log_age() < 0) return "";
    std::string t = log_tail();
    if (t.empty()) return bg_running() ? "Installing the recon arsenal…" : "";
    size_t ok = count(t, "[OK]"), bad = count(t, "[!!]");
    if (!bg_running()) {
        if (t.find("[DONE]") == std::string::npos) return "";   // an old, interrupted run: say nothing
        if (!BG_PROC && log_age() > 6 * 3600) return "";   // finished long ago
        size_t d = t.rfind("[DONE]"), f = t.find("fail=", d);
        if (f != std::string::npos) {   // the summary lists each tool once: "ok= A, B, fail= C,"
            size_t e = t.find_first_of("\r\n", f);
            std::string okl = t.substr(d, f - d), fl = t.substr(f + 5, e == std::string::npos ? std::string::npos : e - f - 5);
            ok = count(okl, ",");
            bad = count(fl, ",");
        }
        return "Recon arsenal: " + std::to_string(ok) + " ready" + (bad ? " · " + std::to_string(bad) + (bad == 1 ? " problem (I)" : " problems (I)") : "");
    }
    std::string step;
    for (size_t p = t.rfind("[..]"); p != std::string::npos;) {
        size_t e = t.find_first_of("\r\n", p);
        step = str::trim(t.substr(p + 4, e == std::string::npos ? std::string::npos : e - p - 4));
        break;
    }
    if (step.rfind("installing ", 0) == 0) step = step.substr(11);
    size_t cut = step.find("  ");
    if (cut != std::string::npos) step = step.substr(0, cut);
    cut = step.find(" - ");
    if (cut != std::string::npos) step = step.substr(0, cut);
    if (step.empty()) step = "system apps";   // the winget checks print no [..] when all is there
    return "Installing tools · " + std::to_string(ok + bad) + " done" + (step.empty() ? "" : " · " + step);
}

static bool run_installer(std::string& err) {
    std::string bat;
    if (!write_installer(bat, err)) return false;
#ifdef _WIN32
    auto w = wstr;
    std::wstring args = L"/c \"\"" + w(bat) + L"\" /auto\"";
    HINSTANCE h = ShellExecuteW(nullptr, L"open", L"cmd.exe", args.c_str(), w(fsx::app_dir()).c_str(), SW_SHOWNORMAL);
    if ((INT_PTR)h <= 32) {
        err = "Windows would not start the installer";
        return false;
    }
    return true;
}
#else
    if (!plat::open_terminal("ReconX installer", "/bin/sh \"" + bat + "\" --auto", fsx::app_dir())) {
        err = "could not open a terminal for the installer";
        return false;
    }
    return true;
}

#endif

static bool have_data() {
    std::string d = fsx::join(fsx::app_dir(), "data");
    return fsx::is_file(fsx::join(d, "sherlock\\data.json")) && fsx::is_file(fsx::join(d, "consensus\\sites.json"));
}

// The databases: Sherlock, Maigret and Consensus for usernames, and the tool library.
static void fetch_data() {
    fsx::mkdirs(fsx::join(fsx::app_dir(), "data"));
    out("");
    out("  " + acc("First start:", true) + dim(" downloading the search databases (about 40 MB, once)."));
    std::vector<std::string> got;
    {
        Spinner sp("Sherlock, Maigret and Consensus site lists");
        got = lookup::update();
    }
    out("  " + (got.empty() ? c("Could not download the lookup databases — check the connection, then press U on the home screen.", WARN)
                            : c("Lookup databases ready: ", OK) + c(str::join(got, ", "), TEXT)));
    std::string readme = fsx::join(fsx::app_dir(), "data\\source_README.md");
    if (!fsx::is_file(readme)) {
        http::Resp r;
        {
            Spinner sp("the tool library");
            r = http::get(library::SOURCE_URL, 30, 20'000'000);
        }
        if (r.ok() && r.body.find('|') != std::string::npos) {
            fsx::write(readme, r.body);
            out("  " + c("Tool library ready.", OK));
        } else
            out("  " + c("Could not download the tool library — press U later to try again.", WARN));
    }
}

static int missing_tools() {
    int n = 0;
    for (auto& t : mod::tool_status())   // API keys are typed in Settings, not installed
        if (t.path.empty() && t.install.rfind("Settings", 0) != 0) n++;
    return n;
}

// Every person who starts ReconX gets the whole arsenal: the first time tools are missing,
// the installer starts hidden right away, so it works while the databases download and the
// intro plays. Settings → I turns this off; Tool status (I) → i runs it again in a window.
static void start_arsenal() {
    if (!console_input() || !CONF.auto_install || CONF.arsenal_auto_done) return;   // a person, once
    if (missing_tools() == 0) return;
    std::string err;
    if (start_background_install(err)) {
        CONF.arsenal_auto_done = true;
        CONF.arsenal_offered = true;
        CONF.save();
    }
}

static void first_run() {
    start_arsenal();                                    // hidden installer first, so it overlaps
    if (!have_data()) fetch_data();                     // needed by every search, scripted or not
    if (!console_input() || CONF.arsenal_offered) return;   // the install offer is for a person, once
    CONF.arsenal_offered = true;
    CONF.save();
    int miss = missing_tools();
    if (miss == 0) return;
    out("");
    outl(box({wht("Install the recon arsenal?", true),
              "",
              dim("ReconX can drive these tools. ") + c(std::to_string(miss), WARN) + dim(" of them are not installed yet:"),
#ifdef _WIN32
              c("  Nmap + Npcap · Wireshark (tshark) · Maltego · Git · Python 3.12 + 3.14", TEXT) + dim("   via winget"),
#else
              c("  Nmap · Wireshark (tshark) · Git · Python 3 · Node.js", TEXT) + dim("   via emerge (or your package manager)"),
#endif
              c("  theHarvester · SpiderFoot · VoidAccess · holehe · Eyes · Phunter", TEXT) + dim("   into tools\\"),
              c("  Mr.Holmes · Osintgram · Amass · recon-ng · God's Eye View · Netryx", TEXT) + dim("   next to ReconX"),
              "",
#ifdef _WIN32
              dim("It runs in the background, so you can keep using ReconX meanwhile. Windows asks"),
              dim("for permission (UAC) for each system app: click Yes. In the Nmap installer keep Npcap"),
              dim("ticked. Takes 10–40 minutes; Netryx downloads several GB of AI models."),
#else
              dim("It opens in a terminal window, so you can keep using ReconX meanwhile. System"),
              dim("packages go through sudo emerge (it asks for your password); the Python tools go"),
              dim("into tools/ without root. Takes 10–40 minutes; Netryx downloads several GB."),
#endif
              dim("Every module works without these — you can install later from Tool status (I)."),
             },
             width(), "Recon arsenal", ACCENT));
    if (str::lower(ask(dim("Install everything now? [Y/n]"), false)) == "n") {
        out("  " + dim("Skipped. Press I on the home screen whenever you want to install them."));
        return;
    }
    std::string err;
#ifndef _WIN32
    if (run_installer(err)) out("  " + c("The installer opened in a terminal window.", OK) + dim(" Progress also shows on the home screen's status line."));
    else
#endif
    if (start_background_install(err)) out("  " + c("Installing in the background.", OK) + dim(" Progress shows on the home screen's status line."));
    else out("  " + c("Could not start the installer: ", BAD) + c(err, TEXT));
}
}  // namespace setup

// The desktop app's "Install all tools" button (gui.cpp): the installer in a window of its own.
bool start_tool_installer(std::string& err) { return setup::run_installer(err); }

struct App {
    // ui::pause, by name: POSIX has a pause() of its own
    static void pause(const std::string& msg = "Enter back · q main menu") { ui::pause(msg); }
    library::Library lib{fsx::join(fsx::app_dir(), "data\\tools.json")};
    std::vector<ResultPtr> results;
    std::vector<report::Link> links;
    std::string status = "Ready";
    std::string public_ip = "checking…";
    std::mutex ip_mx;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    App() {
        if (lib.tools.empty() && fsx::is_file(fsx::join(fsx::app_dir(), "data\\source_README.md"))) {
            library::build(fsx::read(fsx::join(fsx::app_dir(), "data\\source_README.md")), lib.path);
            lib.load();
        }
        apply();
        start_clock();
        std::thread([this] {
            auto r = http::get("https://api.ipify.org", 8);
            std::lock_guard<std::mutex> g(ip_mx);
            public_ip = r.ok() && r.body.size() < 50 ? str::trim(r.body) : "offline";
        }).detach();
    }

    void apply() {
        CONF.apply();
        bot::CFG.depth = CONF.bot_depth;
        bot::CFG.max_entities = CONF.bot_max;
        bot::CFG.web = CONF.bot_web;
    }

    std::string shown_ip() {
        std::lock_guard<std::mutex> g(ip_mx);
        auto p = str::split(public_ip, '.');
        if (CONF.mask_ip && p.size() == 4) return p[0] + ".•••.•••." + p[3];
        return public_ip;
    }

    std::string stats_line() {
        auto cs = lookup::stats();
        std::string inst = setup::install_progress();
        if (!inst.empty()) return inst;
        return "Sherlock " + std::to_string(cs.sherlock) + " + Maigret " + str::fmt_int(cs.maigret) + " + Consensus " + str::fmt_int(cs.consensus + cs.user_rules + cs.email_rules) +
               " checks · " + str::fmt_int(lib.tools.size()) + " tools · " + std::to_string(mod::all().size()) + " modules";
    }

    // ── Swedish time ─────────────────────────────────────────────────────────
    // Stockholm: CET (UTC+1), summer time CEST (UTC+2) from the last Sunday of March to the last
    // Sunday of October, switching at 01:00 UTC (the EU rule).
    static SYSTEMTIME stockholm_now() {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER u{{ft.dwLowDateTime, ft.dwHighDateTime}};
        SYSTEMTIME st;
        FileTimeToSystemTime(&ft, &st);
        auto last_sunday = [](int year, int month) {   // day of month
            int last = month == 3 ? 31 : 31;           // March and October both have 31 days
            std::tm t{};
            t.tm_year = year - 1900; t.tm_mon = month - 1; t.tm_mday = last; t.tm_hour = 12;
            _mkgmtime(&t);
            return last - t.tm_wday;
        };
        auto key = [](int mo, int d, int h) { return (mo * 100 + d) * 100 + h; };
        int now = key(st.wMonth, st.wDay, st.wHour);
        bool summer = now >= key(3, last_sunday(st.wYear, 3), 1) && now < key(10, last_sunday(st.wYear, 10), 1);
        u.QuadPart += (ULONGLONG)(summer ? 2 : 1) * 3600ULL * 10000000ULL;
        ft.dwLowDateTime = u.LowPart;
        ft.dwHighDateTime = u.HighPart;
        FileTimeToSystemTime(&ft, &st);
        return st;
    }
    // HH:MM in three-row block digits (16 columns), then a line with the day and date
    static std::vector<std::string> clock_lines() {
        static const char* D[10][3] = {{"█▀█", "█ █", "▀▀▀"}, {"▀█ ", " █ ", "▀▀▀"}, {"▀▀█", "█▀▀", "▀▀▀"}, {"▀▀█", " ▀█", "▀▀▀"},
                                       {"█ █", "▀▀█", "  ▀"}, {"█▀▀", "▀▀█", "▀▀▀"}, {"█▀▀", "█▀█", "▀▀▀"}, {"▀▀█", "  █", "  ▀"},
                                       {"█▀█", "█▀█", "▀▀▀"}, {"█▀█", "▀▀█", "▀▀▀"}};
        static const char* COLON[3] = {"  ", "▀ ", "▀ "};
        static const char* DAY[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static const char* MON[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        SYSTEMTIME t = stockholm_now();
        int v[4] = {t.wHour / 10, t.wHour % 10, t.wMinute / 10, t.wMinute % 10};
        std::vector<std::string> rows(3);
        for (int r = 0; r < 3; r++) {
            std::string s;
            for (int i = 0; i < 4; i++) {
                s += D[v[i]][r];
                if (i % 2 == 0) s += " ";
                else if (i < 3) s += std::string(" ") + COLON[r];
            }
            rows[r] = gradient(s, ACCENT, WHITE, true);
        }
        char date[48];
        snprintf(date, sizeof date, "%s %d %s %d", DAY[t.wDayOfWeek], t.wDay, MON[t.wMonth - 1], t.wYear);
        rows.push_back(dim(date));
        return rows;
    }
    // where the clock sits on the home screen (1-based); 0 = not shown. A thread repaints it
    // every second while the home prompt waits for input.
    std::atomic<int> clock_row{0}, clock_col{0};
    std::atomic<bool> at_home{false};
    void start_clock() {
        std::thread([this] {
            for (;;) {
                SYSTEMTIME st;
                GetSystemTime(&st);
                Sleep(1000 - st.wMilliseconds + 5);   // on the second
                if (!at_home || !clock_row) continue;
                auto rows = clock_lines();
                std::string s = "\x1b" "7";
                for (size_t i = 0; i < rows.size(); i++)
                    s += "\x1b[" + std::to_string(clock_row + (int)i) + ";" + std::to_string(clock_col) + "H" + rows[i] + RESET;
                s += "\x1b" "8";
                std::lock_guard<std::mutex> g(OUT_MX);
                if (!at_home) continue;
                fputs(s.c_str(), stdout);
                fflush(stdout);
            }
        }).detach();
    }

    // ── home screen ──────────────────────────────────────────────────────────
    std::vector<std::string> header(int w, bool paths = true) {
        clock_row = 0;
        auto eye = anim::eye_lines();
        auto cs = lookup::stats();
        int maxp = w - 34;
#ifdef _WIN32
        char cwd[MAX_PATH];
        GetCurrentDirectoryA(MAX_PATH, cwd);
#else
        char cwd[4096] = ".";
        if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, ".");
#endif
        if (w >= anim::LOGO_W + 30) {   // wide: blossom-eye + block wordmark, facts alongside
            auto logo = anim::logo_lines();
            std::string sep = c("│ ", FAINT);
            auto clk = clock_lines();   // the database counts live on the status line now
            std::vector<std::string> info = {acc("v" + std::string(VERSION), true), "", clk[0], clk[1], clk[2], clk[3]};
            clock_row = 4;                        // box top on row 1, logo rows from 2: the digits are logo rows 2–4
            clock_col = 4 + anim::LOGO_W + 4;     // " │ " + logo + "  │ "
            std::vector<std::string> rows;
            for (size_t i = 0; i < logo.size(); i++) rows.push_back(logo[i] + "  " + sep + info[i]);
            int half = (w - 26) / 2;
            if (paths)
            rows.push_back(c("✿ ", ACCENT) + dim("Working ") + c(ltrunc(cwd, half), TEXT) + dim("   Reports ") + c(ltrunc(CONF.reports, half), TEXT));
            return box(rows, w);
        }
        std::vector<std::string> rows = {
            eye[0] + "   " + acc("RECONX", true) + dim("  v" + std::string(VERSION)) + "  " + faint("C++ · WinHTTP · HTML reports"),
            eye[1] + "   " + gradient("Open-Source Intelligence Console", ACCENT, WHITE, true),
            eye[2] + "   " + wht(anim::TAGLINE),
            eye[3] + "   " + dim("Working  ") + c(ltrunc(cwd, maxp), TEXT),
            eye[4] + "   " + dim("Reports  ") + c(ltrunc(CONF.reports, maxp), TEXT),
            std::string(16, ' ') + dim("Lookup DB: Sherlock " + std::to_string(cs.sherlock) + " + Maigret " + str::fmt_int(cs.maigret) + " + Consensus " +
                                       str::fmt_int(cs.consensus + cs.user_rules + cs.email_rules) + " checks · " +
                                       str::human_date(cs.built) + "   ·   Library: " + str::fmt_int(lib.tools.size()) + " tools"),
        };
        return box(rows, w);
    }

    std::string home() {
        int w = width();
        // Fit the window: 34 rows shows everything spaced out; the standard 120x30 console gets
        // the bot hint folded into the input box; shorter windows drop the paths and the reminder.
        int tc, th;
        term_size(tc, th);
        bool roomy = th >= 32, paths = th >= 29;
        int col = (w - 2) / 3;
        struct Item { const char* k; const char* name; const char* desc; };
        static const std::vector<Item> c1 = {{"1", "Username", "Sherlock+Maigret+…"}, {"2", "Email", "MX, sites, leaks"},
                                             {"3", "Phone", "Country, apps"}, {"4", "Domain", "WHOIS, DNS, certs"},
                                             {"5", "IP address", "Geo, ASN, rDNS"}, {"6", "Website / URL", "Tech, trackers"},
                                             {"7", "Image / File", "EXIF, GPS, hashes"}, {"8", "Crypto wallet", "Balance, activity"},
                                             {"9", "Dork builder", "Google, GitHub"}, {"B", "Bulk search", "Many at once"},
                                             {"P", "hitta.se", "Swedish directory"}, {"J", "HaveIBeenPwned", "Breaches, passwords"},
                                             {"K", "holehe", "Email → 120+ sites"}, {"SV", "Satellite view", "Real imagery, here"},
                                             {"MM", "More modules", "18 new: WB CO AS CV…"}};
        static const std::vector<Item> c2 = {{"A", "theHarvester", "Hosts, IPs, emails"}, {"D", "SpiderFoot", "200+ module scan"},
                                             {"N", "Nmap", "Ports & services"}, {"W", "Wireshark", "PCAP, live capture"},
                                             {"X", "Shodan", "Exposure & CVEs"}, {"V", "Dark web", "Stealers, ransom"},
                                             {"G", "Geolocate", "Netryx, EXIF, AI"}, {"M", "Maltego export", "MTGX, CSV, GraphML"},
                                             {"I", "Tool status", "Install helpers"}, {"E", "Examples", "Try a search"},
                                             {"Y", "Censys", "Hosts, services, certs"}, {"MH", "Mr.Holmes", "OSINT console"},
                                             {"OG", "Osintgram", "Instagram web app"}, {"AM", "Amass", "Attack surface map"},
                                             {"TI", "Threat intel", "OTX, urlscan, VT"}};
        static const std::vector<Item> c3 = {{"O", "Eyes", "Email → profiles"}, {"T", "Phunter", "Phone intel"},
                                             {"Z", "GhostTrack", "IP, phone, user"}, {"GV", "Live map", "God's Eye View"},
                                             {"RN", "recon-ng", "Recon framework"}, {"L", "Tool library", "1,900+ tools"}, {"F", "Find a tool", "Search the library"},
                                             {"R", "Results", ""}, {"CB", "Case board", "Live link graph"}, {"CF", "Case files", "Timeline, notes"},
                                             {"S", "Save report", "HTML graph + JSON"},
                                             {"C", "Settings", "Keys, proxy, tools"}, {"H", "Help", "All commands"},
                                             {"U", "Update data", "Refresh databases"}, {"0", "Exit", "End session"}};
        int hits = 0;
        for (auto& r : results) hits += r->hits;
        std::string res_desc = results.empty() ? "none yet" : std::to_string(results.size()) + " searches \xc2\xb7 " + std::to_string(hits) + " hits";
        auto item = [&](const Item& it) {
            int dw = col - 19;
            bool res = it.k[0] == 'R' && !it.k[1];   // Results shows this session's count
            std::string desc = res ? res_desc : it.desc;
            return " " + acc(it.k, true) + (it.k[1] ? " " : "  ") + wht(pad(it.name, 15)) +
                   (dw > 4 ? (res && !results.empty() ? acc(trunc(desc, dw)) : faint(trunc(desc, dw))) : "");
        };
        std::vector<std::string> lines = header(w, paths);
        lines.push_back(pad(" " + acc("✿ ", true) + wht("Core search", true), col) + pad(" " + acc("✿ ", true) + wht("Recon arsenal", true), col) +
                        " " + acc("✿ ", true) + wht("More tools & session", true));
        size_t menu_rows = std::max({c1.size(), c2.size(), c3.size()});
        for (size_t i = 0; i < menu_rows; i++) {
            std::string a = i < c1.size() ? item(c1[i]) : "";
            std::string b = i < c2.size() ? item(c2[i]) : "";
            std::string c = i < c3.size() ? item(c3[i]) : "";
            lines.push_back(pad(trunc_ansi(a, col), col) + pad(trunc_ansi(b, col), col) + c);
        }
        // one prompt, one status line
        if (roomy) lines.push_back("");
        std::string inbox_title = "Type anything to search everything  \xc2\xb7  or a key above  \xc2\xb7  / for commands";
        auto inbox = box({acc("›", true) + " "}, w, inbox_title, ACCENT, DIM);
        lines.insert(lines.end(), inbox.begin(), inbox.end());
        int up = (int)std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        char sess[32];
        snprintf(sess, sizeof sess, "%02d:%02d:%02d", up / 3600, up % 3600 / 60, up % 60);
        std::string dot = dim("  \xc2\xb7  ");
        std::string left = " " + acc("\xe2\x97\x8f ", true) + c(trunc(status, w / 3), TEXT) + dot + dim("Session ") + c(sess, TEXT) + dot + dim("IP ") +
                           c(shown_ip(), TEXT) + dot + dim("Shodan ") + (CONF.shodan_key.empty() ? dim("\xe2\x80\x94") : c("\xe2\x9c\x93", OK)) + dot +
                           dim("Proxy ") + (CONF.proxy.empty() ? dim("off") : c("on", OK));
        std::string pending = upd::ready();
        std::string inst = setup::install_progress();
        std::string right = !pending.empty() ? c("v" + pending + " ready \xe2\x80\x94 type /upgrade", OK)
                            : !inst.empty()  ? c(trunc(inst, std::max(20, w / 3)), setup::bg_running() ? WARN : OK)
                                             : faint("lawful use only \xc2\xb7 ") + dim("v" + std::string(VERSION));
        if ((int)vlen(left) + (int)vlen(right) + 2 > w) left = trunc_ansi(left, std::max(10, w - (int)vlen(right) - 2));
        lines.push_back(left + std::string(std::max(1, w - (int)vlen(left) - (int)vlen(right)), ' ') + right);
        clear();
        {
            std::lock_guard<std::mutex> g(OUT_MX);
            std::string all = str::join(lines, "\n");
            fputs(all.c_str(), stdout);
            if (console_input()) fputs("\x1b[2A\x1b[6G", stdout);   // into the prompt box
            else fputs("\n", stdout);
            fputs(SHOW, stdout);
            fputs(fg(WHITE).c_str(), stdout);
            fflush(stdout);
        }
        at_home = console_input();   // the clock ticks while the prompt waits
        std::string v = str::trim(read_line());
        at_home = false;
        if (input_eof() && v.empty()) v = "0";
        out(RESET);
        return v;
    }

    static std::string trunc_ansi(const std::string& s, int w) {
        if ((int)vlen(s) <= w) return s;
        // fall back to a plain truncated version
        return trunc(strip_ansi(s), w);
    }

    // ── running modules ──────────────────────────────────────────────────────
    // every search goes into this session and the open case file
    void record(ResultPtr res, const std::string& from_node = "", const std::string& from_label = "") {
        if (!res) return;
        results.push_back(res);
        cases::add(res, from_node, from_label);
    }

    void run(const std::string& kind, std::string target = "", const std::string& from_node = "", const std::string& from_label = "") {
        const mod::Module* m = mod::get(kind);
        if (!m) return;
        if (target.empty() && kind != "holmes" && kind != "osintgram" && kind != "godseye") {   // those ask for their target themselves
            clear();
            outl(box({acc(m->name, true) + dim("  ·  " + m->desc)}, width()));
            static const std::map<std::string, std::string> hint = {
                {"image", "drag pictures or files here, or a path / image URL"}, {"dorks", "domain, name or keyword"}, {"url", "URL or hostname"},
                {"harvester", "domain"}, {"spiderfoot", "target: domain, IP, email, username or name"},
                {"nmap", "host or IP you are authorised to scan"}, {"wireshark", ".pcap/.pcapng path, or  live"},
                {"shodan", "IP address or domain"}, {"censys", "IP address, domain or certificate SHA-256"}, {"darkweb", "email, domain, username, IP or keyword"},
                {"geolocate", "image path / URL, or  lat, lon"}, {"web", "search query"},
                {"hitta", "Swedish full name, optionally  Name, Town"},
                {"hibp", "email address, domain, latest — or p to check a password"}, {"holehe", "email address"},
                {"eyes", "email address"}, {"phunter", "phone number with +country code, or a .txt of numbers"},
                {"ghosttrack", "IP address, phone number, username — or me for your own IP"},
                {"holmes", "target to search (optional — Mr.Holmes asks again in its menu)"},
                {"osintgram", "Instagram username (optional)"}, {"amass", "domain"},
                {"reconng", "domain (blank = open the recon-ng console)"}, {"livemap", "place or  lat, lon  to fly to (blank = whole world)"}, {"satview", "place, address or  lat, lon"},
                {"wayback", "domain or URL"}, {"company", "company name, organisation number or LEI"},
                {"sanctions", "person's or company's full name"}, {"mailheader", ".eml / .txt path (blank = read the headers from the clipboard)"},
                {"docmeta", "drag a PDF / Word / Excel / PowerPoint file here, or a path / URL"}, {"threat", "IP, domain, URL or file hash"},
                {"activity", "username (Reddit, GitHub or Bluesky)"}, {"aircraft", "registration, Mode S hex or callsign"},
                {"ship", "MMSI (9 digits) or IMO number"}, {"plate", "Swedish number plate, e.g. ABC123"}, {"wigle", "Wi-Fi name (SSID) or router MAC (BSSID)"},
                {"asn", "AS number, IP address or domain"}, {"pgp", "email address, name or key ID"},
                {"typo", "domain, e.g. example.com"}, {"hash", "MD5 / SHA-1 / SHA-256 hash, or drag a file here"},
                {"cve", "CVE ID, e.g. CVE-2021-44228"}, {"favicon", "domain or URL, e.g. example.com"}, {"tor", "IP, relay fingerprint or nickname"}};
            auto it = hint.find(kind);
            target = ask(dim("Enter " + (it != hint.end() ? it->second : str::lower(m->name)) + " (blank = back · q menu):"));
            if (target.empty() && kind != "livemap" && kind != "reconng" && kind != "mailheader") return;
        }
        status = "Searching " + str::lower(m->name);
        ui::CANCEL = false;
        mod::Opt o;
        ResultPtr res = m->fn(target, o);
        if (ui::CANCEL) out("\n  " + c("Interrupted.", WARN));
        ui::CANCEL = false;
        record(res, from_node, from_label);
        status = "Ready";
        after(res, kind);
    }

    void after(ResultPtr res, const std::string& kind) {
        bool related_shown = false;
        for (;;) {
            int w = width();
            out("");
            out(rule(w - 1));
            out("  " + acc(std::to_string(res->hits) + " hits", true) + dim(" · " + std::to_string(res->links.size()) + " links") +
                (res->places.empty() ? "" : "   " + acc("[e]", true) + " " + wht("see the neighbourhood")) +
                dim("   [#] open link · [a] open all hits · [t] related tools · [s] save report · [m] Maltego · Enter back · q menu"));
            std::string v = str::lower(ask(""));
            if (v.empty()) return;
            if (!res->places.empty() && (v == "e" || (str::starts(v, "e") && str::is_digits(str::trim(v.substr(1)))))) {
                const std::pair<std::string, std::string>* pl = &res->places[0];
                std::string n = str::trim(v.substr(1));
                if (!n.empty()) {
                    pl = nullptr;
                    for (auto& p : res->places)
                        if (str::starts(p.first, "#" + n + " ")) pl = &p;
                    if (!pl && n == "1" && !str::starts(res->places[0].first, "#")) pl = &res->places[0];
                    if (!pl) { out("  " + dim("No coordinates for match #" + n + ".")); continue; }
                }
                double la = 0, lo = 0;
                if (sscanf(pl->second.c_str(), "%lf,%lf", &la, &lo) != 2) continue;
                if (!console_input() || !mod::satview_run(la, lo, pl->first, 18, true))
                    fsx::open_url("https://earth.google.com/web/search/" + pl->second);
                out("  " + dim("Back from the neighbourhood of ") + acc(pl->first) + dim("   (press g in it for Google Earth)"));
                continue;
            }
            if (v == "s") save_report();
            else if (v == "m") maltego();
            else if (v == "a") {
                int n = 0;
                for (auto& f : res->findings)
                    if (f.hit && str::starts(f.url, "http") && n < 15) { fsx::open_url(f.url); n++; }
                out("  " + dim("Opened " + std::to_string(n) + " hit links in your browser."));
            } else if (v == "t" && !related_shown) {
                related_shown = true;
                const mod::Module* m = mod::get(kind);
                auto tools = lib.related(m ? m->related : std::vector<std::string>{}, 20);
                res->section("Related tools from the library (" + std::to_string(tools.size()) + ")");
                for (auto* t : tools) res->link(trunc(t->name, 22), t->url, t->desc.substr(0, 60));
            } else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)res->links.size()) {
                auto& l = res->links[std::stoi(v) - 1];
                const std::string GE = "https://earth.google.com/web/search/";
                double gla, glo;
                if (res->kind != "satview" && str::starts(l.second, GE) &&
                    sscanf(l.second.c_str() + GE.size(), "%lf,%lf", &gla, &glo) == 2 && console_input()) {
                    char ll[64];
                    snprintf(ll, sizeof ll, "%.6f,%.6f", gla, glo);
                    std::string label = res->target.empty() ? std::string(ll) : res->target;
                    if (!mod::satview_run(gla, glo, label, 18, true)) fsx::open_url(l.second);
                    out("  " + dim("Back from the satellite view of ") + acc(label) + dim("   (press g in it for Google Earth)"));
                    continue;
                }
                if (str::starts(l.second, "omnisight://")) {
                    std::string rest = l.second.substr(12);
                    size_t s = rest.find('/');
                    return run(rest.substr(0, s), s == std::string::npos ? "" : rest.substr(s + 1));
                }
                fsx::open_url(l.second);
                out("  " + dim("Opened ") + acc(l.first));
            }
        }
    }

    void investigate(const std::string& seed) {
        status = "Bot investigating";
        bot::Investigation inv(seed);
        inv.run();
        auto rs = inv.all_results();
        for (auto& r : rs) record(r);
        auto lk = inv.links();
        links.insert(links.end(), lk.begin(), lk.end());
        cases::add_links(lk);
        status = "Ready";
        if (inv.entities.empty()) {
            pause();
            return;
        }
        inv.summary();
        for (;;) {
            std::string v = str::lower(ask(dim("[#] full results · [a] open found accounts · [s] save HTML report + graph · [m] Maltego · Enter back · q menu:")));
            if (v.empty()) return;
            if (v == "s") save_report();
            else if (v == "m") maltego();
            else if (v == "a") {
                int n = 0;
                for (auto& e : inv.entities)
                    for (auto& r : e->results)
                        for (auto& f : r->findings)
                            if (r->kind == "username" && f.hit && str::starts(f.url, "http") && n < 20) { fsx::open_url(f.url); n++; }
                out("  " + dim("Opened " + std::to_string(n) + " account pages."));
            } else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)inv.entities.size()) {
                for (auto& r : inv.entities[std::stoi(v) - 1]->results) replay(*r);
                inv.summary();
            }
        }
    }

    // ── bulk ─────────────────────────────────────────────────────────────────
    void bulk(std::string arg = "") {
        if (arg.empty()) {
            clear();
            outl(box({acc("Bulk search", true) + dim("  ·  path to a .txt file (one per line) or comma-separated list")}, width()));
            arg = ask(dim("Targets (blank = back · q menu):"));
        }
        if (arg.empty()) return;
        std::string p = arg;
        if (p.size() > 1 && p.front() == '"') p = p.substr(1, p.size() - 2);
        std::vector<std::string> items;
        for (auto& i : fsx::is_file(p) ? str::split(fsx::read(p), '\n') : str::split(arg, ',')) {
            std::string t = str::trim(i);
            if (!t.empty() && t[0] != '#' && items.size() < 100) items.push_back(t);
        }
        std::vector<std::tuple<std::string, std::string, int>> summary;
        mod::BULK = true;
        clear();
        ui::CANCEL = false;
        for (size_t n = 0; n < items.size() && !ui::CANCEL; n++) {
            std::string kind = mod::detect(items[n]);
            if (kind == "file") kind = "image";
            if (kind.empty()) { summary.push_back({items[n], "?", 0}); continue; }
            status = "Bulk " + std::to_string(n + 1) + "/" + std::to_string(items.size());
            auto res = mod::get(kind)->fn(items[n], mod::Opt{});
            record(res);
            summary.push_back({items[n], kind, res->hits});
        }
        mod::BULK = false;
        ui::CANCEL = false;
        std::vector<std::string> rows;
        char h[96];
        snprintf(h, sizeof h, "%-40s %-10s %s", "Target", "Module", "Hits");
        rows.push_back(dim(h));
        for (auto& s : summary)
            rows.push_back(c(pad(trunc(std::get<0>(s), 40), 41), TEXT) + acc(pad(std::get<1>(s), 11)) +
                           c(std::to_string(std::get<2>(s)), std::get<2>(s) ? OK : DIM));
        out("");
        outl(box(rows, width(), "Bulk results · " + std::to_string(summary.size()) + " targets"));
        status = "Ready";
        if (confirm(dim("Save report now?"))) {
            save_report();
            pause();
        }
    }

    // ── library ──────────────────────────────────────────────────────────────
    void library_browser() {
        for (;;) {
            clear();
            int w = width();
            int col = (w - 4) / 2;
            size_t half = (lib.groups.size() + 1) / 2;
            std::vector<std::string> rows;
            for (size_t i = 0; i < half; i++) {
                std::string cells[2];
                for (int k = 0; k < 2; k++) {
                    size_t j = i + k * half;
                    if (j >= lib.groups.size()) continue;
                    char n[8], cnt[12];
                    snprintf(n, sizeof n, "%2zu", j + 1);
                    snprintf(cnt, sizeof cnt, "%5zu", lib.in_group(lib.groups[j].key).size());
                    cells[k] = acc(n, true) + "  " + c(pad(lib.groups[j].name, col - 14), TEXT) + dim(cnt);
                }
                rows.push_back(pad(cells[0], col) + (cells[1].empty() ? "" : "   " + cells[1]));
            }
            outl(box(rows, w, "Tool library · " + str::fmt_int(lib.tools.size()) + " unique tools · similar tools combined"));
            out("  " + dim("Source: ") + acc(library::REPO_URL) + dim("  ·  synced " + lib.built));
            std::string v = ask(dim("Group # · /keyword to search · Enter back · q menu:"));
            if (v.empty()) return;
            if (v[0] == '/') tool_list("Search: " + v.substr(1), lib.search(v.substr(1)));
            else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)lib.groups.size()) group(lib.groups[std::stoi(v) - 1]);
        }
    }

    void group(const library::Group& g) {
        auto items = lib.in_group(g.key);
        auto secs = lib.sections(g.key);
        for (;;) {
            clear();
            int w = width();
            std::vector<std::string> rows = {acc(" 0", true) + "  " + wht("All tools in this group", true) + dim("  " + std::to_string(items.size()))};
            for (size_t i = 0; i < secs.size(); i++) {
                char n[8], cnt[8];
                snprintf(n, sizeof n, "%2zu", i + 1);
                snprintf(cnt, sizeof cnt, "%4zu", secs[i].second.size());
                rows.push_back(acc(n, true) + "  " + c(pad(trunc(secs[i].first, w - 20), w - 20), TEXT) + dim(cnt));
            }
            outl(box(rows, w, g.name));
            std::string v = ask(dim("Section # · /keyword · Enter back · q menu:"));
            if (v.empty()) return;
            if (v[0] == '/') tool_list(g.name + " · " + v.substr(1), lib.search(v.substr(1), g.key));
            else if (v == "0") {
                auto s = items;
                std::sort(s.begin(), s.end(), [](auto* a, auto* b) { return str::lower(a->name) < str::lower(b->name); });
                tool_list(g.name, s);
            } else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)secs.size())
                tool_list(g.name + " · " + secs[std::stoi(v) - 1].first, secs[std::stoi(v) - 1].second);
        }
    }

    void tool_list(const std::string& title, std::vector<const library::Tool*> tools) {
        int cols, rows_;
        term_size(cols, rows_);
        int per = std::max(8, rows_ - 9), page = 0;
        for (;;) {
            clear();
            int w = width();
            int pages = std::max(1, ((int)tools.size() + per - 1) / per);
            page = std::max(0, std::min(page, pages - 1));
            std::vector<std::string> rows;
            for (int i = page * per; i < std::min((int)tools.size(), (page + 1) * per); i++) {
                auto* t = tools[i];
                char n[8];
                snprintf(n, sizeof n, "%4d", i + 1);
                rows.push_back(acc(n) + " " + c(pad(trunc(t->name, 26), 27), TEXT) + (t->cli ? wht(" CLI") : "    ") + " " +
                               dim(trunc(t->desc.empty() ? t->url : t->desc, w - 42)));
            }
            if (rows.empty()) rows.push_back(dim("No tools match."));
            outl(box(rows, w, trunc(title, w - 40) + " · " + std::to_string(tools.size()) + " tools · page " + std::to_string(page + 1) + "/" + std::to_string(pages)));
            std::string v = ask(dim("# details · o# open · n/p page · /keyword filter · Enter back · q menu:"));
            if (v.empty()) return;
            std::string lv = str::lower(v);
            if (lv == "n") page++;
            else if (lv == "p") page--;
            else if (v[0] == '/') {
                std::string kw = str::lower(v.substr(1));
                std::vector<const library::Tool*> f;
                for (auto* t : tools) if (str::lower(t->name + t->desc).find(kw) != std::string::npos) f.push_back(t);
                tools = f;
                page = 0;
            } else if (lv[0] == 'o' && str::is_digits(lv.substr(1)) && std::stoi(lv.substr(1)) >= 1 && std::stoi(lv.substr(1)) <= (int)tools.size())
                fsx::open_url(tools[std::stoi(lv.substr(1)) - 1]->url);
            else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)tools.size())
                tool_detail(*tools[std::stoi(v) - 1]);
        }
    }

    void tool_detail(const library::Tool& t) {
        clear();
        int w = width();
        std::vector<std::string> rows = {acc(t.name, true), "", dim("URL       ") + c(t.url, TEXT)};
        std::string desc = t.desc.empty() ? "—" : t.desc;
        bool first = true;
        while (!desc.empty()) {
            auto cp = cps(desc);
            size_t take = std::min<size_t>(cp.size(), w - 16);
            std::string part;
            for (size_t i = 0; i < take; i++) part += cp[i];
            rows.push_back(dim(first ? "About     " : "          ") + c(part, TEXT));
            desc = desc.substr(part.size());
            first = false;
        }
        std::vector<std::string> gn;
        for (auto& g : t.groups) gn.push_back(lib.group_name(g));
        rows.push_back(dim("Groups    ") + wht(str::join(gn, ", ")));
        for (auto& s : t.sections) rows.push_back(dim("Section   ") + c(s, TEXT));
        rows.push_back(dim("Type      ") + c(t.cli ? "Command-line / self-hosted" : "Web / online service", TEXT));
        outl(box(rows, w, "Tool"));
        if (str::lower(ask(dim("[o] open in browser · Enter back · q menu:"))) == "o") fsx::open_url(t.url);
    }

    void find(std::string kw = "") {
        if (kw.empty()) kw = ask(dim("Search the library for:"));
        if (!kw.empty()) tool_list("Search: " + kw, lib.search(kw));
    }

    // ── results / reports ────────────────────────────────────────────────────
    void view_results() {
        for (;;) {
            clear();
            int w = width();
            if (results.empty()) {
                outl(box({dim("No searches yet this session. Type a target on the home screen.")}, w, "Results"));
                pause();
                return;
            }
            std::vector<std::string> rows;
            char h[128];
            snprintf(h, sizeof h, "  #  %-11s %-44s %6s  %s", "Module", "Target", "Hits", "Time");
            rows.push_back(dim(h));
            for (size_t i = 0; i < results.size(); i++) {
                auto& r = results[i];
                char n[8], hh[16];
                snprintf(n, sizeof n, "%3zu", i + 1);
                snprintf(hh, sizeof hh, "%6d", r->hits);
                rows.push_back(acc(n) + "  " + wht(pad(r->kind, 12)) + c(pad(trunc(r->target, 44), 45), TEXT) + c(hh, r->hits ? OK : DIM) +
                               "  " + dim(r->time.size() > 11 ? r->time.substr(11) : r->time));
            }
            outl(box(rows, w, "Session results"));
            std::string v = str::lower(ask(dim("# to reopen · s save report · m Maltego export · x clear · Enter back · q menu:")));
            if (v.empty()) return;
            if (v == "s") { save_report(); pause(); }
            else if (v == "m") { maltego(); pause(); }
            else if (v == "x") { results.clear(); links.clear(); }
            else if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)results.size()) replay(*results[std::stoi(v) - 1]);
        }
    }

    // ── cases ────────────────────────────────────────────────────────────────
    // ── v3.2 modules, one screen ─────────────────────────────────────────────
    void more_modules() {
        struct MM { const char* k; const char* kind; const char* ex; };
        static const MM L[] = {{"WB", "wayback", "example.com"}, {"CO", "company", "Spotify AB"}, {"SA", "sanctions", "full name"},
                               {"EH", "mailheader", "clipboard / .eml"}, {"DM", "docmeta", "report.pdf, cv.docx"}, {"TI", "threat", "IP, domain, hash"},
                               {"AP", "activity", "username"}, {"AC", "aircraft", "SE-RSE, SAS1427"}, {"SH", "ship", "MMSI"},
                               {"PL", "plate", "ABC123"}, {"WF", "wigle", "SSID or MAC"},
                               {"AS", "asn", "AS13335, 1.1.1.1"}, {"PG", "pgp", "email or name"}, {"TY", "typo", "example.com"},
                               {"HL", "hash", "hash or file"}, {"CV", "cve", "CVE-2021-44228"}, {"FV", "favicon", "example.com"},
                               {"TR", "tor", "IP or relay name"}};
        clear();
        int w = width();
        std::vector<std::string> rows;
        for (auto& x : L) {
            auto* m = mod::get(x.kind);
            if (!m) continue;
            rows.push_back(acc(pad(x.k, 4), true) + wht(pad(m->name, 20)) + c(pad(m->desc, 36), TEXT) + faint(x.ex));
        }
        rows.push_back("");
        rows.push_back(dim("The keys also work straight from the home screen, and as / commands: /wayback /company /sanctions /headers"));
        rows.push_back(dim("/docmeta /threat /activity /aircraft /ship /plate /wigle /asn /pgp /typo /hash /cve /favicon /tor. Keys for VirusTotal, AbuseIPDB, WiGLE and"));
        rows.push_back(dim("OpenSanctions are optional: Tool status (I) has a guide for each."));
        outl(box(rows, w, "More modules"));
        std::string v = str::lower(ask(dim("Module key (blank = back):")));
        for (auto& x : L)
            if (v == str::lower(x.k)) { run(x.kind); return; }
    }

    void case_board() {
        status = "Case board";
        cases::board(
            [this](const std::string& kind, const std::string& target, const std::string& from_node, const std::string& from_label) {
                clear();
                run(kind, target, from_node, from_label);
            },
            [this](const Result& r) { replay(r); });
        status = "Ready";
    }

    void case_files() {
        for (;;) {
            clear();
            int w = width();
            auto list = cases::list();
            std::string open_slug;
            std::vector<ResultPtr> rs;
            std::vector<cases::Note> notes;
            std::string name, created;
            {
                std::lock_guard<std::mutex> g(cases::mx());
                auto& cs = cases::cur();
                open_slug = cs.slug;
                rs = cs.results;
                notes = cs.notes;
                name = cs.name;
                created = cs.created;
            }
            // the open case: a timeline of what was found, when
            std::vector<std::string> top;
            int hits = 0;
            for (auto& r : rs) hits += r->hits;
            top.push_back(acc("\xe2\x9c\xbf ", true) + wht(name, true) + dim("   started " + str::replace_all(created.substr(0, 16), "T", " ") + " \xc2\xb7 " +
                                                                        std::to_string(rs.size()) + " searches \xc2\xb7 " + std::to_string(hits) + " hits \xc2\xb7 " +
                                                                        std::to_string(notes.size()) + " notes"));
            top.push_back("");
            if (rs.empty() && notes.empty()) top.push_back(dim("  Nothing here yet. Every search you run goes into this case automatically."));
            // merge searches and notes into one timeline, newest last
            struct Ev { std::string time; std::string line; };
            std::vector<Ev> ev;
            for (auto& r : rs) {
                char hh[16];
                snprintf(hh, sizeof hh, "%4d", r->hits);
                ev.push_back({r->time, c("\xe2\x97\x8f ", r->hits ? OK : DIM) + wht(pad(trunc(mod::title_of(r->kind), 14), 15)) +
                                           c(pad(trunc(r->target, (size_t)std::max(20, w - 57)), (size_t)std::max(20, w - 56)), TEXT) + c(hh, r->hits ? OK : DIM) + dim(" hits")});
            }
            for (auto& n : notes) ev.push_back({n.time, c("\xe2\x9d\x9d ", WARN) + c(trunc(n.text, (size_t)w - 26), TEXT)});
            std::sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.time < b.time; });
            size_t from = ev.size() > 12 ? ev.size() - 12 : 0;
            if (from) top.push_back(faint("  \xe2\x80\xa6 " + std::to_string(from) + " earlier"));
            std::string lastday;
            for (size_t i = from; i < ev.size(); i++) {
                std::string d = ev[i].time.substr(0, 10), t = ev[i].time.size() >= 16 ? ev[i].time.substr(11, 5) : "";
                top.push_back("  " + faint(d != lastday ? d + " " : std::string(11, ' ')) + dim(t) + c("  \xe2\x94\x82 ", RGB{70, 40, 58}) + ev[i].line);
                lastday = d;
            }
            outl(box(top, w, "Open case"));
            // every case on disk
            std::vector<std::string> rows;
            char h[160];
            snprintf(h, sizeof h, "  #   %-40s %9s %6s %6s   %s", "Case", "Searches", "Hits", "Notes", "Last change");
            rows.push_back(dim(h));
            for (size_t i = 0; i < list.size(); i++) {
                auto& k = list[i];
                bool on = k.slug == open_slug;
                char num[8], nums[64];
                snprintf(num, sizeof num, "%3zu", i + 1);
                snprintf(nums, sizeof nums, "%9d %6d %6d", k.searches, k.hits, k.notes);
                rows.push_back(acc(num) + (on ? acc("  \xe2\x96\xb8 ", true) : "    ") + (on ? wht(pad(trunc(k.name, 38), 38), true) : c(pad(trunc(k.name, 38), 38), TEXT)) +
                               c(nums, TEXT) + "   " + dim(str::replace_all(k.updated.substr(0, 16), "T", " ")));
            }
            outl(box(rows, w, "Case files"));
            out("  " + dim("Saved in ") + c(cases::dir(), TEXT));
            std::string v = ask(acc("b", true) + dim(" board \xc2\xb7 ") + acc("#", true) + dim(" open a case \xc2\xb7 ") + acc("n", true) + dim(" new case \xc2\xb7 ") + acc("a", true) +
                                dim(" add a note \xc2\xb7 ") + acc("r", true) + dim(" rename \xc2\xb7 ") + acc("e", true) + dim(" HTML report \xc2\xb7 ") + acc("d#", true) +
                                dim(" delete \xc2\xb7 Enter back:"));
            std::string lv = str::lower(v);
            if (lv.empty()) return;
            if (lv == "b") case_board();
            else if (lv == "n") {
                std::string nm = ask(dim("Name for the new case (blank = today's date):"), false);
                cases::create(nm);
                status = "New case: " + cases::summary();
            } else if (lv == "a") {
                std::string t = ask(dim("Note:"), false);
                if (!t.empty()) cases::note("", t);
            } else if (lv == "r") {
                std::string nm = ask(dim("New name:"), false);
                if (cases::rename(nm)) status = "Renamed the case";
            } else if (lv == "e") {
                if (rs.empty()) { out("  " + c("Nothing to report yet.", WARN)); pause(); continue; }
                std::vector<report::Link> lk;
                {
                    std::lock_guard<std::mutex> g(cases::mx());
                    lk = cases::cur().links;
                }
                auto p = report::save(rs, lk, CONF.reports);
                out("  " + c("Saved ", OK) + c(p.first, TEXT));
                fsx::open_url(p.first);
                pause();
            } else if (lv.size() > 1 && lv[0] == 'd' && str::is_digits(lv.substr(1))) {
                int n = std::stoi(lv.substr(1));
                if (n < 1 || n > (int)list.size()) continue;
                auto& k = list[(size_t)n - 1];
                if (confirm("Delete the case \"" + k.name + "\" (" + std::to_string(k.searches) + " searches)? It moves to data\\cases\\deleted")) {
                    if (cases::remove(k.slug)) status = "Deleted " + k.name;
                    else status = "That case has no file yet";
                }
            } else if (str::is_digits(lv)) {
                int n = std::stoi(lv);
                if (n >= 1 && n <= (int)list.size() && cases::open(list[(size_t)n - 1].slug)) status = "Opened " + cases::summary();
            }
        }
    }

    void replay(const Result& r) {
        mod::banner(mod::title_of(r.kind), r.target, "saved result · " + str::replace_all(r.time, "T", " "));
        std::string sec = "\x01";
        std::vector<std::string> urls;
        for (auto& f : r.findings) {
            if (f.section != sec) {
                sec = f.section;
                out("");
                out("  " + acc("▸ ", true) + wht(str::upper(sec), true));
            }
            std::string tag;
            if (!f.url.empty()) {
                urls.push_back(f.url);
                tag = faint(" [" + std::to_string(urls.size()) + "]");
            }
            out("    " + dim(pad(trunc(f.key, 16), 17)) + c(trunc(f.value, width() - 26), f.hit ? OK : TEXT) + tag);
        }
        for (;;) {
            std::string v = ask(dim("[#] open link · Enter back · q menu:"));
            if (v.empty()) return;
            if (str::is_digits(v) && std::stoi(v) >= 1 && std::stoi(v) <= (int)urls.size() && str::starts(urls[std::stoi(v) - 1], "http"))
                fsx::open_url(urls[std::stoi(v) - 1]);
        }
    }

    void save_report() {
        if (results.empty()) {
            out("  " + c("Nothing to save yet.", WARN));
            return;
        }
        auto p = report::save(results, links, CONF.reports);
        out("  " + c("Saved ", OK) + c(p.first, TEXT));
        out("        " + dim(p.second));
        if (str::lower(ask(dim("Open the HTML report (findings + interactive link graph)? [Y/n]"))) != "n")
            fsx::open_url(p.first);
    }

    void maltego() {
        if (results.empty()) {
            out("  " + c("Nothing to export yet — run a search first.", WARN));
            return;
        }
        auto files = report::export_maltego(results, links, CONF.reports);
        out("  " + c("Maltego export ready:", OK));
        out("    " + acc("MTGX     ") + c(files[0], TEXT) + dim("  (File → Open in Maltego)"));
        out("    " + acc("GraphML  ") + c(files[1], TEXT) + dim("  (Gephi, yEd, Cytoscape)"));
        out("    " + acc("CSV      ") + c(files[2], TEXT) + dim("  (Import → Graph from Table)"));
        if (str::lower(ask(dim("Open the export folder? [Y/n]"))) != "n") fsx::open_url(files[2]);
    }

    // ── API keys: what each unlocks, what it costs, and how to get it, step by step ──
    static constexpr const char* KEY_VIDEO = "https://youtu.be/IufY6PKsZSw";   // the video tutorial (5 min, all five keys)
    struct KeyGuide {
        const char* name;
        std::string* value;
        const char* unlocks;
        const char* cost;
        const char* url;
        std::vector<const char*> steps;
        bool video = true;   // the video tutorial covers the first five keys
    };
    std::vector<KeyGuide> key_guides() {
        return {
            {"Shodan API key", &CONF.shodan_key, "Shodan module (X): open ports, services, CVEs for an IP or domain",
             "Free account works for host lookups; full search needs the one-time Membership (often discounted around Black Friday)",
             "https://account.shodan.io/register",
             {"Open account.shodan.io/register (o opens it) and make an account with your email.",
              "Click the confirmation link Shodan emails you, then log in.",
              "You land on account.shodan.io: your API Key is at the top of the Overview page. Click Show.",
              "Copy the key (Ctrl+C), come back here and press p to paste it."}},
            {"Censys access token", &CONF.censys_token, "Censys module (Y): hosts, services and certificates",
             "Free tier with a monthly credit allowance; paid plans for more",
             "https://accounts.censys.io/register",
             {"Open accounts.censys.io/register (o opens it), sign up and confirm your email.",
              "Log in at platform.censys.io.",
              "Click your account (top right) \xe2\x86\x92 Personal Access Tokens \xe2\x86\x92 Create new token. Give it any name.",
              "Copy the token right away (Censys shows it only once), then press p here to paste it."}},
            {"Have I Been Pwned key", &CONF.hibp_key, "HaveIBeenPwned module (J): which breaches an email address is in",
             "Paid: a monthly subscription (the cheapest plan is enough). Password checks need no key and stay free",
             "https://haveibeenpwned.com/API/Key",
             {"Open haveibeenpwned.com/API/Key (o opens it) and enter your email address.",
              "Click the verification link HIBP emails you.",
              "Pick the smallest subscription and pay with a card on their checkout page.",
              "Your key shows on the API dashboard. Copy it and press p here."}},
            {"Mapillary token", &CONF.mapillary_token, "Satellite view (SV): Space walks the streets in real street-level photos",
             "Free", "https://www.mapillary.com/dashboard/developers",
             {"Open mapillary.com/dashboard/developers (o opens it) and log in, or sign up for free.",
              "Click Register application. Name: ReconX. Description, company and website: anything.",
              "Redirect URL: http://localhost. Allow: turn on READ only. Click Register.",
              "In the app list, click View under Access Token. Copy the value (it starts with MLY|) and press p here."}},
            {"SerpApi key (Google Lens)", &CONF.serpapi_key, "Image / File (7): Google Lens matches and identical pictures, shown right in the console",
             "Free plan with a monthly number of searches; paid plans for more", "https://serpapi.com/users/sign_up",
             {"Open serpapi.com/users/sign_up (o opens it) and sign up with email or Google.",
              "Verify your email (and phone, if SerpApi asks).",
              "Open serpapi.com/manage-api-key: your Private API Key is shown there.",
              "Copy it and press p here."}},
            {"VirusTotal API key", &CONF.virustotal_key, "Threat intel (TI): how many antivirus engines flag an IP, domain, URL or file",
             "Free public API (a few lookups a minute, a daily cap); paid plans for more", "https://www.virustotal.com/gui/join-us",
             {"Open virustotal.com/gui/join-us (o opens it) and sign up.",
              "Confirm your email and log in.",
              "Click your profile picture (top right) \xe2\x86\x92 API key.",
              "Copy the key and press p here."}, false},
            {"AbuseIPDB API key", &CONF.abuseipdb_key, "Threat intel (TI): abuse reports and confidence score for an IP address",
             "Free plan with a daily number of checks", "https://www.abuseipdb.com/register",
             {"Open abuseipdb.com/register (o opens it) and make a free account.",
              "Confirm your email and log in.",
              "Open your Account \xe2\x86\x92 API tab and click Create Key (any name).",
              "Copy the key and press p here."}, false},
            {"WiGLE API token", &CONF.wigle_key, "WiGLE Wi-Fi (WF): where a Wi-Fi network name or router MAC has been seen",
             "Free, with a daily query limit", "https://wigle.net/account",
             {"Open wigle.net (o opens the account page) and register a free account, then log in.",
              "On the Account page, click Show my token.",
              "Copy the \"Encoded for use\" value (or type API name:API token).",
              "Press p here and paste it."}, false},
            {"OpenSanctions API key", &CONF.opensanctions_key, "Sanctions & PEP (SA): EU, UK and 200+ more sanctions and PEP lists",
             "Optional. Free for non-commercial use after you apply; businesses pay. OFAC and UN checks work without it", "https://www.opensanctions.org/api/",
             {"Open opensanctions.org/api (o opens it) and read the plans.",
              "Request a key (choose the non-commercial option if it fits you).",
              "The key arrives by email or in your OpenSanctions account.",
              "Copy it and press p here."}, false},
        };
    }
    void key_guide(KeyGuide& g) {
        for (;;) {
            clear();
            int w = width();
            std::vector<std::string> rows = {
                dim("Unlocks  ") + c(g.unlocks, TEXT),
                dim("Cost     ") + c(g.cost, TEXT),
                dim("Status   ") + (g.value->empty() ? c("not set", WARN) : c("set \xe2\x9c\x93", OK)),
                "",
            };
            for (size_t i = 0; i < g.steps.size(); i++) rows.push_back(acc(" " + std::to_string(i + 1) + " ", true) + " " + wht(g.steps[i]));
            rows.push_back("");
            if (g.video) rows.push_back(acc("\xe2\x96\xb6", true) + " " + wht("Video tutorial") + dim("  press v  \xc2\xb7  ") + href(KEY_VIDEO, c(KEY_VIDEO, {140, 200, 255})));
            rows.push_back(dim("ReconX keeps the key in its own settings file on this PC and sends it only to that service."));
            outl(box(rows, w, std::string("How to get your ") + g.name));
            std::string v = str::lower(ask(dim("o open the page · v watch the video · p paste the key · x remove it · Enter back:")));
            if (v.empty() || v == "q") return;
            if (v == "o") fsx::open_url(g.url);
            else if (v == "v") fsx::open_url(KEY_VIDEO);
            else if (v == "p") {
                std::string k = ask_secret(dim(std::string("Paste your ") + g.name + " (Ctrl+V or right-click, then Enter):"));
                if (!k.empty()) {
                    *g.value = k;
                    CONF.save();
                    out("  " + c("Saved.", OK));
                    pause();
                }
            } else if (v == "x") {
                g.value->clear();
                CONF.save();
            }
        }
    }

    // ── tools status ─────────────────────────────────────────────────────────
    void tool_status() {
        for (;;) {
            clear();
            int w = width();
            auto all_ts = mod::tool_status();
            std::vector<mod::ToolInfo> ts;   // programs here; API keys get their own section with guides
            for (auto& t : all_ts)
                if (t.install.rfind("Settings", 0) != 0) ts.push_back(t);
            auto guides = key_guides();
            std::vector<std::string> rows;
            for (size_t i = 0; i < ts.size(); i++) {
                auto& t = ts[i];
                bool ok = !t.path.empty();
                rows.push_back(acc(std::to_string(i + 1), true) + "  " + wht(pad(t.name, 20)) + (ok ? c("✓ ", OK) + c(trunc(t.path, w - 30), TEXT) : c("✗ not installed", WARN)));
                if (!ok) rows.push_back("     " + dim(trunc(t.install, w - 10)));
            }
            rows.push_back("");
            rows.push_back(wht("API keys", true) + dim("  \xc2\xb7  type g and the number for a step-by-step guide (g1 \xe2\x80\xa6 g" + std::to_string(guides.size()) + ")"));
            for (size_t i = 0; i < guides.size(); i++)
                rows.push_back(acc("g" + std::to_string(i + 1), true) + " " + wht(pad(guides[i].name, 26)) +
                               (guides[i].value->empty() ? c("\xe2\x9c\x97 not set", WARN) : c("\xe2\x9c\x93 set", OK)) + dim("   " + trunc(guides[i].unlocks, w - 50)));
            rows.push_back(acc("v ", true) + " " + wht(pad("\xe2\x96\xb6 Video tutorial", 26)) + dim("keys g1–g5, step by step (5 min)  ") + href(KEY_VIDEO, c("youtu.be", {140, 200, 255})));
            rows.push_back("");
            rows.push_back(dim("Every module still works without these — ReconX falls back to its built-in engines."));
            rows.push_back(wht("Install everything at once: ") + acc("type i") + dim(" (installs in the background; safe to repeat)."));
            outl(box(rows, w, "Recon arsenal · external tools"));
            std::string v = str::lower(ask(dim("i install everything · g# key guide · v video tutorial · c# copy install command · o# open project page · Enter back · q menu:")));
            if (v.empty()) return;
            if (v == "v") { fsx::open_url(KEY_VIDEO); continue; }
            if (v.size() > 1 && v[0] == 'g' && str::is_digits(v.substr(1))) {
                int i = std::stoi(v.substr(1)) - 1;
                if (i >= 0 && i < (int)guides.size()) key_guide(guides[i]);
                continue;
            }
            if (v == "i") {
                std::string err;
                if (setup::bg_running()) out("  " + c("The installer is already running in the background: ", WARN) + c(setup::install_progress(), TEXT) +
                                             dim("  (log: data\\install.log)"));
#ifndef _WIN32
                else if (setup::run_installer(err))   // a terminal window, so sudo emerge can ask for the password
                    out("  " + c("The installer opened in a terminal window.", OK) + dim(" Progress also shows on the home screen's status line (log: data/install.log)."));
#endif
                else if (setup::start_background_install(err))   // hidden, like the first-start install; progress on the status line
                    out("  " + c("Installing in the background.", OK) + dim(" Progress shows on the home screen's status line (log: data\\install.log)."));
                else out("  " + c("Could not start the installer: ", BAD) + c(err, TEXT));
                pause();
                continue;
            }
            if (v.size() > 1 && (v[0] == 'c' || v[0] == 'o') && str::is_digits(v.substr(1))) {
                int i = std::stoi(v.substr(1)) - 1;
                if (i < 0 || i >= (int)ts.size()) continue;
                if (v[0] == 'c') {
                    set_clipboard(ts[i].install);
                    out("  " + c("Copied: ", OK) + c(ts[i].install, TEXT) + dim("  — paste it into a terminal to install."));
                    pause();
                } else
                    fsx::open_url(ts[i].homepage);
            }
        }
    }

    // ── settings / help / misc ───────────────────────────────────────────────
    void settings() {
        for (;;) {
            clear();
            auto on = [](bool b) { return b ? c("on", OK) : c("off", DIM); };
            auto row = [](const char* k, const char* name, const std::string& v) { return acc(k) + "  " + c(pad(name, 24), TEXT) + v; };
            std::string key = CONF.shodan_key.empty() ? dim("none") : wht(CONF.shodan_key.substr(0, 4) + std::string(std::max<int>(0, std::min<int>(12, (int)CONF.shodan_key.size() - 4)), '*'));
            std::vector<std::string> rows = {
                row("1", "Intro animation", on(CONF.intro)),
                row("2", "Request timeout", wht(std::to_string(CONF.timeout) + " s")),
                row("3", "Parallel requests", wht(std::to_string(CONF.threads))),
                row("4", "HTTP(S) proxy", CONF.proxy.empty() ? dim("none") : wht(CONF.proxy)),
                row("5", "Mask public IP", on(CONF.mask_ip)),
                row("6", "Reports folder", wht(trunc(CONF.reports, 60))),
                row("7", "Bot pivot depth", wht(std::to_string(CONF.bot_depth))),
                row("8", "Bot max identifiers", wht(std::to_string(CONF.bot_max))),
                row("9", "Bot web search", on(CONF.bot_web) + dim("  (search engines rate-limit; off is more reliable)")),
                row("S", "Username lookup scope", wht(CONF.scope) + dim("  (fast ≈2,500 checks ~1 min · full ≈9,900 checks ~4 min)")),
                row("N", "Include NSFW sites", on(CONF.nsfw)),
                row("P", "Lookup parallelism", wht(std::to_string(CONF.lookup_threads))),
                row("K", "Shodan API key", key),
                row("H", "Have I Been Pwned key", CONF.hibp_key.empty() ? dim("none  (needed for email searches: haveibeenpwned.com/API/Key)") : c("set", OK)),
                row("Y", "Censys access token", CONF.censys_token.empty() ? dim("none  (free token: accounts.censys.io)") : c("set", OK)),
                row("W", "Mapillary token", CONF.mapillary_token.empty() ? dim("none  (free, for walking street photos: mapillary.com/dashboard/developers)") : c("set", OK)),
                row("G", "Google Lens (SerpApi) key", CONF.serpapi_key.empty() ? dim("none  (free plan: serpapi.com â guide in Tool status, g5)") : c("set", OK)),
                row("T", "External tool paths", dim("Nmap, tshark, theHarvester, SpiderFoot, VoidAccess, Netryx, Python")),
                row("A", "Automatic updates", on(CONF.auto_update)),
                row("B", "Update source", CONF.update_url.empty() ? dim("not set") : wht(trunc(CONF.update_url, 54))),
                row("L", "Start menu + desktop icon", on(CONF.shortcuts)),
                row("I", "Install tools on first start", on(CONF.auto_install) + dim("  (hidden, in the background)")),
                row("R", "Replay intro now", "")};
            outl(box(rows, width(), "Settings"));
            std::string v = str::lower(ask(dim("# / letter to change · Enter back · q menu:")));
            if (v.empty()) return;
            auto num = [&](const std::string& p, int lo, int hi, int& dst) {
                std::string x = ask(dim(p));
                if (str::is_digits(x)) dst = std::max(lo, std::min(hi, std::stoi(x)));
            };
            if (v == "1") CONF.intro = !CONF.intro;
            else if (v == "2") num("Timeout seconds (3-60):", 3, 60, CONF.timeout);
            else if (v == "3") num("Parallel requests (1-48):", 1, 48, CONF.threads);
            else if (v == "4") CONF.proxy = ask(dim("Proxy, e.g. http://127.0.0.1:8080 (blank = none):"));
            else if (v == "5") CONF.mask_ip = !CONF.mask_ip;
            else if (v == "6") {
                std::string x = ask(dim("Folder path:"));
                if (!x.empty()) CONF.reports = x.front() == '"' ? x.substr(1, x.size() - 2) : x;
            } else if (v == "7") num("Depth 0-3 (0 = no pivoting):", 0, 3, CONF.bot_depth);
            else if (v == "8") num("Max identifiers (1-60):", 1, 60, CONF.bot_max);
            else if (v == "9") CONF.bot_web = !CONF.bot_web;
            else if (v == "s") CONF.scope = CONF.scope == "fast" ? "full" : "fast";
            else if (v == "n") CONF.nsfw = !CONF.nsfw;
            else if (v == "p") num("Parallel lookups (8-128):", 8, 128, CONF.lookup_threads);
            else if (v == "k") {
                std::string x = ask_secret(dim("Paste your Shodan API key (blank = remove):"));
                CONF.shodan_key = str::trim(x);
            } else if (v == "h") {
                std::string x = ask_secret(dim("Paste your Have I Been Pwned API key (blank = remove):"));
                CONF.hibp_key = str::trim(x);
            } else if (v == "y") {
                std::string x = ask_secret(dim("Paste your Censys personal access token (blank = remove):"));
                CONF.censys_token = str::trim(x);
            } else if (v == "w") {
                std::string x = ask_secret(dim("Paste your Mapillary access token (Ctrl+V or right-click; blank = remove):"));
                CONF.mapillary_token = str::trim(x);
            } else if (v == "g") {
                std::string x = ask_secret(dim("Paste your SerpApi key, for Google Lens results (blank = remove):"));
                CONF.serpapi_key = str::trim(x);
            } else if (v == "t") tool_paths();
            else if (v == "a") CONF.auto_update = !CONF.auto_update;
            else if (v == "i") CONF.auto_install = !CONF.auto_install;
            else if (v == "l") {
                CONF.shortcuts = !CONF.shortcuts;
                CONF.shortcuts_made = true;
                if (CONF.shortcuts) shortcuts::make();
                else shortcuts::remove();
            }
            else if (v == "b")
                CONF.update_url = str::trim(ask(dim("GitHub repo as owner/name, or an https URL to update.json (blank = none):")));
            else if (v == "r") anim::play([this] { return stats_line(); });
            CONF.save();
            apply();
        }
    }

    void tool_paths() {
        for (;;) {
            clear();
            struct P { const char* k; const char* name; std::string* v; };
            std::vector<P> ps = {{"1", "Nmap (nmap.exe)", &CONF.nmap_path}, {"2", "tshark.exe", &CONF.tshark_path},
                                 {"3", "theHarvester", &CONF.harvester_path}, {"4", "SpiderFoot folder", &CONF.spiderfoot_path},
                                 {"5", "VoidAccess", &CONF.voidaccess_path}, {"6", "Netryx folder", &CONF.netryx_path},
                                 {"7", "Python (python.exe)", &CONF.python_path}};
            std::vector<std::string> rows;
            for (auto& p : ps) rows.push_back(acc(p.k) + "  " + c(pad(p.name, 22), TEXT) + (p.v->empty() ? dim("auto-detect") : wht(trunc(*p.v, 70))));
            outl(box(rows, width(), "External tool paths · blank = auto-detect (PATH, Program Files)"));
            std::string v = ask(dim("# to set · Enter back · q menu:"));
            if (v.empty()) return;
            for (auto& p : ps)
                if (v == p.k) {
                    std::string x = ask(dim(std::string(p.name) + " path (blank = auto):"));
                    if (x.size() > 1 && x.front() == '"') x = x.substr(1, x.size() - 2);
                    *p.v = x;
                    CONF.save();
                }
        }
    }

    void help() {
        clear();
        static const std::vector<std::pair<const char*, const char*>> cmds = {
            {"<anything>", "Bot: search everything + auto-pivot + link graph"}, {"/bot <target>", "Same, explicitly"},
            {"/user /email /phone", "Username · email · phone"}, {"/domain /ip /url", "Domain · IP · website"},
            {"/image /crypto /dork", "File & EXIF · wallet · dork builder"}, {"/web <query>", "Web search only"},
            {"/harvester <domain>", "theHarvester (hosts, IPs, emails)"}, {"/spiderfoot <target>", "SpiderFoot scan"},
            {"/nmap <host>", "Port scan (authorised targets only)"}, {"/pcap <file> · /pcap live", "Wireshark analysis / capture"},
            {"/shodan <ip|domain>", "Shodan exposure & CVEs"}, {"/censys <ip|domain|sha256>", "Censys hosts, services, certificates"},
            {"/hibp <email|domain|p>", "Have I Been Pwned breaches, pastes, password check"}, {"/holehe <email>", "holehe: sites with an account on the email"},
            {"/eyes <email>", "Eyes: accounts and profile details"}, {"/phunter <+number>", "Phunter phone intelligence"},
            {"/ghosttrack <ip|user|me>", "GhostTrack IP / phone / username tracker"}, {"/holmes", "run Mr.Holmes here"},
            {"/osintgram [user]", "open the Osintgram web app"}, {"/amass <domain>", "OWASP Amass attack-surface mapping"},
            {"/recon <domain>", "recon-ng modules on a domain, or its console"}, {"/map [place]", "live map: flights, ships, satellites, quakes"}, {"/sat <place>", "real satellite imagery of a place, in the console"},
            {"/godseye", "God's Eye View: console map or full 3D"}, {"/darkweb <target>", "Stealer logs, leaks, ransomware"},
            {"/geo <image|lat,lon>", "Netryx / EXIF geolocation"}, {"/maltego", "Export session to Maltego"},
            {"/hitta <name[, town]>", "hitta.se: Swedish address, phone, age"},
            {"/wayback <domain|url>", "Wayback Machine: first seen, old pages, archived files"}, {"/company <name|org.no|LEI>", "Company: owners, people, HQ, subsidiaries"},
            {"/sanctions <name>", "OFAC + UN sanctions lists, public office (PEP)"}, {"/headers [file]", "E-mail headers: route, origin IP, spoofing (blank = clipboard)"},
            {"/docmeta <file|url>", "PDF / Office metadata: authors, software, local paths"}, {"/threat <ip|domain|url|hash>", "OTX, urlscan, AbuseIPDB, VirusTotal"},
            {"/activity <user>", "Reddit / GitHub / Bluesky activity, likely time zone"}, {"/aircraft <reg|hex|callsign>", "Owner, route, live position"},
            {"/ship <mmsi|imo>", "Vessel, flag, live AIS"}, {"/plate <ABC123>", "Swedish plate: format, vehicle, registers"},
            {"/wigle <ssid|mac>", "WiGLE: where a Wi-Fi network was seen"},
            {"/asn <as|ip|domain>", "ASN & BGP: owner, prefixes, neighbours"}, {"/pgp <email|name>", "PGP keys on public keyservers"},
            {"/typo <domain>", "Lookalike domains that are registered"}, {"/hash <hash|file>", "Hash lookup: known software, malware links"}, {"/cve <id>", "CVE: severity, exploited in the wild, PoCs"},
            {"/favicon <domain>", "Favicon hash: same site on other servers"}, {"/tor <ip|name>", "Is it a Tor relay or exit node?"}, {"/more", "All new modules on one screen (MM)"},
            {"/bulk <file|a,b,c>", "Bulk search"}, {"/tools · /find <kw>", "Tool library · search it"},
            {"/status", "External tools installed?"}, {"/results · /save", "Session results · HTML report"}, {"/board · /case", "Case board · case files"}, {"/note text", "Add a note to the open case"},
            {"/settings · /update", "Settings · update the app and databases"},
            {"/upgrade", "Check for a new ReconX release now"}, {"/repo /bellingcat /framework", "Open OSINT collections"},
            {"/intro · /clear · /exit", "Replay intro · clear session · quit"}};
        std::vector<std::string> rows;
        for (auto& c2 : cmds) rows.push_back(acc(pad(c2.first, 30)) + dim(c2.second));
        rows.push_back("");
        rows.push_back(wht("Bot: ") + dim("type any target — it detects the type, runs every matching source (incl. theHarvester,"));
        rows.push_back(dim("     Shodan and dark-web intel), mines results for new emails/usernames/domains/IPs and investigates those."));
        rows.push_back(wht("q ") + dim("at any prompt returns to this main menu · Ctrl+C stops a running search."));
        outl(box(rows, width(), "Commands"));
        pause();
    }

    void examples() {
        clear();
        static const std::vector<std::pair<const char*, const char*>> ex = {
            {"torvalds", "username → Sherlock + Maigret + Consensus, verified"}, {"someone@protonmail.com", "email → MX, registrations, stealers"},
            {"+44 20 7946 0958", "phone → country + messenger pivots"}, {"github.com", "domain → WHOIS, DNS, subdomains, harvest"},
            {"1.1.1.1", "IP → ASN, geo, Shodan ports"}, {"https://example.com", "website → redirects, tech, trackers"},
            {"/harvester kernel.org", "theHarvester passive sweep"}, {"/darkweb tesla.com", "infostealer + ransomware exposure"},
            {"/geo 48.8584, 2.2945", "reverse geocode + map pivots"}, {"/dork example.com", "dork builder"},
            {"/hitta Anna Svensson, Malmo", "hitta.se → address, phone, age"}};
        std::vector<std::string> rows;
        for (auto& e : ex) rows.push_back(acc(pad(e.first, 34)) + dim(e.second));
        outl(box(rows, width(), "Example searches"));
        std::string v = ask(dim("Type one to run it, or Enter back · q menu:"));
        if (!v.empty()) dispatch(v);
    }

    // Ask the release feed whether a newer build exists, and put it in place if so.
    // Start the freshly installed build in this same window and hand the console over to it.
    // This process just waits for it and leaves with its exit code, so the window stays open.
    [[noreturn]] void restart_into(const std::string& version) {
        out("  " + acc("Restarting into v" + version + "\xe2\x80\xa6", true));
        cases::save();
#ifdef _WIN32
        wchar_t self[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
        std::wstring exe(self, n);
        std::wstring cmd = L"\"" + exe + L"\" --no-intro";
        std::wstring wv(version.begin(), version.end());
        SetEnvironmentVariableW(L"OMNISIGHT_UPDATED", wv.c_str());
        SetEnvironmentVariableW(L"OMNISIGHT_NOWT", L"1");   // stay in this window
        fflush(stdout);
        out(std::string(RESET) + SHOW);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
            out("  " + c("Could not start the new version \xe2\x80\x94 close ReconX and open it again.", WARN));
            pause();
            throw Back{};
        }
        CloseHandle(pi.hThread);
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        ExitProcess(code);
    }
#else
        setenv("OMNISIGHT_UPDATED", version.c_str(), 1);
        fflush(stdout);
        out(std::string(RESET) + SHOW);
        plat::term_restore();
        std::string exe = plat::self_exe();
        execl(exe.c_str(), exe.c_str(), "--no-intro", (char*)nullptr);
        out("  " + c("Could not start the new version \xe2\x80\x94 close ReconX and open it again.", WARN));
        pause();
        throw Back{};
    }

#endif
    // Check, install, and (when asked) restart into the new version. Returns the version that was
    // installed, or "" when nothing changed.
    std::string update_app() {
        std::string waiting = upd::ready();
        if (!waiting.empty()) {   // the background check already put it in place
            out("  " + c("Version " + waiting + " is installed and ready.", OK));
            return waiting;
        }
        if (upd::source().empty()) {
            out("  " + c("No update source is set.", WARN) +
                dim("  Settings → B, then give a GitHub repo as owner/name or an https URL to update.json."));
            return "";
        }
        upd::Release r;
        std::string err;
        bool got;
        {
            Spinner sp("checking for a newer ReconX");
            got = upd::check(r, err);
        }
        if (!got) {
            out("  " + c("Update check failed: ", BAD) + c(err, TEXT));
            return "";
        }
        if (!upd::newer(r.version, OMNISIGHT_VERSION)) {
            out("  " + c("ReconX is up to date ", OK) + dim("(" OMNISIGHT_VERSION ", newest published is " + r.version + ")"));
            return "";
        }
        out("  " + acc("Version " + r.version + " is available.", true) + dim("  You are on " OMNISIGHT_VERSION "."));
        if (!r.notes.empty()) out("  " + dim(trunc(r.notes, (size_t)width() - 6)));
        bool ok;
        {
            Spinner sp("downloading and verifying " + r.version);
            ok = upd::install(r, err);
        }
        if (!ok) {
            out("  " + c("Update failed: ", BAD) + c(err, TEXT));
            return "";
        }
        out("  " + c("Downloaded and verified " + r.version + ".", OK));
        return r.version;
    }

    // /upgrade: update and go straight into the new version
    void upgrade() {
        clear();
        std::string v = update_app();
        if (v.empty()) { pause(); return; }
        std::string q = "Restart now into v" + v + "?" + (results.empty() ? "" : " (this session's searches stay in the case file)") + " [Y/n]";
        if (str::lower(ask(dim(q))) == "n") {
            status = "v" + v + " installed \xe2\x80\x94 it starts next time you open ReconX";
            return;
        }
        restart_into(v);
    }

    void update_data() {
        clear();
        std::string v = update_app();
        std::vector<std::string> got;
        {
            Spinner sp("updating Sherlock + Maigret + Consensus lookup database");
            got = lookup::update();
        }
        out("  " + (got.empty() ? c("Lookup database update failed (kept current data).", WARN) : c("Lookup database updated: ", OK) + c(str::join(got, ", "), TEXT)));
        size_t before = lib.tools.size();
        http::Resp r;
        {
            Spinner sp("downloading latest tool collection from GitHub");
            r = http::get(library::SOURCE_URL, 30, 20'000'000);
        }
        if (!r.ok() || r.body.find('|') == std::string::npos)
            out("  " + c("Library update failed: " + (r.status ? std::to_string(r.status) : r.error), BAD));
        else {
            fsx::write(fsx::join(fsx::app_dir(), "data\\source_README.md"), r.body);
            library::build(r.body, lib.path);
            lib.load();
            out("  " + c("Library updated: ", OK) + c(std::to_string(before) + " → " + std::to_string(lib.tools.size()) + " unique tools", TEXT));
        }
        if (!v.empty()) {
            if (str::lower(ask(dim("Restart now into v" + v + "? [Y/n]"))) != "n") restart_into(v);
            status = "v" + v + " installed \xe2\x80\x94 it starts next time you open ReconX";
            return;
        }
        pause();
    }

    // ── dispatch ─────────────────────────────────────────────────────────────
    bool dispatch(const std::string& v) {
        static const std::map<std::string, std::string> MENU = {{"1", "username"}, {"2", "email"}, {"3", "phone"}, {"4", "domain"},
                                                               {"5", "ip"}, {"6", "url"}, {"7", "image"}, {"8", "crypto"}, {"9", "dorks"},
                                                               {"a", "harvester"}, {"d", "spiderfoot"}, {"n", "nmap"}, {"w", "wireshark"},
                                                               {"x", "shodan"}, {"y", "censys"}, {"v", "darkweb"}, {"g", "geolocate"},
                                                               {"p", "hitta"}, {"j", "hibp"}, {"k", "holehe"}, {"o", "eyes"},
                                                               {"t", "phunter"}, {"z", "ghosttrack"}, {"mh", "holmes"}, {"og", "osintgram"},
                                                               {"am", "amass"}, {"rn", "reconng"}, {"gv", "godseye"}, {"sv", "satview"},
                                                               {"wb", "wayback"}, {"co", "company"}, {"sa", "sanctions"}, {"eh", "mailheader"},
                                                               {"dm", "docmeta"}, {"ti", "threat"}, {"ap", "activity"}, {"ac", "aircraft"},
                                                               {"sh", "ship"}, {"pl", "plate"}, {"wf", "wigle"},
                                                               {"as", "asn"}, {"pg", "pgp"}, {"ty", "typo"}, {"hl", "hash"},
                                                               {"cv", "cve"}, {"fv", "favicon"}, {"tr", "tor"}};
        static const std::map<std::string, std::string> CMDS = {
            {"user", "username"}, {"username", "username"}, {"email", "email"}, {"mail", "email"}, {"phone", "phone"},
            {"domain", "domain"}, {"ip", "ip"}, {"url", "url"}, {"site", "url"}, {"image", "image"}, {"file", "image"},
            {"exif", "image"}, {"crypto", "crypto"}, {"wallet", "crypto"}, {"dork", "dorks"}, {"dorks", "dorks"}, {"web", "web"},
            {"harvester", "harvester"}, {"theharvester", "harvester"}, {"spiderfoot", "spiderfoot"}, {"sf", "spiderfoot"},
            {"nmap", "nmap"}, {"scan", "nmap"}, {"wireshark", "wireshark"}, {"pcap", "wireshark"}, {"tshark", "wireshark"},
            {"shodan", "shodan"}, {"censys", "censys"}, {"darkweb", "darkweb"}, {"dark", "darkweb"}, {"leaks", "darkweb"}, {"voidaccess", "darkweb"},
            {"geo", "geolocate"}, {"geolocate", "geolocate"}, {"netryx", "geolocate"},
            {"hitta", "hitta"}, {"hitta.se", "hitta"}, {"person", "hitta"}, {"people", "hitta"}, {"sweden", "hitta"},
            {"hibp", "hibp"}, {"pwned", "hibp"}, {"haveibeenpwned", "hibp"}, {"breach", "hibp"}, {"holehe", "holehe"},
            {"eyes", "eyes"}, {"phunter", "phunter"}, {"ghosttrack", "ghosttrack"}, {"ghost", "ghosttrack"}, {"track", "ghosttrack"},
            {"holmes", "holmes"}, {"mrholmes", "holmes"}, {"mr.holmes", "holmes"}, {"osintgram", "osintgram"}, {"instagram", "osintgram"},
            {"amass", "amass"}, {"reconng", "reconng"}, {"recon-ng", "reconng"}, {"recon", "reconng"}, {"livemap", "livemap"}, {"map", "livemap"},
            {"globe", "livemap"}, {"godseye", "godseye"}, {"gev", "godseye"}, {"3d", "godseye"},
            {"sat", "satview"}, {"satellite", "satview"}, {"satview", "satview"}, {"earth", "satview"}, {"aerial", "satview"},
            {"wayback", "wayback"}, {"archive", "wayback"}, {"wb", "wayback"}, {"company", "company"}, {"co", "company"}, {"org", "company"},
            {"sanctions", "sanctions"}, {"pep", "sanctions"}, {"sa", "sanctions"}, {"headers", "mailheader"}, {"header", "mailheader"},
            {"mailheader", "mailheader"}, {"eh", "mailheader"}, {"docmeta", "docmeta"}, {"doc", "docmeta"}, {"meta", "docmeta"}, {"dm", "docmeta"},
            {"threat", "threat"}, {"ti", "threat"}, {"intel", "threat"}, {"vt", "threat"}, {"activity", "activity"}, {"ap", "activity"},
            {"reddit", "activity"}, {"aircraft", "aircraft"}, {"plane", "aircraft"}, {"flight", "aircraft"}, {"ac", "aircraft"},
            {"ship", "ship"}, {"vessel", "ship"}, {"mmsi", "ship"}, {"sh", "ship"}, {"plate", "plate"}, {"regnr", "plate"}, {"pl", "plate"},
            {"wigle", "wigle"}, {"wifi", "wigle"}, {"ssid", "wigle"}, {"wf", "wigle"},
            {"asn", "asn"}, {"bgp", "asn"}, {"as", "asn"}, {"pgp", "pgp"}, {"gpg", "pgp"}, {"pg", "pgp"},
            {"typo", "typo"}, {"typosquat", "typo"}, {"lookalike", "typo"}, {"ty", "typo"}, {"hash", "hash"}, {"hashlookup", "hash"}, {"hl", "hash"},
            {"cve", "cve"}, {"vuln", "cve"}, {"cv", "cve"}, {"favicon", "favicon"}, {"icon", "favicon"}, {"fv", "favicon"},
            {"tor", "tor"}, {"relay", "tor"}, {"onionoo", "tor"}, {"tr", "tor"}};
        std::string lv = str::lower(v);
        auto mit = MENU.find(lv);
        if (mit != MENU.end()) { run(mit->second); return true; }
        if (lv == "b") { bulk(); return true; }
        if (lv == "l") { library_browser(); return true; }
        if (lv == "f") { find(); return true; }
        if (lv == "r") { view_results(); return true; }
        if (lv == "mm") { more_modules(); return true; }
        if (lv == "cb") { case_board(); return true; }
        if (lv == "cf") { case_files(); return true; }
        if (lv == "c") { settings(); return true; }
        if (lv == "h") { help(); return true; }
        if (lv == "u") { update_data(); return true; }
        if (lv == "e") { examples(); return true; }
        if (lv == "i") { tool_status(); return true; }
        if (lv == "m") { maltego(); pause(); return true; }
        if (lv == "s") { save_report(); pause(); return true; }
        if (v[0] == '/') {
            std::string body = v.substr(1);
            size_t sp = body.find(' ');
            std::string cmd = str::lower(body.substr(0, sp)), arg = sp == std::string::npos ? "" : str::trim(body.substr(sp + 1));
            auto cit = CMDS.find(cmd);
            if (cit != CMDS.end()) { run(cit->second, arg); return true; }
            if (cmd == "exit" || cmd == "quit") return false;
            if ((cmd == "bot" || cmd == "all") && !arg.empty()) investigate(arg);
            else if (cmd == "bulk") bulk(arg);
            else if (cmd == "tools" || cmd == "library") library_browser();
            else if (cmd == "find" || cmd == "search") find(arg);
            else if (cmd == "results") view_results();
            else if (cmd == "board" || cmd == "graph") case_board();
            else if (cmd == "more" || cmd == "modules") more_modules();
            else if (cmd == "case" || cmd == "cases") case_files();
            else if (cmd == "note" && !arg.empty()) { cases::note("", arg); status = "Note added to the case"; }
            else if (cmd == "save") { save_report(); pause(); }
            else if (cmd == "maltego") { maltego(); pause(); }
            else if (cmd == "settings") settings();
            else if (cmd == "help") help();
            else if (cmd == "update") update_data();
            else if (cmd == "upgrade" || cmd == "update-app") upgrade();
            else if (cmd == "status") tool_status();
            else if (cmd == "examples") examples();
            else if (cmd == "intro") anim::play([this] { return stats_line(); });
            else if (cmd == "clear") { results.clear(); links.clear(); status = "Session cleared"; }
            else if (cmd == "repo") fsx::open_url(library::REPO_URL);
            else if (cmd == "bellingcat") fsx::open_url("https://bellingcat.gitbook.io/toolkit");
            else if (cmd == "framework") fsx::open_url("https://osintframework.com/");
            else status = "Unknown command /" + cmd + " — type /help";
            return true;
        }
        if (mod::detect(v).empty()) {
            status = "Couldn't recognise that — try a / command";
            return true;
        }
        investigate(v);
        return true;
    }

    void loop() {
        for (;;) {
            std::string v = home();
            if (v.empty()) continue;
            std::string lv = str::lower(v);
            if (lv == "0" || lv == "exit" || lv == "quit") break;
            if (lv == "q") continue;
            try {
                if (!dispatch(v)) break;
            } catch (Back&) {
                status = "Ready";
                if (input_eof()) break;
            } catch (const std::exception& e) {
                status = std::string("Error: ") + trunc(e.what(), 60);
            }
            ui::CANCEL = false;
        }
        clear();
        auto wm = anim::wordmark_lines();
        outl(wm);
        out("");
        out("  " + dim("Session closed · " + std::to_string(results.size()) + " searches · stay sharp."));
        out("");
    }
};


// The old console host cannot draw images at all. When Windows Terminal is installed and we
// are not already inside it, start there instead, so profile pictures render as real photos.
// OMNISIGHT_NOWT=1 keeps it here.
static bool hop_to_windows_terminal(int argc, char** argv) {
#ifndef _WIN32
    (void)argc;
    (void)argv;
    return false;   // Linux terminals: the one we are in already draws what it can
#else
    if (getenv("WT_SESSION") || getenv("OMNISIGHT_NOWT")) return false;
    DWORD m = 0;   // only when a person is driving: never steal a piped or redirected run
    if (!GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &m) || !GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &m)) return false;
    if (fsx::find_on_path("wt.exe").empty()) return false;
    wchar_t self[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    if (!n || n >= MAX_PATH * 2) return false;
    std::wstring exe(self, n);
    size_t slash = exe.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? L"." : exe.substr(0, slash);
    std::wstring args = L"--title \"ReconX\" -d \"" + dir + L"\" \"" + exe + L"\"";
    for (int i = 1; i < argc; i++) {
        int need = MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, nullptr, 0);
        std::wstring a((size_t)std::max(0, need - 1), L'\0');
        if (need > 1) MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, &a[0], need);
        args += L" \"" + a + L"\"";
    }
    SetEnvironmentVariableW(L"OMNISIGHT_NOWT", L"1");   // the child never hops again
    HINSTANCE rc = ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
    return (INT_PTR)rc > 32;
#endif
}

int gui_main();   // gui.cpp: the optional windowed front end (reconx.exe --window)

// reconx.exe --selftest <report.txt>: every module against public test targets, silently;
// the report lists time, findings and the module's own notes, never the findings themselves.
static int selftest(const std::string& path) {
    struct Case { const char* kind; const char* target; };
    static const Case cases[] = {
        {"web", "OpenStreetMap"}, {"username", "torvalds"}, {"email", "noreply@github.com"}, {"phone", "+46 8 405 10 00"},
        {"domain", "example.com"}, {"ip", "1.1.1.1"}, {"url", "https://example.com"},
        {"image", "https://upload.wikimedia.org/wikipedia/commons/a/a9/Example.jpg"}, {"crypto", "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa"},
        {"dorks", "example.com"}, {"hitta", "Anna Svensson, Malmo"}, {"hibp", "latest"}, {"holehe", "noreply@github.com"},
        {"eyes", "noreply@github.com"}, {"phunter", "+46 8 405 10 00"}, {"ghosttrack", "1.1.1.1"}, {"harvester", "example.com"},
        {"nmap", "scanme.nmap.org"}, {"wireshark", "test.pcap"}, {"shodan", "1.1.1.1"}, {"censys", "1.1.1.1"}, {"amass", "example.com"},
        {"darkweb", "example.com"}, {"geolocate", "59.3293, 18.0686"}, {"satview", "Stockholm"},
        {"asn", "1.1.1.1"}, {"pgp", "torvalds@kernel.org"}, {"typo", "example.com"}, {"hash", "FFFFFDAC1B1B4C513896C805C2C698D9688BE69F"},
        {"cve", "CVE-2021-44228"}, {"favicon", "github.com"}, {"tor", "moria1"}};
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return 1;
    QUIET = true;
    mod::Opt opt;
    opt.interactive = false;
    for (auto& cs : cases) {
        const mod::Module* m = mod::get(cs.kind);
        if (!m) { fprintf(f, "%-11s MISSING module\n", cs.kind); continue; }
        auto t0 = std::chrono::steady_clock::now();
        std::string state = "ok", err;
        size_t findings = 0, hits = 0;
        std::vector<std::string> notes;
        auto res = std::make_shared<ResultPtr>();
        auto done = std::make_shared<std::atomic<bool>>(false);
        auto ex = std::make_shared<std::string>();
        std::thread th([m, cs, opt, res, done, ex] {
            try { *res = m->fn(cs.target, opt); } catch (std::exception& e) { *ex = e.what(); } catch (...) { *ex = "unknown exception"; }
            *done = true;
        });
        while (!*done && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(240)) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!*done) { th.detach(); state = "TIMEOUT"; }
        else {
            th.join();
            if (!ex->empty()) { state = "EXCEPTION"; err = *ex; }
            else if (*res) {
                findings = (*res)->findings.size();
                hits = (*res)->hits;
                for (auto& n : (*res)->notes) notes.push_back(n.second);
                if (findings == 0) state = "EMPTY";
            } else state = "NULL";
        }
        fprintf(f, "%-11s %-9s %6.1fs  findings %3zu  hits %3zu  %s\n", cs.kind, state.c_str(), secs, findings, hits, err.c_str());
        for (size_t i = 0; i < notes.size() && i < 6; i++) fprintf(f, "              note: %s\n", strip_ansi(notes[i]).substr(0, 160).c_str());
        fflush(f);
    }
    fclose(f);
    QUIET = false;
    return 0;
}

// ReconX is a desktop app first: with no arguments it opens its window. --cli (or any console
// flag) starts the terminal app instead. On Linux the window needs a graphical session, so from a
// bare TTY or SSH it falls back to the console. RECONX_CLI=1 makes the console the default.
static bool wants_window(int argc, char** argv) {
    bool console_flag = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--window" || a == "--gui") return true;
        if (a == "--cli" || a == "--console" || a == "--json" || a == "--selftest" || a == "--map" || a == "--sat" ||
            a == "--wire" || a == "--board" || a == "--no-intro" || a == "--run")
            console_flag = true;
    }
    if (console_flag) return false;
    if (const char* e = getenv("RECONX_CLI")) if (*e && *e != '0') return false;
#ifdef _WIN32
    return true;
#else
    return getenv("DISPLAY") || getenv("WAYLAND_DISPLAY");
#endif
}

int main(int argc, char** argv) {
    if (wants_window(argc, argv)) {
#ifdef _WIN32
        FreeConsole();   // the window needs no console behind it
#endif
        CONF.load();
        shortcuts::first_run(true);   // Start menu / app menu entry that opens this window
        return gui_main();
    }
    for (int i = 1; i + 2 < argc; i++)   // --json <module> <target>: one search, its result as JSON on stdout
        if (std::string(argv[i]) == "--json") {
            CONF.load();
            CONF.apply();
            QUIET = true;
            auto* m = mod::get(argv[i + 1]);
            if (!m) { fprintf(stderr, "unknown module %s\n", argv[i + 1]); return 2; }
            mod::Opt o;
            o.interactive = false;
            ResultPtr r;
            try { r = m->fn(argv[i + 2], o); } catch (const std::exception& e) { fprintf(stderr, "error: %s\n", e.what()); } catch (...) { fprintf(stderr, "error\n"); }
            if (!r) return 1;
            json j = r->to_json();
            j["notes"] = json::array();
            for (auto& n : r->notes) j["notes"].push_back(n.second);
            printf("%s\n", j.dump(1, ' ', false, json::error_handler_t::replace).c_str());
            return 0;
        }
    for (int i = 1; i + 1 < argc; i++)
        if (std::string(argv[i]) == "--selftest") {
            CONF.load();
            return selftest(argv[i + 1]);
        }
    if (hop_to_windows_terminal(argc, argv)) return 0;
    enable_vt();
    ui::gfx();   // ask the terminal what it can draw now, while the screen is still empty
    CONF.load();
    for (int i = 1; i + 1 < argc; i++)   // reconx.exe --wire capture.pcapng | --wire live [interface#]: Wireshark in the console
        if (std::string(argv[i]) == "--wire") {
            CONF.apply();
            std::string what = argv[i + 1];
            if (str::lower(what) == "live" && i + 2 < argc && str::is_digits(argv[i + 2])) {
                std::string ts = mod::tshark_path();
                std::string file = mod::capture_path();
                if (ts.empty() || !mod::wire_view(ts, file, argv[i + 2], "interface " + std::string(argv[i + 2]))) out("  tshark/sharkd not found — install Wireshark.");
            } else {
                mod::Opt o;
                o.interactive = true;
                auto r = mod::wireshark(what, o);
            }
            out(std::string(RESET) + SHOW);
            return 0;
        }
    for (int i = 1; i < argc; i++)   // reconx.exe --map ["place"]: straight into the live map
        if (std::string(argv[i]) == "--map") {
            CONF.apply();
            mod::Opt o;
            o.interactive = true;
            mod::livemap(i + 1 < argc ? argv[i + 1] : "", o);
            out(std::string(RESET) + SHOW);
            return 0;
        }
    for (int i = 1; i + 1 < argc; i++)   // reconx.exe --sat "place": straight into the satellite view
        if (std::string(argv[i]) == "--sat") {
            CONF.apply();
            mod::Opt o;
            o.interactive = true;
            mod::satview(argv[i + 1], o);
            out(std::string(RESET) + SHOW);
            return 0;
        }
    shortcuts::first_run();          // Start menu + desktop entry, the first time only
    setup::first_run();              // databases, then offer to install the recon arsenal
    upd::sweep();                    // clear out the build this one replaced
    upd::begin_background_check();   // and quietly fetch the next one, if there is one
    lookup::preload();
    bool no_intro = false;
    for (int i = 1; i < argc; i++)
        if (std::string(argv[i]) == "--no-intro") no_intro = true;
    App app;
    if (const char* uv = getenv("OMNISIGHT_UPDATED")) {   // started by /upgrade
        app.status = "Updated to v" + std::string(uv) + " \xe2\x9c\x93";
#ifdef _WIN32
        SetEnvironmentVariableW(L"OMNISIGHT_UPDATED", nullptr);
#else
        unsetenv("OMNISIGHT_UPDATED");
#endif
    }
    for (int i = 1; i < argc; i++)   // reconx.exe --board: straight onto the open case's board, then home
        if (std::string(argv[i]) == "--board") { no_intro = true; app.case_board(); }
    for (int i = 1; i + 1 < argc; i++)   // reconx.exe --run <module> [target]: one module in this console (from the app), then home
        if (std::string(argv[i]) == "--run") { no_intro = true; app.run(argv[i + 1], i + 2 < argc ? argv[i + 2] : ""); break; }
    if (CONF.intro && !no_intro && console_input()) anim::play([&app] { return app.stats_line(); });
    app.loop();
    out(std::string(RESET) + SHOW);
    return 0;
}
