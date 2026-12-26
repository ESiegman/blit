#pragma once
// The brackets in a function's name as profilers and tracers write it: those
// of an operator's own name ("operator<<"), and those around the place after
// a name ("run (/p/app.py:12)").
#include <string_view>

namespace blit {

// How many characters the operator at s[at] has, if a name's "operator" is
// right before it and there is a bracket in it: 2 for the "<<" of
// "operator<<(std::ostream&, int)", 1 for the "<" of "operator<<int>(...)"
// (its template arguments right after it); 0: no such operator there.
inline size_t operator_marks(std::string_view s, size_t at) {
    constexpr std::string_view kWord = "operator";
    if (at > s.size() || !s.substr(0, at).ends_with(kWord)) return 0;
    if (at > kWord.size()) {
        const char c = s[at - kWord.size() - 1];
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') return 0;
    }
    const std::string_view rest = s.substr(at);
    for (const std::string_view op : {"<=>", "<<=", ">>=", "->*", "->", "()", "<<", ">>", "<=", ">=", "<", ">"}) {
        if (!rest.starts_with(op)) continue;
        if (op == "<<" && rest.size() > 2 && std::string_view("( <[").find(rest[2]) == std::string_view::npos) continue;
        return op.size();
    }
    return 0;
}

// Where the " (" of a frame's place starts, in "NAME (FILE:LINE)" (npos:
// none): the first bracket that is still open at the last character, so that
// a folder's own ("run (proj (copy)/app.py:12)") stay in the file and a
// type's ("call(void (*)(int)) (a.cpp:3)") in the name.
inline size_t frame_place_open(std::string_view s) {
    for (size_t at = s.find(" ("); at != std::string_view::npos; at = s.find(" (", at + 1)) {
        int depth = 0;
        size_t i = at + 1;
        for (; i + 1 < s.size(); ++i) {
            depth += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
            if (depth == 0) break;
        }
        if (i + 1 >= s.size()) return at;
    }
    return s.rfind(" (");
}

}  // namespace blit
