#pragma once
// Code variants for experiments (Variolite: Kery, Horvath and Myers, CHI
// 2017): alternative versions of a region kept in place in a Python or
// MATLAB script, one active and the others commented out:
//
//     # @variant fast
//     y = fast(x)
//     # @variant slow
//     # y = slow(x)
//     # @end
//
// ("%" for MATLAB). Switching comments the active one out and the chosen
// one in; what ran notes the variants that were active.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct VariantBlock {
    u32 first = 0, end = 0;  // its first marker's line and its "@end" line, from 0
    std::string indent;      // the markers' indentation
    struct Variant {
        std::string name;
        u32 marker = 0, from = 0, to = 0;  // its marker's line; its lines [from, to)
        bool active = false;
    };
    std::vector<Variant> variants;
};

// The blocks in a text whose comments start with `comment` ("#", "%").
std::vector<VariantBlock> variant_blocks(std::string_view text, std::string_view comment);
// Each block's active variant's name, in order ("fast", "slow").
std::vector<std::string> active_variants(std::string_view text, std::string_view comment);
// The block at `line` made to have `name` active: the new text of its
// lines [first, end] (with the newline after each). False: no such variant.
bool variant_switch(std::string_view text, std::string_view comment, const VariantBlock& b, const std::string& name, std::string* lines);
// Lines [from, to) wrapped in a block of two variants, the second a commented copy.
std::string variant_wrap(std::string_view lines, std::string_view comment, const std::string& a, const std::string& b);
// The comment a file's language uses: "#" (Python, shell, R), "%" (MATLAB), "" (none).
std::string variant_comment(std::string_view path);

}  // namespace blit
