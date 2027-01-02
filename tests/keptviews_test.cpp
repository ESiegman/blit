// Tabs as they were left (keptviews.hpp): a view read back before it is
// written and after, by another that keeps the same kind, told apart by its
// file, its part and the kind of tab, taken away by an empty one, a failure
// to write said once; a state.db from before the table given it, what it had
// still there. A table's view (tablekept.hpp) and a trace's (tracekept.hpp)
// written and read again, for the same file and for one whose columns or
// tracks are others now.
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "blitstate.hpp"
#include "keptviews.hpp"
#include "scratch.hpp"
#include "statedb.hpp"
#include "tablekept.hpp"
#include "tracekept.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

std::string got(KeptViews& k, const std::string& file, const std::string& part = {}) {
    std::string text, why;
    const bool any = k.get(file, part, &text, &why);
    return !why.empty() ? "why: " + why : any ? text : "none";
}

void test_store(const std::string& dir) {
    {
        // A file as the blit before this one left it.
        StateSchema before = blit_state_schema({});
        std::erase_if(before.migrations, [](const StateMigration& m) { return m.version >= 9; });
        std::erase_if(before.caps, [](const StateCap& c) { return c.table == "tab_views"; });
        std::string why;
        const std::unique_ptr<StateDb> db = StateDb::open(dir + "/state.db", before, &why);
        check("the state from before opens", db ? "" : why, "");
        if (!db) return;
        (void)db->exec("INSERT INTO notes_hidden(folder, note, file) VALUES ('f', 'n', '')");
    }
    blit_state_use(dir + "/state.db", {});
    {
        KeptViews tables(KeptTab::kTable), traces(KeptTab::kTrace);
        check("none kept", got(tables, "/a.csv"), "none");
        tables.put("/a.csv", {}, "one");
        check("there at once, written or not", got(tables, "/a.csv"), "one");
        for (int i = 0; i < 100; ++i) tables.put("/a.csv", {}, "view " + std::to_string(i));
        tables.put("/a.csv", "sheet", "its sheet's");
        check("the newest", got(tables, "/a.csv"), "view 99");
        check("another kind of tab's: none", got(traces, "/a.csv"), "none");
        traces.put("/gone", {}, "x");
        traces.put("/gone", {}, "");
        check("taken away", got(traces, "/gone"), "none");
    }
    {
        KeptViews tables(KeptTab::kTable), traces(KeptTab::kTrace);
        check("written as the one before went", got(tables, "/a.csv"), "view 99");
        check("a part of the file", got(tables, "/a.csv", "sheet"), "its sheet's");
        check("another file", got(tables, "/b.csv"), "none");
        check("taken away, on the disk too", got(traces, "/gone"), "none");
        StateDb* const db = blit_state();
        check("what the state had", db && db->one("SELECT count(*) FROM notes_hidden").value_or(0).integer() == 1 ? "there" : "gone", "there");
        if (!db) return;
        (void)db->exec("DROP TABLE tab_views");
        check("no failure yet", tables.trouble(), "");
        tables.put("/a.csv", {}, "new");
        std::string why;
        for (int i = 0; i < 2000 && why.empty(); ++i) {
            why = tables.trouble();
            if (why.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check("a failure is said", why.find("tab_views") != std::string::npos ? "said" : why, "said");
        check("and once", tables.trouble(), "");
        check("one that cannot be read: why", got(tables, "/b.csv").substr(0, 4), "why:");
    }
    blit_state_use({}, {});
    KeptViews none(KeptTab::kTable);
    none.put("/a.csv", {}, "x");
}

class Columns final : public TableSource {
public:
    explicit Columns(const std::vector<std::string>& names) {
        for (const std::string& n : names) cols_.push_back({n, ColType::kText, 4});
    }
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return 0; }
    void row(u64, std::vector<std::string>& out) const override { out.assign(cols_.size(), {}); }

private:
    std::vector<TableColumn> cols_;
};

TableFilter filter(const Columns& of, u32 col, const std::string& typed) {
    TableFilter f;
    std::string why;
    if (!(col == TableFilter::kRows ? of.filter_read(typed, &f, &why) : TableFilter::parse(col, typed, &f, &why))) check("a filter", why, "");
    return f;
}

std::string said(const TableSource& of, const TableKept& k, const std::vector<std::string>& lost) {
    std::string out;
    for (const TableSortKey& s : k.sort) out += "sort " + std::to_string(s.col) + (s.asc ? " up; " : " down; ");
    for (const TableFilter& f : k.filters) out += "filter " + (f.col == TableFilter::kRows ? std::string("rows") : std::to_string(f.col)) + " " + f.text + "; ";
    for (size_t c = 0; c < of.columns().size(); ++c)
        if (k.hidden[c]) out += "hidden " + std::to_string(c) + "; ";
    for (const std::string& l : lost) out += "lost " + l + "; ";
    return out;
}

void test_table() {
    const Columns was({"name", "score", "city", "score"});
    TableKept k;
    k.hidden.assign(4, false);
    check("as the file is: nothing", table_kept_json(was.columns(), k), "");
    k.filters = {filter(was, 1, "> 3")};
    k.filters[0].kept = true;
    check("its feature's own filter: nothing", table_kept_json(was.columns(), k), "");
    k.sort = {{3, false}, {0, true}};
    k.filters = {filter(was, 1, "> 3"), filter(was, 2, "== \"Paris, \\\"FR\""), filter(was, TableFilter::kRows, "name = ada or city = Rome")};
    k.hidden[2] = true;
    const std::string text = table_kept_json(was.columns(), k);
    TableKept back;
    std::vector<std::string> lost;
    check("read", table_kept_parse(was, text, &back, &lost) ? "yes" : "no", "yes");
    check("the same again", said(was, back, lost), said(was, k, {}));
    check("and written the same", table_kept_json(was.columns(), back), text);
    // The columns moved, one gone, one new: each goes by its name.
    const Columns now({"new", "score", "name"});
    check("read for other columns", table_kept_parse(now, text, &back, &lost) ? "yes" : "no", "yes");
    check("what still fits", said(now, back, lost), "sort 2 up; filter 1 > 3; lost score; lost city; lost name = ada or city = Rome; ");
    const Columns only({"city"});
    (void)table_kept_parse(only, text, &back, &lost);
    check("the one column there is, hidden before: on show", back.hidden[0] ? "hidden" : "on show", "on show");
    for (const char* bad : {"", "[1]", "{", "{\"sort\":[]}", "{\"version\":2,\"sort\":[{\"col\":\"name\"}]}"})
        check("not one of this blit's", table_kept_parse(was, bad, &back, &lost) ? "read" : said(was, back, lost), "");
}

std::shared_ptr<const TraceIndex> trace(const std::vector<std::string>& threads, u64 length) {
    auto ix = std::make_shared<TraceIndex>();
    u32 first = 0;
    for (const char* group : {"app", "gpu"}) {
        const u32 g = ix->track(group, -1, TraceKind::kGroup);
        for (const std::string& name : threads) {
            const u32 t = ix->track(name, static_cast<i32>(g), TraceKind::kThread);
            ix->span(t, first++ ? 10 : 0, length, "call");
        }
    }
    (void)ix->finish();
    return ix;
}

std::string said(const TraceView& v, const std::vector<std::string>& names) {
    std::string out = trace_moment(v.t0) + " to " + trace_moment(v.t1) + ", at " + trace_moment(v.cursor);
    const auto flat = [&](u32 t) {
        std::string s = names[t];
        for (char& c : s)
            if (c == '\n') c = '/';
        return s;
    };
    if (v.line < v.lines.size()) out += " on " + flat(v.lines[v.line].track);
    for (const u32 t : v.folded) out += ", folded " + flat(t);
    for (const u32 t : v.hidden) out += ", hidden " + flat(t);
    for (u32 k = 0; k < 26; ++k)
        if (v.marked & (1u << k)) out += std::string(", ") + static_cast<char>('a' + k) + " " + trace_moment(v.marks[k]);
    if (v.last_mark >= 0) out += std::string(", last ") + static_cast<char>('a' + v.last_mark);
    return out;
}

void test_trace() {
    TraceView v;
    v.ix = trace({"main", "pool", "pool"}, 1'000'000);
    v.init();
    const std::vector<std::string> names = trace_track_names(*v.ix);
    check("a track by its groups, one of a name told from the next", names[3], "app\npool\n#2");
    const std::string plain = trace_kept_json(v, names);
    v.folded.insert(4);
    v.hidden.insert(3);
    v.build_lines();
    v.line = 2;
    v.show_window(200'000.25, 600'000);
    v.go_time(300'000);
    v.set_mark(1, 250'000);
    v.set_mark(25, 900'000);
    v.set_mark(0, 300'000);
    const std::string text = trace_kept_json(v, names), all = "200 \xC2\xB5s to 600 \xC2\xB5s, at 300 \xC2\xB5s on app/pool, folded gpu, hidden app/pool/#2, a 300 \xC2\xB5s, b 250 \xC2\xB5s, z 900 \xC2\xB5s, last a";
    TraceView w;
    w.ix = v.ix;
    w.init();
    u32 lost = 9;
    check("read", trace_kept_parse(w, names, text, &lost) ? "yes" : "no", "yes");
    check("the same again", said(w, names) + "; lost " + std::to_string(lost), all + "; lost 0");
    check("and written the same", trace_kept_json(w, names), text);
    // Recorded again: shorter, with fewer threads.
    TraceView s;
    s.ix = trace({"main", "pool"}, 500'000);
    s.init();
    const std::vector<std::string> fewer = trace_track_names(*s.ix);
    check("read for another recording", trace_kept_parse(s, fewer, text, &lost) ? "yes" : "no", "yes");
    check("what still fits", said(s, fewer) + "; lost " + std::to_string(lost), "150 \xC2\xB5s to 550 \xC2\xB5s, at 300 \xC2\xB5s on app/pool, folded gpu, a 300 \xC2\xB5s, b 250 \xC2\xB5s, last a; lost 2");
    // The whole of it on show stays the whole of it.
    s.init();
    (void)trace_kept_parse(s, fewer, plain, &lost);
    check("the whole trace", s.whole() ? "whole" : "not", "whole");
    const std::string before = said(s, fewer);
    for (const char* bad : {"", "{", "[]", "{\"cursor\":5}", "{\"version\":2,\"cursor\":5}"})
        check("not one of this blit's", trace_kept_parse(s, fewer, bad, &lost) ? "read" : said(s, fewer), before);
}

}  // namespace

int main() {
    std::string dir = scratch_name("blit-keptviews-XXXXXX");
    if (!::mkdtemp(dir.data())) return std::printf("no folder for the test\n"), 1;
    ::unsetenv("BLIT_STATE_DB");
    test_store(dir);
    test_table();
    test_trace();
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    if (!failed) std::printf("keptviews: ok\n");
    return failed != 0;
}
