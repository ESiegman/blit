// #includes after files are moved: see headermove.hpp.
#include "headermove.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>

#include "finder.hpp"

namespace blit {

namespace {

// How a kind of file includes others: a line starting with `mark` and then
// `word` (spaces between the two in C) names one, in quotes, or in angle
// brackets where `angled` says so.
struct Directive {
    char mark;  // (0: the word alone, as C++'s import "x.hpp";)
    std::string_view word;
    bool angled;
};
struct IncludeSyntax {
    std::string_view exts;  // (each with a space after it)
    std::vector<Directive> lines;
    std::vector<std::string_view> asks;  // (within an #if: __has_include("x"))
};

const std::vector<IncludeSyntax>& syntaxes() {
    static const std::vector<IncludeSyntax> table = {
        // C, C++, Objective-C, CUDA and HIP, OpenCL and the shader
        // languages, device trees, and assembly run through the
        // preprocessor (.S).
        {"h hh hpp hxx h++ inl ipp tpp tcc txx def inc cuh c cc cpp cxx c++ m mm cu hip ino ixx cppm ccm cxxm mpp cl metal glsl vert frag comp hlsl dts dtsi S ",
         {{'#', "include", true}, {'#', "import", true}, {'#', "embed", true}, {0, "import", true}, {0, "export import", true}},
         {"__has_include", "__has_embed"}},
        {"v vh sv svh ", {{'`', "include", true}}, {}},
        {"s S asm inc ", {{'.', "include", false}, {'.', "incbin", false}}, {}},
    };
    return table;
}

bool has_ext(const IncludeSyntax& s, std::string_view path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return false;
    const std::string ext = " " + std::string(path.substr(dot + 1)) + " ";
    return ext.size() > 2 && (" " + std::string(s.exts)).find(ext) != std::string::npos;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The name in quotes or brackets at `at` (spaces before it passed over), on its line.
std::optional<IncludeName> name_at(std::string_view text, size_t at, bool angled) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
    if (at >= text.size() || (text[at] != '"' && !(angled && text[at] == '<'))) return std::nullopt;
    const char close = text[at] == '<' ? '>' : '"';
    const size_t end = text.find_first_of(close == '>' ? ">\n" : "\"\n", at + 1);
    if (end == std::string_view::npos || text[end] == '\n' || end == at + 1) return std::nullopt;
    return IncludeName{at, end + 1, std::string(text.substr(at + 1, end - at - 1)), close == '>'};
}

std::string folder_of(const std::string& path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }

// `path` from the folder `dir`, when it is in it: "" when not.
std::string under(const std::string& path, const std::string& dir) {
    if (dir.empty() || !path.starts_with(dir + "/")) return {};
    return path.substr(dir.size() + 1);
}

std::string move_one(const FileMoves& moves, const std::string& path, bool back) {
    // (The longest that has it: a file moved out of a folder that moved too.)
    size_t best = 0;
    std::string out = path;
    for (const auto& [a, b] : moves) {
        const std::string &from = back ? b : a, &to = back ? a : b;
        if (from.size() >= best && !from.empty() && (path == from || path.starts_with(from + "/"))) best = from.size(), out = to + path.substr(from.size());
    }
    return out;
}

}  // namespace

std::string moved_to(const FileMoves& moves, const std::string& path) { return move_one(moves, path, false); }
std::string moved_back(const FileMoves& moves, const std::string& path) { return move_one(moves, path, true); }

std::string path_plain(const std::string& path) {
    size_t head = 0;  // (ssh://host: kept as it is)
    if (const size_t at = path.find("://"); at != std::string::npos) head = std::min(path.find('/', at + 3), path.size());
    std::vector<std::string_view> parts;
    for (size_t at = head; at < path.size();) {
        const size_t slash = std::min(path.find('/', at), path.size());
        const std::string_view part = std::string_view(path).substr(at, slash - at);
        at = slash + 1;
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
    }
    std::string out = path.substr(0, head);
    for (const std::string_view p : parts) (out += '/') += p;
    return out;
}

bool includes_others(std::string_view path) {
    return std::ranges::any_of(syntaxes(), [&](const IncludeSyntax& s) { return has_ext(s, path); });
}

std::vector<IncludeName> include_names(std::string_view text, std::string_view path) {
    std::vector<IncludeName> out;
    std::vector<const IncludeSyntax*> kinds;
    for (const IncludeSyntax& s : syntaxes())
        if (has_ext(s, path)) kinds.push_back(&s);
    if (kinds.empty()) return out;
    // A line that may be a directive, from its first character that is no
    // space: what it names.
    auto line_at = [&](size_t at) {
        const std::string_view line = text.substr(at, std::min(text.find('\n', at), text.size()) - at);
        for (const IncludeSyntax* k : kinds) {
            for (const Directive& d : k->lines) {
                size_t i = 0;
                if (d.mark) {
                    if (line[0] != d.mark) continue;
                    ++i;
                    if (d.mark == '#')
                        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
                }
                if (line.substr(i, d.word.size()) != d.word) continue;
                i += d.word.size();
                if (i < line.size() && word_char(line[i])) continue;  // (#include_next: found from where this file was found)
                if (const auto n = name_at(text, at + i, d.angled)) return void(out.push_back(*n));
            }
            if (line[0] != '#') continue;
            for (const std::string_view ask : k->asks)
                for (size_t i = line.find(ask); i != std::string_view::npos; i = line.find(ask, i + 1)) {
                    size_t open = i + ask.size();
                    while (open < line.size() && line[open] == ' ') ++open;
                    if (open >= line.size() || line[open] != '(') continue;
                    if (const auto n = name_at(text, at + open + 1, true)) out.push_back(*n);
                }
        }
    };
    bool fresh = true;  // (nothing but spaces so far on this line)
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\n') {
            fresh = true;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            i = std::min(text.find('\n', i), text.size()) - 1;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            const size_t end = text.find("*/", i + 2);
            if (end == std::string_view::npos) break;
            i = end + 1;  // (a directive may follow a comment)
        } else if (c != ' ' && c != '\t' && c != '\r') {
            if (std::exchange(fresh, false)) line_at(i);
            if (c == '"' && i > 0 && text[i - 1] == 'R') {  // R"x( ... )x": what is in it is no code
                const size_t open = text.find('(', i);
                if (open == std::string_view::npos || open - i > 17) continue;
                const size_t end = text.find(")" + std::string(text.substr(i + 1, open - i - 1)) + "\"", open);
                if (end == std::string_view::npos) break;
                i = end + (open - i);
            } else if (c == '"' || (c == '\'' && (i == 0 || !word_char(text[i - 1])))) {  // (not 1'000)
                size_t j = i + 1;
                while (j < text.size() && text[j] != c && text[j] != '\n') j += text[j] == '\\' ? 2 : 1;
                if (j < text.size() && text[j] == c) i = j;
            }
        }
    }
    std::ranges::sort(out, {}, &IncludeName::start);
    const auto twice = std::ranges::unique(out, {}, &IncludeName::start);  // (.S: two kinds' lines)
    out.erase(twice.begin(), twice.end());
    return out;
}

std::vector<IncludeEdit> include_move_edits(std::string_view text, const std::string& path, const IncludeMove& how) {
    std::vector<IncludeEdit> out;
    const std::vector<IncludeName> names = include_names(text, path);
    if (names.empty()) return out;
    const std::string was_at = moved_back(how.moves, path);
    const std::string dir_now = folder_of(path), dir_was = folder_of(was_at);
    std::vector<std::string> dirs;
    for (const std::string& d : how.dirs(was_at)) dirs.push_back(path_plain(d));
    auto there_before = [&](const std::string& p) {
        if (const std::string to = moved_to(how.moves, p); to != p) return how.there(to);
        return moved_back(how.moves, p) == p && how.there(p);
    };
    auto join = [](const std::string& dir, const std::string& name) { return path_plain(name.starts_with('/') ? name : dir + "/" + name); };
    // The file a name finds, and in which folder (-1: the including file's own).
    auto find = [&](const std::string& own, const std::string& name, bool angled, const std::vector<std::string>& in, const auto& there, int* at) {
        if (!angled)
            if (std::string p = join(own, name); there(p)) return *at = -1, p;
        for (size_t i = 0; i < in.size(); ++i)
            if (std::string p = join(in[i], name); there(p)) return *at = static_cast<int>(i), p;
        return std::string();
    };
    for (const IncludeName& n : names) {
        int by = -1;
        std::vector<std::string> in = dirs;
        std::string file = find(dir_was, n.name, n.angled, in, there_before, &by);
        for (auto m = how.moves.begin(); m != how.moves.end() && file.empty(); ++m)
            for (std::string d = m->first; file.empty();) {  // (a folder above what moved, or it: does the name lead from there to it?)
                if (const std::string p = join(d, n.name); moved_to(how.moves, p) != p && there_before(p)) {
                    file = p, by = static_cast<int>(in.size());
                    in.push_back(d);
                }
                if (d == how.root || d.rfind('/') == std::string::npos || !d.starts_with(how.root + "/")) break;
                d = folder_of(d);
            }
        if (file.empty() || n.name.starts_with('/')) continue;
        const std::string want = moved_to(how.moves, file);
        int now_by = -1;
        if (find(dir_now, n.name, n.angled, in, how.there, &now_by) == want) continue;
        // The names it may have, the best first: each looked up as a compiler would.
        struct Try {
            std::string name;
            bool angled;
        };
        std::vector<Try> tries;
        auto from_dirs = [&] {
            auto from = [&](const std::string& d) {
                if (std::string s = under(want, d); !s.empty()) tries.push_back({std::move(s), n.angled});
            };
            if (by >= 0) from(in[static_cast<size_t>(by)]);
            for (const std::string& d : in)
                if (d == how.root || !under(d, how.root).empty()) from(d);
        };
        std::string own = relative_to(dir_now, want);
        if (n.name.starts_with("./") && !own.starts_with("../")) own = "./" + own;
        const bool beside = by < 0 && (!own.starts_with("../") || n.name.starts_with("../"));
        if (beside) tries.push_back({own, false});
        from_dirs();
        if (!beside) tries.push_back({own, false});
        const auto good = std::ranges::find_if(tries, [&](const Try& t) {
            int at = -1;
            return find(dir_now, t.name, t.angled, in, how.there, &at) == want;
        });
        const Try& t = good != tries.end() ? *good : tries.back();
        out.push_back({n.start, n.end, (t.angled ? "<" : "\"") + t.name + (t.angled ? ">" : "\"")});
    }
    return out;
}

}  // namespace blit
