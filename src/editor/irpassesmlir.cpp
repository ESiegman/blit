// The IR after every pass, as MLIR's pass manager prints it (irpasses.hpp's
// recorder): Clang through ClangIR, and mlir-opt or a project's own tool like
// it, with the IR before and after every pass printed as the whole module,
// one pass at a time. What was printed before the first pass is where it
// begins; which passes changed something is found by comparing.
#include <algorithm>
#include <utility>

#include "irpasses.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kMark = "// -----// IR Dump ";

std::string symbol_at(std::string_view l) {
    size_t at = 0;
    for (; at < l.size() && l[at] != '@'; ++at)
        if (l[at] == '"') at = std::min(l.find('"', at + 1), l.size() - 1);
    if (at + 1 >= l.size()) return {};
    if (l[at + 1] == '"') return std::string(l.substr(at + 2, l.find('"', at + 2) - at - 2));
    size_t end = at + 1;
    while (end < l.size() && std::string_view("(){}<>:,= ").find(l[end]) == std::string_view::npos) ++end;
    return std::string(l.substr(at + 1, end - at - 1));
}

// A module's text: each operation with a name and a body of its own is a
// function's (or a module's in it), and the rest is the module's.
void dump(std::string_view text, std::string_view source, PassReader& out) {
    const IrAdapter* const ir = ir_adapter("mlir");
    if (!ir) return;
    const IrShown v = ir->show(text, source, false);
    IrShown rest, fn;
    std::string name;
    size_t indent = 0;
    bool module = false, in = false;
    size_t row = 0;
    for (size_t at = 0; at < v.text.size(); ++row) {
        const size_t nl = std::min(v.text.find('\n', at), v.text.size());
        const std::string_view l = std::string_view(v.text).substr(at, nl - at);
        at = nl + 1;
        const u32 line = row < v.line.size() ? v.line[row] : 0;
        const size_t blanks = std::min(l.find_first_not_of(' '), l.size());
        if (in) {
            // (Without the blocks a block is reached from, which their branches say too.)
            const size_t from = l.substr(blanks).starts_with('^') ? l.rfind("  // ") : std::string_view::npos;
            fn.text += std::string(from != std::string_view::npos && l.find("pred", from) != std::string_view::npos ? l.substr(0, from) : l) + "\n";
            fn.line.push_back(line);
            if (blanks == indent && l.substr(blanks).starts_with('}')) {
                out.unit(name, "mlir", std::move(fn));
                fn = {};
                in = false;
            }
            continue;
        }
        if (!module && !blanks && (l.starts_with("module") || l.starts_with("builtin.module") || l.starts_with("\"builtin.module\"")) && l.ends_with('{')) {
            module = true;
            indent = 2;
        } else if (blanks == indent && l.ends_with('{') && !(name = symbol_at(l)).empty()) {
            fn.text = std::string(l) + "\n";
            fn.line = {line};
            in = true;
            continue;
        }
        if (l.empty()) continue;
        rest.text += std::string(l) + "\n";
        rest.line.push_back(line);
    }
    if (!module) return;  // (a function by itself: the others are as they were)
    out.unit("", "mlir", std::move(rest));
    out.whole();
}

// "After CSEPass: cse ('func.func' operation: @sum) //----- //", and before MLIR 22 "After CSE (cse)".
void step(std::string_view l, PassReader& out) {
    l = l.substr(6);
    if (const size_t end = l.rfind("//----- //"); end != std::string_view::npos) l = l.substr(0, end);
    l = str_trim(l);
    std::vector<std::string> units;
    if (const size_t op = l.rfind(" operation"); op != std::string_view::npos && l.rfind("('", op) != std::string_view::npos) {
        const std::string_view on = l.substr(l.rfind("('", op));
        if (std::string s = symbol_at(on); !s.empty() && on.find("module'") == std::string_view::npos) units.push_back(std::move(s));
        l = str_trim(l.substr(0, l.rfind("('", op)));
    }
    const bool failed = l.ends_with(" Failed") || l.find(" Failed (") != std::string_view::npos;
    const size_t end = std::min({l.find(':'), l.find(" ("), l.find(" Failed"), l.size()});
    // (Its options as it was given them: the pass's name in a pipeline, then those in braces.)
    std::string detail(str_trim(l.substr(std::min(end + 1, l.size())), " ()"));
    std::erase_if(detail, [&, was = ' '](char c) mutable { return std::exchange(was, c) == ' ' && c == ' '; });
    out.step(std::string(l.substr(0, end)), std::move(detail), {}, units);
    if (failed) out.hidden("the pass failed");
}

void read(std::string_view text, std::string_view source, PassReader& out) {
    bool began = false;
    size_t at = text.starts_with(kMark) ? 0 : text.find("\n" + std::string(kMark));
    if (at != std::string_view::npos && at) ++at;
    while (at < text.size()) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        size_t next = text.find("\n" + std::string(kMark), at);
        const size_t end = text.find("\n" + std::string(kPassStopped), at);
        if (end < next) out.stopped(std::string(str_trim(text.substr(end + 1 + kPassStopped.size()))));
        const size_t to = std::min({next, end, text.size()});
        const std::string_view body = text.substr(std::min(nl + 1, to), to - std::min(nl + 1, to)), what = l.substr(kMark.size());
        if (what.starts_with("After ")) {
            step(what, out);
            dump(body, source, out);
            began = true;
        } else if (!std::exchange(began, true)) {
            dump(body, source, out);
        }
        if (end < next || next == std::string_view::npos) return;
        at = next + 1;
    }
}

const std::vector<std::string> kPrint{"--mlir-disable-threading", "--mlir-print-ir-before-all", "--mlir-print-ir-after-all", "--mlir-print-ir-module-scope", "--mlir-print-local-scope", "--mlir-print-debuginfo"};

}  // namespace

BLIT_PASSES(mlir, 150, {
    .name = "MLIR's passes (ClangIR)",
    .ir = "mlir",
    .began = "The MLIR the passes get",
    .numbered = PassNumbers::kSigned,
    .command = [](std::vector<std::string> compile) {
        std::vector<std::string> with{"-fclangir", "-emit-cir", "-o", "-"};
        for (const std::string& o : kPrint) with.insert(with.end(), {"-mmlir", o});
        compile.insert(compile.begin() + 1, with.begin(), with.end());
        return pass_from_errors(std::move(compile), std::string(kMark));
    },
    .read = read,
    .recorded = [](std::string_view, std::string_view text) { return text.find(kMark) != std::string_view::npos; },
    .tool = "-opt",
    .tool_default = "mlir-opt --canonicalize --cse",
    .tool_command = [](std::vector<std::string> words) {
        words.insert(words.end(), kPrint.begin(), kPrint.end());
        return pass_from_errors(std::move(words), std::string(kMark));
    },
})

}  // namespace blit
