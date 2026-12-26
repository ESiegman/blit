// Text put into Markdown (mdtext.hpp), read back by blit's own reader
// (mdparse.hpp): it says itself, whatever is in it, and a link to a file's
// line has that file's path and that line, whatever the path has in it.
#include <cstdio>
#include <string>
#include <vector>

#include "mdparse.hpp"
#include "mdtext.hpp"
#include "uri.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

struct Read {
    std::string text, link;
    bool marked = false;  // bold, slanted, struck out, code: something its words did not ask for
};
static Read read(const std::vector<MdSpan>& spans) {
    Read r;
    for (const MdSpan& s : spans) {
        r.text += s.text;
        if (!s.link.empty()) r.link = s.link;
        r.marked = r.marked || s.style != 0 || s.tone != 0;
    }
    return r;
}
static Read paragraph(const std::string& md) {
    MdRefs refs;
    const std::vector<MdBlock> blocks = md_blocks(md, refs);
    std::vector<MdSpan> spans;
    if (blocks.size() == 1 && blocks[0].kind == MdBlock::kPara && blocks[0].text.size() == 1) md_inline(blocks[0].text[0], {}, refs, spans);
    else return {"not one paragraph", {}, false};
    return read(spans);
}
static Read cell(const std::string& md) {
    MdRefs refs;
    const std::vector<MdBlock> blocks = md_blocks("| a | b |\n|---|---|\n| " + md + " | end |\n", refs);
    if (blocks.size() != 1 || blocks[0].table.size() != 2 || blocks[0].table[1].size() != 2 || blocks[0].table[1][1] != "end") return {"not one cell", {}, false};
    std::vector<MdSpan> spans;
    md_inline(blocks[0].table[1][0], {}, refs, spans);
    return read(spans);
}

int main() {
    const std::string texts[] = {"plain words, and 1.5 (of 2)", "snake_case_name", "_start_", "*p = &x", "a|b", "operator||", "std::vector<int>", "[0]", "x[i][j]", "\\[a\\]", "\\(x\\)", "$HOME and $5",
                                 "~~gone~~", "a==b", "==mark==", "&amp; &#91;", "a && b", "# not a heading", "#include <x.h>", "#7", "> no quote", "- no list", "+ 1", "---", "4. no list", "4) nor this",
                                 "1999.", "`code`", "``", "see https://a.b/c_d", "www.a.b", "(www.a.b)", "![x](y)", "[x]: y", "[^1]", ": no definition", "@key", "<!-- x -->", "back\\slash", "^block", "\xC3\xA9_\xC3\xA9 \xE2\x86\x92"};
    for (const std::string& t : texts) {
        for (const bool in_words : {true, false}) {
            const Read p = paragraph(md_escape(t, in_words)), c = cell(md_escape(t, in_words));
            check("a paragraph: " + t, p.text + (p.marked || !p.link.empty() ? " (marked)" : ""), t);
            check("a cell: " + t, c.text + (c.marked || !c.link.empty() ? " (marked)" : ""), t);
        }
        check("a cell's code: " + t, cell(md_code_cell(t)).text, t);
        check("code: " + t, paragraph(md_code_span(t)).text, t);
    }
    check("only what would mean something", md_escape("a-b, c+d (e). f:g = h ~ i & j! 50%"), "a-b, c+d (e). f:g = h ~ i & j! 50%");
    check("lines as one", md_escape("a\nb\tc"), "a b c");
    check("no code of nothing", md_code_span("") + md_code_cell(""), "");
    check("Markdown in a cell keeps its marks", md_cell("**a** | `b|c`\nd"), "**a** \\| `b\\|c` d");

    // A path as its link's reader has it: up to the line, %XX read.
    for (const std::string path : {"/p/main.c", "/p/a b/c d.c", "/p/a (old)/b.c", "/p/a(b/c.c", "/p/a)b.c", "/p/50%/x%20y.c", "/p/c#L3/x.c", "/p/a?b.c", "/p/a<b>.c", "/p/a|b.c", "/p/a\\b.c", "/p/x_y_z/[1].c", "/p/\xC3\xA9.c"}) {
        for (const bool table : {false, true}) {
            const std::string md = md_file_link(path.substr(3), path, 12);
            const Read r = table ? cell(md) : paragraph(md);
            const size_t hash = r.link.find("#L");
            check((table ? "a link in a cell: " : "a link: ") + path, percent_decoded(r.link.substr(0, hash)) + " " + (hash == std::string::npos ? "" : r.link.substr(hash)) + " " + r.text, path + " #L12 " + path.substr(3) + ":12");
        }
        check("the file alone: " + path, percent_decoded(paragraph(md_line_link("here", path, 0)).link), path);
    }
    check("a plain path's link as it was always written", md_file_link("src/a.c", "/p/src/a.c", 3) + md_line_link("x", "/p/a b.c", 4), "[src/a.c:3](/p/src/a.c#L3)[x](</p/a b.c#L4>)");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("mdtext: all passed\n");
    return failed ? 1 : 0;
}
