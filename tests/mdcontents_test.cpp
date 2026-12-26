// Tables of contents and links to headings in Markdown (mdcontents.hpp):
// where a new one goes, one brought up to date, and names as the preview
// gives them.
#include <cstdio>
#include <string>

#include "mdcontents.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// The text with its contents put in from a line, or why not.
static std::string put(const std::string& text, u64 line) {
    TextChange c;
    std::string why;
    return md_contents_change(text, line, &c, &why) ? apply_changes(text, {c}) : "(" + why + ")";
}

int main() {
    const std::string doc = "# Guide\n\nIntro.\n\n## Set up\n\n#### Deep `x_y`\n\n## Set up\n\n> ## Quoted\n\n```sh\n# no heading\n```\n\nLast\n----\n";
    const std::string list = "- [Set up](#set-up)\n  - [Deep x_y](#deep-x_y)\n- [Set up](#set-up-1)\n- [Last](#last)\n";
    std::string got;
    for (const MdHeading& h : md_headings(doc)) got += std::to_string(h.line) + ":" + std::to_string(h.level) + (h.nested ? "q" : "") + " " + h.name + "|";
    check("the headings", got, "0:1 guide|4:2 set-up|6:4 deep-x_y|8:2 set-up-1|10:2q quoted|16:2 last|");

    const std::string rest = doc.substr(8);
    const std::string made = "# Guide\n\n<!-- toc -->\n\n" + list + "\n<!-- tocstop -->\n" + rest;
    check("at the title: under it", put(doc, 0), made);
    check("on a blank line: there", put(doc, 1), made);
    check("in a paragraph: above it", put(doc, 2), "# Guide\n\n<!-- toc -->\n\n" + list + "\n<!-- tocstop -->\n\n" + doc.substr(9));
    check("written already", put(made, 9), "(The table of contents is up to date)");
    const std::string more = made + "\n## New *one*\n";
    check("a heading more: only the list changes", put(more, 0),
          "# Guide\n\n<!-- toc -->\n\n" + list + "- [New one](#new-one)\n\n<!-- tocstop -->\n" + rest + "\n## New *one*\n");
    check("in a code block: above it", put("a\n\n```\nx\n\ny\n```\n\n# B\n", 4), "a\n\n<!-- toc -->\n\n- [B](#b)\n\n<!-- tocstop -->\n\n```\nx\n\ny\n```\n\n# B\n");
    check("at an underlined title: under its line", put("Guide\n=====\n\n# B\n", 0), "Guide\n=====\n\n<!-- toc -->\n\n- [B](#b)\n\n<!-- tocstop -->\n\n# B\n");
    check("in the front matter: under the title after it", put("---\ntitle: x\n---\n# A\n## B\n", 0), "---\ntitle: x\n---\n# A\n\n<!-- toc -->\n\n- [B](#b)\n\n<!-- tocstop -->\n\n## B\n");
    check("only where it begins is said", put("<!-- TOC -->\n# B\n", 1), "<!-- TOC -->\n\n- [B](#b)\n\n<!-- tocstop -->\n\n# B\n");
    check("its marks in a code block are none", put("```\n<!-- toc -->\n```\n# A\n# B\n", 3), "```\n<!-- toc -->\n```\n# A\n\n<!-- toc -->\n\n- [B](#b)\n\n<!-- tocstop -->\n\n# B\n");
    check("lines that end in CR LF", put("# A\r\n\r\n## B\r\n", 0), "# A\r\n\r\n<!-- toc -->\r\n\r\n- [B](#b)\r\n\r\n<!-- tocstop -->\r\n\r\n## B\r\n");
    check("none below", put(doc, 17), "(There are no headings below here to list)");
    check("none at all", put("text\n", 0), "(There are no headings below here to list)");
    check("an empty text", put("", 0), "(There are no headings to list)");
    check("words that are marks, and a name that is none", put("# A\n## [x] * y\n## !!!\n## \xC3\x9C" "ber uns\n", 0),
          "# A\n\n<!-- toc -->\n\n- [&#91;x\\] \\* y](#x--y)\n- !!!\n- [\xC3\x9C" "ber uns](#\xC3\xBC" "ber-uns)\n\n<!-- tocstop -->\n\n## [x] * y\n## !!!\n## \xC3\x9C" "ber uns\n");

    check("a link to the heading a line is under", md_heading_link(doc, 9), "[Set up](#set-up-1)");
    check("a line of code is no heading", md_heading_link(doc, 13), "[Quoted](#quoted)");
    check("above the first heading", md_heading_link("text\n\n# A\n", 0), "");
    if (!failed) std::printf("mdcontents: all passed\n");
    return failed ? 1 : 0;
}
