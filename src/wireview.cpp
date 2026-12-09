// OMNISIGHT v3 — Wireshark inside the console, in OMNISIGHT's colours.
//
// The three classic Wireshark panes (packet list, packet details, packet bytes) drawn full-screen.
// Dissection is Wireshark's own: sharkd (shipped with Wireshark) answers JSON requests for the packet
// list, display filters, the protocol tree, raw bytes and stream following. Live captures stream their
// rows from tshark while it writes the capture file, so packets appear the moment they arrive.
#include "platform.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "modules.hpp"

using namespace ui;

namespace mod {
namespace {

#ifdef _WIN32
std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

#endif

std::string b64_decode(const std::string& in) {
    static int T[256];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 256; i++) T[i] = -1;
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; i++) T[(unsigned char)a[i]] = i;
        init = true;
    }
    std::string out;
    int val = 0, bits = -8;
    for (unsigned char ch : in) {
        if (T[ch] < 0) continue;
        val = (val << 6) + T[ch];
        bits += 6;
        if (bits >= 0) { out.push_back((char)((val >> bits) & 0xFF)); bits -= 8; }
    }
    return out;
}

// ── a child process with pipes; the whole tree dies with the job ─────────────
#ifdef _WIN32
struct Proc {
    HANDLE hp = nullptr, in_w = nullptr, out_r = nullptr, job = nullptr;
    std::string buf;
    bool start(const std::string& cmd) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE in_r, out_w;
        if (!CreatePipe(&in_r, &in_w, &sa, 0)) return false;
        if (!CreatePipe(&out_r, &out_w, &sa, 1 << 20)) return false;
        SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in_r;
        si.hStdOutput = out_w;
        si.hStdError = nul;
        PROCESS_INFORMATION pi{};
        std::wstring cl = widen(cmd);
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li);
        BOOL ok = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
        CloseHandle(in_r);
        CloseHandle(out_w);
        CloseHandle(nul);
        if (!ok) return false;
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        hp = pi.hProcess;
        return true;
    }
    bool write_line(const std::string& s) {
        std::string l = s + "\n";
        DWORD w = 0;
        return in_w && WriteFile(in_w, l.data(), (DWORD)l.size(), &w, nullptr) && w == l.size();
    }
    bool read_line(std::string& line) {   // blocking
        for (;;) {
            size_t p = buf.find('\n');
            if (p != std::string::npos) {
                line = buf.substr(0, p);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                buf.erase(0, p + 1);
                return true;
            }
            char tmp[65536];
            DWORD got = 0;
            if (!out_r || !ReadFile(out_r, tmp, sizeof tmp, &got, nullptr) || got == 0) return false;
            buf.append(tmp, got);
        }
    }
    bool alive() const { return hp && WaitForSingleObject(hp, 0) == WAIT_TIMEOUT; }
    bool started() const { return hp != nullptr; }
    void kill() {
        if (job) { TerminateJobObject(job, 0); CloseHandle(job); job = nullptr; }
        if (in_w) { CloseHandle(in_w); in_w = nullptr; }
        if (hp) { WaitForSingleObject(hp, 2000); CloseHandle(hp); hp = nullptr; }
        if (out_r) { CloseHandle(out_r); out_r = nullptr; }
    }
    ~Proc() { kill(); }
};

#else
struct Proc {   // POSIX: its own process group, stopped with it (and when OMNISIGHT exits)
    long pid = -1;
    int in_w = -1, out_r = -1;
    std::string buf;
    bool start(const std::string& cmd) {
        int in[2], out[2];
        if (pipe2(in, O_CLOEXEC) != 0) return false;
        if (pipe2(out, O_CLOEXEC) != 0) {
            close(in[0]);
            close(in[1]);
            return false;
        }
        pid = plat::spawn_argv(plat::split_cmdline(cmd), "", in[0], out[1], -1, true);
        close(in[0]);
        close(out[1]);
        if (pid < 0) {
            close(in[1]);
            close(out[0]);
            return false;
        }
        in_w = in[1];
        out_r = out[0];
        return true;
    }
    bool write_line(const std::string& s) {
        std::string l = s + "\n";
        size_t off = 0;
        while (in_w >= 0 && off < l.size()) {
            ssize_t w = ::write(in_w, l.data() + off, l.size() - off);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return false;
            off += (size_t)w;
        }
        return in_w >= 0;
    }
    bool read_line(std::string& line) {   // blocking
        for (;;) {
            size_t p = buf.find('\n');
            if (p != std::string::npos) {
                line = buf.substr(0, p);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                buf.erase(0, p + 1);
                return true;
            }
            char tmp[65536];
            if (out_r < 0) return false;
            ssize_t got = ::read(out_r, tmp, sizeof tmp);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) return false;
            buf.append(tmp, (size_t)got);
        }
    }
    bool alive() const { return pid > 0 && plat::running(pid); }
    bool started() const { return pid > 0; }
    void kill() {
        if (in_w >= 0) { close(in_w); in_w = -1; }
        if (pid > 0) { plat::stop(pid, 2000); pid = -1; }
        if (out_r >= 0) { close(out_r); out_r = -1; }
    }
    ~Proc() { kill(); }
};

#endif

// ── sharkd: Wireshark's dissection engine over JSON-RPC ──────────────────────
struct Sharkd {
    Proc p;
    std::string exe;
    int id = 0;
    bool start() {
        p.kill();
        return p.start("\"" + exe + "\" -");
    }
    json call(const std::string& method, const json& params = json::object()) {
        if (!p.alive() && !start()) return json();
        int my = ++id;
        json req = {{"jsonrpc", "2.0"}, {"id", my}, {"method", method}};
        if (!params.empty()) req["params"] = params;
        if (!p.write_line(req.dump())) return json();
        std::string line;
        while (p.read_line(line)) {
            if (line.empty() || line[0] != '{') continue;
            json j = json::parse(line, nullptr, false);
            if (j.is_object() && j.value("id", -1) == my) return j;
        }
        return json();
    }
};

// ── colours: Wireshark's colouring rules, re-tinted to OMNISIGHT's dark theme ─
struct Tint { RGB bg, fg; };
RGB hsv(double h, double s, double v) {
    h = std::fmod(h, 360.0);
    if (h < 0) h += 360;
    double c = v * s, x = c * (1 - std::fabs(std::fmod(h / 60.0, 2) - 1)), m = v - c, r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; } else if (h < 120) { r = x; g = c; } else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; } else if (h < 300) { r = x; b = c; } else { r = c; b = x; }
    return {(int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255)};
}
Tint tint_hue(double h) { return {hsv(h, 0.5, 0.2), hsv(h, 0.28, 0.97)}; }
const Tint T_ERR{{70, 14, 28}, {255, 120, 140}};
const Tint T_PLAIN{{20, 14, 20}, {226, 212, 220}};

Tint tint_from_hex(const std::string& bg) {   // sharkd gives Wireshark's own rule colour
    if (bg.size() != 6) return T_PLAIN;
    int v = (int)strtol(bg.c_str(), nullptr, 16);
    double r = (v >> 16 & 255) / 255.0, g = (v >> 8 & 255) / 255.0, b = (v & 255) / 255.0;
    double mx = std::max({r, g, b}), mn = std::min({r, g, b}), lum = 0.3 * r + 0.59 * g + 0.11 * b;
    if (lum < 0.45) return T_ERR;   // Wireshark's dark rules mark trouble: bad TCP, checksum errors, resets
    if (mx - mn < 0.04) return T_PLAIN;
    double h = mx == r ? 60 * std::fmod((g - b) / (mx - mn), 6) : mx == g ? 60 * ((b - r) / (mx - mn) + 2) : 60 * ((r - g) / (mx - mn) + 4);
    return tint_hue(h);
}
Tint tint_from_row(const std::string& proto, const std::string& info) {   // live rows: the same rules, by hand
    std::string p = str::lower(proto), i = str::lower(info);
    if (str::contains(i, "retransmission") || str::contains(i, "[rst") || str::contains(i, "zerowindow") || str::contains(i, "dup ack") ||
        str::contains(i, "malformed") || str::contains(i, "out-of-order") || str::contains(i, "lost segment") || str::contains(p, "malformed"))
        return T_ERR;
    if (p == "http" || str::starts(p, "http/")) return tint_hue(95);
    if (p == "dns" || p == "mdns" || p == "llmnr" || p == "nbns") return tint_hue(205);
    if (str::starts(p, "tls") || str::starts(p, "ssl") || p == "quic") return tint_hue(265);
    if (p == "arp") return tint_hue(42);
    if (str::starts(p, "icmp")) return tint_hue(300);
    if (p == "udp" || p == "ssdp" || p == "dhcp" || p == "ntp") return tint_hue(215);
    if (p == "tcp") return tint_hue(250);
    return T_PLAIN;
}

struct Row {
    int num = 0;
    std::string time, src, dst, proto, len, info;
    Tint t = T_PLAIN;
};

struct TLine {
    int depth;
    std::string text, path;
    int hs = -1, hl = 0;   // bytes this field covers
    bool kids = false, open = false;
};

// ── the view ─────────────────────────────────────────────────────────────────
struct Wire {
    std::string file, iface, iface_label, tshark;
    bool live = false;
    Sharkd sk;
    Proc cap;                    // live capture (tshark)
    std::thread cap_reader, worker;
    std::atomic<bool> stop{false}, capturing{false}, dirty{true};
    std::mutex mx;
    std::vector<Row> live_rows;  // streamed by tshark
    std::vector<Row> rows;       // the list shown (whole file, or the filtered result)
    bool filtered = false;
    std::string filter, filter_err, status;
    int filter_ver = 0, filter_done = -1;
    double last_refresh = 0;
    int loaded_frames = 0;
    // selection
    int sel = 0, top = 0;
    bool tail = true;
    int focus = 0;               // 0 list, 1 details
    // details of the selected packet
    int want = 0, have = 0;
    json tree;
    std::string bytes;
    std::set<std::string> opened, closed;
    int dsel = 0, dtop = 0;
    std::string stream_filter, stream_kind;
    // follow-stream overlay
    bool follow_on = false;
    std::vector<std::pair<bool, std::string>> follow_lines;   // (from server, text)
    std::string follow_title;
    int ftop = 0;
    // layout
    int cols = 120, rows_n = 40, list_h = 10, det_h = 8, hex_h = 6;
    std::string message;
    double message_until = 0;

    static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void say(const std::string& m) { std::lock_guard<std::mutex> g(mx); message = m; message_until = now() + 4; dirty = true; }

    // ── workers ──
    void start_capture() {
        std::string cmd = "\"" + tshark + "\" -i " + iface + " -l -n -w \"" + file + "\" -P -T fields -E separator=/t -E occurrence=f" +
                          " -e frame.number -e frame.time_relative -e _ws.col.def_src -e _ws.col.def_dst -e _ws.col.protocol -e frame.len -e _ws.col.info";
        if (!cap.start(cmd)) { say("Could not start tshark"); return; }
        capturing = true;
        cap_reader = std::thread([this] {
            std::string line;
            while (!stop && cap.read_line(line)) {
                auto f = str::split(line, '\t');
                if (f.size() < 7 || !str::is_digits(f[0])) continue;
                Row r;
                r.num = std::atoi(f[0].c_str());
                r.time = f[1].size() > 10 ? f[1].substr(0, f[1].find('.') + 7) : f[1];
                r.src = f[2]; r.dst = f[3]; r.proto = f[4]; r.len = f[5]; r.info = f[6];
                for (size_t k = 7; k < f.size(); k++) r.info += " " + f[k];
                r.t = tint_from_row(r.proto, r.info);
                std::lock_guard<std::mutex> g(mx);
                live_rows.push_back(std::move(r));
                dirty = true;
            }
            capturing = false;
            dirty = true;
        });
    }
    void stop_capture() {
        if (!capturing && !cap.started()) return;
        cap.kill();
        capturing = false;
        if (cap_reader.joinable()) cap_reader.join();
        say("Capture stopped · saved to " + file);
    }

    bool load() {
        json r = sk.call("load", {{"file", str::replace_all(file, "\\", "/")}});
        if (!r.contains("result")) return false;
        json st = sk.call("status");
        loaded_frames = st.contains("result") ? st["result"].value("frames", 0) : 0;
        return true;
    }
    std::vector<Row> fetch(const std::string& flt, std::string& err) {
        std::vector<Row> out;
        for (int skip = 0;; skip += 5000) {
            json p = {{"limit", 5000}};
            if (skip > 0) p["skip"] = skip;
            if (!flt.empty()) p["filter"] = flt;
            json r = sk.call("frames", p);
            if (r.contains("error")) { err = r["error"].value("message", "error"); return out; }
            if (!r.contains("result") || !r["result"].is_array() || r["result"].empty()) break;
            for (auto& f : r["result"]) {
                Row w;
                auto& c = f["c"];
                if (!c.is_array() || c.size() < 7) continue;
                w.num = f.value("num", 0);
                w.time = c[1].get<std::string>(); w.src = c[2].get<std::string>(); w.dst = c[3].get<std::string>();
                w.proto = c[4].get<std::string>(); w.len = c[5].get<std::string>(); w.info = c[6].get<std::string>();
                w.t = tint_from_hex(f.value("bg", ""));
                out.push_back(std::move(w));
            }
            if (r["result"].size() < 5000 || out.size() > 500000) break;
            if (stop) break;
        }
        return out;
    }
    void work() {
        bool loaded = false;
        while (!stop) {
            std::string flt;
            int ver, w;
            bool need_list;
            {
                std::lock_guard<std::mutex> g(mx);
                flt = filter;
                ver = filter_ver;
                w = want;
                need_list = ver != filter_done || (live && !flt.empty() && capturing && now() - last_refresh > 2.0) || (!live && !loaded);
            }
            if (need_list && (live ? !flt.empty() || ver != filter_done : true)) {
                if (live || !loaded) { std::lock_guard<std::mutex> g(mx); status = live ? "reading capture" : "dissecting " + fsx::basename(file); dirty = true; }
                if (live || !loaded) loaded = load();
                std::string err;
                std::vector<Row> got;
                if (loaded && (!live || !flt.empty())) got = fetch(flt, err);
                std::lock_guard<std::mutex> g(mx);
                last_refresh = now();
                filter_done = ver;
                status.clear();
                if (!err.empty()) filter_err = err;
                else {
                    filter_err.clear();
                    if (!live || !flt.empty()) { rows.swap(got); filtered = !flt.empty(); }
                    else filtered = false;
                    if (!live) sel = std::min(sel, std::max(0, (int)rows.size() - 1));
                }
                dirty = true;
                continue;
            }
            if (w > 0 && w != have) {
                if (live && (w > loaded_frames || !loaded)) {
                    static double last_load = 0;   // busy links add packets constantly: re-read at most once a second
                    if (now() - last_load < 1.0) { Sleep(50); continue; }
                    loaded = load();
                    last_load = now();
                }
                json r = sk.call("frame", {{"frame", w}, {"proto", true}, {"bytes", true}});
                std::lock_guard<std::mutex> g(mx);
                if (r.contains("result")) {
                    tree = r["result"].value("tree", json::array());
                    bytes = b64_decode(r["result"].value("bytes", ""));
                    find_stream();
                } else {
                    tree = json::array();
                    bytes.clear();
                }
                have = w;
                dsel = 0;
                dtop = 0;
                dirty = true;
                continue;
            }
            Sleep(25);
        }
    }
    void find_stream() {
        stream_filter.clear();
        std::function<void(const json&)> walk = [&](const json& n) {
            for (auto& x : n) {
                std::string fn = x.value("fn", "");
                if ((fn == "tcp.stream" || fn == "udp.stream") && stream_filter.empty()) {
                    std::string f = x.value("f", "");
                    size_t p = f.find("==");
                    if (p != std::string::npos) { stream_filter = fn + " eq " + str::trim(f.substr(p + 2)); stream_kind = fn == "tcp.stream" ? "TCP" : "UDP"; }
                }
                if (x.contains("n")) walk(x["n"]);
            }
        };
        if (tree.is_array()) walk(tree);
    }

    // ── the list being shown ──
    const std::vector<Row>& list() const { return live && !filtered ? live_rows : rows; }

    std::vector<TLine> flat() const {
        std::vector<TLine> out;
        std::function<void(const json&, int, const std::string&)> walk = [&](const json& n, int d, const std::string& path) {
            int i = 0;
            for (auto& x : n) {
                TLine t;
                t.depth = d;
                t.text = x.value("l", "");
                t.path = path + "/" + std::to_string(i++);
                t.kids = x.contains("n") && x["n"].is_array() && !x["n"].empty();
                if (x.contains("h") && x["h"].is_array() && x["h"].size() == 2) { t.hs = x["h"][0].get<int>(); t.hl = x["h"][1].get<int>(); }
                bool def = d == 0 && t.path != "/0";   // protocols open, Frame closed (as you would use it)
                t.open = t.kids && (opened.count(t.path) || (def && !closed.count(t.path)));
                out.push_back(t);
                if (t.open) walk(x["n"], d + 1, t.path);
            }
        };
        if (tree.is_array()) walk(tree, 0, "");
        return out;
    }

    void layout() {
        term_size(cols, rows_n);
        cols = std::max(70, cols);
        rows_n = std::max(20, rows_n);
        int body = rows_n - 5;   // top bar, header, two pane titles, bottom bar
        list_h = std::max(5, body * 45 / 100);
        det_h = std::max(4, body * 32 / 100);
        hex_h = std::max(3, body - list_h - det_h);
    }

    // ── drawing ──
    static std::string bgc(RGB c) {
        char b[32];
        snprintf(b, sizeof b, "\x1b[48;2;%d;%d;%dm", c.r, c.g, c.b);
        return b;
    }
    static std::string cut(const std::string& s, size_t w) { return pad(trunc(s, w), w); }

    void draw() {
        layout();
        std::lock_guard<std::mutex> g(mx);
        const auto& L = list();
        int n = (int)L.size();
        if (tail && n) sel = n - 1;
        sel = std::max(0, std::min(sel, n - 1));
        if (sel < top) top = sel;
        int vis = list_h - 1;   // rows under the column header
        if (sel >= top + vis) top = sel - vis + 1;
        top = std::max(0, std::min(top, std::max(0, n - vis)));
        if (n && L[(size_t)sel].num != want) want = L[(size_t)sel].num;
        if (!n) want = 0;

        std::string o;
        o.reserve((size_t)cols * rows_n * 24);
        o += "\x1b[H";
        RGB barbg{24, 10, 22};
        // top bar
        std::string state = live ? (capturing ? c("\xe2\x97\x8f REC ", BAD, true) + c(iface_label, TEXT) : c("\xe2\x96\xa0 stopped ", WARN) + c(iface_label, TEXT))
                                 : c(fsx::basename(file), TEXT);
        std::string cnt = c(str::fmt_int((long long)n), WHITE, true) + dim(filtered ? " shown" : " packets");
        if (live && filtered) cnt += dim(" of " + str::fmt_int((long long)live_rows.size()));
        std::string top_s = " " + acc("\xe2\x97\x89 OMNISIGHT \xc2\xb7 WIRESHARK", true) + "   " + state + "   " + cnt;
        if (!status.empty()) top_s += "   " + c(status + "\xe2\x80\xa6", WARN);
        o += bgc(barbg) + pad(trunc_ansi(top_s, (size_t)cols), (size_t)cols) + RESET + "\r\n";
        // filter row doubles as the column header line
        std::string fl = filter.empty() ? faint("press / to apply a display filter, e.g.  dns  or  tcp.port == 443  or  http.request") : c(filter, OK);
        if (!filter_err.empty()) fl = c(filter, BAD) + "  " + c(filter_err, BAD);
        o += bgc({14, 8, 14}) + pad(trunc_ansi(" " + acc("Filter", true) + dim(" \xe2\x96\xb8 ") + fl, (size_t)cols), (size_t)cols) + RESET + "\r\n";
        // packet list
        int wNo = 7, wT = 11, wS = 20, wD = 20, wP = 9, wL = 6;
        int wI = std::max(10, cols - (wNo + wT + wS + wD + wP + wL + 7));
        auto hdr = [&](const std::string& s, int w) { return cut(s, (size_t)w) + " "; };
        std::string head = hdr("No.", wNo) + hdr("Time", wT) + hdr("Source", wS) + hdr("Destination", wD) + hdr("Protocol", wP) + hdr("Length", wL) + cut("Info", (size_t)wI);
        o += bgc({40, 18, 34}) + c(pad(head, (size_t)cols), WHITE, true) + RESET + "\r\n";
        for (int i = 0; i < list_h - 1; i++) {
            int k = top + i;
            if (k >= n) { o += bgc({10, 6, 10}) + std::string((size_t)cols, ' ') + RESET + "\r\n"; continue; }
            const Row& r = L[(size_t)k];
            bool s = k == sel;
            RGB b = s ? (focus == 0 ? ACCENT : RGB{150, 70, 110}) : r.t.bg, f = s ? RGB{20, 6, 14} : r.t.fg;
            std::string line = cut(std::to_string(r.num), (size_t)wNo) + " " + cut(r.time, (size_t)wT) + " " + cut(r.src, (size_t)wS) + " " + cut(r.dst, (size_t)wD) + " " +
                               cut(r.proto, (size_t)wP) + " " + cut(r.len, (size_t)wL) + " " + cut(r.info, (size_t)wI);
            o += bgc(b) + fg(f) + (s ? BOLD : "") + pad(line, (size_t)cols) + RESET + "\r\n";
        }
        // details pane
        auto F = flat();
        dsel = std::max(0, std::min(dsel, (int)F.size() - 1));
        if (dsel < dtop) dtop = dsel;
        if (dsel >= dtop + det_h) dtop = dsel - det_h + 1;
        std::string dt = " " + acc("Packet details", true) + (want ? dim("  \xc2\xb7  frame " + std::to_string(want)) : "") +
                         (want && want != have ? c("  dissecting\xe2\x80\xa6", WARN) : "") + (focus == 1 ? dim("   \xe2\x86\x91\xe2\x86\x93 move \xc2\xb7 Enter/\xe2\x86\x92 open \xc2\xb7 \xe2\x86\x90 close") : faint("   Tab to explore"));
        o += bgc({30, 14, 28}) + pad(trunc_ansi(dt, (size_t)cols), (size_t)cols) + RESET + "\r\n";
        int hs = -1, hl = 0;
        for (int i = 0; i < det_h; i++) {
            int k = dtop + i;
            if (k >= (int)F.size() || want != have) { o += bgc({12, 8, 12}) + std::string((size_t)cols, ' ') + RESET + "\r\n"; continue; }
            const TLine& t = F[(size_t)k];
            bool s = k == dsel && focus == 1;
            if (k == dsel && focus == 1) { hs = t.hs; hl = t.hl; }
            std::string arrow = t.kids ? (t.open ? "\xe2\x96\xbe " : "\xe2\x96\xb8 ") : "  ";
            std::string text = std::string((size_t)t.depth * 2, ' ') + arrow + t.text;
            RGB col = t.depth == 0 ? ACCENT : t.depth == 1 ? WHITE : TEXT;
            o += bgc(s ? RGB{90, 40, 70} : RGB{12, 8, 12}) + fg(col) + (t.depth == 0 ? BOLD : "") + " " + cut(text, (size_t)cols - 1) + RESET + "\r\n";
        }
        // bytes pane
        o += bgc({30, 14, 28}) + pad(trunc_ansi(" " + acc("Packet bytes", true) + (bytes.empty() ? "" : dim("  \xc2\xb7  " + str::fmt_int((long long)bytes.size()) + " bytes")) +
                                                  (hl > 0 ? c("  \xe2\x96\xa0 selected field", ACCENT) : ""), (size_t)cols), (size_t)cols) + RESET + "\r\n";
        int per = cols >= 80 ? 16 : 8;
        int rows_total = ((int)bytes.size() + per - 1) / per;
        int hrow0 = 0;
        if (hs >= 0) hrow0 = std::max(0, std::min(hs / per, std::max(0, rows_total - hex_h)));
        for (int i = 0; i < hex_h; i++) {
            int rr = hrow0 + i;
            std::string line = bgc({12, 8, 12});
            if (want == have && rr < rows_total) {
                char off[16];
                snprintf(off, sizeof off, " %04x  ", rr * per);
                line += fg(DIM) + off;
                std::string ascii;
                for (int b = 0; b < per; b++) {
                    int idx = rr * per + b;
                    if (idx >= (int)bytes.size()) { line += "   "; ascii += " "; continue; }
                    unsigned char v = (unsigned char)bytes[(size_t)idx];
                    bool h = hs >= 0 && idx >= hs && idx < hs + hl;
                    char hx[8];
                    snprintf(hx, sizeof hx, "%02x", v);
                    line += (h ? bgc(ACCENT) + fg({20, 6, 14}) : bgc({12, 8, 12}) + fg(v ? TEXT : FAINT)) + hx + bgc({12, 8, 12}) + " ";
                    if (b == per / 2 - 1) line += " ";
                    std::string ch = v >= 32 && v < 127 ? std::string(1, (char)v) : "\xc2\xb7";
                    ascii += (h ? bgc(ACCENT) + fg({20, 6, 14}) : bgc({12, 8, 12}) + fg(v >= 32 && v < 127 ? WHITE : FAINT)) + ch;
                }
                line += bgc({12, 8, 12}) + "  " + ascii + bgc({12, 8, 12});
            }
            o += pad(trunc_ansi(line, (size_t)cols), (size_t)cols) + RESET + "\r\n";
        }
        // bottom bar
        std::string help = now() < message_until ? " " + c(message, WARN)
                         : dim(" \xe2\x86\x91\xe2\x86\x93 select \xc2\xb7 Tab details \xc2\xb7 / filter \xc2\xb7 Esc clear \xc2\xb7 F follow stream \xc2\xb7 End live tail") +
                               (live ? dim(capturing ? " \xc2\xb7 s stop capture" : "") : "") + dim(" \xc2\xb7 q done");
        o += bgc(barbg) + pad(trunc_ansi(help, (size_t)cols), (size_t)cols) + RESET;
        if (follow_on) o += follow_overlay();
        fwrite(o.data(), 1, o.size(), stdout);
        fflush(stdout);
        dirty = false;
    }

    std::string follow_overlay() {
        int w = std::min(cols - 6, 140), h = rows_n - 6, x = (cols - w) / 2 + 1, y = 4;
        std::string o;
        auto at = [&](int r) { return "\x1b[" + std::to_string(r) + ";" + std::to_string(x) + "H"; };
        o += at(y - 1) + bgc({40, 18, 34}) + pad(trunc_ansi(" " + acc("Follow " + follow_title, true) + dim("   ") + c("client", ACCENT) + dim(" \xc2\xb7 ") +
                                                            c("server", {140, 200, 255}) + dim("   \xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 Esc close"), (size_t)w), (size_t)w) + RESET;
        ftop = std::max(0, std::min(ftop, std::max(0, (int)follow_lines.size() - h)));
        for (int i = 0; i < h; i++) {
            int k = ftop + i;
            std::string t;
            RGB col = TEXT;
            if (k < (int)follow_lines.size()) { t = follow_lines[(size_t)k].second; col = follow_lines[(size_t)k].first ? RGB{140, 200, 255} : ACCENT; }
            o += at(y + i) + bgc({14, 8, 16}) + fg(col) + " " + cut(t, (size_t)w - 1) + RESET;
        }
        return o;
    }

    static std::string trunc_ansi(const std::string& s, size_t w) {
        if (vlen(s) <= w) return s;
        std::string out;
        size_t vis = 0;
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '\x1b') {
                size_t j = i + 1;
                if (j < s.size() && s[j] == '[') { j++; while (j < s.size() && !isalpha((unsigned char)s[j])) j++; j++; }
                else if (j < s.size() && s[j] == ']') {
                    while (j < s.size() && !(s[j] == '\x1b' && j + 1 < s.size() && s[j + 1] == '\\') && s[j] != '\x07') j++;
                    if (j < s.size()) j += s[j] == '\x07' ? 1 : 2;
                }
                j = std::min(j, s.size());
                out.append(s, i, j - i);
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
        return out + RESET;
    }

    // ── actions ──
    void ask_filter(HANDLE hin, DWORD mode) {
        SetConsoleMode(hin, mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
        printf("\x1b[2;1H%s\x1b[2K %s\x1b[?25h", bgc({14, 8, 14}).c_str(), (acc("Filter", true) + dim(" \xe2\x96\xb8 ") + fg(WHITE)).c_str());
        fflush(stdout);
        std::string q = str::trim(read_line());
        printf("%s\x1b[?25l", RESET);
        SetConsoleMode(hin, mode);
        std::lock_guard<std::mutex> g(mx);
        filter = q;
        filter_ver++;
        filter_err.clear();
        sel = 0;
        top = 0;
        tail = live && q.empty();
        dirty = true;
    }
    void clear_filter() {
        std::lock_guard<std::mutex> g(mx);
        if (filter.empty()) return;
        filter.clear();
        filter_err.clear();
        filter_ver++;
        filtered = false;
        if (live) tail = true;
        dirty = true;
    }
    void follow() {
        std::string sf, kind;
        {
            std::lock_guard<std::mutex> g(mx);
            sf = stream_filter;
            kind = stream_kind;
        }
        if (sf.empty()) { say("This packet is not part of a TCP or UDP stream"); return; }
        { std::lock_guard<std::mutex> g(mx); status = "following " + sf; dirty = true; }
        draw();
        json r;
        {
            // the worker shares sharkd; take a short pause from it by holding the request here
            std::lock_guard<std::mutex> g(follow_mx);
            r = sk2_call(kind, sf);
        }
        std::lock_guard<std::mutex> g(mx);
        status.clear();
        follow_lines.clear();
        if (!r.contains("result")) { message = "Could not follow that stream"; message_until = now() + 4; dirty = true; return; }
        auto& res = r["result"];
        follow_title = kind + " stream  " + res.value("chost", "") + ":" + res.value("cport", "") + "  \xe2\x87\x84  " + res.value("shost", "") + ":" + res.value("sport", "");
        if (res.contains("payloads"))
            for (auto& p : res["payloads"]) {
                bool server = p.value("s", 0) != 0;
                std::string d = b64_decode(p.value("d", ""));
                std::string cur;
                for (unsigned char ch : d) {
                    if (ch == '\n') { follow_lines.push_back({server, cur}); cur.clear(); }
                    else if (ch == '\r') continue;
                    else cur += ch >= 32 && ch < 127 ? (char)ch : '.';
                    if (cur.size() > 400) { follow_lines.push_back({server, cur}); cur.clear(); }
                }
                if (!cur.empty()) follow_lines.push_back({server, cur});
            }
        if (follow_lines.empty()) follow_lines.push_back({false, "(no payload in this stream)"});
        follow_on = true;
        ftop = 0;
        dirty = true;
    }
    std::mutex follow_mx;
    Sharkd fsk;   // a second engine for following, so the list keeps updating
    json sk2_call(const std::string& kind, const std::string& sf) {
        if (fsk.exe.empty()) fsk.exe = sk.exe;
        if (!fsk.p.alive()) fsk.start();
        fsk.call("load", {{"file", str::replace_all(file, "\\", "/")}});
        return fsk.call("follow", {{"follow", kind}, {"filter", sf}});
    }
};

}  // namespace

// The interactive view. `iface` set: live capture into `file`. Returns false if sharkd is missing.
bool wire_view(const std::string& tshark, const std::string& file, const std::string& iface, const std::string& iface_label) {
    size_t slash = tshark.find_last_of("\\/");
#ifdef _WIN32
    std::string sharkd = fsx::join(slash == std::string::npos ? std::string(".") : tshark.substr(0, slash), "sharkd.exe");
#else
    std::string sharkd = fsx::join(slash == std::string::npos ? std::string(".") : tshark.substr(0, slash), "sharkd");
    if (!fsx::is_file(sharkd)) sharkd = fsx::find_on_path("sharkd");   // Gentoo: net-analyzer/wireshark[sharkd]
#endif
    if (!fsx::is_file(sharkd) || !console_input()) return false;
    Wire V;
    V.tshark = tshark;
    V.file = file;
    V.iface = iface;
    V.iface_label = iface_label;
    V.live = !iface.empty();
    V.sk.exe = sharkd;
    if (!V.sk.start()) return false;
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    GetConsoleMode(hin, &old);
    DWORD mode = ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT;
    SetConsoleMode(hin, mode);
    fputs("\x1b[?1049h\x1b[?25l\x1b[2J", stdout);
    if (V.live) V.start_capture();
    else V.tail = false;
    V.worker = std::thread([&V] { V.work(); });
    double last = 0;
    bool quit = false;
    while (!quit) {
        double t = Wire::now();
        if (V.dirty || t - last > 0.5) { V.draw(); last = Wire::now(); }
        if (WaitForSingleObject(hin, 60) != WAIT_OBJECT_0) continue;
        INPUT_RECORD recs[64];
        DWORD got = 0;
        if (!ReadConsoleInputW(hin, recs, 64, &got)) break;
        for (DWORD i = 0; i < got && !quit; i++) {
            auto& r = recs[i];
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) { fputs("\x1b[2J", stdout); V.dirty = true; continue; }
            if (r.EventType == MOUSE_EVENT) {
                auto& m = r.Event.MouseEvent;
                int my = m.dwMousePosition.Y;
                std::lock_guard<std::mutex> g(V.mx);
                int list_y0 = 3, det_y0 = 2 + V.list_h;   // 0-based screen rows: list rows start after the header; det_y0 is the details title
                if (m.dwEventFlags == MOUSE_WHEELED) {
                    int d = (short)HIWORD(m.dwButtonState) > 0 ? -3 : 3;
                    if (V.follow_on) V.ftop += d;
                    else if (my >= det_y0) { V.focus = 1; V.dsel += d; }
                    else { V.sel += d; V.tail = false; V.focus = 0; }
                    V.dirty = true;
                } else if (m.dwEventFlags == 0 && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) && !V.follow_on) {
                    if (my >= list_y0 && my < list_y0 + V.list_h - 1) { V.sel = V.top + my - list_y0; V.tail = false; V.focus = 0; }
                    else if (my > det_y0 && my <= det_y0 + V.det_h) {
                        int k = V.dtop + my - det_y0 - 1;
                        auto F = V.flat();
                        if (k < (int)F.size()) {
                            if (V.focus == 1 && k == V.dsel && F[(size_t)k].kids) {   // second click toggles
                                auto& tl = F[(size_t)k];
                                if (tl.open) { V.opened.erase(tl.path); V.closed.insert(tl.path); }
                                else { V.closed.erase(tl.path); V.opened.insert(tl.path); }
                            }
                            V.dsel = k;
                            V.focus = 1;
                        }
                    }
                    V.dirty = true;
                }
                continue;
            }
            if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
            WORD vk = r.Event.KeyEvent.wVirtualKeyCode;
            wchar_t ch = r.Event.KeyEvent.uChar.UnicodeChar;
            if (V.follow_on) {
                std::lock_guard<std::mutex> g(V.mx);
                if (vk == VK_ESCAPE || ch == L'q' || ch == L'F' || ch == L'f') V.follow_on = false;
                else if (vk == VK_UP) V.ftop--;
                else if (vk == VK_DOWN) V.ftop++;
                else if (vk == VK_PRIOR) V.ftop -= V.rows_n - 8;
                else if (vk == VK_NEXT || ch == L' ') V.ftop += V.rows_n - 8;
                else if (vk == VK_HOME) V.ftop = 0;
                else if (vk == VK_END) V.ftop = 1 << 30;
                fputs("\x1b[2J", stdout);
                V.dirty = true;
                continue;
            }
            if (ch == L'q' || ch == L'Q' || ch == 3) { quit = true; break; }
            if (ch == L'/') { V.ask_filter(hin, mode); continue; }
            if (ch == L'f' || ch == L'F') { V.follow(); continue; }
            if ((ch == L's' || ch == L'S') && V.live) { V.stop_capture(); continue; }
            std::lock_guard<std::mutex> g(V.mx);
            V.dirty = true;
            if (vk == VK_ESCAPE) {
                if (!V.filter.empty()) {
                    V.filter.clear(); V.filter_err.clear(); V.filter_ver++; V.filtered = false; if (V.live) V.tail = true;
                } else if (V.focus == 1) V.focus = 0;
                else quit = true;
                continue;
            }
            if (vk == VK_TAB) { V.focus ^= 1; continue; }
            if (V.focus == 0) {
                int page = V.list_h - 2;
                if (vk == VK_UP) { V.sel--; V.tail = false; }
                else if (vk == VK_DOWN) V.sel++;
                else if (vk == VK_PRIOR) { V.sel -= page; V.tail = false; }
                else if (vk == VK_NEXT) V.sel += page;
                else if (vk == VK_HOME) { V.sel = 0; V.tail = false; }
                else if (vk == VK_END) { V.sel = 1 << 30; V.tail = V.live; }
                else if (vk == VK_RETURN || vk == VK_RIGHT) V.focus = 1;
            } else {
                auto F = V.flat();
                if (vk == VK_UP) V.dsel--;
                else if (vk == VK_DOWN) V.dsel++;
                else if (vk == VK_PRIOR) V.dsel -= V.det_h - 1;
                else if (vk == VK_NEXT) V.dsel += V.det_h - 1;
                else if (vk == VK_HOME) V.dsel = 0;
                else if (vk == VK_END) V.dsel = (int)F.size() - 1;
                else if ((vk == VK_RETURN || vk == VK_RIGHT || ch == L' ') && V.dsel < (int)F.size() && F[(size_t)V.dsel].kids) {
                    auto& tl = F[(size_t)V.dsel];
                    if (vk == VK_RIGHT || !tl.open) { V.closed.erase(tl.path); V.opened.insert(tl.path); }
                    else { V.opened.erase(tl.path); V.closed.insert(tl.path); }
                } else if (vk == VK_LEFT && V.dsel < (int)F.size()) {
                    auto& tl = F[(size_t)V.dsel];
                    if (tl.open) { V.opened.erase(tl.path); V.closed.insert(tl.path); }
                    else for (int k = V.dsel - 1; k >= 0; k--) if (F[(size_t)k].depth < tl.depth) { V.dsel = k; break; }   // up to the parent
                }
            }
        }
    }
    V.stop = true;
    V.stop_capture();
    if (V.worker.joinable()) V.worker.join();
    V.sk.p.kill();
    V.fsk.p.kill();
    fputs("\x1b[?25h\x1b[?1049l", stdout);
    fflush(stdout);
    SetConsoleMode(hin, old);
    return true;
}

}  // namespace mod
