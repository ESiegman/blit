// The document library (doclib.hpp): PDFs' text in an SQLite full-text
// index, kept up to date on a thread of its own, and searched.
#include "doclib.hpp"

#include <dirent.h>
#include <sqlite3.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <map>

#include "strutil.hpp"
#include "fsio.hpp"
#include "picture.h"
#include "wake.hpp"

namespace blit {

namespace {

constexpr int kSchema = 4;  // (3 was to make it again, for those that had pages under another's name, and dropped nothing)
constexpr size_t kMostFiles = 20'000;
constexpr int kDeepest = 8;
constexpr u64 kLargestPdf = u64{1} << 30;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool is_pdf(const std::string& name) { return name.size() > 4 && lower(name.substr(name.size() - 4)) == ".pdf"; }

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// A document's id: its file's name without ".pdf".
std::string id_of(const std::string& path) {
    std::string name = leaf(path);
    return is_pdf(name) ? name.substr(0, name.size() - 4) : name;
}

struct Stmt {
    sqlite3_stmt* st = nullptr;
    Stmt(sqlite3* db, const char* sql) {
        if (db) sqlite3_prepare_v2(db, sql, -1, &st, nullptr);
    }
    ~Stmt() { sqlite3_finalize(st); }
    explicit operator bool() const { return st != nullptr; }
    Stmt& text(int i, const std::string& s) {
        sqlite3_bind_text(st, i, s.data(), static_cast<int>(s.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Stmt& num(int i, i64 v) {
        sqlite3_bind_int64(st, i, v);
        return *this;
    }
    bool row() { return st && sqlite3_step(st) == SQLITE_ROW; }
    bool done() { return st && sqlite3_step(st) == SQLITE_DONE; }
    std::string col(int i) const {
        const unsigned char* t = sqlite3_column_text(st, i);
        return t ? std::string(reinterpret_cast<const char*>(t), static_cast<size_t>(sqlite3_column_bytes(st, i))) : std::string();
    }
    i64 coln(int i) const { return sqlite3_column_int64(st, i); }
    void reset() {
        sqlite3_reset(st);
        sqlite3_clear_bindings(st);
    }
};

void exec(sqlite3* db, const char* sql) { sqlite3_exec(db, sql, nullptr, nullptr, nullptr); }

sqlite3* open_db(const std::string& path, bool write) {
    sqlite3* db = nullptr;
    const int flags = write ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
    if (sqlite3_open_v2(path.c_str(), &db, flags | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return nullptr;
    }
    sqlite3_busy_timeout(db, 2000);
    return db;
}

// The PDFs under a folder (or the file itself), each with its size and time.
struct Found {
    std::string path;
    i64 size = 0, mtime = 0;
};
void walk(const std::string& path, int depth, std::vector<Found>& out, const std::stop_token& stop) {
    if (out.size() >= kMostFiles || stop.stop_requested()) return;
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return;
    if (S_ISREG(st.st_mode)) {
        if (is_pdf(path)) out.push_back({path, static_cast<i64>(st.st_size), static_cast<i64>(st.st_mtime)});
        return;
    }
    if (!S_ISDIR(st.st_mode) || depth > kDeepest) return;
    DIR* d = ::opendir(path.c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (const dirent* e = ::readdir(d))
        if (e->d_name[0] != '.') names.emplace_back(e->d_name);
    ::closedir(d);
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
        const std::string full = path + (path.ends_with('/') ? "" : "/") + n;
        struct stat s{};
        if (::stat(full.c_str(), &s) != 0) continue;
        if (S_ISDIR(s.st_mode)) walk(full, depth + 1, out, stop);
        else if (S_ISREG(s.st_mode) && is_pdf(n) && out.size() < kMostFiles) out.push_back({full, static_cast<i64>(s.st_size), static_cast<i64>(s.st_mtime)});
    }
}

// What is typed, as FTS5's query: each word a phrase of its own (what it
// has that is not a letter or a digit splits it, as the index does), the
// last one a word's start.
std::string query_of(const std::string& typed, bool prefix_last) {
    std::vector<std::string> words;
    std::string w;
    for (const char c : typed + " ") {
        if (c == ' ' || c == '\t' || c == '\n') {
            if (!w.empty()) words.push_back(std::move(w)), w.clear();
        } else if (c != '"') {
            w += c;
        }
    }
    std::string q;
    for (size_t i = 0; i < words.size(); ++i) {
        bool any = false;
        for (const char c : words[i]) any |= std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80);
        if (!any) continue;
        q += (q.empty() ? "\"" : " \"") + words[i] + "\"";
        if (prefix_last && i + 1 == words.size()) q += "*";
    }
    return q;
}

}  // namespace

DocLibrary::DocLibrary(std::string db_path) : db_path_(std::move(db_path)) {
    if (db_path_.empty()) return;
    thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

DocLibrary::~DocLibrary() {
    if (thread_.joinable()) {
        thread_.request_stop();
        cv_.notify_all();
        thread_.join();
    }
}

void DocLibrary::set_folders(std::vector<std::string> folders) {
    folders_ = folders;
    if (db_path_.empty()) return;
    {
        std::lock_guard l(mu_);
        wanted_ = std::move(folders);
        want_ = true;
        busy_.store(true, std::memory_order_release);
    }
    cv_.notify_all();
}

void DocLibrary::run(std::stop_token stop) {
    for (;;) {
        std::vector<std::string> folders;
        {
            std::unique_lock l(mu_);
            cv_.wait(l, stop, [&] { return want_; });
            if (stop.stop_requested()) return;
            folders = std::move(wanted_);
            want_ = false;
        }
        index(stop, folders);
        std::lock_guard l(mu_);
        if (!want_) busy_.store(false, std::memory_order_release);
        post_wake(Wake::kDocs);
    }
}

// The folders looked through: new and changed PDFs read (each page's text
// into the index, a document a transaction), those gone taken out.
void DocLibrary::index(std::stop_token stop, const std::vector<std::string>& folders) {
    const size_t slash = db_path_.rfind('/');
    if (std::string err; slash != std::string::npos) (void)fs_mkdirs(db_path_.substr(0, slash), &err);  // (the database's open says if it failed)
    sqlite3* db = open_db(db_path_, true);
    if (!db) {
        std::lock_guard l(status_mu_);
        failed_ = "the index could not be made: " + db_path_;
        return;
    }
    exec(db, "PRAGMA journal_mode=WAL");
    i64 schema = kSchema;
    {
        Stmt v(db, "PRAGMA user_version");
        if (v.row()) schema = v.coln(0);
    }
    if (schema != kSchema) exec(db, "DROP TABLE IF EXISTS docs; DROP TABLE IF EXISTS pages");  // (once nothing reads it: SQLite drops no table then)
    exec(db, "CREATE TABLE IF NOT EXISTS docs(id INTEGER PRIMARY KEY, path TEXT UNIQUE, name TEXT, size INTEGER, mtime INTEGER, npages INTEGER);"
             "CREATE VIRTUAL TABLE IF NOT EXISTS pages USING fts5(text, doc UNINDEXED, page UNINDEXED);");
    exec(db, ("PRAGMA user_version=" + std::to_string(kSchema)).c_str());

    std::vector<Found> found;
    std::vector<std::string> away;  // (folders not there now, a drive not plugged in: what is known of them is kept)
    for (const std::string& f : folders) {
        std::string at = std::filesystem::path(f).lexically_normal().string();
        struct stat st{};
        if (::stat(at.c_str(), &st) == 0) walk(at, 0, found, stop);
        else if (!is_pdf(at)) away.push_back(at + (at.ends_with('/') ? "" : "/"));  // (a file named itself: gone)
    }
    if (stop.stop_requested()) {  // (not all looked through: nothing is known to be gone)
        sqlite3_close(db);
        return;
    }
    // (A folder inside another of them, or named twice: each file once.)
    std::ranges::stable_sort(found, {}, &Found::path);
    found.erase(std::ranges::unique(found, {}, &Found::path).begin(), found.end());
    std::map<std::string, std::pair<i64, i64>> have;  // (path: size, time)
    std::map<std::string, i64> ids;
    {
        Stmt q(db, "SELECT path, size, mtime, id FROM docs");
        while (q.row()) have[q.col(0)] = {q.coln(1), q.coln(2)}, ids[q.col(0)] = q.coln(3);
    }
    // (Those no longer there: out.)
    std::map<std::string, bool> there;
    for (const Found& f : found) there[f.path] = true;
    for (const auto& [path, id] : ids) {
        if (there.count(path) || std::ranges::any_of(away, [&](const std::string& f) { return (path + "/").starts_with(f); })) continue;
        exec(db, "BEGIN");
        Stmt(db, "DELETE FROM pages WHERE doc = ?").num(1, id).done();
        Stmt(db, "DELETE FROM docs WHERE id = ?").num(1, id).done();
        exec(db, "COMMIT");
    }
    std::vector<const Found*> todo;
    for (const Found& f : found) {
        const auto it = have.find(f.path);
        if (it == have.end() || it->second != std::pair{f.size, f.mtime}) todo.push_back(&f);
    }
    for (size_t k = 0; k < todo.size() && !stop.stop_requested(); ++k) {
        const Found& f = *todo[k];
        {
            std::lock_guard l(status_mu_);
            doing_ = "reading " + leaf(f.path) + " (" + std::to_string(k + 1) + " of " + std::to_string(todo.size()) + ")";
        }
        post_wake(Wake::kDocs);
        std::string bytes, why;
        BlitPdf* pdf = nullptr;
        char err[256] = "";
        // (blit is quitting: the program that reads a whole document's text is not waited for)
        const auto stopped = [](void* with) { return static_cast<int>(static_cast<std::stop_token*>(with)->stop_requested()); };
        if (f.size > static_cast<i64>(kLargestPdf)) why = "it is over 1 GB";
        else if (!fs_read(f.path, &bytes, kLargestPdf)) why = "it could not be read";
        else if (!(pdf = blit_pdf_open(bytes.data(), bytes.size(), err, sizeof err))) why = err[0] ? err : "not a PDF this system can read";
        else if (blit_pdf_locked(pdf)) why = "it is locked with a password";
        if (pdf) blit_pdf_stop_when(pdf, stopped, &stop);
        exec(db, "BEGIN");
        if (const auto it = ids.find(f.path); it != ids.end()) {
            Stmt(db, "DELETE FROM pages WHERE doc = ?").num(1, it->second).done();
            Stmt(db, "DELETE FROM docs WHERE id = ?").num(1, it->second).done();
        }
        // (One that cannot be read is kept too, with no pages: it is not tried again until it changes.)
        const int n = pdf && why.empty() ? blit_pdf_pages(pdf) : 0;
        Stmt ins(db, "INSERT INTO docs(path, name, size, mtime, npages) VALUES(?, ?, ?, ?, ?)");
        ins.text(1, f.path).text(2, id_of(f.path)).num(3, f.size).num(4, f.mtime).num(5, n);
        if (!ins.done()) {  // (no row of its own: its pages would be filed under the one before)
            exec(db, "ROLLBACK");
            if (pdf) blit_pdf_close(pdf);
            std::lock_guard l(status_mu_);
            failed_ = leaf(f.path) + ": the index did not take it";
            continue;
        }
        const i64 id = sqlite3_last_insert_rowid(db);
        Stmt page(db, "INSERT INTO pages(text, doc, page) VALUES(?, ?, ?)");
        for (int p = 0; p < n && !stop.stop_requested(); ++p) {
            BlitPdfText t{};
            if (!blit_pdf_text(pdf, p, 0, &t)) continue;
            if (t.text && t.text[0]) {
                page.text(1, t.text).num(2, id).num(3, p).done();
                page.reset();
            }
            blit_pdf_text_free(&t);
        }
        exec(db, stop.stop_requested() ? "ROLLBACK" : "COMMIT");
        if (pdf) blit_pdf_close(pdf);
        if (!why.empty()) {
            std::lock_guard l(status_mu_);
            failed_ = leaf(f.path) + ": " + why;
        }
    }
    sqlite3_close(db);
    std::lock_guard l(status_mu_);
    doing_.clear();
}

DocLibraryReader::~DocLibraryReader() { sqlite3_close(db_); }

sqlite3* DocLibraryReader::db() const {
    if (!db_ && !db_path_.empty() && fs_kind(db_path_) == 1) db_ = open_db(db_path_, false);
    return db_;
}

const DocLibraryReader& DocLibrary::reader() const {
    if (!reader_) reader_ = std::make_unique<DocLibraryReader>(db_path_);
    return *reader_;
}

std::vector<DocLibrary::Doc> DocLibrary::docs() const { return reader().docs(); }
std::vector<DocLibrary::Hit> DocLibrary::search(const std::string& words, size_t most) const { return reader().search(words, most); }

std::string DocLibrary::status() const {
    std::string out;
    {
        std::lock_guard l(status_mu_);
        if (!doing_.empty()) out = doing_;
    }
    if (out.empty()) {
        i64 docs = 0, pages = 0;
        Stmt q(reader().db(), "SELECT count(*), coalesce(sum(npages), 0) FROM docs");
        if (q.row()) docs = q.coln(0), pages = q.coln(1);
        out = std::to_string(docs) + (docs == 1 ? " document, " : " documents, ") + std::to_string(pages) + (pages == 1 ? " page" : " pages");
    }
    std::lock_guard l(status_mu_);
    if (!failed_.empty()) out += "; " + failed_;
    return out;
}

std::vector<DocLibrary::Doc> DocLibraryReader::docs() const {
    std::vector<DocLibrary::Doc> out;
    Stmt q(db(), "SELECT path, name, npages FROM docs WHERE npages > 0 ORDER BY name COLLATE NOCASE");
    while (q.row()) out.push_back({q.col(0), q.col(1), static_cast<int>(q.coln(2))});
    return out;
}

std::vector<std::string> DocLibrary::named(const std::string& file) const {
    std::vector<std::string> out;
    const std::string want = lower(file);
    Stmt q(reader().db(), "SELECT path FROM docs ORDER BY path");
    while (q.row())
        if (std::string path = q.col(0); lower(leaf(path)) == want) out.push_back(std::move(path));
    return out;
}

std::vector<std::pair<std::string, int>> DocLibrary::having(const std::string& words) const {
    std::vector<std::pair<std::string, int>> out;
    std::string phrase = words;
    std::ranges::replace(phrase, '"', ' ');
    Stmt s(reader().db(), "SELECT d.path, p.page FROM pages p JOIN docs d ON d.id = p.doc WHERE pages MATCH ? ORDER BY d.path, p.page LIMIT 1000");
    if (!s) return out;
    s.text(1, "\"" + phrase + "\"");
    while (s.row()) out.emplace_back(s.col(0), static_cast<int>(s.coln(1)));
    return out;
}

std::string DocLibrary::path_of(const std::string& id) const {
    if (id.empty()) return {};
    const std::string want = lower(id);
    std::string best;
    for (const Doc& d : docs()) {
        const std::string name = lower(d.id);
        if (name == want) return d.path;
        if (best.empty() && name.size() > want.size() && name.starts_with(want) && std::strchr("_- .", name[want.size()])) best = d.path;
    }
    return best;
}

std::vector<DocLibrary::Hit> DocLibraryReader::search(const std::string& words, size_t most) const {
    std::vector<DocLibrary::Hit> out;
    const std::string q = query_of(words, true);
    if (q.empty()) return out;
    Stmt s(db(), "SELECT d.path, d.name, p.page, snippet(pages, 0, '\x02', '\x03', '\xE2\x80\xA6', 12) FROM pages p JOIN docs d ON d.id = p.doc "
                     "WHERE pages MATCH ? ORDER BY rank LIMIT ?");
    if (!s) return out;
    s.text(1, q).num(2, static_cast<i64>(most));
    while (s.row()) {
        DocLibrary::Hit h{s.col(0), s.col(1), static_cast<int>(s.coln(2)), s.col(3)};
        for (char& c : h.snippet)
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        // (The match near the start, a few words before it: a row cut at its
        // right edge keeps it in view.)
        if (const size_t m = h.snippet.find('\x02'); m != std::string::npos) {
            size_t from = m, spaces = 0;
            while (from > 0 && spaces < 4) {
                --from;
                if (h.snippet[from] == ' ' && from + 1 < m && h.snippet[from + 1] != ' ') ++spaces;
            }
            if (spaces == 4) h.snippet = "\xE2\x80\xA6" + h.snippet.substr(from + 1);
        }
        std::erase_if(h.snippet, [](char c) { return c == '\x02' || c == '\x03'; });
        out.push_back(std::move(h));
    }
    return out;
}

std::vector<DocLibrary::Hit> DocLibrary::name(const std::string& word, size_t most) const {
    std::vector<Hit> out;
    if (word.empty() || word.find('"') != std::string::npos) return out;
    Stmt s(reader().db(), "SELECT d.path, d.name, p.page, p.text, rank FROM pages p JOIN docs d ON d.id = p.doc WHERE pages MATCH ?");  // (every page with it: a section's page may say its name once)
    if (!s) return out;
    s.text(1, "\"" + word + "\"");
    struct Scored {
        Hit hit;
        int score;
        double rank;
    };
    std::vector<Scored> all;
    while (s.row()) {
        const std::string text = s.col(3);
        // Where it is the name of a section: "(RCC_AHB1ENR)" or "_AHB1ENR)" or
        // at a line's start; then how often it is there as it is written.
        int score = 0, times = 0;
        for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
            const char before = at ? text[at - 1] : '\n', after = at + word.size() < text.size() ? text[at + word.size()] : '\n';
            if (std::isalnum(static_cast<unsigned char>(before)) || std::isalnum(static_cast<unsigned char>(after)) || after == '_') continue;
            ++times;
            if ((before == '(' || before == '_') && after == ')') score += 100;
            else if (before == '\n' && (after == ' ' || after == '\n' || after == ':')) score += 20;
        }
        all.push_back({{s.col(0), s.col(1), static_cast<int>(s.coln(2)), {}}, score + std::min(times, 50), static_cast<double>(sqlite3_column_double(s.st, 4))});
    }
    std::stable_sort(all.begin(), all.end(), [](const Scored& a, const Scored& b) { return a.score != b.score ? a.score > b.score : a.rank < b.rank; });
    for (size_t i = 0; i < all.size() && i < most; ++i) out.push_back(std::move(all[i].hit));
    return out;
}

}  // namespace blit
