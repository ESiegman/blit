// Literate code: blocks in blocks, files written out, edits brought back
// (src/editor/noteblocks.cpp, literate.cpp).
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "blitstate.hpp"
#include "literate.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got:  [%s]\n  want: [%s]\n", what, got.c_str(), want.c_str());
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string text(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}
static std::string written(const std::string& note, const std::string& file) {
    const Literate l = literate_read(note);
    const LitFile* f = l.file(file);
    if (!f) return "no such file";
    std::string out = f->code.text();
    for (const auto& w : f->code.wrong) out += "! " + std::to_string(w.line + 1) + ": " + w.what + "\n";
    return out;
}
// A file edited, its edits brought back: the note then, or why not.
static std::string back(const std::string& note, const std::string& file, const std::string& now, std::string* made = nullptr) {
    const LitBack b = literate_back(note, file, lit_lines(now));
    if (!b.why.empty()) return "! " + std::to_string(b.line + 1) + ": " + b.why;
    if (made) *made = text(b.file);
    return lit_edited(note, b.note);
}
static std::string swapped(std::string s, const std::string& a, const std::string& b) {
    const size_t at = s.find(a);
    if (at == std::string::npos) return "nothing to swap: " + a;
    return s.replace(at, a.size(), b);
}

static const std::string kNote =
    "# Lexer\n"
    "\n"
    "The loop:\n"
    "\n"
    "```cpp file=src/lexer.cpp\n"
    "int next() {\n"
    "    <<skip blanks>>\n"
    "    return *at++;\n"
    "}\n"
    "```\n"
    "\n"
    "Blanks go first:\n"
    "\n"
    "```cpp name=\"skip blanks\"\n"
    "while (*at == ' ')\n"
    "    ++at;\n"
    "```\n"
    "\n"
    "- And at the end:\n"
    "  ```cpp file=./src//lexer.cpp\n"
    "  // end\n"
    "  ```\n";
static const std::string kCode =
    "int next() {\n"
    "    while (*at == ' ')\n"
    "        ++at;\n"
    "    return *at++;\n"
    "}\n"
    "// end\n";

static void words() {
    const FenceWords w = fence_words("cpp file=src/a.cpp name=\"skip blanks\" uses=x,\"my data.csv\",x");
    check("the language", w.lang, "cpp");
    check("the file", w.file, "src/a.cpp");
    check("the name", w.name, "skip blanks");
    check("what it uses", w.uses.size() == 2 ? w.uses[0] + "|" + w.uses[1] : "", "x|my data.csv");
    check("as Pandoc has it", fence_words("{.python file=a.py}").file, "a.py");
    check("that it uses nothing", fence_words("sh uses=").says_uses && fence_words("sh uses=").uses.empty());
    check("one that says nothing", !fence_words("python").says_uses && !fence_words("python").literate());
    check("no language", fence_words("file=a.txt").lang + "," + fence_words("file=a.txt").file, ",a.txt");
}

static void out() {
    check("written out", written(kNote, "src/lexer.cpp"), kCode);
    check("no block of that name", written("```c file=a.c\nint a;\n<<b>>\n```\n", "a.c"), "int a;\n! 3: there is no block named b\n");
    check("a block in itself", written("```c file=a.c\n<<b>>\n```\n```c name=b\nx\n<<b>>\n```\n", "a.c"), "x\n! 6: the block b includes itself\n");
    check("two of a name, one after another", written("```c file=a.c\n<<b>>\n```\n```c name=b\n1\n```\n```c name=b\n2\n```\n", "a.c"), "1\n2\n");
    check("a line that is code", written("```c file=a.c\n  @<<b>>\n@@<<c>>\n@x\ncout <<b>> c;\n```\n", "a.c"), "  <<b>>\n@<<c>>\n@x\ncout <<b>> c;\n");
    check("empty lines have no blanks put in front", written("```c file=a.c\n    <<b>>\n```\n```c name=b\n1\n\n2\n```\n", "a.c"), "    1\n\n    2\n");
    check("a folder is no file", written("```c file=src/\nx\n```\n", "src"), "x\n! 1: \"src/\" is no file's name\n");
    check("in a quote", written("> ```c file=a.c\n> int a;\n>\n> int b;\n> ```\n", "a.c"), "int a;\n\nint b;\n");
    std::string twice;  // (each block has the next one twice: 2^60 lines)
    for (int k = 0; k < 60; ++k) twice += "```c name=n" + std::to_string(k) + "\n<<n" + std::to_string(k + 1) + ">>\n<<n" + std::to_string(k + 1) + ">>\n```\n";
    const std::string all = written("```c file=a.c\n<<n0>>\n```\n" + twice + "```c name=n60\nx\n```\n", "a.c");
    check("blocks that double without end are given up", all.find("! 1: what it includes is more than") != std::string::npos);
    std::string deep = "```c file=a.c\n<<n0>>\n```\n";
    for (int k = 0; k < 5000; ++k) deep += "```c name=n" + std::to_string(k) + "\n<<n" + std::to_string(k + 1) + ">>\n```\n";
    check("and those too deep in each other", written(deep, "a.c").find("blocks are in each other here") != std::string::npos);
}

static void brought_back() {
    std::string made;
    check("nothing edited, nothing changed", back(kNote, "src/lexer.cpp", kCode, &made), kNote);
    check("nor in the file", made, kCode);
    check("a line changed in a block that is in another", back(kNote, "src/lexer.cpp", swapped(kCode, "        ++at;", "        at += 1;")), swapped(kNote, "    ++at;", "    at += 1;"));
    check("a line after it, as far in", back(kNote, "src/lexer.cpp", swapped(kCode, "        ++at;\n", "        ++at;\n    line();\n")), swapped(kNote, "    ++at;\n", "    ++at;\nline();\n"));
    check("a line after it, less far in", back(kNote, "src/lexer.cpp", swapped(kCode, "        ++at;\n", "        ++at;\n  // so\n")), swapped(kNote, "<<skip blanks>>\n", "<<skip blanks>>\n  // so\n"));
    check("the same before it", back(kNote, "src/lexer.cpp", swapped(kCode, "    while", "  // so\n    while")), swapped(kNote, "    <<skip", "  // so\n    <<skip"));
    check("a line in a list's block", back(kNote, "src/lexer.cpp", swapped(kCode, "// end\n", "// end\n// more\n")), swapped(kNote, "  // end\n", "  // end\n  // more\n"));
    check("lines gone from two blocks", back(kNote, "src/lexer.cpp", swapped(kCode, "        ++at;\n    return *at++;\n", "")), swapped(swapped(kNote, "    ++at;\n", ""), "    return *at++;\n", ""));
    check("lines of two blocks changed at once", back(kNote, "src/lexer.cpp", swapped(kCode, "        ++at;\n    return *at++;\n", "        ++at, ++col;\n    // the next\n    return at[0];\n")),
          swapped(swapped(kNote, "    ++at;\n", "    ++at, ++col;\n// the next\n"), "    return *at++;\n", "    return at[0];\n"));
    check("all of it gone", back("```c file=a.c\nint a;\n```\n", "a.c", ""), "```c file=a.c\n```\n");
    check("and there again", back("```c file=a.c\n```\n", "a.c", "int a;\n"), "```c file=a.c\nint a;\n```\n");
    check("a line that would include a block", back("```c file=a.c\nx\n```\n", "a.c", "x\n  <<x>>\n@<<x>>\n"), "```c file=a.c\nx\n  @<<x>>\n@@<<x>>\n```\n");
    check("a line that would end the block", back("a\n\n```c file=a.c\nx\n```\n", "a.c", "x\n````\ny\n"), "a\n\n`````c file=a.c\nx\n````\ny\n`````\n");
    check("the same in a quote", back("> ```c file=a.c\n> x\n> ```\n", "a.c", "x\n\n```\n"), "> ````c file=a.c\n> x\n>\n> ```\n> ````\n");
    check("less far in than its block", back("```c file=a.c\n    <<b>>\n```\n```c name=b\n1\n2\n3\n```\n", "a.c", "    1\nx\n    3\n"), "! 2: it is indented less than the block it is in, which the note has further in");
    check("a note with CRLF ends", back("```c file=a.c\r\nx\r\n```\r\n", "a.c", "x\ny\n"), "```c file=a.c\r\nx\r\ny\r\n```\r\n");
    check("a file that ends in no line end", back(kNote, "src/lexer.cpp", kCode.substr(0, kCode.size() - 1)), kNote);

    // A block that is in it twice.
    const std::string twice = "```c file=a.c\n<<b>>\nmid\n  <<b>>\n```\n```c name=b\n1\n2\n```\n";
    check("changed in one place, it is in both", back(twice, "a.c", "1\n3\nmid\n  1\n  2\n", &made), swapped(twice, "2\n", "3\n"));
    check("and in the file", made, "1\n3\nmid\n  1\n  3\n");
    check("changed alike in both", back(twice, "a.c", "1\n3\nmid\n  1\n  3\n"), swapped(twice, "2\n", "3\n"));
    check("changed in two ways", back(twice, "a.c", "1\n3\nmid\n  1\n  4\n"), "! 4: the block b is in it more than once, and was changed in two ways");
}

static void states() {
    const std::vector<std::string> note = {"a", "b", "c", "d", "e"};
    const auto state = [&](const char* file, const char* kept) {
        const std::string f = file ? file : "", k = kept ? kept : "";
        return std::string(1, "smnfb"[static_cast<int>(literate_state(note, file ? &f : nullptr, kept ? &k : nullptr))]);
    };
    check("what has changed", state("a\nb\nc\nd\ne\n", nullptr) + state(nullptr, "a\n") + state("a\n", "a\n") + state("x\n", "a\nb\nc\nd\ne\n") + state("x\n", "y\n") + state("x\n", nullptr) + state("a\r\nb\r\nc\r\nd\r\ne", nullptr), "smnfbbs");
    u32 conflicts = 0;
    const std::string kept = "a\nB\nc\nd\nE\n";
    const auto merged = [&](const std::vector<std::string>& file, bool take_file) {
        const std::string out = text(literate_merge(&kept, note, file, take_file, &conflicts));
        return out + std::to_string(conflicts);
    };
    check("both sides' changes", merged({"A", "B", "c", "d", "E"}, true), "A\nb\nc\nd\ne\n0");
    check("the file's where both changed", merged({"a", "x", "c", "d", "E"}, true), "a\nx\nc\nd\ne\n1");
    check("the note's", merged({"a", "x", "c", "d", "E"}, false), "a\nb\nc\nd\ne\n1");
    check("line ends kept", lit_edited("a\r\nb\r\n", {{1, 2, {"c", "d"}}}), "a\r\nc\r\nd\r\n");
    check("after a last line with no end", lit_edited("a", {{1, 1, {"b"}}}), "a\nb\n");
}

static void places() {
    const Literate l = literate_read(kNote);
    const LitFile& f = *l.file("src/lexer.cpp");
    const auto at = [&](const std::string& now, u32 line) {
        const auto p = literate_place(kNote, f, lit_lines(now), line - 1);
        return p ? std::to_string(p->line + 1) + "," + std::to_string(p->shift) : "none";
    };
    check("where a line came from", at(kCode, 1) + " " + at(kCode, 3) + " " + at(kCode, 4) + " " + at(kCode, 6), "6,0 16,-4 8,0 21,2");
    check("past lines put in by hand", at("// mine\n" + kCode, 5), "8,0");
    check("one put in by hand", at(swapped(kCode, "    return", "    log();\n    return"), 4), "16,-4");
    check("past its end", at(kCode, 99), "21,2");
    const auto line = [&](const std::string& now, u32 note) {
        const auto k = literate_line(f, lit_lines(now), note - 1);
        return k ? std::to_string(*k + 1) : "none";
    };
    check("the file's line of a note's", line(kCode, 6) + line(kCode, 16) + line(kCode, 7) + line(kCode, 5) + line(kCode, 14) + line("\n" + kCode, 8), "132125");

    check("a path from the note's folder", literate_path("src/a.c", "/n/x", "", "/h"), "/n/x/src/a.c");
    check("up from it", literate_path("../a.c", "/n/x", "", "/h"), "/n/a.c");
    check("from the project the note is of", literate_path("src/a.c", "/n/x", "~/Dev/uart/", "/h"), "/h/Dev/uart/src/a.c");
    check("whole", literate_path("/t/a.c", "/n/x", "~/Dev", "/h") + literate_path("~/a.c", "/n", "", "/h"), "/t/a.c/h/a.c");
    check("the note's own project", literate_path("a.c", "/n/x", "../src", "/h"), "/n/src/a.c");
    check("on another machine", literate_path("a.c", "ssh://box/n", "", "/h") + " " + literate_path("/t/a.c", "ssh://box/n", "", "/h") + literate_path("~/a.c", "ssh://box/n", "", "/h"), "ssh://box/n/a.c ssh://box/t/a.c");
    check("no home known", literate_path("~/a.c", "/n", "", ""), "");
    check("the front matter's folder", literate_read("---\ncode: ~/Dev/uart\n---\n").base, "~/Dev/uart");
    check("inside", literate_inside("/n/x/a", "/n/x/") && !literate_inside("/n/xy/a", "/n/x") && !literate_inside("/n/x", "/n/x"));
}

// Any file made of random edits is brought back exactly, or said not to be.
static void at_random() {
    std::mt19937 rng(7);
    const auto r = [&](u32 n) { return static_cast<u32>(rng() % n); };
    int exact = 0, no = 0;
    for (int round = 0; round < 3000; ++round) {
        std::string note;
        const u32 names = 1 + r(4);
        const auto block = [&](const std::string& info, u32 next) {
            const std::string front = r(4) ? "" : r(2) ? "> " : "  ";
            note += "words\n\n" + front + "```c " + info + "\n";
            for (u32 k = r(6); k--;) {
                if (next < names && !r(3)) note += front + std::string(r(3) * 2, ' ') + "<<n" + std::to_string(next + r(names - next)) + ">>\n";
                else note += r(6) ? front + std::string(r(3) * 2, ' ') + "line" + std::to_string(r(20)) + "\n" : std::string(str_trim_right(front)) + "\n";
            }
            note += front + "```\n\n";
        };
        block("file=a.c", 0);
        for (u32 n = 0; n < names; ++n) block("name=n" + std::to_string(n), n + 1);
        if (!r(3)) block("file=a.c", 0);
        const std::string was = written(note, "a.c");
        check("round trip", back(note, "a.c", was), note);
        std::vector<std::string> lines = lit_lines(was);
        for (u32 k = 1 + r(4); k--;) {
            const u32 at = r(static_cast<u32>(lines.size()) + 1);
            const std::string fresh = std::string(r(4) * 2, ' ') + (r(9) ? "new" + std::to_string(r(9)) : r(2) ? "```" : "<<n0>>");
            if (r(3) == 0 || at == lines.size()) lines.insert(lines.begin() + at, fresh);
            else if (r(2)) lines.erase(lines.begin() + at);
            else lines[at] = fresh;
        }
        const LitBack b = literate_back(note, "a.c", lines);
        if (!b.why.empty()) {
            ++no;
            continue;
        }
        const std::string then = lit_edited(note, b.note);
        check("what it says the file is", written(then, "a.c"), text(b.file));
        if (lit_same(b.file, lines)) ++exact;
    }
    std::printf("at random: %d exact, %d not brought back\n", exact, no);
    check("most of them are", exact > 2000);
}

static void kept() {
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-literate-XXXXXX", why;
    if (!mkdtemp(dir.data())) return check("a folder", "none", "one");
    const auto db = StateDb::open(dir + "/state.db", blit_state_schema({}), &why);
    check("the state opens", why, "");
    if (!db) return;
    literate_keep(*db, "/p/src/a.c", {"/n/A.md", "x\n", ""});
    literate_keep(*db, "/p/src/a.c", {"/n/A.md", "y\n", "z\n"});
    literate_moved(*db, "/n", "/m");
    literate_moved(*db, "/p/src/a.c", "/p/src/b.c");
    const auto k = literate_kept(*db, "/p/src/b.c");
    check("kept, and moved with both", k ? k->note + " " + k->text : "none", "/m/A.md y\n");
    check("by its note alone", literate_note(*db, "/p/src/b.c") + literate_note(*db, "/p/src/a.c"), "/m/A.md");
    check("what the two agreed on", k ? k->agreed({"y"}) + k->agreed({"z"}) + k->agreed({"other"}) : "", "y\nz\ny\n");
    check("no longer under its old name", !literate_kept(*db, "/p/src/a.c"));
    note_ran_keep(*db, "/n/A.md", "12345678");
    note_ran_keep(*db, "/n/A.md", "12345678");
    literate_moved(*db, "/n/A.md", "/n/B.md");
    check("a run that gave nothing", text(note_ran(*db, "/n/B.md")), "12345678\n");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

int main() {
    words();
    out();
    brought_back();
    states();
    places();
    at_random();
    kept();
    if (!failed) std::puts("literate: ok");
    return failed ? 1 : 0;
}
