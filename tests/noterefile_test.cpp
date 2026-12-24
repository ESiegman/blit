// A task or a section moved to another note (src/editor/noterefile.hpp):
// what goes with it, where it is put, and every link to it, in it and to
// what it left, with the [ref]: and [^1]: lines it uses.
#include "noterefile.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include "notesdb.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

using Notes = std::map<std::string, std::string>;

// The notes once what is on a line of `from` has gone to `to`, under a
// heading ("" none): those changed, "== path\n" before each; `lost` and all.
std::string moved(const Notes& notes, const std::string& from, u32 line, const std::string& to, const std::string& under = {}, bool section = false, std::string* where = nullptr, const NoteFolders& folders = "/n") {
    std::vector<NoteInfo> all;
    for (const auto& [path, text] : notes) {
        NoteInfo n;
        n.path = path;
        n.aliases = note_read(text).front.aliases;
        all.push_back(std::move(n));
    }
    const std::string& a = notes.at(from);
    const NotePiece piece = note_piece(a, line, section);
    if (!piece.why.empty()) return "not a piece: " + piece.why;
    i64 at = -1;
    if (!under.empty())
        for (const NoteUnder& u : note_unders(notes.at(to)))
            if (u.name == under) at = u.line;
    const NoteRefiled r = note_refile(piece, from, to, at, notes, NoteNames(all, folders), {[](const std::string& p) { return p == "math/pic.png" || p == "attachments/a.png" || p == "math/x.pdf"; }});
    if (!r.why.empty()) return "cannot: " + r.why;
    std::string out;
    for (const NoteTextEdits& n : r.notes) {
        const std::string text = note_edited(notes.at(n.path), n.edits);
        out += "== " + n.path + "\n" + text;
        if (n.path != to || !where) continue;
        size_t s = 0;
        for (u32 k = 0; k < r.line; ++k) s = text.find('\n', s) + 1;
        *where = text.substr(s, text.find('\n', s) - s);
    }
    return out + (r.links ? "links " + std::to_string(r.links) : "") + (r.lost ? " lost " + std::to_string(r.lost) : "") + (r.shut ? " shut " + std::to_string(r.shut) : "");
}

void test_piece() {
    const std::string text = "---\ntags: a\n---\n# T\n\n- [ ] one\n  more of it\n\n  - [ ] under\n- [ ] two\n\n## S\n\ntext\n\n### Sub\n\nx\n\n## Next\n";
    const auto piece = [&](u32 line, bool section = false) {
        const NotePiece p = note_piece(text, line, section);
        return p.why.empty() ? p.name + "|" + text.substr(p.from, p.to - p.from) : p.why.substr(0, 20);
    };
    check("a task with what is under it", piece(5), "one|- [ ] one\n  more of it\n\n  - [ ] under\n");
    check("the one under it alone", piece(8), "under|  - [ ] under\n");
    check("the last", piece(9), "two|- [ ] two\n");
    check("a section, from a line in it", piece(13), "S|## S\n\ntext\n\n### Sub\n\nx\n\n");
    check("a smaller one", piece(17), "Sub|### Sub\n\nx\n\n");
    check("a task's section", piece(5, true).substr(0, 5), "That ");
    check("nothing over it", note_piece("text\n\n# H\n", 0).why.substr(0, 14), "Put the cursor");
    check("in a quote", note_piece("> - [ ] a\n", 0).why.substr(0, 17), "A task in a quote");
}

void test_put() {
    std::string where;
    check("after what is under the title", moved({{"a.md", "- [ ] x\n"}, {"b.md", "# B\n\n- [ ] y\n\n## C\n"}}, "a.md", 0, "b.md", "", false, &where), "== a.md\n== b.md\n# B\n\n- [ ] y\n- [ ] x\n\n## C\n");
    check("its line", where, "- [ ] x");
    check("under a heading with nothing", moved({{"a.md", "- [ ] x\n"}, {"b.md", "# B\n\n## C\n## D\n"}}, "a.md", 0, "b.md", "C", false, &where), "== a.md\n== b.md\n# B\n\n## C\n\n- [ ] x\n\n## D\n");
    check("its line there", where, "- [ ] x");
    check("after text, a line between", moved({{"a.md", "- [ ] x\n"}, {"b.md", "text"}}, "a.md", 0, "b.md"), "== a.md\n== b.md\ntext\n\n- [ ] x\n");
    check("one from under another comes out", moved({{"a.md", "- [ ] p\n    - [ ] x\n      - deep\n- [ ] q\n"}, {"b.md", ""}}, "a.md", 1, "b.md"), "== a.md\n- [ ] p\n- [ ] q\n== b.md\n- [ ] x\n  - deep\n");
    check("no two empty lines left", moved({{"a.md", "text\n\n- [ ] x\n\nmore\n"}, {"b.md", ""}}, "a.md", 2, "b.md"), "== a.md\ntext\n\nmore\n== b.md\n- [ ] x\n");
    check("a section, its headings as far in as they go", moved({{"a.md", "# A\n\n## S\n\nt\n\n### U\n\n## Z\n"}, {"b.md", "# B\n\n## C\n\nc\n\n## D\n"}}, "a.md", 2, "b.md", "C", false, &where),
          "== a.md\n# A\n\n## Z\n== b.md\n# B\n\n## C\n\nc\n\n### S\n\nt\n\n#### U\n\n## D\n");
    check("its line, the section's", where, "### S");
    check("underlined headings", moved({{"a.md", "A\n=\n\nS\n---\n\nt\n"}, {"b.md", "# B\n\n## C\n"}}, "a.md", 3, "b.md", "C"), "== a.md\nA\n=\n== b.md\n# B\n\n## C\n\n### S\n\nt\n");
    check("at the note's end", moved({{"a.md", "x\n\n### S\nt\n"}, {"b.md", "# B\n\n## C\n"}}, "a.md", 2, "b.md"), "== a.md\nx\n== b.md\n# B\n\n## C\n\n## S\nt\n");
    check("in its own note", moved({{"a.md", "# A\n\n- [ ] x\n\n## C\n\nc\n"}}, "a.md", 2, "a.md", "C", false, &where), "== a.md\n# A\n\n## C\n\nc\n\n- [ ] x\n");
    check("its line in its own note", where, "- [ ] x");
    check("further up", moved({{"a.md", "# A\n\n## C\n\n## D\n\n- [ ] x\n"}}, "a.md", 6, "a.md", "C"), "== a.md\n# A\n\n## C\n\n- [ ] x\n\n## D\n");
    check("where it is", moved({{"a.md", "# A\n\n- [ ] x\n"}}, "a.md", 2, "a.md", "A"), "cannot: It is there already");
    check("not into a cell left open", moved({{"a.md", "- [ ] x\n"}, {"b.md", "```python\nx = 1\n"}}, "a.md", 0, "b.md").substr(0, 22), "cannot: It cannot go t");
}

void test_links() {
    const Notes notes = {
        {"a.md", "# A\n\nSee [[#S]] and [[#Rest]].\n\n## S\n\nBack to [[#Rest]], [[#U]], [[a]], [[math/g#G|g]], [r](math/g.md), ![[pic.png]], ![p](math/pic.png)\n\n### U\n\n## Rest\n"},
        {"math/g.md", "# G\n\n[[a#S]], ![[a#U]], [s](../a.md#s), [[a]], [[a#Rest]], [[#S]]\n"},
        {"o.md", "[[A#S|the part]] `[[a#S]]`\n"},
        {"n.md", "[[g]]\n"},
    };
    check("to it, in it, and what it left", moved(notes, "a.md", 4, "math/g.md"),
          "== a.md\n# A\n\nSee [[g#S]] and [[#Rest]].\n\n## Rest\n"
          "== math/g.md\n# G\n\n[[g#S]], ![[g#U]], [s](g.md#s), [[a]], [[a#Rest]], [[#S]]\n\n"
          "## S\n\nBack to [[a#Rest]], [[#U]], [[a]], [[math/g#G|g]], [r](math/g.md), ![[pic.png]], ![p](pic.png)\n\n### U\n"
          "== o.md\n[[g#S|the part]] `[[a#S]]`\n"
          "links 7");
    check("a name another has: its path", moved({{"a.md", "x\n\n## S\n"}, {"x/b.md", ""}, {"y/b.md", ""}, {"o.md", "[[a#S]]\n"}}, "a.md", 2, "x/b.md"), "== a.md\nx\n== x/b.md\n## S\n== o.md\n[[x/b#S]]\nlinks 1");
    check("a name [[ ]] cannot say", moved({{"a.md", "x\n\n## S t\n"}, {"C# b.md", ""}, {"o.md", "[[a#S t]]\n"}}, "a.md", 2, "C# b.md"), "== a.md\nx\n== C# b.md\n## S t\n== o.md\n[C# b](C%23%20b.md#S%20t)\nlinks 1");
    check("a heading of its name there first", moved({{"a.md", "x\n\n## S\n"}, {"b.md", "# B\n\n## S\n"}, {"o.md", "[[a#S]]\n"}}, "a.md", 2, "b.md"), "== a.md\nx\n== b.md\n# B\n\n## S\n\n## S\n== o.md\n[[b#S]]\nlinks 1 lost 1");
    check("out of its folder", moved({{"math/g.md", "# G\n\n- [ ] [h](h.md) [[#G]] ![](pic.png)\n"}, {"math/h.md", ""}, {"a.md", ""}}, "math/g.md", 2, "a.md"), "== math/g.md\n# G\n== a.md\n- [ ] [h](math/h.md) [[g#G]] ![](math/pic.png)\nlinks 3");
    check("a task's own", moved({{"a.md", "# A\n\n- [ ] Read [[#A]] and [x](math/x.pdf)\n"}, {"math/g.md", ""}}, "a.md", 2, "math/g.md"), "== a.md\n# A\n== math/g.md\n- [ ] Read [[a#A]] and [x](x.pdf)\nlinks 2");
}

// To a note of another folder: what it links to is named with its folder, and
// what linked to it finds it there, but from a folder that may not link out.
void test_folders() {
    const auto two = [](bool links) { return NoteFolders(std::vector<NoteFolder>{{"/n", "Notes", true, true, false, {}}, {"/p", "Papers", true, links, true, {}}}); };
    const Notes notes = {
        {"a.md", "# A\n\n## S\n\n[[o]], [[Papers:G]], [[#S]] ![](math/pic.png)\n"},
        {"o.md", "[[a#S|the part]]\n"},
        {"Papers:G.md", "# G\n\n[[Notes:a#S]]\n"},
    };
    const std::string kept = "== a.md\n# A\n== o.md\n[[Papers:G#S|the part]]\n";
    const std::string gone = "== Papers:G.md\n# G\n\n[[G#S]]\n\n## S\n\n[[Notes:o]], [[Papers:G]], [[#S]] ![](../n/math/pic.png)\n";
    std::string got = moved(notes, "a.md", 2, "Papers:G.md", {}, false, nullptr, two(true));
    check("to another folder", got.substr(0, got.rfind('\n') + 1), kept.substr(0, kept.find("== o.md")) + gone + kept.substr(kept.find("== o.md")));
    got = moved(notes, "a.md", 2, "Papers:G.md", {}, false, nullptr, two(false));
    check("one that may not link: said how many go nowhere", got.substr(got.rfind('\n') + 1).contains("shut") ? "said" : got, "said");
    const Notes back = {{"a.md", "# A\n"}, {"Papers:G.md", "# G\n\n- [ ] Do [[L]] and [[Notes:a]]\n"}, {"Papers:L.md", "[[G]]\n"}};
    got = moved(back, "Papers:G.md", 2, "a.md", {}, false, nullptr, two(false));
    check("and home", got.substr(0, got.rfind('\n') + 1), "== Papers:G.md\n# G\n== a.md\n# A\n\n- [ ] Do [[Papers:L]] and [[Notes:a]]\n");
}

void test_defs() {
    check("a footnote and a reference go with it, those others use stay too",
          moved({{"a.md", "x [^1] [R]\n\n- [ ] Read [^1] [the book][r]\n\n[^1]: Note\n    more\n[r]: math/g.md\n"}, {"math/g.md", "# G\n"}}, "a.md", 2, "math/g.md"),
          "== a.md\nx [^1] [R]\n\n[^1]: Note\n    more\n[r]: math/g.md\n== math/g.md\n# G\n\n- [ ] Read [^1] [the book][r]\n\n[^1]: Note\n    more\n[r]: math/g.md\n");
    check("another name where one is taken", moved({{"a.md", "- [ ] Read [^1] and [r]\n\n[^1]: Mine\n[r]: https://x.y\n"}, {"b.md", "t [^1]\n\n[^1]: Theirs\n[r]: https://z\n"}}, "a.md", 0, "b.md"),
          "== a.md\n[^1]: Mine\n[r]: https://x.y\n== b.md\nt [^1]\n\n[^1]: Theirs\n[r]: https://z\n\n- [ ] Read [^1-2] and [r][r-2]\n\n[^1-2]: Mine\n[r-2]: https://x.y\n");
    check("one it has, that the rest uses", moved({{"a.md", "x [^1]\n\n## S\n\ny [^1]\n\n[^1]: Note\n"}, {"b.md", ""}}, "a.md", 2, "b.md"), "== a.md\nx [^1]\n\n[^1]: Note\n== b.md\n## S\n\ny [^1]\n\n[^1]: Note\n");
}

}  // namespace

int main() {
    test_piece();
    test_put();
    test_links();
    test_defs();
    test_folders();
    if (failures) return std::printf("%d failed\n", failures), 1;
    std::puts("noterefile: all passed");
    return 0;
}
