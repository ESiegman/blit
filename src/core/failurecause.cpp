// A failure's line made general, so that one cause is one group (failurecause.hpp).
#include "failurecause.hpp"

#include <cctype>
#include <cstring>

namespace blit {

namespace {

bool unit_word(std::string_view w) { return w == "fs" || w == "ps" || w == "ns" || w == "us" || w == "ms" || w == "s" || w == "FS" || w == "PS" || w == "NS" || w == "US" || w == "MS"; }

}  // namespace

std::string failure_cause(std::string_view e) {
    std::string s;
    // UVM: "UVM_ERROR file(line) @ time: component [ID] message" as "UVM_ERROR [ID] message".
    if (e.starts_with("UVM_")) {
        const size_t sp = e.find(' ');
        const size_t open = e.find(" [");
        const size_t close = open == std::string_view::npos ? open : e.find(']', open);
        if (sp != std::string_view::npos && close != std::string_view::npos) s = std::string(e.substr(0, sp)) + std::string(e.substr(open, close - open + 1)) + std::string(e.substr(close + 1));
        else s = std::string(e);
    } else {
        s = std::string(e);
    }
    // Then word by word: paths, hex, times, numbers.
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        const bool start = i == 0 || !(std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '_');
        // (a path: a run of name characters with a / in it, or a source's name)
        if (start && (std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '.' || c == '~')) {
            size_t e2 = i;
            while (e2 < s.size() && (std::isalnum(static_cast<unsigned char>(s[e2])) || s[e2] == '/' || s[e2] == '.' || s[e2] == '_' || s[e2] == '-' || s[e2] == '~')) ++e2;
            std::string_view w(s.data() + i, e2 - i);
            while (!w.empty() && w.back() == '.') w.remove_suffix(1);
            const bool path = w.find('/') != std::string_view::npos && w.size() > 1;
            const bool source = w.ends_with(".sv") || w.ends_with(".v") || w.ends_with(".svh") || w.ends_with(".vh") || w.ends_with(".vhd") || w.ends_with(".vhdl") || w.ends_with(".log");
            if (path || source) {
                out += "<path>";
                i += w.size();
                continue;
            }
        }
        if (start && c == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
            size_t e2 = i + 2;
            while (e2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[e2]))) ++e2;
            out += "<h>";
            i = e2;
            continue;
        }
        if (c == '\'' && i + 1 < s.size() && std::strchr("hHbBdDoOsS", s[i + 1])) {  // (8'hff, 'h1f; not 'bad', a word in quotes)
            const bool sized = out.ends_with("<n>") || (!out.empty() && std::isdigit(static_cast<unsigned char>(out.back())));
            size_t e2 = i + 2;
            if (e2 < s.size() && std::strchr("hHbBdDoO", s[e2]) && (s[i + 1] == 's' || s[i + 1] == 'S')) ++e2;
            const size_t digits = e2;
            while (e2 < s.size() && (std::isxdigit(static_cast<unsigned char>(s[e2])) || s[e2] == '_' || s[e2] == 'x' || s[e2] == 'z' || s[e2] == 'X' || s[e2] == 'Z')) ++e2;
            if (e2 > digits && (sized || e2 == s.size() || !(std::isalnum(static_cast<unsigned char>(s[e2])) || s[e2] == '\''))) {
                while (!out.empty() && std::isdigit(static_cast<unsigned char>(out.back()))) out.pop_back();
                if (out.ends_with("<n>")) out.resize(out.size() - 3);
                out += "<h>";
                i = e2;
                continue;
            }
        }
        // (an address with no 0x that begins with a letter, deadbeef12: long, and with digits enough to be no word)
        if (start && std::isxdigit(static_cast<unsigned char>(c)) && std::isalpha(static_cast<unsigned char>(c))) {
            size_t e2 = i, digits = 0;
            while (e2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[e2]))) digits += std::isdigit(static_cast<unsigned char>(s[e2++])) != 0;
            if (e2 - i >= 8 && digits >= 2 && (e2 == s.size() || !(std::isalnum(static_cast<unsigned char>(s[e2])) || s[e2] == '_'))) {
                out += "<h>";
                i = e2;
                continue;
            }
        }
        if (start && std::isdigit(static_cast<unsigned char>(c))) {
            size_t e2 = i;
            while (e2 < s.size() && (std::isdigit(static_cast<unsigned char>(s[e2])) || s[e2] == '.')) ++e2;
            // (a hex word with letters in it: 12deadbeef is <h>)
            size_t h = e2;
            while (h < s.size() && std::isxdigit(static_cast<unsigned char>(s[h]))) ++h;
            if (h > e2 && (h == s.size() || !std::isalnum(static_cast<unsigned char>(s[h])))) {
                out += "<h>";
                i = h;
                continue;
            }
            size_t u = e2;
            while (u < s.size() && s[u] == ' ') ++u;
            size_t ue = u;
            while (ue < s.size() && std::isalpha(static_cast<unsigned char>(s[ue]))) ++ue;
            if (ue > u && unit_word(std::string_view(s).substr(u, ue - u))) {
                out += "<t>";
                i = ue;
                continue;
            }
            out += "<n>";
            i = e2;
            continue;
        }
        out += c;
        ++i;
    }
    // (spaces run together)
    std::string tidy;
    for (const char c : out)
        if (!(c == ' ' && (tidy.empty() || tidy.back() == ' '))) tidy += c;
    while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
    return tidy;
}

}  // namespace blit
