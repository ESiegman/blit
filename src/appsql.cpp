// A database's query buffer (docs/research/blit/native-general.md 6.2): "Query
// this database in a buffer" (Q in a database's table tab) opens a .sql file
// of its own beside the table, kept in blit's cache (one for each
// database, so that what was written there is there the next time), whose
// first line names the database:
//
//     -- blit: query /path/to/people.db
//
// Cmd+Enter (Ctrl+Enter off a Mac) in such a file runs the statement the
// cursor is in (statements end at a ; outside quotes and comments) against
// that database, read only as the table tab asks it; the answer opens in the
// database's table tab, which is made, under the buffer, if it is not open.
#include <SDL3/SDL.h>

#include "app.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "tabletabs.hpp"
#include <functional>

namespace blit {

namespace {

constexpr std::string_view kHead = "-- blit: query ";

}  // namespace

// The statement the cursor (a byte offset) is in, its comments taken out:
// statements end at a ; outside quotes ('', "", ``, []) and comments (--, /* */).
// On a blank line between two, the one before it. Empty if there is none.
std::string sql_statement_at(std::string_view text, size_t at) {
    struct Part {
        size_t from, to;
    };
    std::vector<Part> parts;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\'' || c == '"' || c == '`' || c == '[') {
            const char close = c == '[' ? ']' : c;
            for (++i; i < text.size() && text[i] != close; ++i) {}
        } else if (c == '-' && i + 1 < text.size() && text[i + 1] == '-') {
            while (i < text.size() && text[i] != '\n') ++i;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            const size_t end = text.find("*/", i + 2);
            i = end == std::string_view::npos ? text.size() : end + 1;
        } else if (c == ';') {
            parts.push_back({start, i + 1});
            start = i + 1;
        }
    }
    parts.push_back({start, text.size()});
    // (what is in a part besides comments and blanks)
    auto bare = [&](const Part& p) {
        std::string out;
        std::string_view s = text.substr(p.from, p.to - p.from);
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '-' && i + 1 < s.size() && s[i + 1] == '-') {
                while (i < s.size() && s[i] != '\n') ++i;
                out += ' ';
                continue;
            }
            if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*') {
                const size_t end = s.find("*/", i + 2);
                i = end == std::string_view::npos ? s.size() : end + 1;
                out += ' ';
                continue;
            }
            out += s[i];
        }
        const size_t a = out.find_first_not_of(" \t\r\n;");
        if (a == std::string::npos) return std::string();
        const size_t b = out.find_last_not_of(" \t\r\n;");
        return out.substr(a, b - a + 1);
    };
    // (on a blank line: from the end of what is before it)
    const size_t bol = at > 0 ? text.rfind('\n', at - 1) : std::string_view::npos;
    const size_t eol = text.find('\n', at);
    const std::string_view line = text.substr(bol == std::string_view::npos ? 0 : bol + 1, (eol == std::string_view::npos ? text.size() : eol) - (bol == std::string_view::npos ? 0 : bol + 1));
    if (line.find_first_not_of(" \t\r") == std::string_view::npos) {
        const size_t last = at > 0 ? text.find_last_not_of(" \t\r\n", at - 1) : std::string_view::npos;
        at = last == std::string_view::npos ? 0 : last;
    }
    size_t k = 0;
    while (k + 1 < parts.size() && at >= parts[k].to) ++k;
    // (the cursor after a statement's ; on its line, with only a comment or
    // blanks between: that statement; and in a part with none: the one before)
    if (k > 0) {
        const Part before{parts[k].from, std::max(parts[k].from, at)};
        if (text.substr(before.from, before.to - before.from).find('\n') == std::string_view::npos && bare(before).empty()) --k;
        else if (bare(parts[k]).empty()) --k;
    }
    for (size_t j = k + 1; j-- > 0;)
        if (std::string s = bare(parts[j]); !s.empty()) return s;
    return {};
}

// The database a query buffer names on its first line ("": not one).
std::string App::sql_buffer_db(const Doc& d) {
    if (!d.ed.path.ends_with(".sql") || d.table || d.term) return {};
    const u64 end = d.ed.buf.size() < 4096 ? d.ed.buf.size() : 4096;
    std::string head = d.ed.buf.text(0, end);
    head = head.substr(0, head.find('\n'));
    if (!head.starts_with(kHead)) return {};
    std::string db = head.substr(kHead.size());
    while (!db.empty() && (db.back() == ' ' || db.back() == '\r')) db.pop_back();
    return db;
}

// "Query this database in a buffer": the buffer of the database whose table
// tab is in front (or the one `db` names), beside it.
void App::sql_buffer_open(const std::string& db_given) {
    std::string db = db_given;
    if (db.empty() && pane_->doc && pane_->doc->table && TableTabs::is_db_path(pane_->doc->ed.path)) db = pane_->doc->ed.path;
    if (db.empty()) return notify("No database's tab in front (a SQLite file opened as its tables)", 1);
    std::string safe = db.substr(db.find_last_of('/') + 1);
    for (char& c : safe)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') c = '_';
    const std::string dir = cache_dir() + "/sql";
    const std::string path = dir + "/" + safe + "-" + std::to_string(std::hash<std::string>{}(db) % 1000000007ull) + ".sql";
    if (fs_kind(path) != 1) {
        std::string err;
        const std::string text = std::string(kHead) + db +
                                 "\n-- " + std::string(kPrimaryMod == SDL_KMOD_GUI ? "Cmd" : "Ctrl") +
                                 "+Enter runs the statement the cursor is in; its rows open in the database's table tab. Nothing is written to it.\n\n"
                                 "SELECT name, type FROM sqlite_schema ORDER BY name;\n";
        if (!fs_mkdirs(dir, &err) || !fs_write(path, text, &err)) return notify("Could not make the query buffer: " + err, 1);
    }
    // (beside the table: a split to its right, made if there is none)
    Pane* const from = pane_;
    Pane* into = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p.get() != from && p.get() != dock_pane() && !p->floating) into = p.get();
    if (!into && (into = split_pane(from, kEdgeRight))) {  // (a new split: an empty file in it, which the buffer takes the place of)
        pane_ = into;
        add_doc(0);
        tab_show(0);
        pane_ = from;
    }
    if (into) focus_pane(into);
    open_path(path.c_str());
    // (the cursor on its last statement)
    if (Doc* d = pane_->doc; d && d->ed.path == path) {
        const u64 n = d->ed.buf.line_count();
        d->ed.move_to(d->ed.buf.line_start(n > 1 && d->ed.buf.line_start(n - 1) == d->ed.buf.size() ? n - 2 : n - 1), false);
        scroll_to_cursor();
    }
}

// Cmd+Enter in a query buffer: its statement at the cursor, run.
bool App::sql_key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) || !(k.mod & kPrimaryMod)) return false;
    if (!pane_->doc) return false;
    const std::string db = sql_buffer_db(*pane_->doc);
    if (db.empty()) return false;
    Doc& d = *pane_->doc;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const std::string sql = sql_statement_at(text, d.ed.cursor());
    term_drop_text_ = true;
    if (sql.empty()) return notify("No statement at the cursor"), true;
    table_query(db, sql);
    dirty_ = true;
    return true;
}

}  // namespace blit
