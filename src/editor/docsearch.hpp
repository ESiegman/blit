#pragma once
// "Search the documentation" as text in and rows out: where its answers
// come from (docsets, man pages, PDFs, the project's own documents, the
// notes), how well a name or a passage answers what is typed, on one scale
// for all of them, and the one list made of each source's best. Nothing
// here reads a file: docsources.hpp does.
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// (In the order equals are listed in, and of the box's Option+1 to Option+5.)
enum class DocSource : u8 { kSets, kMan, kPdfs, kProject, kNotes };
inline constexpr size_t kDocSources = 5;
// What each is called: in the box, and in docs.search_without.
const char* doc_source_name(DocSource s);
bool doc_source_of(std::string_view name, DocSource* s);

// How well an answer fits, the best first. A name is told by where in it
// the words are (doc_name_score); a passage of text has kText, and more
// where its heading or its document's name has the words too.
inline constexpr int kDocHeadingIs = 880, kDocNamed = 780, kDocHeading = 740, kDocText = 560, kDocSpread = 420, kDocBeside = 300;

struct DocHit {
    DocSource from = DocSource::kSets;
    int score = 0;
    std::string title;  // "printf(3)", "std::vector", "RM0090 p. 12", "docs/build.md:12"
    std::string about;  // after it: an entry's kind, the words in their place
    std::string where;  // at the row's right: "man page", "C++ · DevDocs"
    // What opens it: a file's path (a PDF's, a document's, a note's), a docset's
    // folder ("devdocs:SLUG", a DevDocs set's), or nothing (a man page's
    // title says it); the page in the set; the place in the file (from 0).
    std::string path, page;
    u32 line = 0, col = 0;
    bool operator==(const DocHit&) const = default;
};

// What is typed: its words, in small letters.
struct DocWords {
    std::vector<std::string> words;
    std::string all;  // (one space between them)
    bool empty() const { return words.empty(); }
    const std::string& longest() const;  // ("" none)
};
DocWords doc_words(std::string_view typed);
std::string doc_lower(std::string_view s);  // (ASCII's letters; the rest as it is)

// A name's score (-1: it is no answer). Every word must be in the name or
// in what stands beside it (its kind, its set, its section), in small
// letters both: the whole name first (printf for printf(3)), then its last
// part (vector for std::vector), a part, the start of one, anywhere.
int doc_name_score(std::string_view name, std::string_view beside, const DocWords& w);

// Entries by name, many thousand: a docset's, the man pages.
class DocNames {
public:
    // A set of them: what its rows say at their right, what opens it, the
    // language it is of ("cpp"; "" any).
    u32 add_set(std::string where, std::string path, std::string lang = {});
    // An entry; less: taken off its score (a section nobody asks for first).
    void add(u32 set, std::string_view name, std::string_view kind, std::string_view page, int less = 0);
    size_t size() const { return entries_.size(); }
    // The best `most` for what is typed, the best first (nothing typed: the
    // first ones, those of `lang` before the rest).
    std::vector<DocHit> find(DocSource from, const DocWords& w, std::string_view lang, size_t most) const;

private:
    struct Set {
        std::string where, path, lang, lower;
    };
    struct Entry {
        u32 at = 0, low = 0, name = 0, kind = 0, page = 0;  // (where its three texts start in text_, one after another, and its name in lower_; how long each is)
        u32 set = 0;
        int less = 0;
    };
    std::vector<Set> sets_;
    std::vector<Entry> entries_;
    std::string text_, lower_;
};
// The language a docset is of, from its name or its slug ("C++", "cpp~20",
// "Python 3"): "" if it says none blit knows.
std::string doc_set_language(std::string_view name);

// `ls` of the folders man looks in (a file's name a line): the pages.
std::vector<std::string> man_page_names(std::string_view listed);  // ("printf.3.gz": "printf(3)"; each once, by name)
// How much less a page is what is asked for, by the front file's language:
// C and C++ want sections 3, 2 and 1, the rest 1 and 8, a library's own
// sections (3ssl) after those, names that are no word (4ccconv(1)) last.
int man_page_less(std::string_view page, std::string_view lang);

// ------------------------------------------------------ a project's documents

// Whether a file of a project is documentation: Markdown, reStructuredText,
// AsciiDoc, Org, Textile, a wiki's; text files and those with no ending
// that are named as documents are (README, INSTALL).
bool doc_file(std::string_view path);

// One read, its sections found (by its markup's headings).
struct DocText {
    struct Section {
        u32 line = 0;           // its heading's (the first: the text above any)
        size_t from = 0, to = 0;
        std::string heading;    // with those it is under: "Building › On Linux"
        size_t own = 0;         // where its own starts in that
    };
    std::string path;  // from the project's folder
    std::string text, lower;
    std::vector<Section> sections;
    int less = 0;      // (someone else's, in third_party/)
};
std::shared_ptr<const DocText> doc_text(std::string path, std::string text, int less = 0);
// Where it answers: at most three sections, each at the line with the most
// of the words; the document itself where its name has them. Appended.
void doc_text_find(const DocText& d, const DocWords& w, std::vector<DocHit>* out);

// A line cut to what a row has room for, the byte `at` kept in it, at
// letters' edges ("…" where it was cut).
std::string doc_line_shown(std::string_view line, size_t at, size_t most = 140);

// ------------------------------------------------------------------ the list

// The best first, at most `most`.
void doc_best(std::vector<DocHit>* hits, size_t most);
// One list of each source's own (each the best first): by score, a
// source's later answers counting for a little less each, so that a
// hundred names that start with what is typed do not hide the one page
// about it.
std::vector<DocHit> doc_merged(const std::array<std::vector<DocHit>, kDocSources>& from, size_t most);
std::string doc_row(const DocHit& h);

// A page of a DevDocs set: where the JSON of its HTML (a string, with its
// quotes) is in the set's db.json.
struct DevDocsPage {
    std::string path;
    u64 at = 0, len = 0;
};
// The pages of a db.json (an object, a page's path to its HTML), none of
// them copied: hundreds of MB in a large set. False if it is not one.
bool devdocs_pages(std::string_view db, std::vector<DevDocsPage>* out);

}  // namespace blit
