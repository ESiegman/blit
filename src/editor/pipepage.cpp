// A pipeline's steps run one at a time (pipepage.hpp). A step is run by a
// small sh script, so that this machine and another are the same: its input
// is the file the step before it wrote, its output a file beside that one,
// of which only the start comes back. A step that gives more than blit keeps
// is ended as `| head` ends one.
#include "pipepage.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

#include "viewtext.hpp"

namespace blit {

namespace {

constexpr size_t kErrorsShown = 4000;    // bytes of what a step writes as errors
constexpr size_t kRowsShort = 6;         // lines of each step's output on the page
constexpr size_t kRowsChosen = 400;      // and of the chosen one's
constexpr size_t kRowBytes = 400;
constexpr std::string_view kMark = "blit-step ";

// (Each script's first words: base, id. The folder is the user's alone.)
constexpr std::string_view kFolder =
    "b=$1; d=$b/$2; shift 2\n"
    "case $b in '') b=${XDG_CACHE_HOME:-$HOME/.cache}/blit/pipelines; d=$b/${d#/};; esac\n";

// A step's output's size and start, and its errors'.
constexpr std::string_view kSay =
    "say() {\n"
    "  set -- $(wc -c <\"$d/$1.out\") $(wc -l <\"$d/$1.out\") \"$1\"\n"
    "  printf 'blit-step %s %s %s %s\\n' \"$(cat \"$d/$3.st\" 2>/dev/null || echo -1)\" \"$1\" \"$2\" \"$d/$3.out\"\n"
    "  head -c \"$shown\" \"$d/$3.out\"\n"
    "  head -c 4000 \"$d/$3.err\" >&2\n"
    "}\n";

// (What an earlier blit left is removed a day on: one that was killed cannot.
// A step's output goes to its file through tee, which writes what it reads
// at once: a Mac's head writes when it ends, and one stopped at the time
// limit would have kept nothing. head ends them both at the size kept, and
// what came after it is cut off.)
constexpr std::string_view kRun =
    "sh=$1 in=$2 out=$3 kept=$4 shown=$5 both=$6 step=$7; shift 7\n"
    "umask 077\n"
    "[ -d \"$d\" ] || { mkdir -p \"$d\" || exit 1; find \"$b\" -mindepth 1 -maxdepth 1 -type d -mtime +1 -exec rm -rf {} + 2>/dev/null; }\n"
    "for f do rm -f \"$d/$f.out\" \"$d/$f.err\" \"$d/$f.st\"; done\n"
    "[ -n \"$sh\" ] || { command -v bash >/dev/null 2>&1 && sh=bash || sh=sh; }\n"
    "case $in in '') in=/dev/null;; *) in=$d/$in.out;; esac\n"
    ": >\"$d/$out.err\"\n"
    "keep() { tee \"$d/$out.out\" | head -c \"$kept\" >/dev/null; }\n"
    "if [ -n \"$both\" ]; then\n"
    "  { \"$sh\" -c \"$step\" <\"$in\" 2>&1; echo $? >\"$d/$out.st\"; } | keep\n"
    "else\n"
    "  { { \"$sh\" -c \"$step\" <\"$in\" 2>&3 3>&-; echo $? >\"$d/$out.st\"; } | keep 3>&-; } 3>&1 | { head -c 1000000; cat >/dev/null; } >\"$d/$out.err\"\n"
    "fi\n"
    "[ \"$(wc -c <\"$d/$out.out\")\" -le \"$kept\" ] || { head -c \"$kept\" \"$d/$out.out\" >\"$d/$out.cut\" && mv -f \"$d/$out.cut\" \"$d/$out.out\"; }\n"
    "say \"$out\"\n";

std::string count(u64 n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3;) s.insert(at -= 3, ",");
    return s;
}

std::string size_text(u64 n) {
    if (n < 1024) return std::to_string(n) + " B";
    char b[32];
    double v = static_cast<double>(n) / 1024;
    const char* unit = "KB";
    if (v >= 1024) v /= 1024, unit = "MB";
    std::snprintf(b, sizeof b, v < 10 ? "%.1f %s" : "%.0f %s", v, unit);
    return b;
}

std::string time_text(u64 ns) {
    char b[32];
    if (ns < 1'000'000'000) std::snprintf(b, sizeof b, "%u ms", static_cast<unsigned>(ns / 1'000'000));
    else std::snprintf(b, sizeof b, "%.1f s", static_cast<double>(ns) / 1e9);
    return b;
}

// A line of output as a row: tabs as blanks, what cannot be shown as dots.
std::string row_text(std::string_view line) {
    std::string out;
    for (const char c : line.substr(0, kRowBytes)) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '\t') out.append(8 - out.size() % 8, ' ');
        else out += u < 0x20 || u == 0x7f ? '.' : c;
    }
    if (line.size() > kRowBytes) {
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();
        if (!out.empty() && static_cast<unsigned char>(out.back()) >= 0xC0) out.pop_back();
        out += "\xE2\x80\xA6";
    }
    return out;
}

}  // namespace

std::string pipe_key(const PipeChain& c, size_t step, std::string_view shell, std::string_view where) {
    const PipeStep& s = c.steps[step];
    std::string key(where);
    key += '\n';
    key += shell;
    key += '\n';
    key += c.before;
    key += '\n';
    key += s.errors_too ? "&" : "";
    key += '\n';
    key += s.text;
    return key;
}

void pipe_keep(const PipeChain& c, std::string_view shell, std::string_view where, std::vector<PipeResult>* results, std::vector<std::string>* gone) {
    size_t same = 0;
    while (same < results->size() && same < c.steps.size() && (*results)[same].step == pipe_key(c, same, shell, where)) ++same;
    for (size_t i = same; i < results->size(); ++i)
        if (!(*results)[i].file.empty()) gone->push_back((*results)[i].file);
    results->resize(same);
    // (One that waits or is due and is the same step may read otherwise: a setting changed.)
    for (size_t i = 0; i < c.steps.size(); ++i) {
        if (i >= results->size()) {
            results->emplace_back();
            results->back().step = pipe_key(c, i, shell, where);
        }
        PipeResult& r = (*results)[i];
        if (r.state == PipeResult::kDue || r.state == PipeResult::kWaits) r.state = c.steps[i].writes.empty() ? PipeResult::kDue : PipeResult::kWaits;
    }
}

std::vector<std::string> pipe_run_argv(const PipePlace& p, const PipeChain& c, size_t step, const std::string& in, const std::string& out, const std::vector<std::string>& gone) {
    const PipeStep& s = c.steps[step];
    std::vector<std::string> argv = {"/bin/sh", "-c", std::string(kFolder) + std::string(kSay) + std::string(kRun), "blit", p.base, p.id, p.shell, in, out,
                                     std::to_string(kPipeKept), std::to_string(kPipeShown), s.errors_too ? "1" : "", c.before + s.text};
    argv.insert(argv.end(), gone.begin(), gone.end());
    return argv;
}

std::vector<std::string> pipe_look_argv(const PipePlace& p, const std::string& out) {
    return {"/bin/sh", "-c", std::string(kFolder) + "shown=$2\n" + std::string(kSay) + "say \"$1\"\n", "blit", p.base, p.id, out, std::to_string(kPipeShown)};
}

std::vector<std::string> pipe_clear_argv(const PipePlace& p) {
    return {"/bin/sh", "-c", std::string(kFolder) + "rm -rf \"$d\"\n", "blit", p.base, p.id};
}

bool pipe_read_run(const std::string& out, const std::string& err, PipeResult* r) {
    const size_t nl = out.find('\n');
    std::string_view head = std::string_view(out).substr(0, nl);
    if (nl == std::string::npos || !head.starts_with(kMark)) {
        r->failed = err.empty() ? "it could not be run" : err.substr(0, err.find('\n'));
        return false;
    }
    head.remove_prefix(kMark.size());
    const auto number = [&](auto* n) {
        const auto [end, bad] = std::from_chars(head.data(), head.data() + head.size(), *n);
        head.remove_prefix(std::min(static_cast<size_t>(end - head.data()) + 1, head.size()));
        return bad == std::errc();
    };
    if (!number(&r->status) || !number(&r->bytes) || !number(&r->lines)) {
        r->failed = "what it gave could not be read";
        return false;
    }
    r->path = head;
    r->shown = out.substr(nl + 1);
    if (r->shown.size() > std::min<u64>(r->bytes, kPipeShown)) r->shown.resize(std::min<u64>(r->bytes, kPipeShown));  // (a newline the reader of lines added)
    r->errors = err.substr(0, kErrorsShown);
    r->cut = r->bytes >= kPipeKept;
    if (r->bytes && r->lines == 0) r->lines = 1;
    if (r->cut) r->status = 0;  // (ended by blit, as it had given enough)
    return true;
}

PipePage pipe_page(const PipeChain& c, const std::vector<PipeResult>& results, size_t chosen, const std::string& where) {
    PipePage p;
    ViewText t;
    const auto end = [&](int step) {
        t.end();
        p.step_of.push_back(step);
    };
    if (c.steps.empty()) {
        t.put("Type a pipeline (cat log | grep error | sort), or put the cursor on one."), end(-1);
        t.put("Each step's output is shown here as you type.", 4), end(-1);
    } else {
        t.put("In " + where + (c.before.empty() ? "" : ", after " + c.before.substr(0, c.before.size() - 4)), 4), end(-1);
    }
    if (!c.wrong.empty()) t.put(c.wrong, 5), end(-1);
    for (size_t i = 0; i < c.steps.size(); ++i) {
        const int step = static_cast<int>(i);
        const PipeResult none, &r = i < results.size() ? results[i] : none;
        end(-1);
        p.heads.push_back(static_cast<u32>(p.step_of.size()));
        std::string head;
        for (const char ch : c.steps[i].text) head += ch == '\n' || ch == '\t' ? ' ' : ch;
        t.put((i == chosen ? "\xE2\x96\xB8 " : "  ") + std::to_string(i + 1) + "  " + head, 3);
        const bool after = i > 0 && i - 1 < results.size() && results[i - 1].state != PipeResult::kDone;
        switch (r.state) {
            case PipeResult::kDue: t.put(after ? "   after the step before it" : "   to run", 4); break;
            case PipeResult::kRuns: t.put("   running\xE2\x80\xA6", 4); break;
            case PipeResult::kWaits: break;
            case PipeResult::kDone:
                if (!r.failed.empty()) break;
                t.put("   " + (r.bytes ? count(r.lines) + (r.lines == 1 ? " line, " : " lines, ") + size_text(r.bytes) : std::string("nothing")) + ", " + time_text(r.took_ns), 4);
                if (r.status > 0) t.put("   exit " + std::to_string(r.status), 5);
        }
        end(step);
        const auto say = [&](std::string_view s, u8 style) { t.put("     "), t.put(s, style), end(step); };
        if (r.state == PipeResult::kWaits) {
            say(after ? "Waits for the step before it, then for Enter:" : "Waits for you: Enter runs it", 5);
            say(c.steps[i].writes, 4);
            continue;
        }
        if (r.state != PipeResult::kDone) continue;
        if (!r.failed.empty()) {
            say(r.failed, 5);
            continue;
        }
        if (r.late) say("Stopped at the time limit: this is what it gave until then (Enter runs it with no limit)", 5);
        if (r.stopped) say("Stopped: this is what it gave until then", 5);
        if (r.cut) say("It gave more than " + size_text(kPipeKept) + ": only that much goes on to the next step", 5);
        const auto rows = [&](std::string_view s, size_t most, u8 style) {
            size_t shown = 0;
            for (; shown < most && !s.empty(); ++shown) {
                const size_t nl = std::min(s.find('\n'), s.size());
                say(row_text(s.substr(0, nl)), style);
                s.remove_prefix(std::min(nl + 1, s.size()));
            }
            return shown;
        };
        rows(r.errors, i == chosen ? 40 : 3, 5);
        const size_t shown = rows(r.shown, i == chosen ? kRowsChosen : kRowsShort, 0);
        if (r.lines > shown) say("\xE2\x80\xA6 " + count(r.lines - shown) + " more" + (r.lines - shown == 1 ? " line" : " lines"), 4);
    }
    if (!c.steps.empty()) {
        end(-1);
        t.put("Enter run the step   r run all again   s stop   o whole output", 4), end(-1);
    }
    p.text = std::move(t.text), p.off = std::move(t.off), p.style = std::move(t.style);
    return p;
}

}  // namespace blit
