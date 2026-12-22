// The IR after every pass, as LLVM prints it (irpasses.hpp's recorder): Clang
// and opt with -print-changed, which prints the function a pass ran on (the
// file, for a pass over all of it) where the pass changed it and says so
// where it did not. A log of -print-after-all is read too. A pass added by a
// plugin is one of them, by its own name.
#include <algorithm>
#include <charconv>

#include "irpasses.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

// The numbers of metadata and of attribute sets go: they are counted again
// in each text printed, and what they are the numbers of is not printed
// with a function. The places -print-inst-debug-locs writes after an
// instruction say its line.
std::string clean(std::string_view l, std::string_view source, u32* line) {
    if (const size_t dbg = l.rfind("!dbg !"); dbg != std::string_view::npos) {
        if (const size_t c = l.find(" ; ", dbg); c != std::string_view::npos) {
            // (clip.hpp:1:33 @[ sum.cpp:15:30 ]: inlined there, the file's own line of it.)
            for (std::string_view at = l.substr(c + 3); !at.empty() && !*line;) {
                const size_t next = at.find(" @[ ");
                std::string_view place = at.substr(0, next);
                at = next == std::string_view::npos ? std::string_view{} : at.substr(next + 4);
                place = str_trim_right(place, " ]");
                std::vector<u32> numbers;
                while (numbers.size() < 2) {
                    size_t from = place.size();
                    while (from && digit(place[from - 1])) --from;
                    if (from == place.size() || !from || place[from - 1] != ':') break;
                    u32 n = 0;
                    std::from_chars(place.data() + from, place.data() + place.size(), n);
                    numbers.push_back(n);
                    place = place.substr(0, from - 1);
                }
                if (!numbers.empty() && same_source(place, source)) *line = numbers.back();
            }
            l = l.substr(0, c);
        }
    }
    // (The blocks a block is reached from, which their branches say too.)
    if (const size_t from = l.find("; preds = "); from != std::string_view::npos && !l.starts_with(' ')) l = str_trim_right(l.substr(0, from));
    std::string out;
    for (size_t i = 0; i < l.size();) {
        if (l[i] == '"') {
            const size_t end = std::min(l.find('"', i + 1), l.size() - 1) + 1;
            out += l.substr(i, end - i);
            i = end;
            continue;
        }
        if (l[i] == ' ' && i + 2 < l.size() && (l[i + 1] == '!' || l[i + 1] == '#') && digit(l[i + 2])) {
            size_t end = i + 2;
            while (end < l.size() && digit(l[end])) ++end;
            if (out.ends_with("!dbg")) {  // (", !dbg !7", or a define's " !dbg !7 {")
                out.resize(out.size() - 4);
                while (out.ends_with(' ') || out.ends_with(',')) out.pop_back();
            }
            i = end;
            continue;
        }
        out += l[i++];
    }
    return out;
}

bool debug_line(std::string_view t) {
    return t.starts_with("#dbg_") || t.starts_with("call void @llvm.dbg.") || t.starts_with("tail call void @llvm.dbg.") || t.starts_with("declare void @llvm.dbg.");
}

// The name after an @ (its quotes taken off).
std::string name_at(std::string_view l) {
    const size_t at = l.find('@');
    if (at == std::string_view::npos) return {};
    if (at + 1 < l.size() && l[at + 1] == '"') return std::string(l.substr(at + 2, l.find('"', at + 2) - at - 2));
    return std::string(l.substr(at + 1, l.find('(', at) - at - 1));
}

// A text printed: its functions, and (of the whole file's) what is outside them.
// False: neither, a loop by itself.
bool dump(std::string_view text, std::string_view source, PassReader& out) {
    const bool file = text.find("; ModuleID = ") != std::string_view::npos;
    IrShown rest, fn, said;  // (said: the comment before a function, which is its)
    std::string name;
    bool in = false, any = false, blank = true;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at), t = str_trim(l);
        at = nl + 1;
        if (debug_line(t)) continue;
        u32 line = 0;
        if (in || l.starts_with("define ")) {
            if (!in) fn = std::move(said), said = {}, name = name_at(l), in = true;
            fn.text += clean(l, source, &line) + "\n";
            fn.line.push_back(line);
            if (l == "}") {
                out.unit(name, "llvm-ir", std::move(fn));
                fn = {};
                in = false;
                any = true;
            }
            continue;
        }
        if (t.starts_with("; Function Attrs:")) {
            said.text = std::string(l) + "\n";
            said.line = {0};
            continue;
        }
        if (!file || t.starts_with('!') || t.starts_with("attributes #") || t.starts_with("; ModuleID") || t.starts_with("source_filename") || t.starts_with('^')) {
            said = {};
            continue;
        }
        if (t.empty() && blank) continue;
        blank = t.empty();
        rest.text += said.text + clean(l, source, &line) + "\n";
        rest.line.insert(rest.line.end(), said.line.begin(), said.line.end());
        rest.line.push_back(line);
        said = {};
    }
    if (file) {
        while (rest.text.ends_with("\n\n")) rest.text.pop_back(), rest.line.pop_back();
        out.unit("", "llvm-ir", std::move(rest));
        out.whole();
    }
    return any || file;
}

// "*** IR Dump After SROAPass on _Z4normRK5Point ***", and its like.
struct Mark {
    enum { kNone, kStart, kDump, kSame, kGone, kLost, kIgnored } kind = kNone;
    std::string_view pass, on;
};
Mark mark_of(std::string_view l) {
    if (l.starts_with("; ")) l.remove_prefix(2);
    if (!l.starts_with("*** IR ")) return {};
    l = str_trim_right(l, " \r:");
    if (!l.ends_with("***")) return {};
    l = str_trim(l.substr(7, l.size() - 10));
    if (l == "Dump At Start") return {Mark::kStart, {}, {}};
    Mark m;
    auto cut = [&](std::string_view end) {
        if (!l.ends_with(end)) return false;
        l.remove_suffix(end.size());
        return true;
    };
    if (cut(" omitted because no change")) m.kind = Mark::kSame;
    else if (cut(" ignored") || cut(" filtered out")) m.kind = Mark::kIgnored;
    else if (cut(" invalidated") || cut(" (invalidated)")) m.kind = Mark::kLost;
    else m.kind = l.starts_with("Deleted After ") ? Mark::kGone : Mark::kDump;
    for (const std::string_view how : {"Dump After ", "Deleted After ", "Pass "}) {
        if (!l.starts_with(how)) continue;
        l.remove_prefix(how.size());
        const size_t on = l.find(" on ");
        m.pass = l.substr(0, on);
        if (on != std::string_view::npos) m.on = l.substr(on + 4);
        return m;
    }
    return {};  // (a text from before a pass: the one after the last)
}

void step(const Mark& m, PassReader& out) {
    std::vector<std::string> units;
    std::string on;
    if (m.on.starts_with('(') && m.on.ends_with(')')) {  // (functions that call one another)
        for (size_t at = 1; at < m.on.size();) {
            const size_t end = std::min(m.on.find(", ", at), m.on.size() - 1);
            units.emplace_back(m.on.substr(at, end - at));
            at = end + 2;
        }
    } else if (const size_t in = m.on.find(" in function "); in != std::string_view::npos) {
        on = std::string(m.on.substr(0, in));
        units.emplace_back(m.on.substr(in + 13));
    } else if (!m.on.empty() && m.on != "[module]") {
        units.emplace_back(m.on);
    }
    out.step(std::string(m.pass), {}, std::move(on), units);
}

void read(std::string_view text, std::string_view source, PassReader& out) {
    Mark open;
    size_t from = 0;
    std::string_view loop;  // (what the last pass ran on, where that was a loop)
    auto close = [&](size_t to) {
        if (open.kind == Mark::kStart) dump(text.substr(from, to - from), source, out);
        if (open.kind != Mark::kDump) return;
        step(open, out);
        if (!dump(text.substr(from, to - from), source, out)) out.hidden("it printed only the loop it ran on: what it changed is with the next pass's");
    };
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        if (l == kPassStopped) {
            close(at);
            return out.stopped(std::string(str_trim(text.substr(std::min(nl + 1, text.size())))));
        }
        if (l == kPassEnd) {
            close(at);
            std::vector<std::string> names;
            for (at = nl + 1; at < text.size(); at = std::min(text.find('\n', at), text.size()) + 1)
                if (text.substr(at, 7) == "define ") names.push_back(name_at(text.substr(at, text.find('\n', at) - at)));
            return out.ended(names, '@');
        }
        if (const Mark m = mark_of(l); m.kind != Mark::kNone) {
            close(at);
            open = m;
            from = std::min(nl + 1, text.size());
            if (!m.on.empty()) loop = m.on.contains(" in function ") ? m.on : std::string_view{};
            if (m.kind == Mark::kSame) step(m, out);
            if (m.kind == Mark::kGone) {
                step(m, out);
                out.gone(m.on);
            }
            // (A manager of passes is none itself. The compiler names no more
            // than the pass: it ran on the loop of the one before it.)
            if (m.kind == Mark::kLost && !m.pass.starts_with("PassManager<")) {
                step({m.kind, m.pass, m.on.empty() ? loop : m.on}, out);
                out.hidden("what it ran on is gone: what it changed is with the next pass's");
            }
        } else if (l.starts_with("*** IR ") || l.starts_with("; *** IR ")) {
            close(at);
            open = {};
        }
        at = nl + 1;
    }
    close(text.size());
}

constexpr const char* kMark = "^[*][*][*] IR Dump";

std::vector<std::string> command(std::vector<std::string> compile) {
    const std::vector<std::string> with{"-S", "-emit-llvm", "-g", "-fno-discard-value-names", "-mllvm", "-print-changed", "-o", "-"};
    compile.insert(compile.begin() + 1, with.begin(), with.end());
    // (From LLVM 20 on: a loop's pass prints the function, and each instruction its line.)
    return pass_from_errors(std::move(compile), kMark, "-mllvm -print-loop-func-scope -mllvm -print-inst-debug-locs", true);
}

}  // namespace

BLIT_PASSES(llvm, 100, {
    .name = "LLVM's passes",
    .ir = "llvm-ir",
    .began = "The IR the passes get",
    .numbered = PassNumbers::kSigned,
    .command = command,
    .read = read,
    .recorded = [](std::string_view, std::string_view text) { return text.find("*** IR Dump A") != std::string_view::npos; },
    .tool = "opt",
    .tool_default = "opt -passes='default<O2>'",
    .tool_command = [](std::vector<std::string> words) {
        for (size_t k = 1; k < words.size();) {  // (what is said below: each may be there once)
            const std::string_view w = std::string_view(words[k]).substr(words[k].starts_with("--") ? 1 : 0);
            const size_t n = w == "-o" ? std::min<size_t>(2, words.size() - k) : w == "-S" || w == "-disable-output" || w == "-print-changed" ? 1 : 0;
            words.erase(words.begin() + static_cast<std::ptrdiff_t>(k), words.begin() + static_cast<std::ptrdiff_t>(k + n));
            k += !n;
        }
        words.insert(words.end(), {"-S", "-o", "-", "-print-changed"});
        return pass_from_errors(std::move(words), kMark, "-print-loop-func-scope -print-inst-debug-locs", true);
    },
})

}  // namespace blit
