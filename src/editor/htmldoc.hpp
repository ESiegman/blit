#pragma once
// The HTML reader: a documentation page's HTML (cppreference's, Sphinx's,
// Doxygen's, a man page's on man7.org, a notebook's text/html) parsed with
// lexbor (third_party/lexbor) and written as the Markdown the Docs tab
// shows: headings, paragraphs, lists, tables, code blocks (their language
// from the page's classes), links made whole from the page's address. The
// page's chrome is left out: its main part where it marks one (<main>,
// [role=main], <article>, Sphinx's div.body, MediaWiki's #mw-content-text,
// Doxygen's div.contents), and everywhere scripts, styles, navigation,
// headers and footers, sidebars, what is hidden, and Sphinx's ¶ links.
#include <string>
#include <string_view>

namespace blit {

struct HtmlDoc {
    std::string title;     // the page's <title> (its first heading where it has none)
    std::string markdown;  // what it says, as Markdown
};

HtmlDoc html_read(std::string_view html, const std::string& url);
// What was selected on a page and copied, as Markdown with no newline at its
// end: all of it, where html_read keeps a page's main part and leaves its
// headers, sidebars and forms out ("" where it says nothing).
std::string html_copied(std::string_view html);

// A link on a page at `base` made whole: http(s), file, a path from the
// page's folder, from the host's root, or a #fragment of the page itself.
std::string url_join(const std::string& base, std::string_view href);
// An address as [text](address) can hold it: its parentheses written %28 and
// %29 where they are not in pairs (its end is the first ")" that has no "(").
std::string link_address(std::string url);

}  // namespace blit
