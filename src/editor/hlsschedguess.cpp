// The C or C++ lines of a schedule whose tool names none (hlsschedule.hpp):
// the function is found in the project's sources, its loops read in their
// order and matched with the schedule's where there are as many, nested the
// same way; an operation is then put on the line of its own loop (or of the
// function outside its loops) that does what it does: a load on a line that
// reads an array, a product on one with a *, a value of a variable on one
// that sets it. The first such line it is, and the loop's own where there
// is none; all of it is marked as worked out.
#include <algorithm>
#include <cctype>
#include <map>

#include "hlsschedule.hpp"

namespace blit {

namespace {

// The source with its comments, strings and preprocessor lines blanked, the same length.
std::string bare(std::string_view s) {
    std::string out(s);
    const auto blank = [&](size_t a, size_t b) {
        for (; a < b && a < out.size(); ++a)
            if (out[a] != '\n') out[a] = ' ';
    };
    bool start = true;
    for (size_t k = 0; k < s.size(); ++k) {
        const char c = s[k];
        size_t end = k;
        if (c == '/' && k + 1 < s.size() && s[k + 1] == '/') end = std::min(s.find('\n', k), s.size());
        else if (c == '/' && k + 1 < s.size() && s[k + 1] == '*') end = s.find("*/", k + 2) == std::string_view::npos ? s.size() : s.find("*/", k + 2) + 2;
        else if (c == '#' && start) end = std::min(s.find('\n', k), s.size());
        else if (c == '"' || (c == '\'' && (k == 0 || !std::isalnum(static_cast<unsigned char>(s[k - 1]))))) {
            for (end = k + 1; end < s.size() && s[end] != c && s[end] != '\n'; ++end)
                if (s[end] == '\\') ++end;
            end = std::min(end + 1, s.size());
        }
        if (end > k) blank(k, end), k = end - 1;
        if (k < s.size()) start = s[k] == '\n' || (start && (s[k] == ' ' || s[k] == '\t'));
    }
    return out;
}

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Where a word is, from `at` on.
size_t find_word(std::string_view s, std::string_view w, size_t at) {
    for (at = s.find(w, at); at != std::string_view::npos; at = s.find(w, at + 1))
        if ((at == 0 || !word(s[at - 1])) && (at + w.size() >= s.size() || !word(s[at + w.size()]))) return at;
    return at;
}

size_t past(std::string_view s, size_t at, char open, char close) {
    int deep = 0;
    for (; at < s.size(); ++at) {
        if (s[at] == open) ++deep;
        else if (s[at] == close && --deep == 0) return at + 1;
    }
    return s.size();
}

size_t skip(std::string_view s, size_t at) {
    while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
    return at;
}

struct SrcLoop {
    size_t from = 0, to = 0;
    int parent = -1;
};

// Where the statement at `at` ends.
size_t statement_end(std::string_view s, size_t at) {
    at = skip(s, at);
    if (at < s.size() && s[at] == '{') return past(s, at, '{', '}');
    for (const std::string_view w : {"for", "while", "if"})
        if (s.substr(at).starts_with(w) && at + w.size() < s.size() && !word(s[at + w.size()])) {
            size_t end = statement_end(s, past(s, s.find('(', at), '(', ')'));
            if (const size_t next = skip(s, end); w == "if" && s.substr(next).starts_with("else") && next + 4 < s.size() && !word(s[next + 4])) end = statement_end(s, next + 4);
            return end;
        }
    return std::min(s.find(';', at), s.size() - 1) + 1;
}

std::vector<SrcLoop> loops_in(std::string_view s, size_t from, size_t to) {
    std::vector<SrcLoop> out;
    size_t skip_while = std::string_view::npos;
    for (size_t k = from; k < to; ++k) {
        if (!word(s[k]) || (k && word(s[k - 1]))) continue;
        SrcLoop l;
        l.from = k;
        if (s.substr(k).starts_with("do") && !word(s[std::min(k + 2, s.size() - 1)])) {
            l.to = statement_end(s, k + 2);
            if (const size_t w = skip(s, l.to); s.substr(w).starts_with("while")) skip_while = w, l.to = std::min(s.find(';', w), to);
        } else if ((s.substr(k).starts_with("for") && !word(s[std::min(k + 3, s.size() - 1)])) || (k != skip_while && s.substr(k).starts_with("while") && !word(s[std::min(k + 5, s.size() - 1)]))) {
            const size_t open = s.find('(', k);
            if (open == std::string_view::npos) break;
            l.to = statement_end(s, past(s, open, '(', ')'));
        } else {
            continue;
        }
        for (size_t j = 0; j < out.size(); ++j)
            if (out[j].from < l.from && l.from < out[j].to) l.parent = static_cast<int>(j);
        out.push_back(l);
    }
    return out;
}

// "_Z3firPiS_i" (or "fir"): "fir".
std::string plain(std::string_view name) {
    if (!name.starts_with("_Z") || name.size() < 4 || !std::isdigit(static_cast<unsigned char>(name[2]))) return std::string(name);
    size_t n = 0, k = 2;
    while (k < name.size() && std::isdigit(static_cast<unsigned char>(name[k])) && n < 1000) n = n * 10 + static_cast<size_t>(name[k++] - '0');
    return std::string(name.substr(k, n));
}

bool compares(std::string_view kind) {
    for (const std::string_view w : {"lt", "gt", "le", "ge", "eq", "ne"})
        if (kind == w || (kind.starts_with("un") && kind.substr(2) == w)) return true;
    return false;
}

// Whether a line does what an operation of this kind does.
bool does(std::string_view line, const HlsOp& o) {
    const std::string& k = o.kind;
    const size_t eq = [&] {
        for (size_t at = line.find('='); at != std::string_view::npos; at = line.find('=', at + 1)) {
            const char a = at ? line[at - 1] : ' ', b = at + 1 < line.size() ? line[at + 1] : ' ';
            if (b == '=') ++at;
            else if (a != '!' && a != '<' && a != '>') return at;
        }
        return std::string_view::npos;
    }();
    const std::string_view left = eq == std::string_view::npos ? std::string_view{} : line.substr(0, eq), right = eq == std::string_view::npos ? line : line.substr(eq + 1);
    const auto memory = [&](std::string_view s) { return s.find('[') != std::string_view::npos || s.find("->") != std::string_view::npos || s.find('*') != std::string_view::npos; };
    const bool both = eq != std::string_view::npos && eq && std::string_view("+-*/%&|^").find(line[eq - 1]) != std::string_view::npos;  // "x[i] += y"
    if (k == "load") return memory(right) || (both && memory(left));
    if (k == "store") return left.find('[') != std::string_view::npos || left.find("->") != std::string_view::npos || left.find('*') != std::string_view::npos;
    const auto any = [&](std::string_view of) { return line.find_first_of(of) != std::string_view::npos; };
    if (k.find("mul") != std::string::npos) return any("*");
    if (k.find("div") != std::string::npos) return any("/");
    if (k.find("rem") != std::string::npos || k.find("mod") != std::string::npos) return any("%");
    if (k.find("add") != std::string::npos || k.find("plus") != std::string::npos || k.find("tern") != std::string::npos) return any("+") || any("-");
    if (k.find("sub") != std::string::npos || k.find("minus") != std::string::npos || k.find("neg") != std::string::npos) return any("-");
    if (k.find("shl") != std::string::npos || k.find("lshift") != std::string::npos) return line.find("<<") != std::string_view::npos;
    if (k.find("shr") != std::string::npos || k.find("rshift") != std::string::npos) return line.find(">>") != std::string_view::npos;
    if (k.starts_with("return")) return find_word(line, "return", 0) != std::string_view::npos;
    if (compares(k)) return any("<>") || line.find("==") != std::string_view::npos || line.find("!=") != std::string_view::npos;
    return false;
}

// Whether a line gives a variable a value: "i = ", "i += ", "++i", "i++".
bool sets(std::string_view line, std::string_view var) {
    for (size_t at = find_word(line, var, 0); at != std::string_view::npos; at = find_word(line, var, at + 1)) {
        const std::string_view after = line.substr(skip(line, at + var.size())), before = line.substr(0, at);
        if (after.starts_with("++") || after.starts_with("--") || before.ends_with("++") || before.ends_with("--")) return true;
        if (after.starts_with("=") ? !after.starts_with("==") : after.size() > 1 && after[1] == '=' && std::string_view("+-*/%&|^").find(after[0]) != std::string_view::npos) return true;
    }
    return false;
}

// "sum_33617": "sum" (a compiler's name for one value of a variable).
std::string_view variable(std::string_view name) {
    const size_t under = name.rfind('_');
    if (under == std::string_view::npos || !under || under + 1 == name.size()) return {};
    return std::ranges::all_of(name.substr(under + 1), [](char c) { return c >= '0' && c <= '9'; }) ? name.substr(0, under) : std::string_view{};
}

// Where a function is defined, NAME ( ... ) {, and its {; npos: not here.
size_t definition(std::string_view s, std::string_view name, size_t* open) {
    for (size_t at = find_word(s, name, 0); at != std::string_view::npos; at = find_word(s, name, at + 1)) {
        size_t k = skip(s, at + name.size());
        if (k >= s.size() || s[k] != '(') continue;
        k = skip(s, past(s, k, '(', ')'));
        for (const std::string_view w : {"const", "noexcept"})
            if (s.substr(std::min(k, s.size())).starts_with(w)) k = skip(s, k + w.size());
        if (k < s.size() && s[k] == '{') return *open = k, at;
    }
    return std::string_view::npos;
}

// The line a place in the source is on, from 1.
u32 line_at(std::string_view s, size_t p) { return static_cast<u32>(std::ranges::count(s.substr(0, p), '\n') + 1); }

// Where a loop is labelled in a part of a source, "NAME: for": the longest
// label that is `name` or that it starts with ("ROWS_COLS": ROWS, the outer of
// two made one); npos: none.
size_t labelled(std::string_view s, std::string_view name, size_t from, size_t to) {
    size_t best = std::string_view::npos, most = 0;
    for (size_t at = s.find(':', from); at < to; at = s.find(':', at + 1)) {
        size_t b = at;
        while (b > from && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        size_t a = b;
        while (a > from && word(s[a - 1])) --a;
        const std::string_view label = s.substr(a, b - a), after = s.substr(skip(s, at + 1));
        if (label.size() <= most || !(name == label || (name.starts_with(label) && name[label.size()] == '_'))) continue;
        if (after.starts_with("for") || after.starts_with("while") || after.starts_with("do")) best = a, most = label.size();
    }
    return best;
}

}  // namespace

HlsPlace hls_source_place(const HlsSchedule* s, const std::vector<HlsFile>& sources, const std::string& name, const std::string& in, bool loop) {
    constexpr std::string_view kAtLine = "VITIS_LOOP_";
    // ("dsp_Pipeline_taps", "dsp_Outline_samples": the module made of dsp's loop of that name)
    const auto made = [](const std::string& m) { return std::min(m.find("_Pipeline_"), m.find("_Outline_")); };
    if (const size_t p = made(name); !loop && p != std::string::npos) return hls_source_place(s, sources, name.substr(name.find('_', p + 1) + 1), name.substr(0, p), true);
    const std::string of = in.substr(0, made(in));
    if (loop && s)
        for (const bool there : {true, false})  // (the function's own first: another may have a loop of that name)
            for (const HlsFunction& f : s->functions) {
                if (there != (f.name == in || f.name.substr(0, made(f.name)) == of)) continue;
                for (const HlsLoop& l : f.loops)
                    if (l.name == name && l.line && !l.file.empty()) return {l.file, l.line};
            }
    u32 line = 0;
    if (loop && name.starts_with(kAtLine))
        for (size_t k = kAtLine.size(); k < name.size() && name[k] >= '0' && name[k] <= '9' && line < 100'000'000; ++k) line = line * 10 + static_cast<u32>(name[k] - '0');
    HlsPlace any;
    for (const HlsFile& src : sources) {
        const std::string t = bare(src.text);
        size_t open = 0;
        const size_t at = definition(t, loop ? of : name, &open);
        if (!loop) {
            if (at != std::string::npos) return {src.path, line_at(t, at)};
            continue;
        }
        const size_t end = at == std::string::npos ? 0 : past(t, open, '{', '}');
        if (line) {
            if (end && line_at(t, at) <= line && line <= line_at(t, end)) return {src.path, line};
            continue;
        }
        if (end)
            if (const size_t l = labelled(t, name, open, end); l != std::string::npos) return {src.path, line_at(t, l)};
        if (!any.line)
            if (const size_t l = labelled(t, name, 0, t.size()); l != std::string::npos) any = {src.path, line_at(t, l)};
    }
    return any;
}

bool hls_guess_lines(HlsFunction* f, const std::vector<HlsFile>& sources) {
    const std::string name = plain(f->name);
    for (const HlsFile& src : sources) {
        if (name.empty() || src.text.find(name) == std::string::npos) continue;
        const std::string s = bare(src.text);
        size_t open = 0;
        const size_t at = definition(s, name, &open);
        if (at == std::string::npos) continue;
        const size_t end = past(s, open, '{', '}');
        const auto line_of = [&](size_t p) { return line_at(s, p); };
        const std::vector<SrcLoop> loops = loops_in(s, open, end);

        // The schedule's loops and the source's, if as many and nested alike.
        std::vector<int> parent(f->loops.size(), -1);
        for (size_t k = 0; k < f->loops.size(); ++k)
            for (size_t j = 0; j < k; ++j)
                if (std::ranges::includes(f->loops[j].blocks, f->loops[k].blocks)) parent[k] = static_cast<int>(j);
        bool same = loops.size() == f->loops.size();
        for (size_t k = 0; same && k < loops.size(); ++k) same = loops[k].parent == parent[k];

        const u32 first = line_of(at), last = line_of(end);
        std::vector<int> of(last - first + 1, -1);  // each line's loop
        if (same)
            for (size_t k = 0; k < loops.size(); ++k) {
                f->loops[k].file = src.path, f->loops[k].line = line_of(loops[k].from), f->loops[k].about = true;
                f->loops[k].name = "at line " + std::to_string(f->loops[k].line);
                for (u32 l = line_of(loops[k].from); l <= line_of(loops[k].to - 1); ++l) of[l - first] = static_cast<int>(k);
            }
        std::vector<std::string_view> lines;
        for (size_t p = 0, n = 1; p < s.size(); ++n) {
            const size_t nl = std::min(s.find('\n', p), s.size());
            if (n >= line_of(open) && n <= last) lines.push_back(std::string_view(s).substr(std::max(p, std::min(open, nl)), nl - std::max(p, std::min(open, nl))));
            p = nl + 1;
        }
        const u32 body = line_of(open);
        for (HlsOp& o : f->ops) {
            int in = -1;
            for (size_t k = 0; k < f->loops.size(); ++k)
                if (std::ranges::binary_search(f->loops[k].blocks, o.block)) in = static_cast<int>(k);
            const u32 head = in >= 0 && same ? f->loops[static_cast<size_t>(in)].line : 0;
            const auto pick = [&](bool named) {
                for (u32 l = body; l < body + lines.size() && !o.line; ++l) {
                    const std::string_view t = lines[l - body];
                    // (a loop's first line last: its own counting is the least of what it does)
                    if ((same && of[l - first] != in) || l == head || (named && find_word(t, o.array, 0) == std::string_view::npos)) continue;
                    if (does(t, o)) o.line = l;
                }
            };
            if (!o.array.empty()) pick(true);
            if (const std::string_view var = variable(o.name); !o.line && !var.empty())
                for (u32 l = body; l < body + lines.size() && !o.line; ++l)
                    if ((!same || of[l - first] == in) && sets(lines[l - body], var) && does(lines[l - body], o)) o.line = l;
            if (!o.line && o.kind.starts_with("call")) {
                for (u32 l = body; l < body + lines.size() && !o.line; ++l)
                    if (const size_t p = o.text.find('('); p != std::string::npos)
                        for (size_t b = p; b > 0 && word(o.text[b - 1]) && !o.line; --b)
                            if ((b == 1 || !word(o.text[b - 2])) && find_word(lines[l - body], std::string_view(o.text).substr(b - 1, p - b + 1), 0) != std::string_view::npos) o.line = l;
            }
            if (!o.line) pick(false);
            // (a comparison that nothing there makes: whether to go into the next loop at all)
            if (!o.line && same && in < 0 && compares(o.kind))
                for (size_t k = 0; k < f->loops.size() && !o.line; ++k)
                    if (f->loops[k].blocks.front() > o.block) o.line = f->loops[k].line;
            if (!o.line) o.line = head ? head : first;
            o.file = src.path, o.about = true;
        }
        return true;
    }
    return false;
}

}  // namespace blit
