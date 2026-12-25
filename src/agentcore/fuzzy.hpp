#pragma once
// Fuzzy matching of the kind fzf does: the letters typed must all be in the
// candidate, in that order, but not necessarily next to one another. What
// was typed is split at spaces into terms, and every term has to match.
// Letters that follow one another, and letters at the start of a word
// (after a slash, an underscore, a capital after a small letter), count for
// more than letters scattered about.
//
// Some words filter instead: "!word" leaves out what has the word as it
// stands, "ext:cpp" (or "ext:cpp,hpp") keeps the files with that extension
// and "!ext:md" leaves them out. They are the same in every list blit has.
// A backslash before one makes it a word like any other ("\!word").
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// One word of what was typed, made ready for matching. A term with no
// capital in it matches either case; one with a capital matches as typed.
struct FuzzyTerm {
    enum Kind : u8 { kWord, kNot, kExt, kNotExt };
    std::string text;  // in lower case unless exact_case
    bool exact_case = false;
    bool word = false;  // (find_term: only where it is a whole word: no word_ends before it, no word_starts after)
    Kind kind = kWord;  // (kExt, kNotExt: text is the extensions, "cpp,hpp", with no dot and in lower case)
    bool filter() const { return kind != kWord; }
    bool operator==(const FuzzyTerm&) const = default;
};

// What is typed in a list, apart: its words and its filters. A filter with
// nothing after its sign yet ("!", "ext:") is none.
std::vector<FuzzyTerm> fuzzy_terms(std::string_view typed);

// Whether a text has a capital, past ASCII too: typed, it makes case count.
// And a text with its capitals made small, no byte longer or shorter.
bool has_capital(std::string_view s);
std::string small_letters(std::string_view s);

// The words alone, each as it stands: for text that filters nothing (a
// file's name being typed, code being searched for).
std::vector<FuzzyTerm> plain_terms(std::string_view typed);

// What is typed with its filters taken out: what a language server or a
// web search is asked for.
std::string fuzzy_words(std::string_view typed);

// What Search in files is asked, apart: the text to look for, and which
// files. Code has "!ready" and "a != b" in it, so that only "ext:", "!ext:"
// and a "!" before a path or a glob ("!test/", "!*.md") are filters there.
struct TextAsked {
    std::string text;
    std::vector<FuzzyTerm> filters;
};
TextAsked text_asked(std::string_view typed);

// Whether everything `now` matches, `was` matched too: a list narrowed by
// `was` may be narrowed further, rather than searched again whole. (Not
// "!te" typed onto "!t", which leaves out less.)
bool fuzzy_narrows(std::span<const FuzzyTerm> was, std::span<const FuzzyTerm> now);

// The filter over the rows of a tab (a log's, a size view's, "/ filters"):
// the words typed, kept as one phrase, stand in one of a row's texts, in
// either case, and its "!word", "ext:" and "!ext:" let the row in.
struct RowFilter {
    std::string words;  // in lower case ("": every row, but for the filters)
    std::vector<FuzzyTerm> filters;
    bool empty() const { return words.empty() && filters.empty(); }
    bool has_words(std::initializer_list<std::string_view> texts) const;
    bool lets(std::initializer_list<std::string_view> texts) const;  // (its filters alone)
    bool takes(std::initializer_list<std::string_view> texts) const { return has_words(texts) && lets(texts); }
};
RowFilter row_filter(std::string_view typed);

// The filters in words, for a list's footer: "only .cpp, .hpp, without test".
std::string filters_said(std::span<const FuzzyTerm> terms);

// How well `text` matches one term: -1 if it does not, otherwise the higher
// the better, 0 for letters far apart. `at`, if given, has the byte position in `text` of each
// matched letter added to it. (A filter: 0 where it lets the text in, and no
// letters. An extension is that of a file the text names anywhere.)
int fuzzy_score(const FuzzyTerm& term, std::string_view text, std::vector<u32>* at = nullptr);

// A closer match than fuzzy_score() asks for: the term whole somewhere in
// the text, or each letter just after the one before it or at the start of
// a word ("lnum" in "line numbers"; not "tot" in "editor.tab_width").
bool fuzzy_word_starts(const FuzzyTerm& term, std::string_view text);

// The same for a path and all the terms. A term found in the file's name
// alone counts for more than one that needs the folders too, and of two
// equally good matches the shorter path wins. A filter looks at the whole
// path: "!test/" leaves out a folder, "!*.md" what a glob matches, any other
// "!word" every path with the word in it (and so for the paths a row names).
int fuzzy_path_score(std::span<const FuzzyTerm> terms, std::string_view path, std::vector<u32>* at = nullptr);

// Whether a word's character (utf8.hpp's word_class: a letter, a digit, an
// underscore; a curly quote or a dash is none) starts at `at`, or ends just
// before `end`: false at the text's own ends.
bool word_starts(std::string_view s, size_t at);
bool word_ends(std::string_view s, size_t end);

// Where a term is in a piece of text as it stands (no gaps): the first
// place at or after `from`, or npos. For searching in files.
size_t find_term(std::string_view hay, const FuzzyTerm& term, size_t from = 0);

// Where `needle` is in `hay` as it stands: the first place at or after
// `from`, and before `until`, where it starts (and all of it is in `hay`);
// npos if there is none. With any_case a letter matches in either case, one
// past ASCII too where both cases take as many bytes: what is found is as
// long as the needle.
size_t find_text(std::string_view hay, std::string_view needle, bool any_case, size_t from = 0, size_t until = std::string_view::npos);

}  // namespace blit
