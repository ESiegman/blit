#include "runlines.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <tuple>
#include <utility>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// What a line has after one of lit's words ("RUN:"), which starts the line or stands after something that is no word's.
bool after_word(std::string_view line, std::string_view word, std::string_view* rest) {
    for (size_t at = line.find(word); at != std::string_view::npos; at = line.find(word, at + 1))
        if (!at || (!std::isalnum(static_cast<u8>(line[at - 1])) && line[at - 1] != '_')) return *rest = trim(line.substr(at + word.size())), true;
    return false;
}

using Defined = std::vector<std::pair<std::string, std::string>>;  // ("%{name}", its text)

std::string expanded(std::string text, const Defined& defined) {
    for (int depth = 0; depth < 8 && text.size() < 64 * 1024; ++depth) {
        bool any = false;
        for (const auto& [name, value] : defined)
            for (size_t at = 0; (at = text.find(name, at)) != std::string::npos && text.size() < 64 * 1024; at += value.size()) text.replace(at, name.size(), value), any = true;
        if (!any) break;
    }
    return text;
}

// The tool a command's first word names, and how it is written there
// ("/x/llc", "llc-21", "%llc_dwarf", "llc.exe"); -1: none of them.
int tool_named(std::string_view word, std::span<const std::string_view> tools) {
    std::string name(path_base(word));
    if (name.starts_with('%')) name.erase(0, 1);
    std::ranges::replace(name, '_', '-');
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    for (size_t k = 0; k < tools.size(); ++k) {
        if (!name.starts_with(tools[k])) continue;
        const std::string_view more = std::string_view(name).substr(tools[k].size());
        if (more.empty() || more == "-dwarf" || (more.size() > 1 && more[0] == '-' && more.substr(1).find_first_not_of("0123456789.") == std::string_view::npos)) return static_cast<int>(k);
    }
    return -1;
}

// Whether a word has something in it that only lit can say ("%t", "%{x}"): a % before a letter or a brace.
bool lits_own(std::string_view w) {
    for (size_t at = w.find('%'); at != std::string_view::npos; at = w.find('%', at + 1)) {
        if (at + 1 < w.size() && w[at + 1] == '%') ++at;
        else if (at + 1 < w.size() && (std::isalpha(static_cast<u8>(w[at + 1])) || w[at + 1] == '{' || w[at + 1] == '(')) return true;
    }
    return false;
}

// Options that have a tool write a file or load a library of the test's own: a
// file's words are not taken for those.
bool touches_files(std::string_view option) {
    static constexpr std::string_view kThose[] = {"-o", "-load", "-load-pass-plugin", "-info-output-file", "-pass-remarks-output", "-split-dwarf-file", "-split-dwarf-output", "-stats-json", "-time-trace", "-time-trace-file"};
    return std::ranges::find(kThose, llvm_option_name(option)) != std::end(kThose);
}

// One command of a RUN line: what its words come to.
struct Command {
    std::vector<std::string> words;
    bool itself = false;  // (the test's file is one of them, or its input)
};

// The program's words alone: without what lit or the shell has before it (not, env A=1, %if x %{).
void without_prefix(std::vector<std::string>* words) {
    size_t at = 0;
    while (at < words->size()) {
        const std::string& w = (*words)[at];
        const size_t eq = w.find('=');
        if (w == "%if") {
            while (at < words->size() && (*words)[at] != "%{") ++at;
        } else if (w != "not" && w != "--crash" && w != "env" && w != "%{" && w != "%}" && w != "%else" && (!eq || eq == std::string::npos || w[0] == '-' || w[0] == '%')) {
            break;
        }
        if (at < words->size()) ++at;
    }
    words->erase(words->begin(), words->begin() + static_cast<std::ptrdiff_t>(at));
}

void runs_of(const std::string& line, u32 first, u32 last, std::span<const std::string_view> tools, std::vector<ToolRun>* out) {
    const std::vector<ShWord> words = sh_line(line);
    std::string before;
    bool piped = false;
    for (size_t i = 0; i < words.size();) {
        Command c;
        for (; i < words.size(); ++i) {
            const ShWord& w = words[i];
            if (!w.op) {
                // (2> and the like: the number is the file's, not a word.)
                if (i + 1 < words.size() && words[i + 1].op && words[i + 1].at == w.end && words[i + 1].text[0] == '>' && w.text.find_first_not_of("0123456789") == std::string::npos) continue;
                if (w.text == "%s") c.itself = true;
                else c.words.push_back(w.text);
                continue;
            }
            if (w.text.find_first_of("<>") == std::string::npos) break;
            if (i + 1 < words.size() && !words[i + 1].op) c.itself |= words[++i].text == "%s" && w.text == "<";
        }
        without_prefix(&c.words);
        const int tool = c.words.empty() ? -1 : tool_named(c.words[0], tools);
        if (tool >= 0) {
            ToolRun r;
            r.line = first, r.last = last, r.tool = static_cast<size_t>(tool), r.itself = c.itself;
            if (piped && !c.itself) r.before = before;
            r.words.emplace_back(tools[r.tool]);
            for (std::string& o : llvm_options(std::span(c.words).subspan(1))) {
                if (o.size() > 1 && o[0] == '-' && !touches_files(o) && !lits_own(o)) r.words.push_back(std::move(o));
            }
            out->push_back(std::move(r));
        }
        before = c.words.empty() ? std::string() : std::string(path_base(c.words[0]));
        piped = i < words.size() && words[i].text.starts_with('|') && words[i].text != "||";
        if (i < words.size()) ++i;
    }
}

}  // namespace

std::vector<ToolRun> tool_runs(std::string_view text, std::span<const std::string_view> tools) {
    std::vector<ToolRun> out;
    Defined defined;
    std::string going;  // (a line that goes on on the next one)
    enum { kNone, kRun, kDefine } what = kNone;
    u32 n = 0, first = 0, last = 0;
    const auto done = [&] {
        if (what == kRun) runs_of(expanded(going, defined), first, last, tools, &out);
        if (const size_t eq = going.find('='); what == kDefine && eq != std::string::npos) {
            const std::string name(trim(std::string_view(going).substr(0, eq))), value(trim(std::string_view(going).substr(eq + 1)));
            const auto had = std::ranges::find(defined, name, &std::pair<std::string, std::string>::first);
            if (had != defined.end()) had->second = value;
            else if (name.starts_with("%{") && name.ends_with('}')) defined.emplace_back(name, value);
        }
        going.clear();
        what = kNone;
    };
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl), rest;
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        ++n;
        if (line.find(':') == std::string_view::npos && line.find("END.") == std::string_view::npos) continue;
        if (after_word(line, "END.", &rest)) break;
        const bool run = after_word(line, "RUN:", &rest);
        if (!run && !after_word(line, "REDEFINE:", &rest) && !after_word(line, "DEFINE:", &rest)) continue;
        if (what != (run ? kRun : kDefine)) done(), what = run ? kRun : kDefine, first = n;
        last = n;
        const bool more = rest.ends_with('\\');
        if (more) rest.remove_suffix(1);
        going += (going.empty() ? "" : " ") + std::string(trim(rest));
        if (!more) done();
    }
    done();
    return out;
}

const ToolRun* tool_run_for(std::span<const ToolRun> runs, u32 line) {
    const ToolRun* best = nullptr;
    const auto rank = [line](const ToolRun& r) { return std::tuple(!(line && r.line <= line && line <= r.last), r.tool, !r.itself); };
    for (const ToolRun& r : runs)
        if (!best || rank(r) < rank(*best)) best = &r;
    return best;
}

std::vector<std::string> llvm_options(std::span<const std::string> words) {
    // (Those whose value can be a word of its own, of the tools a RUN line is read for.)
    static constexpr std::string_view kValued[] = {"-mtriple", "-triple", "-march", "-arch", "-mcpu", "-mattr", "-o", "-target"};
    std::vector<std::string> out;
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i].starts_with("--") && words[i].size() > 2 ? words[i].substr(1) : words[i];
        if (std::ranges::find(kValued, std::string_view(w)) != std::end(kValued) && i + 1 < words.size()) w += "=" + words[++i];
        for (const auto& [was, now] : {std::pair<std::string_view, std::string_view>{"-triple=", "-mtriple="}, {"-target=", "-mtriple="}, {"-arch=", "-march="}})
            if (w.starts_with(was)) w = std::string(now) + w.substr(was.size());
        out.push_back(std::move(w));
    }
    return out;
}

std::string_view llvm_option_name(std::string_view word) {
    if (word.size() == 3 && word.starts_with("-O")) return word.substr(0, 2);
    return word.substr(0, word.find('='));
}

void llvm_options_add(std::vector<std::string>* options, std::span<const std::string> more) {
    for (std::string& w : llvm_options(more)) {
        const std::string_view name = llvm_option_name(w);
        const auto had = std::ranges::find_if(*options, [&](const std::string& o) { return llvm_option_name(o) == name; });
        if (had != options->end() && name != "-mattr" && w.starts_with('-')) *had = std::move(w);
        else options->push_back(std::move(w));
    }
}

std::vector<std::string> llc_options(const ToolRun& run) {
    static constexpr std::string_view kTarget[] = {"-mtriple", "-march", "-mcpu", "-mattr"};
    static constexpr std::string_view kNot[] = {"-filetype", "-run-pass", "-debug", "-debug-only", "-stats", "-time-passes", "-asm-show-inst"};
    std::vector<std::string> out;
    for (size_t i = 1; i < run.words.size(); ++i) {
        const std::string& w = run.words[i];
        const std::string_view name = llvm_option_name(w);
        if (run.words[0] != "llc" ? std::ranges::find(kTarget, name) == std::end(kTarget)
                                  : std::ranges::find(kNot, name) != std::end(kNot) || name.starts_with("-stop-") || name.starts_with("-start-") || name.starts_with("-print-") || name.starts_with("-pass-remarks"))
            continue;
        out.push_back(w);
    }
    return out;
}

}  // namespace blit
