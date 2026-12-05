// OMNISIGHT v2 — self-update: check a release feed, verify the download, swap the exe.
#pragma once
#include <string>

// release.bat writes version_gen.hpp; without it this is a development build.
#if defined(__has_include)
#if __has_include("version_gen.hpp")
#include "version_gen.hpp"
#endif
#endif
#ifndef OMNISIGHT_VERSION
#define OMNISIGHT_VERSION "2.1.0"
#endif

namespace upd {

struct Release {
    std::string version, url, sha256, notes;
    bool empty() const { return version.empty() || url.empty(); }
};

// Where releases are published. Either "owner/repo" (GitHub releases) or a full https URL
// to a manifest. Empty when the build has no update source configured.
std::string source();

// true when a is a strictly higher version than b ("2.10.0" > "2.9.3").
bool newer(const std::string& a, const std::string& b);

// Ask the feed what the latest release is. Returns false and fills err on failure.
bool check(Release& out, std::string& err);

// Read a manifest body. base_url resolves a relative "url". Exposed so it can be tested.
bool parse_manifest(const std::string& body, const std::string& base_url, Release& out, std::string& err);

// Download it, verify the SHA-256, and put it in place of the running exe. The new build
// starts being used at the next launch. Returns false and fills err on failure.
bool install(const Release& r, std::string& err);

// Startup housekeeping: delete the previous exe left behind by an earlier update.
void sweep();

// Fire-and-forget check in the background, at most once every few hours. When it finds and
// installs a newer build it records the version, which ready() then reports to the UI.
void begin_background_check();
std::string ready();   // version that is installed and waiting for a restart, else ""

}   // namespace upd
