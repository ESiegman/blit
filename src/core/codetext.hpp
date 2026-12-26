#pragma once
// Code read as text, with no grammar: which of it is a comment, a string, a
// word or a sign, by a few facts about each language (code_style: one row
// of a table each, so that a language is a row and not a branch). The
// edits by structure (structedit.hpp) and the folds by kind (below) rest
// on it.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct CodeStyle {
    const char* langs = "";   // the languages it is of, between spaces
    const char* line = "";    // what starts a comment to the line's end ("": nothing does)
    const char* open = "";    // what opens a comment that has an end, and what closes it
    const char* close = "";
    bool own_lines = false;   // (those two count only on lines of their own: MATLAB's %{ and %})
    // What a ' is: a string's quote, a character's (never after a letter or
    // a digit: 1'000), a number's base and nothing else (SystemVerilog's
    // 8'hFF, '{), or a quote unless it comes after a value (MATLAB's
    // transpose).
    enum Tick : u8 { kQuote, kChar, kBase, kTranspose } tick = kQuote;
    bool backslash = true;    // a backslash in a string takes the next character along (else a quote is written twice)
    bool triple = false;      // """ and ''', and letters before a quote (Python's)
    bool raw = false;         // R"x( )x"
    bool backtick = false;    // `a string`, over several lines
    bool angles = false;      // <a, b> holds arguments
    const char* more = "";    // what at a line's end carries it on to the next (MATLAB's ...; a backslash does in every language)
    bool any_case = false;    // capitals in a name make no difference (VHDL's)
    char directive = 0;       // what starts a line for the preprocessor
    // Lists.
    bool rows = false;        // in [] and {}, a ; or a line's end starts a row, and blanks part elements
    bool blanks = false;      // blanks part a list's items (CMake's)
    bool semis = false;       // ; parts items in round brackets (VHDL's ports)
    bool events = false;      // "or" parts what is inside @( )
    // A comma after the last item: left out unless it was there, put in when
    // the list is split, or needed there. And whether one there says
    // something of its own (an empty argument), so that joining keeps it.
    enum Comma : u8 { kNoComma, kUsual, kMust } comma = kNoComma;
    bool comma_counts = false;       // everywhere
    bool comma_counts_round = false; // in round and angle brackets only (a macro's empty argument)
    // Blocks: the words around one, or (`headed`) a header typed for it, a
    // line the block is under, with `block_close` after it if that is not "".
    const char* block_open = "";
    const char* block_close = "";
    bool headed = false;
    bool colon = false;              // a header ends in ":", and its block is what is indented under it
    const char* controls = "";       // the words a block hangs from ("if (x)"); where a block has a header, those that start one
    const char* nests = "";          // the other words `block_close` closes
    // What makes a string that takes values (Python's f"...").
    const char* format_open = "";
    const char* format_close = "";
};

// A language's row; for one with none, a row with quotes and brackets and no more.
const CodeStyle& code_style(std::string_view lang);

// Whether a word is in a list of words between spaces.
bool word_in(std::string_view word, const char* list);

struct CodeToken {
    enum Kind : u8 { kEnd, kBlank, kNewline, kMore, kLineComment, kComment, kString, kWord, kSign } kind = kEnd;
    u64 s = 0, e = 0;
    bool blank() const { return kind == kBlank || kind == kNewline || kind == kMore; }
    bool comment() const { return kind == kComment || kind == kLineComment; }
};

// The text's tokens one after another, every byte in one. (kMore: what
// carries a line on, whatever is after it on the line, and the line's end.)
class CodeLexer {
public:
    CodeLexer(std::string_view text, const CodeStyle& style, u64 at = 0) : t_(text), st_(style), at_(at) {}
    CodeToken next();
    u64 at() const { return at_; }
    void skip_to(u64 at) { at_ = at; }

private:
    CodeToken make(CodeToken::Kind k, u64 e);
    u64 string_end(u64 quote, bool triple) const;
    std::string_view t_;
    const CodeStyle& st_;
    u64 at_;
};

// The text as its code alone: its comments as blanks, and so what is inside
// its raw and triple-quoted strings (code written there is not the file's).
// Every byte keeps its place and every line its end. Other strings stay.
std::string code_uncommented(std::string_view text, const CodeStyle& style);

// A < at `at` that opens a list of arguments: where its > is; ~0 if it does not.
u64 angle_close(std::string_view text, const CodeStyle& style, u64 at);

// Runs of lines to fold, the header (which stays on show) and the last
// line hidden under it: each comment of two lines or more (lines of // one
// after another are one comment, and a string on its own, Python's
// docstring, counts), or each branch of an #if (the guard around a whole
// header left be).
enum class CodeFold : u8 { kComments, kBranches };
std::vector<std::pair<u64, u64>> code_folds(std::string_view text, const CodeStyle& style, CodeFold what);

}  // namespace blit
