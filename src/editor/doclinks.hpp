#pragma once
// Links in Markdown and HTML once files were moved or renamed: the relative
// links and pictures in a project's documents that named them, and those the
// moved documents have themselves, changed to name what they named before. The kinds of document are a table
// (Markdown, with the HTML in it, and HTML): one more is a row there.
// Pure: what is where is asked of the caller, as headermove.hpp does for
// #includes. ([[links]] between notes are notelinks.hpp's.)
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "headermove.hpp"

namespace blit {

// Whether files of this name are documents whose links are read here, and
// the names they have, as globs for a search ("*.md").
bool links_others(std::string_view path);
std::vector<std::string> doc_link_globs();

// A link's target in a document's text, without its ?query and #heading.
struct DocLink {
    u64 start = 0, end = 0;
    std::string target;   // as written
    bool angled = false;  // (Markdown's between < and >)
    bool operator==(const DocLink&) const = default;
};
// Those that name files, in the order of the text: none in code or
// comments, no web address, no place in the same document.
std::vector<DocLink> doc_links(std::string_view text, std::string_view path);

struct DocLinkMove {
    const FileMoves& moves;
    std::string root;  // the project's folder: where a link from "/" starts ("": such links are left alone)
    std::function<bool(const std::string& path)> there;  // whether a file or a folder is there now
};
// The edits to the text of the document now at `path`: each link that named
// something before the moves which is elsewhere now, or elsewhere as seen
// from where the document is, written so that it names it again (from "/"
// where it was; "./" kept). One whose file is not to be found is left alone.
std::vector<IncludeEdit> doc_link_edits(std::string_view text, const std::string& path, const DocLinkMove& how);

}  // namespace blit
