// The IR after every pass, as GCC dumps it (irpasses.hpp's recorder): a file
// for each pass, its number before its name (sum.cpp.143t.sra), with every
// function the pass ran on: GIMPLE ('t', and the passes over the whole
// program that print functions, 'i'), then RTL ('r'). A pass that ran and
// changed nothing writes them all the same, so what changed is found by
// comparing. A pass added by a plugin has a file of its own too.
#include <algorithm>
#include <map>

#include "ircompilers.hpp"
#include "irpasses.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kFile = "@@ pass ";  // (before each file, in the script's answer)

// A dump file's functions, as printed: each its name ("": none said, as in
// the first dump, only its first line), and its text.
struct Function {
    std::string name;
    std::string head;  // the line it is declared on
    IrShown shown;
};
struct Dump {
    std::string pass, number;
    bool rtl = false;
    std::vector<Function> functions;
};

// The functions' bodies in a GIMPLE dump's text: what a pass logs before them goes.
void bodies(IrShown v, const std::string& name, std::vector<Function>* out) {
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < v.text.size();) {
        const size_t nl = std::min(v.text.find('\n', at), v.text.size());
        lines.push_back(std::string_view(v.text).substr(at, nl - at));
        at = nl + 1;
    }
    std::vector<Function> found;
    for (size_t k = 1; k < lines.size(); ++k) {
        if (lines[k] != "{" || lines[k - 1].empty() || lines[k - 1].starts_with(' ') || lines[k - 1].starts_with(";;")) continue;
        size_t from = k - 1, to = k;
        while (from && lines[from - 1].starts_with("__attribute__")) --from;
        while (to < lines.size() && lines[to] != "}") ++to;
        if (to == lines.size()) break;
        Function f;
        f.name = name;
        f.head = lines[k - 1];
        for (size_t l = from; l <= to; ++l) {
            f.shown.text += std::string(lines[l]) + "\n";
            f.shown.line.push_back(l < v.line.size() ? v.line[l] : 0);
        }
        found.push_back(std::move(f));
        k = to;
    }
    // (Under a function's own heading: its last, as the pass left it.)
    if (!name.empty() && found.size() > 1) found.erase(found.begin(), found.end() - 1);
    std::ranges::move(found, std::back_inserter(*out));
}

// An RTL dump's instructions, under the function's heading: what the pass
// logs, and the registers' uses it counts, go.
std::string instructions(std::string_view heading, std::string_view text) {
    std::string out;
    std::string_view first;  // (its first instruction, "(note 1 ": where that comes again the function is printed again, and the last is what the pass left)
    bool in = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with(' ') && !l.starts_with('\t'))
            in = std::ranges::any_of(std::initializer_list<std::string_view>{"(note", "(insn", "(jump_insn", "(call_insn", "(code_label", "(barrier", "(debug_insn", "(jump_table_data"}, [&](std::string_view w) { return l.starts_with(w); });
        if (!in || l.empty()) continue;
        if (l.starts_with('(')) {
            const std::string_view which = l.substr(0, l.find(' ', std::min(l.find(' '), l.size() - 1) + 1));
            if (first.empty()) first = which;
            else if (which == first) out.clear();
        }
        out += std::string(l) + "\n";
    }
    return !out.empty() ? std::string(heading) + "\n\n" + out : std::string();
}

Dump dump(std::string_view file, std::string_view text, std::string_view source) {
    Dump d;
    const size_t dot = file.rfind('.'), before = dot == std::string_view::npos || !dot ? dot : file.rfind('.', dot - 1);
    if (before == std::string_view::npos) return d;
    d.pass = file.substr(dot + 1);
    d.number = file.substr(before + 1, dot - before - 1);
    d.rtl = d.number.ends_with('r');
    const IrAdapter* const ir = ir_adapter(d.rtl ? "gcc-rtl" : "gimple");
    if (!ir || d.pass == "original") return d;  // (that one is C's syntax, not GIMPLE: a syntax tree's)
    constexpr std::string_view kHead = ";; Function ";
    auto start = [&](size_t from) {
        for (size_t at = from; (at = text.find(kHead, at)) != std::string_view::npos; ++at)
            if (!at || text[at - 1] == '\n') return at;
        return text.size();
    };
    size_t at = start(0);
    if (at == text.size()) {
        if (!d.rtl) bodies(ir->show(text, source, false), {}, &d.functions);
        return d;
    }
    while (at < text.size()) {
        const size_t next = start(at + 1), nl = std::min(text.find('\n', at), text.size());
        // ";; Function norm (_Z4normRK5Point, funcdef_no=1, ...)": its name in the object file.
        const std::string_view heading = text.substr(at, nl - at);
        const size_t no = heading.find(", funcdef_no="), open = no == std::string_view::npos ? no : heading.rfind(" (", no);
        if (open != std::string_view::npos && nl < next) {
            const std::string name(heading.substr(open + 2, no - open - 2));
            const std::string_view body = text.substr(nl + 1, next - nl - 1);
            if (!d.rtl) {
                bodies(ir->show(body, source, false), name, &d.functions);
            } else if (const std::string all = instructions(heading, body); !all.empty()) {
                d.functions.push_back({name, {}, ir->show(all, source, false)});
            }
        }
        at = next;
    }
    return d;
}

void read(std::string_view text, std::string_view source, PassReader& out) {
    std::vector<Dump> dumps;
    std::string stopped;
    for (size_t at = text.starts_with(kFile) ? 0 : text.find("\n" + std::string(kFile)); at < text.size();) {
        if (text[at] == '\n') ++at;
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view file = str_trim(text.substr(at + kFile.size(), nl - at - kFile.size()));
        size_t next = std::min(text.find("\n" + std::string(kFile), nl), text.size());
        if (const size_t end = text.find("\n" + std::string(kPassStopped), nl); end < next) {
            stopped = str_trim(text.substr(end + 1 + kPassStopped.size()));
            next = end;
            text = text.substr(0, end);
        }
        if (Dump d = dump(file, text.substr(std::min(nl + 1, next), next - std::min(nl + 1, next)), source); !d.functions.empty()) dumps.push_back(std::move(d));
        at = next;
    }
    // The first dump has the functions as they are declared: named as the later ones name them.
    std::map<std::string, std::string> named;
    for (const Dump& d : dumps)
        for (const Function& f : d.functions)
            if (!f.name.empty() && !f.head.empty()) named.emplace(f.head, f.name);
    std::map<std::string, size_t> last;  // (the last dump each is in)
    for (size_t k = 0; k < dumps.size(); ++k)
        for (Function& f : dumps[k].functions) {
            if (f.name.empty()) {
                const auto it = named.find(f.head);
                f.name = it != named.end() ? it->second : f.head;
            }
            last[f.name] = k;
        }
    for (size_t k = 0; k < dumps.size(); ++k) {
        Dump& d = dumps[k];
        std::vector<std::string> units;
        for (const Function& f : d.functions) units.push_back(f.name);
        // (One in no later dump is gone, inlined or not used: with the next pass that is over them all.)
        std::vector<std::string> gone;
        for (const auto& [name, in] : last)
            if (k && in == k - 1 && in + 1 < dumps.size()) gone.push_back(name), units.push_back(name);
        if (k) out.step(d.pass, d.number + "." + d.pass, {}, units);
        for (Function& f : d.functions) out.unit(f.name, d.rtl ? "gcc-rtl" : "gimple", std::move(f.shown));
        for (const std::string& g : gone) out.gone(g);
    }
    out.stopped(std::move(stopped));
}

// (Each dump under its file's name.)
constexpr const char* kEach = "for f in \"$b\"[0-9][0-9][0-9][tri].*; do [ -f \"$f\" ] || continue; echo; echo \"@@ pass ${f##*/}\"; cat \"$f\"; done\n";

std::vector<std::string> command(std::vector<std::string> compile) {
    // (No addresses, nor the numbers of an instruction's neighbours: they differ where nothing else does.)
    const std::vector<std::string> with{"-S", "-fdump-tree-all-lineno", "-fdump-ipa-all-lineno", "-fdump-rtl-all", "-fdump-noaddr", "-fdump-unnumbered-links"};
    compile.insert(compile.begin() + 1, with.begin(), with.end());
    std::vector<std::string> out{"sh", "-c",
                                 "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-passes.XXXXXX\") || exit 1\n"
                                 "trap 'rm -rf \"$d\"' EXIT\n"
                                 "\"$@\" -o \"$d/out.s\" 2>\"$d/said\" </dev/null; s=$?\n"
                                 "b=$d/out.\n"
                                 "for f in \"$d\"/*.[0-9][0-9][0-9]t.cfg; do [ -f \"$f\" ] && b=${f%[0-9][0-9][0-9]t.cfg}; done\n"
                                 "if [ $s != 0 ] && [ ! -f \"$f\" ]; then cat \"$d/said\" >&2; exit $s; fi\n" + std::string(kEach) +
                                 "[ $s = 0 ] || { echo; echo \"" + std::string(kPassStopped) + "\"; tail -n 40 \"$d/said\"; }",
                                 "sh"};
    out.insert(out.end(), std::make_move_iterator(compile.begin()), std::make_move_iterator(compile.end()));
    return out;
}

bool dump_file(std::string_view name) { return gcc_dump_file(name, 't') || gcc_dump_file(name, 'r') || gcc_dump_file(name, 'i'); }

}  // namespace

BLIT_PASSES(gcc, 200, {
    .name = "GCC's passes",
    .ir = "gimple",
    .began = "The GIMPLE the passes get",
    .numbered = PassNumbers::kSuffix,
    .command = command,
    .read = read,
    .recorded = [](std::string_view name, std::string_view) { return dump_file(name); },
    // (One of the dumps in a folder: the others of its file.)
    .gather = [](const std::string& file) {
        const size_t dot = file.rfind('.');
        return std::vector<std::string>{"sh", "-c", "b=$1\n" + std::string(kEach), "sh", file.substr(0, file.rfind('.', dot - 1) + 1)};
    },
})

}  // namespace blit
