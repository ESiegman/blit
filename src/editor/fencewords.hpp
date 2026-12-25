#pragma once
// What a fenced block says after its fence: its language, and the words that
// make literate code of it (noteblocks.hpp, literate.hpp):
//
//     ```cpp file=src/lexer.cpp name=skip-blanks uses=tables,words.txt
//
// The file its code is written to, the name other blocks include it by, and
// what it depends on when it is run. A value with blanks in it is quoted
// (file="my notes/a.py").
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "strutil.hpp"

namespace blit {

struct FenceWords {
    std::string lang;  // as written
    std::string file, name;
    std::vector<std::string> uses;
    bool says_uses = false;  // it says uses=, if only that it uses nothing
    bool literate() const { return !file.empty() || !name.empty(); }
};
inline FenceWords fence_words(std::string_view info) {
    FenceWords out;
    info = str_trim(info);
    if (info.starts_with('{') && info.ends_with('}')) info = info.substr(1, info.size() - 2);  // ("{.python file=a.py}", as Pandoc has it)
    bool first = true;
    for (size_t at = 0; at < info.size();) {
        if (info[at] == ' ' || info[at] == '\t') {
            ++at;
            continue;
        }
        std::string word;
        size_t equals = std::string::npos;
        char quote = 0;
        for (; at < info.size() && (quote || (info[at] != ' ' && info[at] != '\t')); ++at) {
            const char c = info[at];
            if (quote ? c == quote : (c == '"' || c == '\'') && equals != std::string::npos) {
                quote = quote ? '\0' : c;
                continue;
            }
            if (c == '=' && equals == std::string::npos) equals = word.size();
            word += c;
        }
        const std::string key = equals == std::string::npos ? std::string() : word.substr(0, equals);
        const std::string value = equals == std::string::npos ? std::string() : word.substr(equals + 1);
        if (key == "file") {
            out.file = value;
        } else if (key == "name") {
            out.name = str_trim(value);
        } else if (key == "uses") {
            out.says_uses = true;
            for (const std::string_view u : str_split(value, ','))
                if (const std::string one(str_trim(u)); !one.empty() && std::ranges::find(out.uses, one) == out.uses.end()) out.uses.push_back(one);
        } else if (first) {
            out.lang = word;
        }
        first = false;
    }
    return out;
}

}  // namespace blit
