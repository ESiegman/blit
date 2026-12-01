// The table tabs (tabletabs.hpp). A file is read on a thread of its own
// (another machine's fetched whole first), and each sort, filter, search
// and count runs on the view's worker, a newer one stopping the one before;
// what they finish wakes the main loop (Wake::kTable), and sync() takes it.
// Drawn as cells: the columns' names, the rows on show with their numbers
// in the file down the left, and the bottom row saying where the cursor is,
// how the rows are sorted and filtered, and what a worker is doing.
#include "tabletabs.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>

#include "buildscan.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "sql.hpp"
#include "table.hpp"
#include "textbox.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kRemoteMost = 64ull << 20;  // (a CSV or database on another machine is fetched whole up to this)
constexpr u64 kSqlRowsMost = 5'000'000;   // (a table's or query's rows held, at most)
constexpr u32 kWidthMost = 32, kWidthLeast = 3;
constexpr u32 kGap = 2;                   // (cells between columns)
constexpr u32 kInfoCols = 38;             // (the column's figures, at the right)
constexpr u32 kInkNumber = 1;             // (the palette's: the theme's colour for numbers)

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// s cut to n cells, an ellipsis last where it is cut; line breaks and tabs as spaces.
std::string fit(std::string_view s, u32 n) {
    std::string out;
    out.reserve(std::min<size_t>(s.size(), n * 4));
    u32 w = 0;
    Joiner j;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        const u32 cw = j.width(d.cp < 0x20 ? ' ' : d.cp);
        if (w + cw > n || (w + cw == n && i + d.len < s.size())) {
            if (n) out += "\xE2\x80\xA6";
            return out;
        }
        if (d.cp == '\n' || d.cp == '\r' || d.cp == '\t') out += ' ';
        else out.append(s.substr(i, d.len));
        w += cw;
        i += d.len;
    }
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

bool null_cell(std::string_view s) {
    s = trimmed(s);
    return s.empty() || s == "NULL" || s == "null" || s == "NaN" || s == "nan";
}

const char* type_mark(ColType t) { return t == ColType::kInt ? "#" : t == ColType::kFloat ? "." : "T"; }
const char* type_name(ColType t) { return t == ColType::kInt ? "whole numbers" : t == ColType::kFloat ? "numbers" : "text"; }

std::string figure(double v) {
    char b[48];
    if (v == std::floor(v) && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

std::string tsv_cell(const std::string& s) {
    if (s.find_first_of("\t\n\"") == std::string::npos) return s;
    std::string q = "\"";
    for (const char c : s) q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
}

// (The tests' dumps: a line break and a tab written out.)
std::string one_line(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '\n' ? std::string("\\n") : c == '\t' ? std::string("\\t") : std::string(1, c);
    return out;
}

std::string md_cell(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '|' ? std::string("\\|") : c == '\n' ? std::string(" ") : std::string(1, c);
    return out;
}

}  // namespace

// What a worker hands back.
struct TableDone {
    enum Kind : u8 { kNone, kRead, kOrder, kFound, kStats } kind = kNone;
    u64 gen = 0;  // (the job's: an older one's result is dropped)
    std::unique_ptr<TableSource> src;
    std::string why;
    std::vector<u32> order;
    bool all = true;
    i64 keep = -1;  // (the row the cursor was on, where it is now in the order)
    i64 found = -1;
    TableStats stats;
    std::shared_ptr<SqlDb> db;  // (a database's: kept to be asked again)
    std::string table;          // (its table or query read; empty: its list of tables)
    bool cut = false;           // (more rows than kSqlRowsMost)
};

// What a worker shares with the view, the view's to keep alive.
struct TableShared {
    std::mutex mu;
    std::vector<TableDone> done;
    double progress = 0;   // (reading: how far)
    u64 fetched = 0;       // (another machine's: bytes come)
    bool working = false;  // (a job under way)
};

struct TableView {
    u64 doc = 0;
    std::string path, name;
    std::shared_ptr<TableShared> sh = std::make_shared<TableShared>();
    std::jthread reader, worker;
    u64 job_gen = 0;
    std::string job_what;  // ("sorting", "filtering", "finding", "counting": said on the bottom row)

    std::shared_ptr<TableSource> src;  // (shared with the worker)
    bool reading = true;
    // A database: the connection (its reader's alone, one read at a time),
    // its list of tables kept to go back to, and what is on show of it.
    std::shared_ptr<SqlDb> db;
    std::shared_ptr<TableSource> listing;
    u64 listing_row = 0;
    std::string table;
    std::string error;
    std::vector<TableColumn> cols;
    std::vector<bool> hidden;
    std::vector<u32> order;  // the source's rows shown, in order (all: every row, in the file's)
    bool all = true;
    std::vector<TableFilter> filters;
    i64 sort_col = -1;
    bool sort_asc = true;

    u64 row = 0;  // the cursor: a row of those shown, and a column
    u32 col = 0;
    u64 top = 0;
    u32 left = 0;  // the first column on show
    std::string count;
    bool g = false;
    bool visual = false;
    u64 vrow = 0;
    u32 vcol = 0;
    std::string search;
    i64 search_col = -1;
    bool search_fwd = true;
    bool info = false;
    std::optional<TableStats> stats;
    std::string message;
    bool message_bad = false;
    std::string clip, opened;

    // As last laid out.
    int x = 0, y = 0, w = 0, h = 0, pad_x = 0, pad_y = 0;
    u32 grid_cols = 0, grid_rows = 0, gutter = 0, info_at = 0;
    std::vector<std::pair<u32, u32>> col_at;  // (each column on show: its first cell, its width)
    std::vector<u32> col_of;                  // (and which it is)
    TextBox box;
    u64 key = 0, gen = 0;
    float palette[32][4];

    u64 shown() const { return all ? (src ? src->rows() : 0) : order.size(); }
    u64 source_row(u64 r) const { return all ? r : order[r]; }
    u32 data_rows() const { return grid_rows > 2 ? grid_rows - 2 : 0; }
    ~TableView() {
        reader.request_stop();
        worker.request_stop();
    }
};

struct TableTabs::Impl {
    Host& host;
    explicit Impl(Host& h) : host(h) {}

    void say(TableView& v, std::string text, bool bad = false) {
        v.message = std::move(text);
        v.message_bad = bad;
    }

    // A job on the view's worker (a newer one stops the one before): what
    // it makes goes back through the shared state.
    void job(TableView& v, const char* what, std::function<void(std::stop_token, TableDone&)> fn) {
        v.worker.request_stop();
        v.worker = {};  // (waits for it: it looks for the stop often)
        const u64 gen = ++v.job_gen;
        v.job_what = what;
        std::shared_ptr<TableShared> sh = v.sh;
        {
            std::lock_guard lock(sh->mu);
            sh->working = true;
        }
        v.worker = std::jthread([sh, gen, fn = std::move(fn)](std::stop_token stop) {
            TableDone d;
            d.gen = gen;
            fn(stop, d);
            {
                std::lock_guard lock(sh->mu);
                sh->working = false;
                if (!stop.stop_requested()) sh->done.push_back(std::move(d));
            }
            post_wake(Wake::kTable);
        });
        ++v.gen;
    }

    // A read on the view's reader (one at a time; a newer stops the one
    // before): a file, a database's table or a query's answer.
    void read(TableView& v, std::function<void(std::stop_token, TableDone&)> fn) {
        v.reader.request_stop();
        v.reader = {};
        std::shared_ptr<TableShared> sh = v.sh;
        {
            std::lock_guard lock(sh->mu);
            sh->working = true;
            sh->progress = 0;
        }
        v.reading = true;
        v.error.clear();
        v.reader = std::jthread([sh, fn = std::move(fn)](std::stop_token stop) {
            TableDone d;
            d.kind = TableDone::kRead;
            fn(stop, d);
            if (!d.src && d.why.empty() && !stop.stop_requested()) d.why = "could not be read";
            {
                std::lock_guard lock(sh->mu);
                sh->working = false;
                if (!stop.stop_requested()) sh->done.push_back(std::move(d));
            }
            post_wake(Wake::kTable);
        });
        ++v.gen;
    }

    // A source on show from its first row (or `row`), as read: no order, filter or figures.
    void show(TableView& v, std::shared_ptr<TableSource> src, u64 row) {
        v.worker.request_stop();
        ++v.job_gen;
        v.job_what.clear();
        v.src = std::move(src);
        v.order.clear();
        v.all = true;
        v.filters.clear();
        v.sort_col = -1;
        v.stats.reset();
        v.info = v.visual = false;
        v.row = row, v.col = 0, v.top = 0, v.left = 0;
        widths(v);
        show_row(v);
        ++v.gen;
    }

    // A database's table read (all its rows, up to kSqlRowsMost), or what `sql` answers.
    void db_read(TableView& v, const std::string& table, const std::string& sql) {
        if (!v.db) return;
        if (v.src && v.src == v.listing) v.listing_row = v.row;
        std::shared_ptr<SqlDb> db = v.db;
        v.src.reset();
        v.table = table;
        read(v, [db, table, sql](std::stop_token stop, TableDone& d) {
            d.table = table;
            d.src = db->query(sql, kSqlRowsMost, stop, table, &d.cut, &d.why);
        });
    }

    // The rows shown made again: filtered, then sorted (the cursor kept on its row).
    void reorder(TableView& v) {
        if (!v.src) return;
        if (v.filters.empty() && v.sort_col < 0) {
            if (!v.all && v.row < v.order.size()) v.row = v.order[v.row];
            v.all = true;
            v.order.clear();
            v.worker.request_stop();
            v.job_what.clear();
            ++v.job_gen;
            ++v.gen;
            return;
        }
        std::shared_ptr<TableSource> src = v.src;
        const std::vector<TableFilter> filters = v.filters;
        const i64 col = v.sort_col;
        const bool asc = v.sort_asc;
        const i64 keep = v.shown() ? static_cast<i64>(v.source_row(std::min(v.row, v.shown() - 1))) : -1;
        job(v, filters.empty() ? "sorting" : "filtering", [src, filters, col, asc, keep](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kOrder;
            if (filters.empty()) {
                d.order.resize(src->rows());
                for (u32 i = 0; i < d.order.size(); ++i) d.order[i] = i;
            } else {
                d.order = table_filter(*src, filters, stop);
            }
            if (col >= 0 && !stop.stop_requested()) table_sort(*src, d.order, static_cast<u32>(col), asc, stop);
            d.all = false;
            if (keep >= 0)
                for (size_t i = 0; i < d.order.size(); ++i)
                    if (d.order[i] == static_cast<u32>(keep)) {
                        d.keep = static_cast<i64>(i);
                        break;
                    }
        });
    }

    void find(TableView& v, bool forward) {
        if (!v.src || v.search.empty()) return;
        std::shared_ptr<TableSource> src = v.src;
        std::vector<u32> order = v.all ? std::vector<u32>() : v.order;
        const u64 count = v.shown(), from = v.row;
        const std::string needle = v.search;
        const i64 col = v.search_col;
        job(v, "finding", [=](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kFound;
            d.found = table_find(*src, order, count, from, needle, col, forward, stop);
        });
    }

    void count(TableView& v) {
        if (!v.src || v.col >= v.cols.size()) return;
        std::shared_ptr<TableSource> src = v.src;
        std::vector<u32> order = v.order;
        const bool all = v.all;
        const u32 col = v.col;
        job(v, "counting", [=](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kStats;
            d.stats = table_stats(*src, order, all, col, stop);
        });
    }

    // Columns' widths: their names (and type mark), and their first rows.
    void widths(TableView& v) {
        v.cols = v.src->columns();
        v.hidden.assign(v.cols.size(), false);
        std::vector<std::string> cells;
        const u64 n = std::min<u64>(v.src->rows(), 200);
        for (u32 c = 0; c < v.cols.size(); ++c) v.cols[c].width = std::max(kWidthLeast, width_of(v.cols[c].name) + 2);
        for (u64 r = 0; r < n; ++r) {
            v.src->row(r, cells);
            for (u32 c = 0; c < v.cols.size() && c < cells.size(); ++c) v.cols[c].width = std::max(v.cols[c].width, width_of(cells[c]));
        }
        for (TableColumn& c : v.cols) c.width = std::clamp(c.width, kWidthLeast, kWidthMost);
    }

    // The cursor's column on show, the columns before it scrolled away as needed.
    void show_col(TableView& v) {
        if (v.cols.empty()) return;
        v.col = std::min<u32>(v.col, static_cast<u32>(v.cols.size() - 1));
        if (v.left > v.col) v.left = v.col;
        const u32 room = v.grid_cols > v.gutter + (v.info ? kInfoCols : 0) ? v.grid_cols - v.gutter - (v.info ? kInfoCols : 0) : 1;
        for (;;) {
            u32 used = 0;
            for (u32 c = v.left; c <= v.col; ++c)
                if (!v.hidden[c]) used += v.cols[c].width + kGap;
            if (used <= room || v.left == v.col) break;
            ++v.left;
        }
    }

    void show_row(TableView& v) {
        const u64 n = v.shown();
        if (!n) {
            v.row = v.top = 0;
            return;
        }
        v.row = std::min(v.row, n - 1);
        const u64 vis = std::max<u32>(1, v.data_rows());
        if (v.row < v.top) v.top = v.row;
        if (v.row >= v.top + vis) v.top = v.row - vis + 1;
    }

    // The next column on show from c, by `by` (negative: to the left).
    u32 step_col(const TableView& v, u32 c, i64 by) {
        while (by != 0) {
            u32 n = c;
            do {
                if (by > 0 && n + 1 < v.cols.size()) ++n;
                else if (by < 0 && n > 0) --n;
                else break;
            } while (v.hidden[n]);
            if (v.hidden[n] || n == c) break;
            c = n;
            by += by > 0 ? -1 : 1;
        }
        return c;
    }

    std::string cell(const TableView& v, u64 r, u32 c) const { return v.src && r < v.shown() ? v.src->cell(v.source_row(r), c) : std::string(); }

    // The cells from (r0, c0) to (r1, c1), the hidden columns left out: as
    // TSV, or (md) a Markdown table under the columns' names.
    std::string block(const TableView& v, u64 r0, u32 c0, u64 r1, u32 c1, bool md) {
        if (r0 > r1) std::swap(r0, r1);
        if (c0 > c1) std::swap(c0, c1);
        std::string out;
        auto line = [&](const std::vector<std::string>& cells) {
            if (md) {
                out += "|";
                for (const std::string& s : cells) out += " " + md_cell(s) + " |";
            } else {
                for (size_t i = 0; i < cells.size(); ++i) out += (i ? "\t" : "") + tsv_cell(cells[i]);
            }
            out += "\n";
        };
        std::vector<std::string> names;
        for (u32 c = c0; c <= c1; ++c)
            if (!v.hidden[c]) names.push_back(v.cols[c].name);
        if (md) {
            line(names);
            out += "|";
            for (u32 c = c0; c <= c1; ++c)
                if (!v.hidden[c]) out += v.cols[c].type == ColType::kText ? " --- |" : " ---: |";
            out += "\n";
        }
        std::vector<std::string> all, cells;
        for (u64 r = r0; r <= r1 && r < v.shown(); ++r) {
            v.src->row(v.source_row(r), all);
            cells.clear();
            for (u32 c = c0; c <= c1; ++c)
                if (!v.hidden[c]) cells.push_back(c < all.size() ? all[c] : std::string());
            line(cells);
        }
        return out;
    }

    void copy(TableView& v, std::string text, const std::string& what) {
        if (!text.empty() && text.back() == '\n') text.pop_back();
        v.clip = text;
        host.copy(text);
        say(v, "Copied " + what);
    }

    // Enter: a database's table opens; a cell naming a place in a file goes
    // there; a long one opens to be read.
    void enter(TableView& v) {
        if (v.db && v.src == v.listing) {
            const std::string name = cell(v, v.row, 0);
            v.opened = "table " + name;
            return db_read(v, name, "SELECT * FROM " + SqlDb::quoted(name));
        }
        const std::string c = cell(v, v.row, v.col);
        if (TextPlace p; !c.empty() && place_in_text(c, 0, &p) && p.line > 0) {
            v.opened = p.path + ":" + std::to_string(p.line);
            host.go_to(p.path, p.line, p.col);
            return;
        }
        if (c.find('\n') != std::string::npos || width_of(c) > v.cols[v.col].width) {
            v.opened = "text of " + v.cols[v.col].name;
            host.show_text(v.cols[v.col].name + ", row " + std::to_string(v.source_row(v.row) + 1), c);
            return;
        }
        say(v, "Nothing more in this cell");
    }

    void filter_typed(TableView& v, u32 col, const std::string& typed) {
        TableFilter f;
        std::string why;
        if (!TableFilter::parse(col, typed, &f, &why)) return say(v, "Filter: " + why, true), host.redraw();
        v.filters.push_back(std::move(f));
        reorder(v);
        host.redraw();
    }
};

TableTabs::TableTabs(Host& host) : impl_(std::make_unique<Impl>(host)) {}
TableTabs::~TableTabs() = default;

bool TableTabs::is_table_path(std::string_view path) { return blit::is_table_path(path); }
bool TableTabs::is_db_path(std::string_view path) { return blit::is_db_path(path); }

std::shared_ptr<TableView> TableTabs::open(const std::string& full, u64 doc, std::string* bytes) {
    auto v = std::make_shared<TableView>();
    v->doc = doc;
    v->path = full;
    const size_t slash = full.find_last_of('/');
    v->name = slash == std::string::npos ? full : full.substr(slash + 1);
    std::shared_ptr<TableShared> sh = v->sh;
    std::string given;
    const bool have = bytes != nullptr;
    if (have) given = std::move(*bytes);
    const bool database = is_db_path(full);
    impl_->read(*v, [full, name = v->name, sh, have, database, given = std::move(given)](std::stop_token stop, TableDone& d) mutable {
        auto progress = [&](u64 done, u64 total) {
            std::lock_guard lock(sh->mu);
            sh->progress = total ? static_cast<double>(done) / static_cast<double>(total) : 0;
        };
        if (!have && is_remote(full)) {  // (another machine's: fetched whole first)
            auto fetched = [&](u64 done, u64) {
                std::lock_guard lock(sh->mu);
                sh->fetched = done;
            };
            if (!fs_read_range(full, 0, ~0ull, kRemoteMost, &given, &d.why, stop, fetched)) {
                if (d.why.starts_with("the file is too big")) d.why = database ? "databases larger than 64 MB on another machine are not shown yet" : "tables larger than 64 MB on another machine are not shown yet";
                return;
            }
        }
        if (database) {  // its list of tables first
            std::unique_ptr<SqlDb> db = have || is_remote(full) ? SqlDb::from_bytes(given, &d.why) : SqlDb::open_file(full, &d.why);
            given = {};
            if (!db) return;
            d.src = db->objects(stop, &d.why);
            d.db = std::move(db);
        } else if (have || is_remote(full)) {
            d.src = CsvSource::from_bytes(std::move(given), name, stop, progress, &d.why);
        } else {
            d.src = CsvSource::open_file(full, stop, progress, &d.why);
        }
    });
    return v;
}

void TableTabs::sync(std::span<TableView* const> all) {
    Impl& m = *impl_;
    bool changed = false;
    for (TableView* const vp : all) {
        TableView& v = *vp;
        std::vector<TableDone> done;
        {
            std::lock_guard lock(v.sh->mu);
            done.swap(v.sh->done);
        }
        for (TableDone& d : done) {
            changed = true;
            ++v.gen;
            if (d.kind == TableDone::kRead) {
                v.reading = false;
                if (d.db) v.db = std::move(d.db);
                if (!d.src) {
                    if (v.db && v.listing) {  // (a table or query that failed: back to the list, saying why)
                        m.show(v, v.listing, v.listing_row);
                        v.table.clear();
                        m.say(v, d.why, true);
                    } else {
                        v.error = d.why;
                    }
                    continue;
                }
                std::shared_ptr<TableSource> src = std::move(d.src);
                if (v.db && d.table.empty()) v.listing = src;
                m.show(v, std::move(src), 0);
                if (d.cut) m.say(v, "The first " + commas(kSqlRowsMost) + " rows");
                continue;
            }
            if (d.gen != v.job_gen) continue;  // (a job since asked for in its place)
            v.job_what.clear();
            if (d.kind == TableDone::kOrder) {
                v.order = std::move(d.order);
                v.all = d.all;
                v.row = d.keep >= 0 ? static_cast<u64>(d.keep) : 0;
                if (v.order.empty() && !v.all) m.say(v, "No row passes the filter");
                m.show_row(v);
            } else if (d.kind == TableDone::kFound) {
                if (d.found < 0) m.say(v, "Not found: " + v.search, true);
                else {
                    if (static_cast<u64>(d.found) <= v.row && v.search_fwd) m.say(v, "Searched from the top");
                    else if (static_cast<u64>(d.found) >= v.row && !v.search_fwd) m.say(v, "Searched from the bottom");
                    v.row = static_cast<u64>(d.found);
                    m.show_row(v);
                }
            } else if (d.kind == TableDone::kStats) {
                v.stats = std::move(d.stats);
            }
        }
    }
    if (changed) m.host.redraw();
}

void TableTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    Impl& m = *impl_;
    const TabLooks lk = m.host.looks();
    Font& font = *lk.font;
    const int cw = font.cell_w(), ch = font.cell_h();
    for (const Placed& p : on_show) {
        if (fd.popup_count >= std::size(fd.popups)) break;
        TableView& v = *p.view;
        if (p.w < cw * 12 || p.h < ch * 4) continue;
        const u32 cols = static_cast<u32>(p.w / cw), rows = static_cast<u32>(p.h / ch);
        v.x = p.x, v.y = p.y, v.w = p.w, v.h = p.h;
        v.pad_x = (p.w - static_cast<int>(cols) * cw) / 2;
        v.pad_y = (p.h - static_cast<int>(rows) * ch) / 2;
        const bool resized = cols != v.grid_cols || rows != v.grid_rows;
        v.grid_cols = cols, v.grid_rows = rows;
        double progress = 0;
        u64 fetched = 0;
        bool working = false;
        {
            std::lock_guard lock(v.sh->mu);
            progress = v.sh->progress, fetched = v.sh->fetched, working = v.sh->working;
        }
        const u64 rows_n = v.shown();
        v.gutter = static_cast<u32>(commas(v.src ? std::max<u64>(1, v.src->rows()) : 1).size()) + 2;  // (a cell either side of the numbers)
        if (resized) m.show_row(v), m.show_col(v);
        u64 key = 1469598103934665603ull;
        auto mix = [&](u64 k) { key = (key ^ k) * 1099511628211ull; };
        mix(cols), mix(rows), mix(font.generation()), mix(lk.theme_gen), mix(v.gen), mix(v.row), mix(v.col), mix(v.top), mix(v.left);
        mix(static_cast<u64>(progress * 1000)), mix(fetched), mix(working), mix(v.visual), mix(v.vrow), mix(v.vcol), mix(v.info);
        if (key == v.key) {
            Popup& q = fd.popups[fd.popup_count++];
            q = Popup{};
            q.x = p.x, q.y = p.y, q.w = p.w, q.h = p.h, q.pad_x = v.pad_x, q.pad_y = v.pad_y;
            q.cols = v.box.cols, q.rows = v.box.rows, q.cells = v.box.cells.data();
            q.border_px = 0, q.bg = lk.theme->bg, q.palette = &v.palette[0][0];
            continue;
        }
        v.key = key;
        std::memcpy(v.palette, lk.theme->palette, sizeof v.palette);
        if (lk.colours) {
            const Rgb n = lk.colours->syntax_color("number");
            v.palette[kInkNumber][0] = n.r, v.palette[kInkNumber][1] = n.g, v.palette[kInkNumber][2] = n.b, v.palette[kInkNumber][3] = 1;
        }
        TextBox& box = v.box;
        box.resize(cols, rows);
        v.col_at.clear(), v.col_of.clear();
        auto put = [&](u32 r, u32 c, std::string_view s, u32 ink, u32 style = 0) { return box.put(font, r, c, s, ink, style); };

        if (!v.src) {
            const std::string what = !v.error.empty() ? v.name + ": " + v.error
                                     : !v.table.empty() ? "Reading " + v.table
                                     : fetched && v.reading ? "Fetching " + v.name + ": " + commas(fetched >> 10) + " KB"
                                               : "Reading " + v.name + (progress > 0 ? " " + std::to_string(static_cast<int>(progress * 100)) + "%" : std::string());
            put(rows / 2, cols > width_of(what) ? (cols - width_of(what)) / 2 : 0, fit(what, cols), v.error.empty() ? kInkMuted : kInkDiagnostic);
        } else {
            v.info_at = v.info && cols > kInfoCols + v.gutter + 8 ? cols - kInfoCols : cols;
            // The columns on show, from `left`.
            u32 at = v.gutter;
            for (u32 c = v.left; c < v.cols.size() && at < v.info_at; ++c) {
                if (v.hidden[c]) continue;
                const u32 wd = std::min(v.cols[c].width, v.info_at - at);
                v.col_at.push_back({at, wd});
                v.col_of.push_back(c);
                at += v.cols[c].width + kGap;
            }
            // The header.
            for (size_t k = 0; k < v.col_of.size(); ++k) {
                const u32 c = v.col_of[k];
                const auto [cx, wd] = v.col_at[k];
                std::string label = v.cols[c].name;
                const std::string mark = v.sort_col == c ? (v.sort_asc ? " \xE2\x86\x91" : " \xE2\x86\x93") : std::string(" ") + type_mark(v.cols[c].type);
                const u32 room = wd > width_of(mark) ? wd - width_of(mark) : 0;
                const u32 e = put(0, cx, fit(label, room), 0, Font::kBold);
                put(0, e, mark, v.sort_col == c ? kInkAccent : kInkMuted);
            }
            // The rows.
            std::vector<std::string> cells;
            const u64 r0 = std::min(v.row, v.vrow), r1 = std::max(v.row, v.vrow);
            const u32 c0 = std::min(v.col, v.vcol), c1 = std::max(v.col, v.vcol);
            for (u32 i = 0; i < v.data_rows() && v.top + i < rows_n; ++i) {
                const u64 r = v.top + i;
                const u32 gr = 1 + i;
                const u64 sr = v.source_row(r);
                const std::string num = commas(sr + 1);
                put(gr, v.gutter - 1 - std::min<u32>(v.gutter - 1, static_cast<u32>(num.size())), num, r == v.row ? kInkAccent : kInkMuted);
                v.src->row(sr, cells);
                for (size_t k = 0; k < v.col_of.size(); ++k) {
                    const u32 c = v.col_of[k];
                    const auto [cx, wd] = v.col_at[k];
                    const std::string& s = c < cells.size() ? cells[c] : std::string();
                    const bool null = null_cell(s);
                    const bool number = v.cols[c].type != ColType::kText && !null;
                    const std::string shown = fit(trimmed(s), wd);
                    const u32 sw = width_of(shown);
                    put(gr, number && sw < wd ? cx + wd - sw : cx, shown, null ? kInkMuted : number ? kInkNumber : 0);
                    const bool lit = v.visual ? (r >= r0 && r <= r1 && c >= c0 && c <= c1) : (r == v.row && c == v.col);
                    if (lit)
                        for (u32 x = cx; x < cx + wd && x < cols; ++x) box.cells[static_cast<size_t>(gr) * cols + x] |= kCellSelected;
                }
            }
            if (!rows_n) put(2, v.gutter, v.filters.empty() ? "No rows" : "No row passes the filter", kInkMuted);
            // The column's figures, at the right.
            if (v.info && v.info_at < cols) {
                const u32 ix = v.info_at + 1, iw = cols - ix - 1;
                for (u32 r = 0; r + 1 < rows; ++r) put(r, v.info_at, "\xE2\x94\x82", kInkMuted);
                u32 r = 0;
                auto line = [&](const std::string& a, const std::string& b = {}, u32 ink = 0) {
                    if (r + 1 >= rows) return;
                    const u32 e = put(r, ix, fit(a, iw), b.empty() ? ink : kInkMuted);
                    if (!b.empty()) put(r, std::max(e + 1, ix + 10), fit(b, iw > 10 ? iw - 10 : 1), ink);
                    ++r;
                };
                const TableColumn& tc = v.cols[v.col];
                line(fit(tc.name, iw), {}, 0);
                line(type_name(tc.type), {}, kInkMuted);
                if (!v.stats || v.stats->col != v.col) line(v.job_what == "counting" ? "Counting\xE2\x80\xA6" : "", {}, kInkMuted);
                else {
                    const TableStats& s = *v.stats;
                    ++r;
                    line("rows", commas(s.count));
                    line("empty", commas(s.nulls));
                    line("distinct", commas(s.distinct) + (s.distinct_more ? "+" : ""));
                    if (s.numeric && !s.bins.empty()) {
                        line("least", figure(s.min), kInkNumber);
                        line("most", figure(s.max), kInkNumber);
                        line("mean", figure(s.mean), kInkNumber);
                        line("spread", figure(s.sd), kInkNumber);
                        ++r;
                        const u64 top = *std::ranges::max_element(s.bins);
                        static const char* const kEighth[] = {"", "\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89"};
                        const u32 bar = iw > 2 ? iw - 2 : 1;
                        for (u64 b : s.bins) {
                            if (r + 1 >= rows) break;
                            const u64 eighths = top ? (b * bar * 8 + top - 1) / top : 0;
                            std::string s8;
                            for (u64 k = 0; k < eighths / 8; ++k) s8 += "\xE2\x96\x88";
                            s8 += kEighth[eighths % 8];
                            put(r++, ix, s8, kInkAccent);
                        }
                    } else if (!s.numeric) {
                        line("shortest", s.shortest);
                        line("longest", s.longest);
                    }
                }
            }
            // The bottom row: where the cursor is, how the rows are ordered, what is under way.
            std::string where = (v.db ? (v.table.empty() ? std::string("tables") : v.table) + " \xC2\xB7 " : std::string()) + "row " + commas(rows_n ? v.row + 1 : 0) + " of " + commas(rows_n);
            if (v.src->rows() != rows_n) where += " (" + commas(v.src->rows()) + " in all)";
            if (!v.cols.empty()) where += " \xC2\xB7 col " + std::to_string(v.col + 1) + " of " + std::to_string(v.cols.size()) + " " + v.cols[v.col].name;
            if (v.sort_col >= 0) where += " \xC2\xB7 sorted by " + v.cols[static_cast<size_t>(v.sort_col)].name + (v.sort_asc ? " \xE2\x86\x91" : " \xE2\x86\x93");
            for (const TableFilter& f : v.filters) where += " \xC2\xB7 " + v.cols[f.col].name + " " + f.text;
            const u32 e = put(rows - 1, 1, fit(where, cols > 2 ? cols - 2 : 1), kInkMuted);
            std::string right = working && !v.job_what.empty() ? v.job_what + "\xE2\x80\xA6" : v.message;
            if (v.visual) right = "block: y copies, gy as Markdown";
            if (!right.empty() && e + 3 + width_of(right) < cols)
                put(rows - 1, cols - 1 - width_of(right), right, (working || v.visual) ? kInkAccent : v.message_bad ? kInkDiagnostic : kInkMuted);
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = p.x, q.y = p.y, q.w = p.w, q.h = p.h, q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = box.cols, q.rows = box.rows, q.cells = box.cells.data();
        q.border_px = 0, q.bg = lk.theme->bg, q.palette = &v.palette[0][0];
    }
}

bool TableTabs::hit(const TableView& v, int px, int py) { return px >= v.x && px < v.x + v.w && py >= v.y && py < v.y + v.h; }

TableTabs::Key TableTabs::key(TableView& v, const SDL_KeyboardEvent& k) {
    if (k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) return Key::kNotMine;
    Impl& m = *impl_;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, ctrl = (k.mod & SDL_KMOD_CTRL) != 0;
    // A database: Backspace goes back to its list of tables (from a table
    // still being read, too); `:` asks it in SQL.
    if (v.db && v.listing && k.key == SDLK_BACKSPACE && !ctrl) {
        if (v.src == v.listing) return Key::kTook;
        v.reader.request_stop();
        v.reader = {};
        v.reading = false;
        v.table.clear();
        m.show(v, v.listing, v.listing_row);
        m.host.redraw();
        return Key::kTook;
    }
    if (!v.src) return k.key == SDLK_ESCAPE ? Key::kNotMine : Key::kTook;
    if (v.db && k.key == SDLK_SEMICOLON && shift) {
        m.host.ask_text(v.doc, "SQL", [&m](TableView& t, const std::string& sql) {
            if (sql.find_first_not_of(" \t") == std::string::npos) return;
            m.db_read(t, sql, sql);
            m.host.redraw();
        });
        return Key::kTook;
    }
    const u64 n = v.shown();
    const u64 page = std::max<u32>(1, v.data_rows());
    const u64 cnt = v.count.empty() ? 1 : std::stoull(v.count);
    const bool counted = !v.count.empty();
    auto done = [&] {
        v.count.clear();
        v.g = false;
        m.show_row(v);
        m.show_col(v);
        ++v.gen;
        m.host.redraw();
        return Key::kTook;
    };
    auto down = [&](u64 by) { v.row = n ? std::min(n - 1, v.row + by) : 0; };
    auto up = [&](u64 by) { v.row = v.row > by ? v.row - by : 0; };
    if (ctrl) {
        switch (k.key) {
            case SDLK_D: down(page / 2); v.top = std::min(v.top + page / 2, n > page ? n - page : 0); return done();
            case SDLK_U: up(page / 2); v.top = v.top > page / 2 ? v.top - page / 2 : 0; return done();
            case SDLK_F: down(page); return done();
            case SDLK_B: up(page); return done();
            case SDLK_V:
                v.visual = !v.visual;
                v.vrow = v.row, v.vcol = v.col;
                return done();
            default: return Key::kNotMine;
        }
    }
    if (k.key == SDLK_ESCAPE) {
        if (v.count.empty() && !v.g && !v.visual && !v.info && v.message.empty()) return Key::kNotMine;
        v.visual = v.info = false;
        v.message.clear();
        return done();
    }
    v.message.clear();
    // The second key of g's: gg, g/, gy.
    if (v.g) {
        v.g = false;
        if (k.key == SDLK_G && !shift) {
            v.row = counted ? std::min(n ? n - 1 : 0, cnt - 1) : 0;
            return done();
        }
        if (k.key == SDLK_SLASH && !shift) {
            m.host.ask_text(v.doc, "Find in " + v.cols[v.col].name, [&m, col = v.col](TableView& t, const std::string& s) {
                t.search = s, t.search_col = col, t.search_fwd = true;
                m.find(t, true);
                m.host.redraw();
            });
            return done();
        }
        if (k.key == SDLK_Y && !shift) {
            if (v.visual) m.copy(v, m.block(v, v.vrow, v.vcol, v.row, v.col, true), "the block as a Markdown table");
            else m.copy(v, m.block(v, v.row, 0, v.row, static_cast<u32>(v.cols.size() - 1), true), "the row as a Markdown table");
            v.visual = false;
            return done();
        }
        return done();
    }
    if (k.key >= SDLK_0 && k.key <= SDLK_9 && !shift && (k.key != SDLK_0 || !v.count.empty())) {
        if (v.count.size() < 12) v.count += static_cast<char>('0' + (k.key - SDLK_0));
        ++v.gen;
        return Key::kTook;
    }
    switch (k.key) {
        case SDLK_J: case SDLK_DOWN: if (!shift) down(cnt); return done();
        case SDLK_K: case SDLK_UP: if (!shift) up(cnt); return done();
        case SDLK_H: case SDLK_LEFT: case SDLK_B:
            if (shift) return done();
            v.col = m.step_col(v, v.col, -static_cast<i64>(cnt));
            return done();
        case SDLK_L: case SDLK_RIGHT: case SDLK_W:
            if (shift) return done();
            v.col = m.step_col(v, v.col, static_cast<i64>(cnt));
            return done();
        case SDLK_0: case SDLK_HOME:
            v.col = m.step_col(v, 0, 0);
            if (v.hidden[v.col]) v.col = m.step_col(v, v.col, 1);
            return done();
        case SDLK_END:
            v.col = m.step_col(v, static_cast<u32>(v.cols.size() - 1), 0);
            return done();
        case SDLK_4:
            if (shift) v.col = m.step_col(v, static_cast<u32>(v.cols.size() - 1), v.hidden.back() ? -1 : 0);  // ($)
            return done();
        case SDLK_6:
            if (shift) v.col = v.hidden[0] ? m.step_col(v, 0, 1) : 0;  // (^)
            return done();
        case SDLK_G:
            if (!shift) {
                v.g = true;
                ++v.gen;
                return Key::kTook;
            }
            v.row = counted ? std::min(n ? n - 1 : 0, cnt - 1) : (n ? n - 1 : 0);
            return done();
        case SDLK_PAGEDOWN: down(page); return done();
        case SDLK_PAGEUP: up(page); return done();
        case SDLK_SLASH:
            if (shift) return done();
            m.host.ask_text(v.doc, "Find in the table", [&m](TableView& t, const std::string& s) {
                t.search = s, t.search_col = -1, t.search_fwd = true;
                m.find(t, true);
                m.host.redraw();
            });
            return done();
        case SDLK_N:
            if (v.search.empty()) return m.say(v, "Nothing to find again: / first", true), done();
            v.search_fwd = !shift;
            m.find(v, !shift);
            return done();
        case SDLK_S:
            if (shift) return done();
            if (v.sort_col != v.col) v.sort_col = v.col, v.sort_asc = true;
            else if (v.sort_asc) v.sort_asc = false;
            else v.sort_col = -1;
            m.reorder(v);
            return done();
        case SDLK_F:
            if (shift) {
                v.filters.clear();
                m.reorder(v);
                m.say(v, "Filters cleared");
                return done();
            }
            m.host.ask_text(v.doc, "Filter " + v.cols[v.col].name + " (> 3, ~ regex, == x, null, !null)", [&m, col = v.col](TableView& t, const std::string& s) { m.filter_typed(t, col, s); });
            return done();
        case SDLK_I:
            if (shift) return done();
            v.info = !v.info;
            if (v.info && (!v.stats || v.stats->col != v.col)) m.count(v);
            return done();
        case SDLK_COMMA: case SDLK_PERIOD:
            if (!shift) return done();
            v.cols[v.col].width = std::clamp<u32>(k.key == SDLK_PERIOD ? v.cols[v.col].width + 2 : v.cols[v.col].width - std::min<u32>(2, v.cols[v.col].width), kWidthLeast, 200);
            ++v.gen;
            return done();
        case SDLK_MINUS:
            if (shift) return done();
            if (std::ranges::count(v.hidden, false) <= 1) return m.say(v, "The last column on show stays", true), done();
            v.hidden[v.col] = true;
            v.col = m.step_col(v, v.col, 1) == v.col ? m.step_col(v, v.col, -1) : m.step_col(v, v.col, 1);
            m.say(v, "Hidden: = shows them all");
            return done();
        case SDLK_EQUALS:
            if (shift) return done();
            v.hidden.assign(v.cols.size(), false);
            return done();
        case SDLK_Y:
            if (v.visual) m.copy(v, m.block(v, v.vrow, v.vcol, v.row, v.col, false), "the block");
            else if (shift) m.copy(v, m.block(v, v.row, 0, v.row, static_cast<u32>(v.cols.size() - 1), false), "the row");
            else {
                v.clip = m.cell(v, v.row, v.col);
                m.host.copy(v.clip);
                m.say(v, "Copied the cell");
            }
            v.visual = false;
            return done();
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (n) m.enter(v);
            if (!v.src) return m.host.redraw(), Key::kTook;  // (a database's table being read)
            return done();
        default: break;
    }
    // (Other letters are nobody's here: not typed into the empty text behind the tab.)
    if ((k.key >= SDLK_A && k.key <= SDLK_Z) || k.key == SDLK_SPACE) return Key::kTook;
    return Key::kNotMine;
}

void TableTabs::wheel(TableView& v, const SDL_MouseWheelEvent& e, SDL_Keymod mod) {
    if (!v.src) return;
    Impl& m = *impl_;
    const float lines = m.host.scroll_lines();
    const bool across = (mod & SDL_KMOD_SHIFT) || std::fabs(e.x) > std::fabs(e.y);
    if (across) {
        const float by = (mod & SDL_KMOD_SHIFT) ? -e.y : e.x;
        const i64 steps = static_cast<i64>(std::lround(by));
        if (steps) {
            v.left = m.step_col(v, v.left, steps);
            v.col = std::max(v.col, v.left);
        }
    } else {
        const i64 by = static_cast<i64>(std::lround(-e.y * lines));
        const u64 n = v.shown(), vis = std::max<u32>(1, v.data_rows());
        const u64 most = n > vis ? n - vis : 0;
        v.top = by < 0 ? (v.top > static_cast<u64>(-by) ? v.top - static_cast<u64>(-by) : 0) : std::min(most, v.top + static_cast<u64>(by));
        v.row = std::clamp(v.row, v.top, v.top + vis - 1);
    }
    ++v.gen;
    m.host.redraw();
}

void TableTabs::mouse_down(TableView& v, const SDL_MouseButtonEvent& b, float px, float py) {
    if (!v.src || b.button != SDL_BUTTON_LEFT) return;
    Impl& m = *impl_;
    const TabLooks lk = m.host.looks();
    const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
    const int gx = (static_cast<int>(px) - v.x - v.pad_x) / cw, gy = (static_cast<int>(py) - v.y - v.pad_y) / ch;
    if (gx < 0 || gy < 0) return;
    for (size_t k = 0; k < v.col_at.size(); ++k) {
        const auto [cx, wd] = v.col_at[k];
        if (static_cast<u32>(gx) < cx || static_cast<u32>(gx) >= cx + wd + kGap) continue;
        const u32 c = v.col_of[k];
        if (gy == 0) {  // the header: sorted by it (then the other way, then not)
            if (v.sort_col != c) v.sort_col = c, v.sort_asc = true;
            else if (v.sort_asc) v.sort_asc = false;
            else v.sort_col = -1;
            v.col = c;
            m.reorder(v);
        } else if (static_cast<u32>(gy) <= v.data_rows() && v.top + static_cast<u64>(gy) - 1 < v.shown()) {
            v.col = c;
            v.row = v.top + static_cast<u64>(gy) - 1;
            if (b.clicks == 2) m.enter(v);
        }
        break;
    }
    ++v.gen;
    m.host.redraw();
}

bool TableTabs::busy(std::span<TableView* const> all) const {
    for (TableView* const v : all) {
        std::lock_guard lock(v->sh->mu);
        if (v->sh->working || !v->sh->done.empty()) return true;
    }
    return false;
}

// One line: the file, its rows and columns, how they are ordered, the
// cursor, the columns on show (with their type marks) and the rows on show
// (their numbers in the file, and their cells on show joined by commas).
std::string TableTabs::dump(const TableView& v) const {
    if (!v.src) return v.name + (v.error.empty() ? " reading" : ": " + v.error);
    std::string out = v.name + " " + std::to_string(v.src->rows()) + " rows " + std::to_string(v.cols.size()) + " cols";
    if (v.shown() != v.src->rows()) out += " (" + std::to_string(v.shown()) + " shown)";
    if (const std::string k = v.src->kind(); !k.empty()) out += " " + k;
    out += " | cursor " + std::to_string(v.row + 1) + "," + std::to_string(v.col + 1);
    if (v.sort_col >= 0) out += " | sorted " + v.cols[static_cast<size_t>(v.sort_col)].name + (v.sort_asc ? " up" : " down");
    for (const TableFilter& f : v.filters) out += " | filter " + v.cols[f.col].name + " " + f.text;
    out += " | cols";
    for (const u32 c : v.col_of) out += " " + v.cols[c].name + type_mark(v.cols[c].type);
    out += " | rows";
    std::vector<std::string> cells;
    for (u32 i = 0; i < v.data_rows() && v.top + i < v.shown() && i < 5; ++i) {
        const u64 sr = v.source_row(v.top + i);
        v.src->row(sr, cells);
        out += " " + std::to_string(sr + 1) + ":";
        for (size_t k = 0; k < v.col_of.size(); ++k) out += (k ? "," : "") + one_line(v.col_of[k] < cells.size() ? cells[v.col_of[k]] : std::string());
    }
    if (!v.message.empty()) out += " | " + v.message;
    return out;
}

std::string TableTabs::dump_more(const TableView* v, std::string_view what) const {
    if (!v) return "no table tab";
    if (what == "clip") return "copied: " + one_line(v->clip);
    if (what == "opened") return "opened: " + (v->opened.empty() ? std::string("nothing") : v->opened);
    if (what == "info") {
        if (!v->stats) return "no figures";
        const TableStats& s = *v->stats;
        std::string out = v->cols[s.col].name + ": rows " + std::to_string(s.count) + " empty " + std::to_string(s.nulls) + " distinct " + std::to_string(s.distinct) + (s.distinct_more ? "+" : "");
        if (s.numeric && !s.bins.empty()) {
            out += " least " + figure(s.min) + " most " + figure(s.max) + " mean " + figure(s.mean) + " spread " + figure(s.sd) + " bins";
            for (const u64 b : s.bins) out += " " + std::to_string(b);
        } else if (!s.numeric) {
            out += " shortest " + s.shortest + " longest " + s.longest;
        }
        return out;
    }
    return "no such dump: " + std::string(what);
}

}  // namespace blit
