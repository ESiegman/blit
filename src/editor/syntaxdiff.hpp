#pragma once
// A diff by syntax (after GumTree: Falleri et al., ASE 2014): two versions
// of a file compared definition by definition (functions, classes,
// modules, as the tree-sitter grammar's scopes find them), each by its
// tokens, so that a definition reformatted is said to be only that, one
// whose comments alone changed is said so, and one moved among the others
// is said to have moved (from its line to its line) rather than shown as
// one removed and one added.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SynDef {
    std::string name;
    u8 kind = 0;  // (a language server's symbol kind: 12 a function, 5 a class...)
    u32 depth = 0;
    u64 start = 0, end = 0;  // bytes
};

struct SynChange {
    enum Kind : u8 { kSame, kReformatted, kComments, kChanged, kAdded, kRemoved };
    std::string name;      // its qualified name (Outer::inner), "(outside the definitions)" for the rest
    Kind kind = kSame;
    bool moved = false;    // among its siblings, its place changed
    u32 old_line = 0, new_line = 0;  // (from 1; 0: none)
    u32 tokens = 0, of = 0;          // (changed) tokens that differ, of how many
    std::vector<std::string> diff;   // (changed) the lines that differ, "-" and "+" before them, " " the ones around
};

// The two versions compared (their scopes as the grammar found them; the
// language names its comments). Rows for what differs, in the new
// version's order, those removed after.
std::vector<SynChange> syntax_diff(std::string_view lang, std::string_view old_text, const std::vector<SynDef>& old_defs, std::string_view new_text, const std::vector<SynDef>& new_defs);
// The report: a summary line, a table, then each changed definition's lines.
std::string syntax_diff_markdown(const std::string& file, const std::string& against, const std::vector<SynChange>& rows);

// (Tests) a text's tokens, as the diff sees them, comments marked "#".
std::vector<std::string> syntax_tokens(std::string_view lang, std::string_view text);

}  // namespace blit
