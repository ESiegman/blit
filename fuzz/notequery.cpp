// libFuzzer: a query in a note (notequery.hpp) read and answered, and the
// front matter it goes by (noteprops.hpp). Every query is run or its mistake
// is in a line and at the columns the block has; a property's bytes are in
// its note, and one put in is there when the note is read again; a heading's
// too (noteoutline.hpp). Worked in as a table (noteview.hpp), a query is
// still one, and a cell changed says what was put in it.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include "fsio.hpp"
#include "fuzzy.hpp"
#include "notemd.hpp"
#include "noteoutline.hpp"
#include "noteprops.hpp"
#include "notequery.hpp"
#include "notetasks.hpp"
#include "noteview.hpp"
#include "strutil.hpp"

// What the notes' links, folders and embeds (notelinks.cpp, notefolders.cpp,
// noteembed.cpp) ask for, which no query reaches: names completed, folders
// made, files read.
namespace blit {
std::vector<FuzzyTerm> plain_terms(std::string_view) { return {}; }
int fuzzy_score(const FuzzyTerm&, std::string_view, std::vector<u32>*) { return -1; }
int fs_kind(const std::string&, std::string*) { return 0; }
bool fs_read_whole(const std::string&, std::string*, std::string*, u64, std::stop_token, i64*) { return false; }
}  // namespace blit

namespace {

void must(bool ok, std::source_location at = std::source_location::current()) {
    if (ok) return;
    std::fprintf(stderr, "fuzz/notequery.cpp:%u: not so\n", static_cast<unsigned>(at.line()));
    std::abort();
}

std::string changed(std::string_view text, const blit::NotePropEdit& e) {
    must(e.from <= e.to && e.to <= text.size());
    return std::string(text.substr(0, e.from)) + e.put + std::string(text.substr(e.to));
}

const blit::NoteProp* named(const blit::Note& n, std::string_view name) {
    for (const blit::NoteProp& p : n.front.props)
        if (p.name == name) return &p;
    return nullptr;
}

void front(std::string_view text) {
    const blit::Note n = blit::note_read(text);
    uint32_t last = 0;
    for (const blit::NoteProp& p : n.front.props) {
        must(p.line >= last && p.line < p.end && p.end <= n.front.lines && p.from <= p.to && p.to <= text.size());
        last = p.end;
        for (const std::string& v : p.values) (void)blit::note_value(v);
    }
    for (const std::vector<std::string>& values : {std::vector<std::string>{"a: #b"}, std::vector<std::string>{"[[Groups]]", "2026-12-24"}}) {
        const std::string with = changed(text, blit::note_prop_put(text, "zz", values));
        const blit::Note now = blit::note_read(with);
        const blit::NoteProp* p = named(now, "zz");
        must(p && p->values == values);
        must(!named(blit::note_read(changed(with, blit::note_prop_drop(with, "zz"))), "zz"));
    }
}

const blit::NoteProp* named(const std::vector<blit::NoteProp>& props, std::string_view name) {
    for (const blit::NoteProp& p : props)
        if (p.name == name) return &p;
    return nullptr;
}

void outline(std::string_view text) {
    const std::vector<blit::NoteOutlineRow> rows = blit::note_outline(text);
    for (size_t k = 0; k < rows.size() && k < 8; ++k) {
        const std::vector<std::string> values{"a: #b"};
        // (Lines further in, under a list, are its last item's by Markdown.)
        if (text.contains("\n ") || text.contains("\n\t")) break;
        const std::string with = changed(text, blit::note_outline_put(text, rows[k], "zz", values));
        const std::vector<blit::NoteOutlineRow> now = blit::note_outline(with);
        must(now.size() == rows.size());
        const blit::NoteProp* const p = named(now[k].props, "zz");
        must(p && p->values == values);
        if (named(rows[k].props, "zz")) continue;
        must(now[k].props.size() == rows[k].props.size() + 1);
        must(!named(blit::note_outline(changed(with, blit::note_outline_drop(with, now[k], "zz")))[k].props, "zz"));
    }
}

blit::NoteQuery read(const std::string& block) {
    blit::NoteQuery q;
    blit::NoteQueryWrong wrong;
    must(blit::note_query_read(block, &q, &wrong));
    return q;
}

// Its lines changed as a table's are.
void view(std::string_view block, const blit::NoteQuery& q, std::string_view note) {
    const std::string_view typed = note.substr(0, note.find('\n'));
    blit::NoteQuery::Name by;
    by.said = by.key = "a, b";
    if (!q.show.empty()) by = q.show[0];
    const std::string sorted = blit::note_view_sorted(block, by, true);
    (void)read(sorted);
    const std::vector<blit::NoteQuery::Name> show = read(blit::note_view_columns(block, {by})).show;
    must(show.size() == 1 && blit::note_view_same(show[0], by));
    must(read(blit::note_view_fold(block, "x, y", true)).folded.size() >= 1);
    std::string why;
    const std::string test = blit::note_view_test(by, typed, &why);
    must(test.empty() == !why.empty());
    if (!test.empty()) (void)read(blit::note_view_where_add(block, test));
    // Kept among others, if a query at the end of them is one (no fence left open above it).
    const std::string more(note);
    const auto has = [](const std::vector<blit::NoteView>& all, std::string_view title) {
        for (const blit::NoteView& v : all)
            if (v.title == title) return true;
        return false;
    };
    if (has(blit::note_views(more + "\n\n```query\nnotes:\ntitle: probe\n```\n"), "probe")) must(has(blit::note_views(changed(note, blit::note_view_keep(note, "Zz", block))), "Zz"));
}

// Each cell of the note's rows given another value.
void cells(const blit::NoteQueryAnswer& a, std::string_view note, const blit::NotePropTypes& types) {
    size_t n = 0;
    for (const blit::NoteQueryAnswer::Row& r : a.rows) {
        if (r.place != "cs/Paxos.md" || ++n > 6) continue;
        for (const blit::NoteQuery::Name& c : a.columns) {
            const blit::NoteField f = blit::note_field(note, r, c, types);
            for (const char* typed : {"2026-01-02", "x y", ""}) {
                blit::NotePropEdit e;
                std::string why;
                if (!blit::note_field_put(note, r, f, c, typed, "2026-12-24", &e, &why)) {
                    must(!why.empty());
                    continue;
                }
                const std::string now = changed(note, e);
                if (f.where != blit::NoteField::kFront && f.where != blit::NoteField::kHeading) continue;
                const blit::NoteField is = blit::note_field(now, r, c, types);
                // (One said twice and taken out: the other is still there, perhaps with lines of its own.)
                const bool out = !*typed && now.size() < note.size();
                must(is.where == f.where || out);
                if (*typed) must(!is.values.empty());
                else must(is.values.empty() || out);
            }
        }
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (32u << 10)) return 0;
    // (the query, then a line of ===, then a note)
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    const size_t at = all.find("\n===\n");
    const std::string_view block = all.substr(0, at);
    const std::string_view note = at == std::string_view::npos ? std::string_view() : all.substr(at + 5);
    front(note);
    outline(note);
    std::vector<blit::NotePropMistake> mistakes;
    const blit::NotePropTypes types = blit::note_prop_types(note, &mistakes);

    uint32_t lines = 1;
    for (const char c : block) lines += c == '\n';
    blit::NoteQuery q;
    blit::NoteQueryWrong wrong;
    if (!blit::note_query_read(block, &q, &wrong)) {
        must(!wrong.said.empty() && wrong.line < lines && wrong.from <= wrong.to);
        return 0;
    }
    (void)blit::note_query_needs(q);
    blit::NoteQueryData d;
    d.today = "2026-12-24";
    d.in = "Here.md";
    d.types = {types};
    blit::NoteRecord one{.path = "cs/Paxos.md", .modified = 1, .tags = {{"paper", 1, true}}, .props = {}}, two{.path = "Plain.md", .modified = 2, .tags = {}, .props = {{"rating", {"4"}}, {"due", {"2026-01-02"}}}};
    for (const blit::NoteProp& p : blit::note_read(note).front.props) one.props.push_back({blit::str_lower(p.name), p.values});
    d.notes = {std::move(one), std::move(two)};
    d.any_column = q.show.size() % 2;
    if (q.outline) d.notes.pop_back(), d.outline = blit::note_outline(note);
    if (q.tasks) {
        std::vector<blit::NoteTaskIn> tasks;
        for (const blit::NoteTask& t : blit::note_read(note).tasks) tasks.push_back({"cs/Paxos.md", t});
        d.tasks = blit::note_todos(std::move(tasks), d.today, d.folders);
    }
    const blit::NoteQueryAnswer a = blit::note_query_run(q, d);
    must(a.rows.size() <= a.total);
    for (const blit::NoteQueryAnswer::Row& r : a.rows) must(r.cells.size() == a.columns.size());
    (void)blit::note_query_markdown(a, block, d.folders, d.today, true);
    view(block, q, note);
    cells(a, note, types);
    return 0;
}
