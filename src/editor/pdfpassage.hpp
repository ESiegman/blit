#pragma once
// A passage of a PDF, as a link names it: the file, its page, and the words
// it starts and ends with, so that it is found again when the file has
// moved, is read by another system's reader (whose text differs in its
// spaces) or has been revised. And the passage as a note quotes it. Pure
// functions: the PDF tabs (pdftabs.cpp) read the pages, apphighlight.cpp
// asks, writes and follows.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PdfPassage {
    int page = 0, page2 = 0;  // the pages it starts and ends on, from 0
    std::string start, end;   // its first words and its last ("" end: `start` is all of it; "" start: only the page)
    // Where it starts on its page and ends on its last, counted in what is
    // not a space: which of several the same it is.
    u32 at = 0, to = 0;
    bool operator==(const PdfPassage&) const = default;
};

// A page's text as passages are compared: without spaces, line ends and
// soft hyphens, "fi" for the one letter some fonts have for it. `from`: the
// byte of the text each byte of it is from.
std::string pdf_passage_key(std::string_view text, std::vector<u32>* from = nullptr);

// The passage from byte `from` of page `page`'s text to byte `to` of page
// `page2`'s (the same page's: `last` is its text again).
PdfPassage pdf_passage_of(int page, std::string_view first, size_t from, int page2, std::string_view last, size_t to);

// Where a passage is: from a byte of one page's text to a byte of another's.
struct PdfPlace {
    int page = -1, page2 = -1;  // (-1: it is not there)
    u32 from = 0, to = 0;
};
// It looked for in a document of `pages` pages (text(k): page k's): on its
// page, then, if it has words enough to be known by, on those nearest it.
PdfPlace pdf_passage_find(const PdfPassage& p, int pages, const std::function<std::string_view(int)>& text);

// Its link: "/ds/RM0090.pdf#page=47&text=Address%20offset,0x40&at=120-431"
// (page=47, from 1, is what other PDF readers go by). `page` alone where
// the passage has no words.
std::string pdf_link(std::string_view path, const PdfPassage& p);
// Such a link read: false if it is not to a page of a PDF file (a web
// page's is not). The path as it is written, its %20s read.
bool pdf_link_read(std::string_view link, std::string* path, PdfPassage* p);
// The link from a file in `dir`: one that says a file from there made whole.
std::string pdf_link_from(std::string_view link, std::string_view dir);

// The words of a passage to ask the document library for (whole words: what
// was chosen may start or end inside one); "" where it has too few to be
// known by.
std::string pdf_passage_words(const PdfPassage& p);

// A passage as a note has it: a quote of its text (lines joined, a blank
// line kept), with the link under it. "" for a passage that says nothing.
std::string pdf_passage_entry(std::string_view text, std::string_view path, const PdfPassage& p);
// The note a PDF's passages go in, if none has any of them yet:
// "RM0090_rev19.md".
std::string pdf_passage_note(std::string_view path);

}  // namespace blit
