#pragma once
// A Markdown text's headings with the names links have for them, and its
// table of contents: a list of links to the headings below it, between two
// comments that say it is one ("<!-- toc -->" and "<!-- tocstop -->", as
// markdown-toc writes them), so that it can be written again. Pure.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

struct MdHeading {
    int level = 0;
    std::string title, name;  // its words, without Markdown's marks; what a link to it says after its # (MdSlugs)
    u64 line = 0;             // from 0
    bool nested = false;      // in a quote or a list
};
std::vector<MdHeading> md_headings(std::string_view text);

// The headings as a list of links, each as far in as the headings it is under.
std::string md_contents(const std::vector<MdHeading>& headings);

// The change that brings the text's contents up to date; where it has none,
// the one that puts them in at `line` (from 0; next to the block that is
// there, never inside one, and under a heading). `change` is left as it is
// where nothing is to be changed: `why` says why.
bool md_contents_change(std::string_view text, u64 line, TextChange* change, std::string* why);

// A link to the heading `line` is under, "[Set up](#set-up)" ("": there is none).
std::string md_heading_link(std::string_view text, u64 line);

}  // namespace blit
