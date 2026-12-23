#pragma once
// BibTeX's .bib files, read (bibtex.cpp): each entry with its fields as
// text (TeX's accents and braces taken out, @string's names put in, what a
// crossref lends), its authors as names in parts, and what it is written as
// in a list of references. BibLaTeX's names for the fields (date,
// journaltitle, location) are known too. A pure function of the text: what
// is not an entry is a comment, as BibTeX has it, and an entry with a
// mistake in it is left out with its line said.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct BibName {
    std::string first, von, last, jr;  // "Ludwig", "van", "Beethoven", "Jr."
    // As a reference says it ("L. van Beethoven, Jr."), and as one sorted by
    // names does ("van Beethoven, L., Jr."); the name alone ("van Beethoven").
    std::string initials() const;
    std::string leading() const;
    std::string shown() const;
    std::string reversed() const;
};

struct BibEntry {
    std::string key, type;  // the type in small letters: "article"
    std::map<std::string, std::string, std::less<>> fields;  // by name in small letters, as text; a title's math as $...$
    std::vector<BibName> authors, editors;
    bool more_authors = false, more_editors = false;  // ("and others")
    u32 line = 0;  // in its file, from 0
    u32 file = 0;  // which of the files read (whoever reads several says)
    std::string_view field(std::string_view name) const;  // ("" none)
    std::string year() const;  // four digits, from year or date; "" none
    std::string url() const;   // its DOI's address, else its URL, else its arXiv page; "" none
};

struct BibFile {
    std::vector<BibEntry> entries;  // in the file's order; the first of a key is the one
    struct Mistake {
        u32 line = 0;
        std::string what;
    };
    std::vector<Mistake> mistakes;
};
BibFile bib_read(std::string_view text);

// TeX's text as plain text: accents (\"{o}, \'e, \c{c}), letters (\ss, \o),
// dashes and quotes, braces and commands gone; math ($...$) as it is.
std::string bib_plain(std::string_view tex);

// How citations and their list are written: by number ([1], in the order
// they are first cited, the list as IEEE has it), or by author and year
// ((Knuth, 1984), the list by names, as APA has it).
enum class BibStyle : u8 { kNumbers, kAuthorYear };
bool bib_style(std::string_view name, BibStyle* out);  // "numbers", "author-year"

// An entry as the list has it, in Markdown (what is its text escaped, its
// title or journal in italics, its address a link), without its number.
// `letter`: what tells it from another of the same names and year ('a'; 0).
std::string bib_reference(const BibEntry& e, BibStyle style, char letter = 0);
// The names a citation by author and year has: "Knuth", "Knuth & Bendix",
// "Aho et al."; without authors its editors, else its title.
std::string bib_short_names(const BibEntry& e);
// A line about it, for a list to choose from: "Knuth 1984, The TeXbook".
std::string bib_line(const BibEntry& e);

}  // namespace blit
