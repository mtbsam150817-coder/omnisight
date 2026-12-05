// OMNISIGHT v2 — WinHTTP client (system certificate store, proxy, gzip, redirects).
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "vendor/json.hpp"

using json = nlohmann::json;

namespace http {

struct Settings {
    int timeout = 10;          // seconds
    std::string proxy;         // http://host:port
};
extern Settings SETTINGS;
void reset_sessions();         // call after proxy changes

struct Resp {
    int status = 0;            // 0 = transport error
    std::string url, body, error;
    std::map<std::string, std::string> headers;   // lower-case names
    bool ok() const { return status >= 200 && status < 300; }
    json js() const;
    std::string header(const std::string& k) const;
};

struct Req {
    std::string url, method = "GET", body;
    std::vector<std::pair<std::string, std::string>> headers;
    bool follow = true;
    int timeout = 0;
    size_t limit = 600'000;
};

Resp request(const Req& r);
Resp get(const std::string& url, int timeout = 0, size_t limit = 600'000,
         const std::vector<std::pair<std::string, std::string>>& headers = {});
json get_json(const std::string& url, int timeout = 0,
              const std::vector<std::pair<std::string, std::string>>& headers = {});
Resp post(const std::string& url, const std::string& body, const std::string& ctype, int timeout = 0);

struct Hop { int status; std::string url; };
std::pair<std::vector<Hop>, Resp> redirect_chain(std::string url, int max_hops = 12);
std::string urljoin(const std::string& base, const std::string& rel);

// DNS over HTTPS. ok=false when both resolvers failed.
std::vector<std::string> dns(const std::string& name, const std::string& type, bool* ok = nullptr);

std::string q(const std::string& s);   // percent-encode everything unsafe
}  // namespace http
