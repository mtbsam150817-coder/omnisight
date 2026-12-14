#pragma once
// ReconX Database: a local, on-disk index of everything ReconX's lookups have found on this computer.
// It only ever holds what your own searches returned from public sources; nothing is downloaded in bulk.
#include "modules.hpp"

namespace vault {
void ingest(const Result& r);                        // every finding of a result becomes a record (deduplicated)
json stats();                                        // counts for the Database page
json search(const std::string& q, size_t limit = 400);
json recent(size_t n = 60);                          // newest identifiers, for the page's live view
struct Seen { std::string module, target, section, key; };
std::vector<Seen> about(const std::string& kind, const std::string& value, size_t limit = 30, long long before_t = 0);   // before_t: only records older than this   // where an identifier turned up before
bool clear();
std::string ident_kind(const Finding& f, std::string& value);   // typed identifier in a finding, or ""
}
