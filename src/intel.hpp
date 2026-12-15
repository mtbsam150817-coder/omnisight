#pragma once
// ReconX Intel: an offline database of open datasets (data/reconx-intel.db, built by scripts/build_intel.py).
// IP owners, cloud/Tor/botnet flags, top sites, mail providers, breach catalogue, exploited CVEs, MAC vendors,
// sanctions, places, phone prefixes, threat actors and the official accounts of notable people.
// Every lookup is local: nothing about the target leaves the computer.
#include "modules.hpp"

namespace intel {
bool available();                       // the database file is there and opens
std::string path();                     // where it is (or would be)
json info();                            // build date, size, sources with counts and licences
json search(const std::string& q, int limit = 40);   // full-text search over everything with a name
// Add an "Offline intel" section to a module's result (quiet when there is nothing to add).
void enrich(const std::string& module, const std::string& target, Result& r);
bool enriches(const std::string& module);
// Many targets at once (one per line): kind, worst verdict and the key facts for each.
json bulk(const std::string& text, size_t max_lines = 500);
// Page through one dataset (newest exploited CVEs, biggest breaches, Tor exits, …), optionally filtered.
json browse(const std::string& dataset, const std::string& filter, int offset, int limit);
json datasets();
// Who runs an address, offline: {asn, org, cc, cloud, city, tor, bad}; empty object when unknown.
json ip_brief(const std::string& ip);
json vuln_brief(const std::string& software);   // {name, cpe, total, critical, exploited} from the offline CVE catalogue, or {} 

// Other accounts of the notable person or organisation behind an account (Wikidata).
struct Linked { std::string platform, handle, url, qid, name, about; };
std::vector<Linked> linked(const std::string& handle, const std::string& platform = "");
std::string account_url(const std::string& platform, const std::string& handle);

// Download the newest database published with a ReconX release (verified by SHA-256).
json update_status();
bool start_update(std::string& err);
}

namespace mod {
ResultPtr intel(const std::string&, const Opt&);   // offline lookup of anything, type detected automatically
}
