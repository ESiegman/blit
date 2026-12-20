#include "compiledb.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

#include "json.hpp"

namespace blit {

namespace {

// A macOS SDK's C headers named as an include folder of the command's
// own ("-isystem .../MacOSX.sdk/usr/include", as a find_package gives
// them): GCC drops it, the compiler's own folder, but clang keeps it ahead
// of the C++ library's headers, whose <cstdlib> then finds the wrong
// <stdlib.h> ("unknown type name 'ldiv_t'", "<cctype> tried including
// <ctype.h> but didn't find libc++'s <ctype.h> header"). Whether `dir` is one.
bool sdk_c_headers(std::string_view dir) {
    while (dir.size() > 1 && dir.back() == '/') dir.remove_suffix(1);
    return dir.ends_with(".sdk/usr/include");
}

}  // namespace

std::string db_without_gcc_flags(const std::string& text) {
    static const char* const kGccOnly[] = {"-fcallgraph-info", "-fno-tree-switch-conversion", "-fstrict-volatile-bitfields", "-mlongcalls",
                                           "-fanalyzer", "-fconserve-stack", "-fno-allow-store-data-races", "-fcond-mismatch", "-fno-tree-loop-distribute-patterns",
                                           "-mtext-section-literals", "-fno-shrink-wrap", "-fipa-pta"};
    if (std::ranges::none_of(kGccOnly, [&](const char* f) { return text.find(f) != std::string::npos; })) return {};
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        bool cut = false;
        // (A flag starts after a space or a quote: in "command" a word, in "arguments" a string of its own.)
        if ((text[i] == '-') && i > 0 && (text[i - 1] == ' ' || text[i - 1] == '"'))
            for (const char* f : kGccOnly) {
                const size_t n = std::strlen(f);
                if (text.compare(i, n, f) != 0) continue;
                size_t e = i + n;
                if (e < text.size() && text[e] != ' ' && text[e] != '"' && text[e] != '=') continue;  // (another flag that starts so)
                while (e < text.size() && text[e] != ' ' && text[e] != '"') ++e;
                if (text[i - 1] == '"' && e < text.size() && text[e] == '"') {  // an argument of its own: it, its comma and what is after it go
                    size_t after = e + 1;
                    while (after < text.size() && (text[after] == ' ' || text[after] == '\n')) ++after;
                    if (after < text.size() && text[after] == ',') {
                        ++after;
                        while (after < text.size() && (text[after] == ' ' || text[after] == '\n')) ++after;
                        if (after < text.size() && text[after] == '"') {
                            out.pop_back();  // (its opening quote)
                            i = after;
                            cut = true;
                            break;
                        }
                    }
                    if (after < text.size() && text[after] == ']') {  // the last of its list: the comma before it goes
                        out.pop_back();
                        while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
                        if (!out.empty() && out.back() == ',') out.pop_back();
                        i = e + 1;
                        cut = true;
                    }
                    break;
                }
                if (!out.empty() && out.back() == ' ') out.pop_back();  // a word: it and the space before it
                i = e;
                cut = true;
                break;
            }
        if (!cut) out += text[i++];
    }
    return out == text ? std::string() : out;
}

std::string db_without_sdk_includes(const std::string& text) {
    if (text.find(".sdk/usr/include") == std::string::npos) return {};
    json::Doc doc;
    if (!doc.parse(text) || !doc.root().is_array()) return {};
    bool changed = false;
    // (The words left: "-isystem DIR", "-isystemDIR", "-I DIR", "-IDIR" for the SDK's go.)
    auto keep = [&](const std::vector<std::string>& words) {
        std::vector<std::string> out;
        for (size_t i = 0; i < words.size(); ++i) {
            const std::string& w = words[i];
            size_t gone = 0;  // (words that go: 2 for "-isystem DIR", 1 for "-isystemDIR")
            for (const char* flag : {"-isystem", "-I"})
                if (const size_t n = std::strlen(flag); !gone && w.starts_with(flag)) {
                    if (w.size() == n && i + 1 < words.size() && sdk_c_headers(words[i + 1])) gone = 2;
                    else if (w.size() > n && sdk_c_headers(std::string_view(w).substr(n))) gone = 1;
                }
            if (!gone) out.push_back(w);
            else changed = true, i += gone - 1;
        }
        return out;
    };
    json::Writer wr;
    wr.begin_array();
    for (const json::Value c : doc.root()) {
        wr.begin_object();
        for (const json::Value m : c) {
            wr.key(m.key());
            if (m.key() == "arguments" && m.is_array()) {
                std::vector<std::string> words;
                for (const json::Value a : m) words.emplace_back(a.str());
                wr.begin_array();
                for (const std::string& w : keep(words)) wr.value(w);
                wr.end_array();
            } else if (m.key() == "command" && m.is_string()) {
                // (Its words split at spaces: a word with a space in it, quoted, is kept as it is.)
                std::vector<std::string> words;
                const std::string_view cmd = m.str();
                for (size_t at = 0; at < cmd.size();) {
                    const size_t e = std::min(cmd.find(' ', at), cmd.size());
                    if (e > at) words.emplace_back(cmd.substr(at, e - at));
                    at = e + 1;
                }
                std::string out;
                for (const std::string& w : keep(words)) out += (out.empty() ? "" : " ") + w;
                wr.value(out);
            } else {
                std::string raw;
                json::dump(raw, m);
                wr.raw(raw);
            }
        }
        wr.end_object();
    }
    wr.end_array();
    return changed ? wr.out + "\n" : std::string();
}

}  // namespace blit
