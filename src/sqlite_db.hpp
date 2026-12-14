#pragma once
// A thin RAII layer over SQLite (vendored amalgamation in src/vendor/sqlite3.c).
// Used by the ReconX Database (vault.cpp, your own findings) and the Intel database (intel.cpp, open datasets).
#include "vendor/sqlite3.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sql {

class Stmt {
public:
    Stmt() = default;
    Stmt(sqlite3* db, const std::string& q) {
        if (db && sqlite3_prepare_v2(db, q.c_str(), (int)q.size(), &st_, nullptr) != SQLITE_OK) st_ = nullptr;
    }
    ~Stmt() { if (st_) sqlite3_finalize(st_); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    Stmt(Stmt&& o) noexcept : st_(o.st_), col_(o.col_) { o.st_ = nullptr; }

    explicit operator bool() const { return st_ != nullptr; }

    Stmt& bind(int i, const std::string& v) { if (st_) sqlite3_bind_text(st_, i, v.data(), (int)v.size(), SQLITE_TRANSIENT); return *this; }
    Stmt& bind(int i, const char* v) { return bind(i, std::string(v)); }
    Stmt& bind(int i, long long v) { if (st_) sqlite3_bind_int64(st_, i, v); return *this; }
    Stmt& bind(int i, int v) { return bind(i, (long long)v); }
    Stmt& bind(int i, double v) { if (st_) sqlite3_bind_double(st_, i, v); return *this; }
    Stmt& blob(int i, const void* p, int n) { if (st_) sqlite3_bind_blob(st_, i, p, n, SQLITE_TRANSIENT); return *this; }

    // Bind everything at once: q.all("a", 3, "b")
    template <class... A> Stmt& all(A&&... a) { int i = 1; (bind(i++, std::forward<A>(a)), ...); return *this; }

    bool step() { return st_ && sqlite3_step(st_) == SQLITE_ROW; }
    bool run() { if (!st_) return false; int rc = sqlite3_step(st_); sqlite3_reset(st_); return rc == SQLITE_DONE || rc == SQLITE_ROW; }
    void reset() { if (st_) { sqlite3_reset(st_); sqlite3_clear_bindings(st_); } }

    std::string s(int c) const {
        const unsigned char* t = st_ ? sqlite3_column_text(st_, c) : nullptr;
        return t ? std::string((const char*)t, (size_t)sqlite3_column_bytes(st_, c)) : std::string();
    }
    long long i(int c) const { return st_ ? sqlite3_column_int64(st_, c) : 0; }
    double d(int c) const { return st_ ? sqlite3_column_double(st_, c) : 0; }
    bool null(int c) const { return !st_ || sqlite3_column_type(st_, c) == SQLITE_NULL; }
    std::string name(int c) const { const char* n = st_ ? sqlite3_column_name(st_, c) : nullptr; return n ? n : ""; }
    int cols() const { return st_ ? sqlite3_column_count(st_) : 0; }

private:
    sqlite3_stmt* st_ = nullptr;
    int col_ = 0;
};

class Db {
public:
    Db() = default;
    ~Db() { close(); }
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;

    bool open(const std::string& path, bool readonly = false) {
        close();
        int fl = readonly ? SQLITE_OPEN_READONLY : (SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        fl |= SQLITE_OPEN_FULLMUTEX;
        if (sqlite3_open_v2(path.c_str(), &db_, fl, nullptr) != SQLITE_OK) { close(); return false; }
        sqlite3_busy_timeout(db_, 4000);
        return true;
    }
    void close() { if (db_) sqlite3_close_v2(db_); db_ = nullptr; }
    explicit operator bool() const { return db_ != nullptr; }
    sqlite3* raw() const { return db_; }

    bool exec(const std::string& q) { return db_ && sqlite3_exec(db_, q.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK; }
    Stmt prep(const std::string& q) const { return Stmt(db_, q); }
    std::string error() const { return db_ ? sqlite3_errmsg(db_) : "not open"; }

    long long one_i(const std::string& q) const { Stmt s(db_, q); return s.step() ? s.i(0) : 0; }
    std::string one_s(const std::string& q) const { Stmt s(db_, q); return s.step() ? s.s(0) : ""; }

private:
    sqlite3* db_ = nullptr;
};

// Turn free text into a safe FTS5 query: every word becomes a quoted prefix term.
inline std::string fts_query(const std::string& text) {
    std::string out, w;
    auto flush = [&] {
        if (w.empty()) return;
        if (!out.empty()) out += ' ';
        out += '"' + w + "\"*";
        w.clear();
    };
    for (unsigned char c : text) {
        if (c >= 0x80 || isalnum(c) || c == '_') w += (char)c;
        else flush();
    }
    flush();
    return out;
}

}   // namespace sql
