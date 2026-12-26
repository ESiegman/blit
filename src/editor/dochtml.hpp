#pragma once
// A Markdown document as one HTML file (dochtml.cpp): the same text the
// preview draws and docpdf.hpp sets on pages, with everything it shows in
// the file itself: its style, its pictures, its diagrams and formulas as
// shapes. It has no scripts, and takes nothing from the web to be shown.
//
// HTML in the text comes through as the elements that say how text is laid
// out (a table, <details>), without what they carry: nothing in a document
// can make the page do something.
#include <functional>
#include <map>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "markdown.hpp"

namespace blit {

class DiagramFont;

struct DocHtmlLook {
    std::function<bool(const std::string& src, std::string* bytes, std::string* mime)> picture;  // a picture as a browser takes it
    MdCodeFn colour;                    // code blocks' colours (as the preview's)
    const DiagramFont* font = nullptr;  // diagrams' (null: their text is shown)
    i64 today = INT64_MIN;              // (diagram.hpp's kDiagramNoDay)
    std::stop_token stop;
    bool title = true;                  // the title block (title, author and date of the front matter)
    std::string name;                   // the page's title, where the text has none
    std::string family;                 // the typeface ("": the system's)
    std::string css;                    // more style, after blit's own
    std::string header, footer;         // over and under the text (docpdf.hpp's doc_edge; what says a page's number is left out)
    std::string page;                   // a page to put it into: {{body}}, {{style}}, {{contents}}, {{title}} and `values` ("": blit's own)
    std::map<std::string, std::string, std::less<>> values;
};

struct DocHtmlMade {
    std::string bytes;
    std::vector<std::string> wrong;  // pictures not found, diagrams and formulas with a mistake, links to nowhere: each once
};
// False: stopped.
bool doc_html(std::string_view text, const DocHtmlLook& look, DocHtmlMade* out);

// The same of a page in parts, one under the other (a notebook's cells): each
// read as a document of its own, so that nothing left open in one reaches
// the next, but a link to a heading finds it in any of them (by the name
// Jupyter gives it too: "#The-title"); or HTML that is put in as it is.
struct DocHtmlPart {
    std::string text;  // Markdown
    std::string raw;   // or HTML (then `text` is not looked at)
    std::function<bool(const std::string& src, std::string* bytes, std::string* mime)> picture;  // asked before look.picture: this part's own
};
bool doc_html_parts(const std::vector<DocHtmlPart>& parts, const DocHtmlLook& look, DocHtmlMade* out);

// What says in such a file that blit wrote it: after its doctype.
inline constexpr std::string_view kDocHtmlMark = "<!-- Written by blit -->";

}  // namespace blit
