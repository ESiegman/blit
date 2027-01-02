#pragma once
// DocsAccess: documentation: the Docs tab (DevDocs, Dash's and Zeal's
// docsets, the document library), Markdown read as text and shown, its
// outline.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Doc;
struct TableRows;
struct ThemeColors;

// The rows of each table in a page of the Docs tab, in the page's order:
// Enter on a table there opens it in the table tab (rowtable.hpp).
using PageTables = std::shared_ptr<const std::vector<TableRows>>;

// Markdown made easy to read as text (appdocs.cpp).
std::string docs_markdown(std::string_view md);

// The Markdown preview's inks for a theme (appmarkdown.cpp).
void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);

class DocsAccess {
public:
    virtual ~DocsAccess() = default;

    // A page of Markdown open in a tab made again (unfocused; not opened if it
    // is not open).
    virtual void docs_replace(const std::string& title, std::string markdown, PageTables tables = {}) = 0;

    // The Markdown file in front shown rendered.
    virtual void markdown_view() = 0;

    // The file in front's Markdown or notebook view, beside it (keep_keys: the
    // split with the keyboard kept as it was).
    virtual void md_view_beside(bool keep_keys) = 0;

    // The Docs tab's (appdocs.hpp): a document given a language as the status
    // bar gives one, in its own split, its view there back at its top if it is
    // in front (a new page in it); a link of the document library's opened
    // (DOCID#page=N; false: it is not one); a DevDocs set's page opened, a
    // name looked up in the sets named (false: none has it), and in Dash's
    // and Zeal's docsets; a name's value in a notebook's kernel shown as its help
    // (false: none there).
    virtual void page_language(Doc& d, const std::string& lang) = 0;
    virtual bool library_link(const std::string& url) = 0;
    virtual void results_link(const std::string& page, const std::string& link) = 0;  // (an FPGA build's results': fpga:)
    virtual bool devdocs_open(const std::string& slug, const std::string& path) = 0;
    virtual bool devdocs_lookup(const std::vector<std::string>& slugs, const std::string& name) = 0;
    virtual bool docset_lookup(const std::string& name) = 0;
    virtual bool nb_help_value(Doc& d, const std::string& expr) = 0;

    // The Docs tab's lookups, a hover in it, a link opened there, the Markdown
    // outline.
    virtual bool docs_lookup(u64 off) = 0;
    virtual void docs_from_hover(const std::string& word, const std::string& markdown) = 0;
    virtual bool markdown_outline() = 0;
    virtual bool doc_library_link(const std::string& word) = 0;
    virtual void open_named(std::string name) = 0;
};

}  // namespace blit
