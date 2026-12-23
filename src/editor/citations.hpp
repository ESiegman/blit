#pragma once
// Citations in Markdown, as Pandoc writes them: [@knuth84], [see @a, p. 3;
// @b], @knuth84 in the sentence, [-@knuth84] without the names. Found in a
// text (not in its code, math or links), resolved against the entries of
// its .bib files (bibtex.hpp), and the text made again as plain Markdown
// with each citation written out as a link into a list of references at its
// end: what the preview (appmarkdown.cpp) and the PDF (docpdf.hpp) draw, so
// neither knows of citations. Pure functions of the text.
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bibtex.hpp"
#include "common.hpp"

namespace blit {

// A document's front matter (--- to --- at its top): its keys in small
// letters, each with its values (a list's, or the one).
using FrontMatter = std::map<std::string, std::vector<std::string>, std::less<>>;
FrontMatter front_matter(std::string_view text);

struct CiteItem {
    std::string key;
    std::string prefix, suffix;  // "see", "p. 3" (Markdown, as written)
    bool no_names = false;       // -@key
    u32 from = 0, to = 0;        // the @key's bytes in the text
};
struct Citation {
    std::vector<CiteItem> items;
    bool in_text = false;  // @key in the sentence, not in brackets
    u32 from = 0, to = 0;  // all of it
};
std::vector<Citation> citations_find(std::string_view text);

// The entries of a document's .bib files, by key.
struct CiteBook {
    std::vector<std::string> files;  // (their paths, which an entry's `file` counts in)
    std::vector<BibEntry> entries;
    std::map<std::string, u32, std::less<>> by_key;
    std::vector<std::string> wrong;  // what could not be read, a line each
    void add(const std::string& path, BibFile&& file);
    const BibEntry* find(std::string_view key) const;
};

struct CitedText {
    std::string text;
    std::vector<u32> lines;            // for each of its lines, the line of the source it is from
    std::vector<std::string> unknown;  // keys cited that no file has, each once
    u32 cited = 0;                     // how many entries its list has
    u32 line_of(u32 line) const { return lines.empty() ? line : lines[line < lines.size() ? line : lines.size() - 1]; }
};
// False: there is nothing to do (no citation of an entry there is, nor one
// in brackets), and the text is to be shown as it is. The list goes under
// the text's own last heading for it (References, Bibliography, Works
// cited, Literature) if nothing is under that yet, else at the end under
// one made for it.
bool citations_write(std::string_view text, const CiteBook& book, BibStyle style, CitedText* out);

// The name an entry goes by in links: "#" and this.
std::string cite_id(std::string_view key);

// The key being typed at byte `at` of a line: where it starts (after its
// @), and how much after `at` is the rest of it. False: none is.
bool cite_typing(std::string_view line, size_t at, size_t* from, size_t* tail);
// The entries that go with what is typed of a key: those whose key starts
// with it, then those that have it in their key, names or title.
std::vector<u32> cite_complete(const CiteBook& book, std::string_view typed, size_t most);

}  // namespace blit
