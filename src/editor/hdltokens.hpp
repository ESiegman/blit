#pragma once
// The words and marks of a Verilog or VHDL source, each with its place:
// what the readers of a design's sources share (hdlindex.cpp and
// vhdlindex.cpp its hierarchy, rtlverilog.cpp and rtlvhdl.cpp its logic).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HdlTok {
    std::string text;      // as written
    std::string low;       // in lower case (VHDL's alone, whose case says nothing)
    bool ident = false;    // a name or a keyword
    u32 line = 0, col = 0;  // from 1
    u32 off = 0, end = 0;  // where it is in the text: [off, end)
};

// Verilog and SystemVerilog: comments, strings and directives left out, one
// arm of each `ifdef read.
std::vector<HdlTok> verilog_tokens(std::string_view s);
bool verilog_keyword(std::string_view w);
// The binary operator at t[k], before `end`: how strongly it binds (0: none; 6
// ==, 7 <, 8 a shift, 9 a sum), and how many marks it is.
int verilog_operator(const std::vector<HdlTok>& t, size_t k, size_t end, size_t* len);
// VHDL: comments left out, a string and a character literal each one mark.
std::vector<HdlTok> vhdl_tokens(std::string_view s);
bool vhdl_reserved(std::string_view w);  // (of a word in lower case)

// The index of the bracket that closes the one at t[at], (, [ or { (the last token if none does).
size_t hdl_skip_group(const std::vector<HdlTok>& t, size_t at);
// The text of tokens [from, to] as written.
std::string hdl_text_of(std::string_view src, const std::vector<HdlTok>& t, size_t from, size_t to);

// VHDL's: the ; that ends the statement from t[k] (outside parentheses);
// and a subprogram's end, from its `function` or `procedure` (or `pure`,
// `impure`): its declaration's ;, or its body's last ;.
size_t vhdl_to_semi(const std::vector<HdlTok>& t, size_t k, size_t stop);
size_t vhdl_skip_subprogram(const std::vector<HdlTok>& t, size_t k, size_t stop);

}  // namespace blit
