// ReconX — WinHTTP client.
#include "http.hpp"

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

#include <chrono>
#include <mutex>

#include "common.hpp"

#ifdef _WIN32
#ifndef WINHTTP_OPTION_DECOMPRESSION
#define WINHTTP_OPTION_DECOMPRESSION 118
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_ALL
#define WINHTTP_DECOMPRESSION_FLAG_ALL 3
#endif
#endif

namespace http {

Settings SETTINGS;

#ifdef _WIN32
static const wchar_t* UA =
    L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36";

static std::mutex g_mx;
static HINTERNET g_session = nullptr;
static std::string g_session_proxy = "\x01";

static std::wstring u2w(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string w2u(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static HINTERNET session() {
    std::lock_guard<std::mutex> g(g_mx);
    if (g_session && g_session_proxy == SETTINGS.proxy) return g_session;
    // Old sessions are intentionally not closed: requests may still be running on them.
    std::string p = SETTINGS.proxy;
    if (!p.empty()) {
        std::string host = p;
        size_t s = host.find("://");
        if (s != std::string::npos) host = host.substr(s + 3);
        while (!host.empty() && host.back() == '/') host.pop_back();
        std::wstring wp = u2w(host);
        g_session = WinHttpOpen(UA, WINHTTP_ACCESS_TYPE_NAMED_PROXY, wp.c_str(), L"<local>", 0);
    } else {
        g_session = WinHttpOpen(UA, 4 /*WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY*/, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
        if (!g_session)
            g_session = WinHttpOpen(UA, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (g_session) {
        DWORD protos = 0x00000800 | 0x00002000;   // TLS 1.2 | TLS 1.3
        if (!WinHttpSetOption(g_session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof protos)) {
            protos = 0x00000800;
            WinHttpSetOption(g_session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof protos);
        }
        DWORD maxc = 256;
        WinHttpSetOption(g_session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxc, sizeof maxc);
    }
    g_session_proxy = SETTINGS.proxy;
    return g_session;
}

void reset_sessions() {
    std::lock_guard<std::mutex> g(g_mx);
    g_session_proxy = "\x01";
}

#endif

// Percent-encode spaces and non-ASCII bytes so WinHttpCrackUrl accepts the URL.
static std::string sanitize(const std::string& u) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char ch : u) {
        if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '<' || ch == '>' || ch == '\\' || ch == '^' || ch == '`' ||
            ch == '{' || ch == '|' || ch == '}') {
            o += '%';
            o += hex[ch >> 4];
            o += hex[ch & 15];
        } else
            o += ch;
    }
    return o;
}

#ifdef _WIN32
static std::string err_text(DWORD e) {
    switch (e) {
        case ERROR_WINHTTP_TIMEOUT: return "timed out";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "host not found";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "cannot connect";
        case ERROR_WINHTTP_CONNECTION_ERROR: return "connection reset";
        case ERROR_WINHTTP_SECURE_FAILURE: return "TLS certificate rejected";
        case ERROR_WINHTTP_INVALID_URL: return "invalid URL";
        case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return "unsupported scheme";
        case ERROR_WINHTTP_REDIRECT_FAILED: return "redirect failed";
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "invalid server response";
        default: return "network error " + std::to_string(e);
    }
}

#endif

json Resp::js() const { return json::parse(body, nullptr, false); }

std::string Resp::header(const std::string& k) const {
    auto it = headers.find(str::lower(k));
    return it == headers.end() ? "" : it->second;
}

#ifdef _WIN32
Resp request(const Req& rq) {
    Resp r;
    r.url = rq.url;
    std::string url = sanitize(rq.url);
    std::wstring wurl = u2w(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[512], path[8192], extra[8192];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 512;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 8192;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 8192;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        r.error = "invalid URL";
        return r;
    }
    HINTERNET ses = session();
    if (!ses) {
        r.error = "WinHTTP unavailable";
        return r;
    }
    int to = (rq.timeout > 0 ? rq.timeout : SETTINGS.timeout) * 1000;
    HINTERNET con = WinHttpConnect(ses, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0);
    if (!con) {
        r.error = err_text(GetLastError());
        return r;
    }
    std::wstring obj = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
    if (obj.empty()) obj = L"/";
    bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET req = WinHttpOpenRequest(con, u2w(rq.method).c_str(), obj.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req) {
        r.error = err_text(GetLastError());
        WinHttpCloseHandle(con);
        return r;
    }
    WinHttpSetTimeouts(req, to, to, to, to);
    DWORD pol = rq.follow ? 2 /*ALWAYS*/ : 0 /*NEVER*/;
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof pol);
    DWORD dec = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(req, WINHTTP_OPTION_DECOMPRESSION, &dec, sizeof dec);
    DWORD feat = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &feat, sizeof feat);

    bool has_accept = false, has_lang = false;
    std::string hdr;
    for (auto& h : rq.headers) {
        std::string k = str::lower(h.first);
        if (k == "accept") has_accept = true;
        if (k == "accept-language") has_lang = true;
        if (k == "accept-encoding" || k == "content-length" || k == "host") continue;
        if (k == "user-agent") {   // replaces the session's browser UA (Wikimedia wants a descriptive one)
            std::wstring ua = u2w("User-Agent: " + h.second);
            WinHttpAddRequestHeaders(req, ua.c_str(), (DWORD)ua.size(), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            continue;
        }
        hdr += h.first + ": " + h.second + "\r\n";
    }
    if (!has_accept) hdr += "Accept: */*\r\n";
    if (!has_lang) hdr += "Accept-Language: en-US,en;q=0.8\r\n";
    std::wstring whdr = u2w(hdr);
    BOOL ok = WinHttpSendRequest(req, whdr.c_str(), (DWORD)whdr.size(),
                                 rq.body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)rq.body.data(),
                                 (DWORD)rq.body.size(), (DWORD)rq.body.size(), 0);
    if (ok) ok = WinHttpReceiveResponse(req, nullptr);
    if (!ok) {
        r.error = err_text(GetLastError());
        WinHttpCloseHandle(req);
        WinHttpCloseHandle(con);
        return r;
    }
    DWORD code = 0, sz = sizeof code;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                        &sz, WINHTTP_NO_HEADER_INDEX);
    r.status = (int)code;
    DWORD hsz = 0;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &hsz,
                        WINHTTP_NO_HEADER_INDEX);
    if (hsz) {
        std::wstring hb(hsz / sizeof(wchar_t) + 1, 0);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, &hb[0], &hsz,
                                WINHTTP_NO_HEADER_INDEX)) {
            for (auto& line : str::split(w2u(hb.c_str()), '\n')) {
                size_t c = line.find(':');
                if (c == std::string::npos) continue;
                std::string k = str::lower(str::trim(line.substr(0, c)));
                std::string v = str::trim(line.substr(c + 1));
                auto it = r.headers.find(k);
                if (it == r.headers.end()) r.headers[k] = v;
                else if (k == "set-cookie") it->second += "; " + v;
            }
        }
    }
    DWORD ulen = 0;
    WinHttpQueryOption(req, WINHTTP_OPTION_URL, nullptr, &ulen);
    if (ulen) {
        std::wstring ub(ulen / sizeof(wchar_t) + 1, 0);
        if (WinHttpQueryOption(req, WINHTTP_OPTION_URL, &ub[0], &ulen)) r.url = w2u(ub.c_str());
    }
    auto start = std::chrono::steady_clock::now();
    double budget = std::max(5.0, to / 1000.0 * 2.5);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        size_t old = r.body.size();
        r.body.resize(old + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req, &r.body[old], avail, &got)) {
            r.body.resize(old);
            break;
        }
        r.body.resize(old + got);
        if (got == 0 || r.body.size() >= rq.limit) break;
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > budget) break;
    }
    if (r.body.size() > rq.limit) r.body.resize(rq.limit);
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    return r;
}

#else
// ── libcurl (Linux and other POSIX systems) ──────────────────────────────────
// Same behaviour as the WinHTTP client: the system's CA store, the proxy from Settings (or the
// usual http_proxy/https_proxy variables), gzip/deflate/br, redirects on request, no cookies,
// and a body read that stops at `limit` bytes or a time budget, keeping what arrived.
static const char* UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36";

void reset_sessions() {}   // the proxy is read on every request

namespace {
struct Xfer {
    Resp* r;
    size_t limit;
    bool cut = false;              // we stopped reading on purpose (limit reached)
    std::chrono::steady_clock::time_point body_start{};
    bool body_started = false;
    double budget = 25;
    bool over_budget = false;
};

size_t on_body(char* p, size_t sz, size_t n, void* ud) {
    Xfer* x = (Xfer*)ud;
    size_t len = sz * n;
    if (!x->body_started) {
        x->body_started = true;
        x->body_start = std::chrono::steady_clock::now();
    }
    size_t room = x->limit > x->r->body.size() ? x->limit - x->r->body.size() : 0;
    x->r->body.append(p, std::min(len, room));
    if (x->r->body.size() >= x->limit) {
        x->cut = true;
        return 0;   // stop the transfer: we have all we wanted
    }
    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - x->body_start).count() > x->budget) {
        x->over_budget = true;
        return 0;
    }
    return len;
}

size_t on_header(char* p, size_t sz, size_t n, void* ud) {
    Xfer* x = (Xfer*)ud;
    size_t len = sz * n;
    std::string line(p, len);
    if (str::starts(line, "HTTP/")) {   // a new response (after a redirect or 100 Continue): start over
        x->r->headers.clear();
        return len;
    }
    size_t c = line.find(':');
    if (c == std::string::npos) return len;
    std::string k = str::lower(str::trim(line.substr(0, c)));
    std::string v = str::trim(line.substr(c + 1));
    auto it = x->r->headers.find(k);
    if (it == x->r->headers.end()) x->r->headers[k] = v;
    else if (k == "set-cookie") it->second += "; " + v;
    return len;
}

std::string curl_err(CURLcode e) {
    switch (e) {
        case CURLE_OPERATION_TIMEDOUT: return "timed out";
        case CURLE_COULDNT_RESOLVE_HOST: return "host not found";
        case CURLE_COULDNT_RESOLVE_PROXY: return "proxy not found";
        case CURLE_COULDNT_CONNECT: return "cannot connect";
        case CURLE_SEND_ERROR:
        case CURLE_RECV_ERROR:
        case CURLE_GOT_NOTHING: return "connection reset";
        case CURLE_PEER_FAILED_VERIFICATION:
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_SSL_CERTPROBLEM:
        case CURLE_SSL_CACERT_BADFILE: return "TLS certificate rejected";
        case CURLE_URL_MALFORMAT: return "invalid URL";
        case CURLE_UNSUPPORTED_PROTOCOL: return "unsupported scheme";
        case CURLE_TOO_MANY_REDIRECTS: return "redirect failed";
        case CURLE_WEIRD_SERVER_REPLY: return "invalid server response";
        default: return std::string("network error: ") + curl_easy_strerror(e);
    }
}

// One share for every thread: a DNS answer, TLS session or open connection found by one search
// worker is reused by the next, so the dozens of parallel requests a search makes skip most
// lookups and handshakes.
std::mutex g_share_mx[CURL_LOCK_DATA_LAST];
CURLSH* g_share = nullptr;
void share_lock(CURL*, curl_lock_data d, curl_lock_access, void*) { g_share_mx[d].lock(); }
void share_unlock(CURL*, curl_lock_data d, void*) { g_share_mx[d].unlock(); }

CURL* handle() {   // one per thread, so connections and TLS sessions are reused
    static std::once_flag once;
    std::call_once(once, [] {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_share = curl_share_init();
        if (g_share) {
            curl_share_setopt(g_share, CURLSHOPT_LOCKFUNC, share_lock);
            curl_share_setopt(g_share, CURLSHOPT_UNLOCKFUNC, share_unlock);
            curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
            curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
        }
    });
    thread_local struct H {
        CURL* c = curl_easy_init();
        ~H() {
            if (c) curl_easy_cleanup(c);
        }
    } h;
    if (h.c) curl_easy_reset(h.c);
    return h.c;
}
}  // namespace

Resp request(const Req& rq) {
    Resp r;
    r.url = rq.url;
    std::string url = sanitize(rq.url);
    std::string scheme = str::lower(url.substr(0, url.find("://")));
    if (url.find("://") == std::string::npos || (scheme != "http" && scheme != "https")) {
        r.error = url.find("://") == std::string::npos ? "invalid URL" : "unsupported scheme";
        return r;
    }
    CURL* c = handle();
    if (!c) {
        r.error = "libcurl unavailable";
        return r;
    }
    int to = (rq.timeout > 0 ? rq.timeout : SETTINGS.timeout) * 1000;
    Xfer x{&r, rq.limit};
    x.budget = std::max(5.0, to / 1000.0 * 2.5);

    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (g_share) curl_easy_setopt(c, CURLOPT_SHARE, g_share);
    curl_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
    curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
#ifdef CURL_HTTP_VERSION_2TLS
    curl_easy_setopt(c, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_2TLS);
#endif
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(c, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, rq.follow ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 20L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");   // everything this libcurl can decode
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, (long)to);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)(to * 2 + x.budget * 1000));
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);   // nothing at all for `to` seconds: give up
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, (long)std::max(1, to / 1000));
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &x);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &x);
    if (!SETTINGS.proxy.empty()) {
        curl_easy_setopt(c, CURLOPT_PROXY, SETTINGS.proxy.c_str());
        curl_easy_setopt(c, CURLOPT_NOPROXY, "localhost,127.0.0.1,::1");
    }

    std::string method = str::upper(rq.method);
    if (method == "HEAD") curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    else if (method == "POST") {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, rq.body.data());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)rq.body.size());
    } else if (method != "GET") {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
        if (!rq.body.empty()) {
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, rq.body.data());
            curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)rq.body.size());
        }
    }

    bool has_accept = false, has_lang = false, has_ctype = false;
    std::string ua = UA;
    curl_slist* hl = nullptr;
    for (auto& h : rq.headers) {
        std::string k = str::lower(h.first);
        if (k == "accept") has_accept = true;
        if (k == "accept-language") has_lang = true;
        if (k == "content-type") has_ctype = true;
        if (k == "accept-encoding" || k == "content-length" || k == "host") continue;
        if (k == "user-agent") {
            ua = h.second;
            continue;
        }
        hl = curl_slist_append(hl, (h.first + ": " + h.second).c_str());
    }
    if (!has_accept) hl = curl_slist_append(hl, "Accept: */*");
    if (!has_lang) hl = curl_slist_append(hl, "Accept-Language: en-US,en;q=0.8");
    if (!has_ctype && !rq.body.empty()) hl = curl_slist_append(hl, "Content-Type:");   // as WinHTTP: none unless asked
    hl = curl_slist_append(hl, "Expect:");
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);

    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    char* eff = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff) r.url = eff;
    curl_slist_free_all(hl);

    bool partial_ok = (rc == CURLE_WRITE_ERROR && (x.cut || x.over_budget)) || (rc == CURLE_OPERATION_TIMEDOUT && x.body_started) ||
                      ((rc == CURLE_PARTIAL_FILE || rc == CURLE_RECV_ERROR) && x.body_started);
    if (rc != CURLE_OK && !partial_ok) {
        r.status = 0;
        r.error = curl_err(rc);
        r.body.clear();
        r.headers.clear();
        return r;
    }
    r.status = (int)code;
    if (r.body.size() > rq.limit) r.body.resize(rq.limit);
    return r;
}

#endif

Resp get(const std::string& url, int timeout, size_t limit, const std::vector<std::pair<std::string, std::string>>& headers) {
    Req r;
    r.url = url;
    r.timeout = timeout;
    r.limit = limit;
    r.headers = headers;
    return request(r);
}

json get_json(const std::string& url, int timeout, const std::vector<std::pair<std::string, std::string>>& headers) {
    auto h = headers;
    bool has = false;
    for (auto& p : h)
        if (str::lower(p.first) == "accept") has = true;
    if (!has) h.push_back({"Accept", "application/json"});
    Resp r = get(url, timeout, 20'000'000, h);
    if (r.status == 0) return json();
    json j = r.js();
    return j.is_discarded() ? json() : j;
}

Resp post(const std::string& url, const std::string& body, const std::string& ctype, int timeout) {
    Req r;
    r.url = url;
    r.method = "POST";
    r.body = body;
    r.timeout = timeout;
    r.headers.push_back({"Content-Type", ctype});
    return request(r);
}

std::string urljoin(const std::string& base, const std::string& rel) {
    if (rel.find("://") != std::string::npos) return rel;
    size_t sch = base.find("://");
    std::string scheme = sch == std::string::npos ? "https" : base.substr(0, sch);
    if (str::starts(rel, "//")) return scheme + ":" + rel;
    size_t hs = sch == std::string::npos ? 0 : sch + 3;
    size_t pe = base.find('/', hs);
    std::string origin = pe == std::string::npos ? base : base.substr(0, pe);
    if (!rel.empty() && rel[0] == '/') return origin + rel;
    std::string path = pe == std::string::npos ? "/" : base.substr(pe);
    size_t q = path.find_first_of("?#");
    if (q != std::string::npos) path = path.substr(0, q);
    path = path.substr(0, path.rfind('/') + 1);
    return origin + path + rel;
}

std::pair<std::vector<Hop>, Resp> redirect_chain(std::string url, int max_hops) {
    std::vector<Hop> hops;
    Resp r;
    for (int i = 0; i < max_hops; i++) {
        Req rq;
        rq.url = url;
        rq.follow = false;
        rq.limit = 400'000;
        r = request(rq);
        hops.push_back({r.status, url});
        std::string loc = r.header("location");
        if (r.status >= 300 && r.status < 400 && !loc.empty()) {
            url = urljoin(url, loc);
            continue;
        }
        break;
    }
    return {hops, r};
}

std::vector<std::string> dns(const std::string& name, const std::string& type, bool* ok) {
    std::vector<std::string> out;
    std::string qs = "name=" + q(name) + "&type=" + type;
    static const std::map<std::string, int> T = {{"A", 1}, {"NS", 2}, {"CNAME", 5}, {"SOA", 6}, {"PTR", 12}, {"MX", 15},
                                                 {"TXT", 16}, {"AAAA", 28}, {"SRV", 33}, {"CAA", 257}};
    int want = T.count(type) ? T.at(type) : -1;
    for (const char* base : {"https://cloudflare-dns.com/dns-query?", "https://dns.google/resolve?"}) {
        json j = get_json(std::string(base) + qs, 8, {{"Accept", "application/dns-json"}});
        if (j.is_object() && j.contains("Status")) {
            if (j.contains("Answer") && j["Answer"].is_array())
                for (auto& a : j["Answer"]) {
                    if (want > 0 && a.value("type", want) != want) continue;
                    if (a.contains("data") && a["data"].is_string()) out.push_back(a["data"].get<std::string>());
                }
            if (ok) *ok = true;
            return out;
        }
    }
    if (ok) *ok = false;
    return out;
}

std::string q(const std::string& s) { return str::urlenc(s, "-_.~"); }

}  // namespace http
