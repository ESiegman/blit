// libFuzzer: a query in a note (notequery.hpp) read and answered, and the
// front matter it goes by (noteprops.hpp). Every query is run or its mistake
// is in a line and at the columns the block has; a property's bytes are in
// its note, and one put in is there when the note is read again.
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "fsio.hpp"
#include "fuzzy.hpp"
#include "notemd.hpp"
#include "noteprops.hpp"
#include "notequery.hpp"
#include "strutil.hpp"

// What the notes' links, folders and embeds (notelinks.cpp, notefolders.cpp,
// noteembed.cpp) ask for, which no query reaches: names completed, folders
// made, files read.
namespace blit {
std::vector<FuzzyTerm> plain_terms(std::string_view) { return {}; }
int fuzzy_score(const FuzzyTerm&, std::string_view, std::vector<u32>*) { return -1; }
int fs_kind(const std::string&) { return 0; }
bool fs_read_whole(const std::string&, std::string*, std::string*, u64, std::stop_token, i64*) { return false; }
}  // namespace blit

namespace {

void must(bool ok) {
    if (!ok) std::abort();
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

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > (32u << 10)) return 0;
    // (the query, then a line of ===, then a note)
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    const size_t at = all.find("\n===\n");
    const std::string_view block = all.substr(0, at);
    const std::string_view note = at == std::string_view::npos ? std::string_view() : all.substr(at + 5);
    front(note);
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
    const blit::NoteQueryAnswer a = blit::note_query_run(q, d);
    must(a.rows.size() <= a.total);
    for (const blit::NoteQueryAnswer::Row& r : a.rows) must(r.cells.size() == a.columns.size());
    (void)blit::note_query_markdown(a, block, d.folders, d.today, true);
    return 0;
}
