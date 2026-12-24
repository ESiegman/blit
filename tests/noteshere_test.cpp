// The notes about a place (src/editor/noteshere.hpp): the names and the
// definition at a cursor in C++, SystemVerilog and VHDL, a file's tags in
// its comments, which links go to a file, a definition, a page or a
// heading, what counts as a note naming something, the index asked for all
// of it (notesdb.hpp), the list's rows, and the notes hidden.
#include "noteshere.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "blitstate.hpp"
#include "notelinks.hpp"
#include "statedb.hpp"

using namespace blit;
namespace fs = std::filesystem;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

std::string names(const NotePlace& p) {
    std::string out = p.within + " " + std::to_string(p.first) + "-" + std::to_string(p.last) + ":";
    for (const NotePlaceName& n : p.names) out += " " + n.text + (n.telling ? "" : "`");
    return out;
}

NotePlace at(const std::string& line, size_t col, const std::vector<NotePlaceScope>& around, const std::string& lang, u32 no = 9) {
    NotePlace p;
    p.path = "/w/src/lexer.cpp";
    p.rel = "src/lexer.cpp";
    p.line = no;
    note_place_code(&p, line, col, around, lang);
    return p;
}

void test_names() {
    check("a word, its method, its class; not the namespace", names(at("  if (rx_count) return;", 8, {{"blit", 3, 0, 99}, {"Lexer", 5, 2, 40}, {"next", 6, 8, 12}}, "cpp")), "next 8-12: rx_count next` Lexer");
    check("a method defined outside its class", names(at("x", 1, {{"Lexer::next_token", 12, 8, 12}}, "cpp")), "next_token 8-12: next_token Lexer");
    check("nothing around, nothing there", names(at("  ;", 1, {}, "cpp")), " 9-9:");
    check("a number is no name", names(at("  142;", 3, {}, "cpp")), " 9-9:");
    check("a SystemVerilog module", names(at("  assign tx = 1;", 10, {{"uart_rx", 2, 0, 30}, {"always_ff", 12, 8, 12}}, "systemverilog")), "uart_rx 0-30: tx` uart_rx");
    check("VHDL's capitals", std::to_string(at("x", 0, {}, "vhdl").any_case) + std::to_string(at("x", 0, {}, "cpp").any_case), "10");
}

void test_tags() {
    const auto tags = [](const std::string& text, const std::string& lang, bool note = false) {
        std::string out;
        for (const std::string& t : note_place_read(text, lang, note).tags) out += t + " ";
        return out;
    };
    check("in comments, not in code or strings", tags("#include <a>\n// #DMA and (#power/sleep)\nint a = 1; /* x#no #12 #dma */\nauto s = \"#str\"; // see\n", "cpp"), "dma power/sleep ");
    check("Python's comments start with one", tags("#print(x)\n# about #timing\nx = '#no'\n", "python"), "timing ");
    check("VHDL's", tags("-- #uart\nsignal a : bit;\n", "vhdl"), "uart ");
    check("plain text has none", tags("#a\n", "text"), "");
    check("a note's own", tags("---\ntags: [cs/pl]\n---\n# Head\nsee #Parsing\n", "markdown", true), "cs/pl parsing ");
}

// How a link in the note class/a.md goes to a place: 0, 1 the file, 2 the place.
std::string goes(const std::string& text, const NotePlace& p) {
    const NoteNames none({}, "/notes");
    const Note n = note_read(text);
    return n.links.empty() ? "no link" : std::to_string(note_link_here(n.links[0], "class/a.md", p, none));
}

void test_links() {
    const NotePlace p = at("x", 1, {{"next_token", 12, 8, 12}}, "cpp");
    const struct { const char *text, *want; } cases[] = {
        {"[lexer.cpp:10](/w/src/lexer.cpp#L10)", "2"},      // (as "Capture a note…" writes it)
        {"[x](/w/src/lexer.cpp#L9)", "2"},                 // (its first line)
        {"[x](/w/src/lexer.cpp#L13)", "2"},                // (and its last)
        {"[x](/w/src/lexer.cpp#L8)", "1"},
        {"[x](/w/src/lexer.cpp#L2-L9)", "2"},
        {"[x](/w/src/lexer.cpp#L2-5)", "1"},
        {"[x](/w/src/lexer.cpp)", "1"},
        {"[x](/w/src/lexer.cpp#next_token)", "2"},
        {"[x](/other/clone/src/lexer.cpp)", "1"},          // (the same project elsewhere)
        {"[x](/w/tests/lexer.cpp)", "0"},
        {"[x](src/lexer.cpp#L9)", "2"},
        {"[x](../../w/src/lexer.cpp)", "1"},
        {"[x](lexer.cpp)", "0"},                           // (one beside the note, that is)
        {"[[lexer.cpp]]", "1"},
        {"[[lexer.hpp]]", "0"},
        {"[x](https://a.org/w/src/lexer.cpp)", "0"},
    };
    for (const auto& c : cases) check(c.text, goes(c.text, p), c.want);
    NotePlace pdf;
    pdf.path = "/docs/RM0090 manual.pdf";
    pdf.page = 47;
    check("a page", goes("[x](../files/RM0090%20manual.pdf#page=47)", pdf), "2");
    check("a passage of it", goes("[x](RM0090%20manual.pdf#page=47&text=a,b)", pdf), "2");
    check("another page", goes("[[RM0090 manual.pdf#page=4]]", pdf), "1");
    check("another document", goes("[[RM0091 manual.pdf#page=47]]", pdf), "0");
}

std::string said(const std::string& text, const NotePlace& p, const std::string& path = "a.md") {
    const NoteNames none({}, "/notes");
    std::string out;
    for (const NoteReason& r : note_reasons(note_read(text), text, path, p, none)) {
        static const char* const kWhy[] = {"here", "file", "names", "namesfile", "tag"};
        out += std::string(out.empty() ? "" : " | ") + kWhy[static_cast<int>(r.why)] + (r.what.empty() ? "" : " " + r.what) + " " + std::to_string(r.line) + ":" + text.substr(r.from, r.to - r.from);
    }
    return out;
}

void test_reasons() {
    const NotePlace p = at("  count += 1;", 4, {{"Lexer", 5, 2, 40}, {"next_token", 6, 8, 12}}, "cpp");
    check("a name anywhere, a line once", said("The next_token loop.\nAnd next_token, next_token().\n", p), "names next_token 0:next_token | names next_token 1:next_token");
    check("as a whole word, as it is written", said("my_next_token next_tokens NEXT_TOKEN\n", p), "");
    check("in code too", said("```cpp\nlex.next_token();\n```\n", p), "names next_token 1:next_token");
    check("lines counted from the note's top", said("---\ndate: 2026-12-18\n---\n\nnext_token\n", p), "names next_token 4:next_token");
    check("a plain word only as code", said("They count. `count`, `count(x)`, `a count`\n\n`count()`\n", p), "names count 0:count | names count 2:count");
    check("a class by its capital", said("The Lexer reads. A lexer does.\n", p), "names Lexer 0:Lexer");
    check("the file, in either case", said("See Lexer.cpp.\n", p), "names Lexer 0:Lexer | namesfile 0:Lexer.cpp");
    check("a link's own words are no mention", said("[next_token](/w/src/lexer.cpp#L9), [x](next_token.md)\n", p), "here 0:[next_token](/w/src/lexer.cpp#L9)");
    check("the note's name, and another it goes by", said("---\naliases: [Lexer]\n---\n", p, "how next_token works.md"), "names next_token 0: | names Lexer 0:");
    NotePlace v = at("x", 0, {{"uart_rx", 2, 0, 30}}, "vhdl");
    v.path = "/w/rtl/uart_rx.vhd";
    check("VHDL's names in capitals", said("UART_RX samples.\n", v), "names uart_rx 0:UART_RX");
    NotePlace d;
    d.path = "/docs/RM0090.pdf";
    d.page = 2;
    check("a document without its ending", said("Table 3 of rm0090\n", d), "namesfile 0:rm0090");
}

// (Each written a second after the one before, as its file says.)
void write(const fs::path& p, const std::string& text) {
    static const fs::file_time_type start = fs::file_time_type::clock::now() - std::chrono::hours(1);
    static int n = 0;
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text;
    fs::last_write_time(p, start + std::chrono::seconds(++n));
}

std::string rows(const std::vector<NoteHere>& found, const NotePlace& p, const NoteHidden& hidden = {}, const std::set<std::string>& folded = {}) {
    std::string out;
    for (const NoteHereRow& r : note_here_rows(found, p, hidden, folded))
        out += std::string(out.empty() ? "" : " | ") + (r.kind == NoteHereRow::kSection ? "" : r.kind == NoteHereRow::kNote ? "- " : "-- ") + r.text + (r.count.empty() ? "" : " (" + r.count + ")");
    return out;
}

void test_index(const fs::path& top) {
    const std::string folder = (top / "notes").string();
    write(top / "notes/Lexer design.md", "#compilers\n\n[lexer.cpp:10](/w/src/lexer.cpp#L10) is slow.\nnext_token peeks.\n");
    write(top / "notes/Inbox.md", "- [lexer.cpp:90](/w/src/lexer.cpp#L90) again\n");
    write(top / "notes/Peeking.md", "Call next_token twice. #perf\n");
    write(top / "notes/COP 4020.md", "#compilers/parsing\n");
    write(top / "notes/Cooking.md", "Next, a token of thanks. #food\n");
    write(top / "notes/Speed.md", "#perf\n");
    std::string why;
    const std::unique_ptr<NotesDb> db = NotesDb::open(folder, (top / "i.db").string(), &why);
    NotesDb::Look look;
    if (!db || !db->scan(&look)) return check("the index", why + look.why, "");
    NotePlace p = at("x", 1, {{"next_token", 12, 8, 12}}, "cpp");
    p.tags = {"perf"};
    std::vector<NoteHere> found;
    check("asked", std::to_string(db->here(p, NoteNames({}, folder), &found)), "1");
    check("each under its strongest reason, and what else it has", rows(found, p),
          "Link to next_token (1) | - Lexer design | -- [lexer.cpp:10](/w/src/lexer.cpp#L10) is slow. | -- also names next_token | "
          "Link to lexer.cpp (1) | - Inbox | -- - [lexer.cpp:90](/w/src/lexer.cpp#L90) again | "
          "Name next_token (1) | - Peeking | -- Call next_token twice. #perf | -- also #perf | "
          "Share its tags (2) | - Speed | -- #perf | - COP 4020 | -- #compilers/parsing, as in Lexer design");
    check("hidden here, and everywhere; a section shut", rows(found, p, {{"Peeking.md", p.path}, {"Speed.md", ""}, {"Inbox.md", "/w/other.cpp"}}, {"0", kNotesHidden}),
          "Link to next_token (1) | Link to lexer.cpp (1) | - Inbox | -- - [lexer.cpp:90](/w/src/lexer.cpp#L90) again | "
          "Share its tags (1) | - COP 4020 | -- #compilers/parsing, as in Lexer design | Hidden (2) | - Peeking (for this file) | - Speed (everywhere)");
    // From a note: links to its heading, its own tags, itself left out.
    NotePlace n;
    n.path = folder + "/Speed.md", n.note = "Speed.md", n.tags = {"perf"};
    (void)db->here(n, NoteNames(db->notes(), folder), &found);
    check("a note's", rows(found, n), "Share its tags (1) | - Peeking | -- #perf");
    write(top / "notes/Links.md", "[[Speed]] and speed\n");
    (void)db->scan(&look);
    (void)db->here(n, NoteNames(db->notes(), folder), &found);
    check("a link to it and its name on one line", rows(found, n), "Link to Speed (1) | - Links | -- [[Speed]] and speed | -- also names Speed | Share its tags (1) | - Peeking | -- #perf");
    const bool ok = db->here(NotePlace(), NoteNames(), &found);
    check("nowhere", std::to_string(ok) + std::to_string(found.size()), "10");
}

void test_hidden(const fs::path& top) {
    std::string why;
    const std::unique_ptr<StateDb> db = StateDb::open((top / "state.db").string(), blit_state_schema(""), &why);
    if (!db) return check("blit's state", why, "");
    const auto all = [&](const std::string& folder) {
        std::string out;
        for (const auto& [note, file] : notes_hidden_read(*db, folder)) out += note + ">" + file + ";";
        return out;
    };
    for (const auto& [note, file] : {std::pair("a/x.md", "/w/one.c"), {"a/x.md", "/w/sub/two.c"}, {"y.md", ""}, {"y.md", ""}}) (void)notes_hidden_set(*db, "/n", note, file, true);
    (void)notes_hidden_set(*db, "/m", "a/x.md", "/w/one.c", true);
    check("kept, by folder", all("/n") + " " + all("/m"), "a/x.md>/w/one.c;a/x.md>/w/sub/two.c;y.md>; a/x.md>/w/one.c;");
    (void)notes_hidden_moved(*db, "/n", "/w/sub", "/w/lib");
    (void)notes_hidden_moved(*db, "/n", "/w/one", "/w/no");  // (one.c is not in it)
    (void)notes_hidden_moved(*db, "/n", "/n/a", "/n/b");
    check("a folder of files and one of notes renamed", all("/n") + " " + all("/m"), "b/x.md>/w/lib/two.c;b/x.md>/w/one.c;y.md>; a/x.md>/w/one.c;");
    (void)notes_hidden_set(*db, "/n", "y.md", "", false);
    check("shown again", all("/n"), "b/x.md>/w/lib/two.c;b/x.md>/w/one.c;");
    // Of several folders: each kept by its own, a note moved to another going with it.
    const NoteFolders two(std::vector<NoteFolder>{{"/n", "Notes", true, true, false, {}}, {"/m", "Papers", false, false, true, {}}});
    const auto both = [&] {
        std::string out;
        for (const auto& [note, file] : notes_hidden_read(*db, two)) out += note + ">" + file + ";";
        return out;
    };
    check("of two folders", both(), "Papers:a/x.md>/w/one.c;b/x.md>/w/lib/two.c;b/x.md>/w/one.c;");
    (void)notes_hidden_moved(*db, two, "/n/b/x.md", "/m/c/x.md");
    (void)notes_hidden_set(*db, two, "Papers:a/x.md", "/w/one.c", false);
    check("moved to the other, and one shown again", both(), "Papers:c/x.md>/w/lib/two.c;Papers:c/x.md>/w/one.c;");
    check("alone, as it is from there", all("/n") + " " + all("/m"), " c/x.md>/w/lib/two.c;c/x.md>/w/one.c;");
}

}  // namespace

int main() {
    const char* tmp = std::getenv("TMPDIR");
    const fs::path top = fs::path(tmp && *tmp ? tmp : "/tmp") / ("noteshere-" + std::to_string(static_cast<unsigned long>(now_ns())));
    fs::create_directories(top);
    test_names();
    test_tags();
    test_links();
    test_reasons();
    test_index(top);
    test_hidden(top);
    std::error_code ec;
    fs::remove_all(top, ec);
    if (!failures) std::printf("noteshere ok\n");
    return failures != 0;
}
