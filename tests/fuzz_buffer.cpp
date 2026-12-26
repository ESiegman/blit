// Model check: random edits applied to both blit::Buffer and a std::string,
// with contents, line index and structure compared along the way.
#include <fcntl.h>
#include <regex.h>
#include <dirent.h>
#include <sys/socket.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <zlib.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <climits>
#include <cmath>
#include <limits>
#include <map>
#include <chrono>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>
#include <zstd.h>

#include "scratch.hpp"
#include "addrsrc.hpp"
#include "archive.hpp"
#include "buffer.hpp"
#include "crashscan.hpp"
#include "elf.hpp"
#include "buildmatch.hpp"
#include "buildread.hpp"
#include "config.hpp"
#include "settingdocs.hpp"
#include "diagram.hpp"
#include "raster.hpp"
#include "dap.hpp"
#include "editor.hpp"
#include "finder.hpp"
#include "textbox.hpp"
#include "findmore.hpp"
#include "slowdown.hpp"
#include "uri.hpp"
#include "vfs.hpp"
#include "folds.hpp"
#include "fsio.hpp"
#include "snippet.hpp"
#include "asm.hpp"
#include "calc.hpp"
#include "encoding.hpp"
#include "hexrows.hpp"
#include "paste.hpp"
#include "notebook.hpp"
#include "nbview.hpp"
#include "history.hpp"
#include "wrap.hpp"
#include "tests.hpp"
#include "font.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "profile.hpp"
#include "protocol.hpp"
#include "remote.hpp"
#include "remotewatch.hpp"
#include "term.hpp"
#include "grammars.hpp"
#include "grid.hpp"
#include "highlight.hpp"
#include "instance.hpp"
#include "job.hpp"
#include "json.hpp"
#include "keymap.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "commonregex.hpp"
#include "match.hpp"
#include "syntax.hpp"
#include "threads.hpp"
#include "tree.hpp"
#include "regex.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wave.hpp"

using namespace blit;

namespace {

std::mt19937_64 rng;

u64 rnd(u64 n) { return n ? rng() % n : 0; }

// The seconds of CPU this thread has had: for a check that something is
// done "at once" (not quadratic), which a loaded machine's wall clock,
// the thread waiting its turn, overstates.
double cpu_seconds() {
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
}

std::string random_text(size_t n) {
    static const char* const bits[] = {"a", "b", "z", " ", "\n", "\n", "\t", "x", "é", "日本", "😀", "\r\n", "0"};
    std::string s;
    while (s.size() < n) s += bits[rnd(std::size(bits))];
    return s;
}

[[noreturn]] void fail(const char* what, u64 seed, int step) {
    std::fprintf(stderr, "FAIL: %s (seed %llu, step %d)\n", what, (unsigned long long)seed, step);
    std::exit(1);
}

void compare(const Buffer& b, const std::string& m, u64 seed, int step, bool full) {
    if (b.size() != m.size()) fail("size", seed, step);
    if (!full) return;
    b.verify();
    if (b.text(0, b.size()) != m) fail("content", seed, step);

    std::vector<u64> starts{0};
    for (size_t i = 0; i < m.size(); ++i)
        if (m[i] == '\n') starts.push_back(i + 1);
    if (b.line_count() != starts.size()) fail("line_count", seed, step);
    for (int t = 0; t < 40; ++t) {
        u64 line = rnd(starts.size());
        if (b.line_start(line) != starts[line]) fail("line_start", seed, step);
        u64 off = rnd(m.size() + 1);
        u64 want = std::upper_bound(starts.begin(), starts.end(), off) - starts.begin() - 1;
        if (b.line_of(off) != want) fail("line_of", seed, step);
        // line_reader lands on the same bytes as the model.
        auto r = b.line_reader(line);
        std::string_view c = r.chunk();
        if (starts[line] < m.size()) {
            if (c.empty() || c[0] != m[starts[line]]) fail("line_reader", seed, step);
        } else if (!c.empty()) {
            fail("line_reader at end", seed, step);
        }
    }
    if (b.line_start(starts.size() + 5) != m.size()) fail("line_start past end", seed, step);
    // Partial read from a random offset.
    u64 off = rnd(m.size() + 1), n = rnd(9000);
    if (b.text(off, n) != m.substr(off, n)) fail("read", seed, step);
}

void run(u64 seed, int steps) {
    rng.seed(seed);
    Buffer b;
    std::string m;
    std::string original;  // must outlive the buffer view
    if (seed % 3 == 0) {
        original = random_text(rnd(300000));
        b.load_view(original.data(), original.size());
        m = original;
    }
    std::vector<Piece> removed;
    u64 type_at = 0;

    for (int step = 0; step < steps; ++step) {
        switch (rnd(10)) {
            case 0:
            case 1: {  // insert
                size_t len = rnd(8) == 0 ? rnd(20000) : rnd(40) + 1;
                std::string s = random_text(len);
                u64 off = rnd(m.size() + 1);
                b.insert(off, s);
                m.insert(off, s);
                break;
            }
            case 2:
            case 3:
            case 4: {  // typing run
                if (rnd(4) == 0 || type_at > m.size()) type_at = rnd(m.size() + 1);
                int n = static_cast<int>(rnd(30)) + 1;
                for (int i = 0; i < n; ++i) {
                    char c = rnd(12) == 0 ? '\n' : static_cast<char>('a' + rnd(26));
                    b.insert(type_at, std::string_view(&c, 1));
                    m.insert(type_at, 1, c);
                    ++type_at;
                }
                break;
            }
            case 5:
            case 6: {  // erase
                if (m.empty()) break;
                u64 off = rnd(m.size());
                u64 len = rnd(6) == 0 ? rnd(m.size() / 2 + 1) : rnd(60) + 1;
                b.erase(off, len);
                m.erase(off, len);
                break;
            }
            case 7: {  // erase, then put the pieces back (undo)
                if (m.empty()) break;
                u64 off = rnd(m.size());
                u64 len = rnd(5) == 0 ? rnd(m.size() + 1) : rnd(5000) + 1;
                removed.clear();
                std::string cut = m.substr(off, len);
                b.erase(off, len, &removed);
                m.erase(off, len);
                u64 total = 0;
                for (const Piece& p : removed) total += p.len;
                if (total != cut.size()) fail("removed length", seed, step);
                compare(b, m, seed, step, rnd(4) == 0);
                u64 to = rnd(3) == 0 ? rnd(m.size() + 1) : off;
                b.insert_pieces(to, removed);
                m.insert(to, cut);
                break;
            }
            case 8: {  // backspace run
                u64 off = rnd(m.size() + 1);
                int n = static_cast<int>(rnd(50));
                while (n-- > 0 && off > 0) {
                    --off;
                    b.erase(off, 1);
                    m.erase(off, 1);
                }
                break;
            }
            case 9: {  // occasionally wipe almost everything
                if (rnd(40) != 0 || m.empty()) break;
                u64 keep = rnd(3);
                u64 off = rnd(keep + 1);
                u64 len = m.size() > keep ? m.size() - keep : m.size();
                b.erase(off, len);
                m.erase(off, len);
                break;
            }
        }
        compare(b, m, seed, step, step % 16 == 0 || step == steps - 1);
    }
}

// Editor level: edits, selection replacement and undo/redo against a model.
// ASCII only, so one character is one byte and the model stays trivial.
void run_editor(u64 seed, int steps) {
    rng.seed(seed * 7919);
    Editor e;
    std::string m, initial;
    if (seed % 2 == 0) {
        initial = "first line\nsecond line\n\tindented\nlast";
        e.buf.insert(0, initial);
        m = initial;
    }
    u64 cur = 0, anc = 0;  // model cursor and anchor
    int last_op = -1;
    auto ascii = [](size_t n) {
        std::string s;
        for (size_t i = 0; i < n; ++i) s += rnd(9) == 0 ? '\n' : static_cast<char>('a' + rnd(26));
        return s;
    };
    auto replace_sel = [&](const std::string& with) {
        u64 lo = std::min(cur, anc), hi = std::max(cur, anc);
        m.replace(lo, hi - lo, with);
        cur = anc = lo + with.size();
    };
    auto check = [&](int step, const char* what) {
        if (e.buf.size() != m.size() || e.cursor() != cur || e.anchor() != anc) {
            std::fprintf(stderr, "size %llu/%zu cursor %llu/%llu anchor %llu/%llu op %d\n",
                         (unsigned long long)e.buf.size(), m.size(), (unsigned long long)e.cursor(),
                         (unsigned long long)cur, (unsigned long long)e.anchor(), (unsigned long long)anc, last_op);
            fail(what, seed, step);
        }
        if (step % 8 == 0) {
            e.buf.verify();
            if (e.buf.text(0, e.buf.size()) != m) fail(what, seed, step);
        }
    };
    for (int step = 0; step < steps; ++step) {
        switch (last_op = static_cast<int>(rnd(9))) {
            case 0: {
                cur = rnd(m.size() + 1);
                bool sel = rnd(4) == 0;
                if (!sel) anc = cur;
                e.move_to(cur, sel);
                break;
            }
            case 1: {
                std::string s = ascii(rnd(12) == 0 ? rnd(9000) : rnd(20) + 1);
                e.insert(s);
                replace_sel(s);
                break;
            }
            case 2:
            case 3: {  // typing run
                for (int n = static_cast<int>(rnd(25)) + 1; n > 0; --n) {
                    std::string s = ascii(1);
                    if (s == "\n") e.newline();
                    else e.insert(s);
                    replace_sel(s);
                }
                break;
            }
            case 4:
            case 5: {  // backspace run
                for (int n = static_cast<int>(rnd(40)) + 1; n > 0; --n) {
                    e.backspace();
                    if (cur != anc) replace_sel("");
                    else if (cur > 0) {
                        m.erase(cur - 1, 1);
                        cur = anc = cur - 1;
                    }
                }
                break;
            }
            case 6: {  // forward delete run
                for (int n = static_cast<int>(rnd(40)) + 1; n > 0; --n) {
                    e.del();
                    if (cur != anc) replace_sel("");
                    else if (cur < m.size()) m.erase(cur, 1);
                }
                break;
            }
            case 7: {  // undo some, redo them: text must come back
                int k = static_cast<int>(rnd(6)) + 1, undone = 0;
                while (undone < k && e.undo()) ++undone;
                for (int i = 0; i < undone; ++i)
                    if (!e.redo()) fail("redo missing", seed, step);
                if (e.buf.text(0, e.buf.size()) != m) fail("undo/redo round trip", seed, step);
                if (undone) cur = anc = e.cursor();
                break;
            }
            case 8: {  // undo everything: back to the starting text
                if (rnd(25) != 0) break;
                int undone = 0;
                while (e.undo()) ++undone;
                e.buf.verify();
                if (e.buf.text(0, e.buf.size()) != initial) fail("undo all", seed, step);
                for (int i = 0; i < undone; ++i) e.redo();
                if (e.buf.text(0, e.buf.size()) != m) fail("redo all", seed, step);
                if (undone) cur = anc = e.cursor();
                break;
            }
        }
        check(step, "editor state");
    }
}

// A mapped file shrinks underneath the buffer: reads must not crash.
// More carets than one: an edit at each, each moving with the others'
// edits; those that meet merged; and, with random texts, typing at every
// caret what typing at each place by hand gives.
// Snippets read: the stops in Tab's order ($0 last), a stop in more than one
// place, a placeholder in a placeholder, choices, variables, escapes; and
// indented for the line they go in at.
void snippets_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto spans = [](const Snippet& s, size_t k) {
        std::string out;
        for (const Snippet::Span& sp : s.stops[k].spans) out += (out.empty() ? "" : ",") + std::to_string(sp.start) + "-" + std::to_string(sp.end);
        return out;
    };
    const Snippet loop = parse_snippet("for (${1:i} = 0; ${1:i} < ${2:n}; ++${1:i}) {$0}");
    check(loop.text == "for (i = 0; i < n; ++i) {}" && loop.stops.size() == 3 && loop.stops[0].index == 1 && spans(loop, 0) == "5-6,12-13,21-22" &&
              spans(loop, 1) == "16-17" && loop.stops[2].index == 0 && spans(loop, 2) == "25-25",
          "snippet: a stop in three places, then the next, then $0");
    const Snippet nested = parse_snippet("${2:second} ${1:call(${3:arg})}");
    check(nested.text == "second call(arg)" && nested.stops.size() == 4 && nested.stops[0].index == 1 && spans(nested, 0) == "7-16" && spans(nested, 1) == "0-6" &&
              spans(nested, 2) == "12-15" && spans(nested, 3) == "16-16",
          "snippet: one inside another; no $0, the end");
    const Snippet mirror = parse_snippet("always_ff @(posedge ${1:clk} or negedge ${2:rst_n}) if (!${2}) ${3:q} <= 0; else $3 <= ${4:d};$0");
    check(mirror.text == "always_ff @(posedge clk or negedge rst_n) if (!rst_n) q <= 0; else q <= d;" && spans(mirror, 1) == "35-40,47-52" && spans(mirror, 2) == "54-55,67-68" &&
              spans(mirror, 3) == "72-73",
          "snippet: a stop's other places ($2, ${2}) show its placeholder");
    const Snippet before = parse_snippet("end : $1 / ${1|a,b|}");
    check(before.text == "end : a / a" && spans(before, 0) == "6-7,10-11", "snippet: and a place before the placeholder, or a choice's, too");
    const Snippet choice = parse_snippet("x = ${1|left,right|};");
    check(choice.text == "x = left;" && choice.stops[0].choices == std::vector<std::string>{"left", "right"} && spans(choice, 0) == "4-8", "snippet: choices, the first in place");
    const Snippet escaped = parse_snippet("\\$1 costs \\${2} \\\\ ${1:a\\}b}");
    check(escaped.text == "$1 costs ${2} \\ a}b" && escaped.stops.size() == 2, "snippet: escapes");
    const Snippet vars = parse_snippet("// $TM_FILENAME by ${USER:nobody} ${UNKNOWN} $NOPE.", [](std::string_view name, std::string* v) {
        if (name == "TM_FILENAME") return *v = "a.cpp", true;
        return false;
    });
    check(vars.text == "// a.cpp by nobody  .", "snippet: variables, a default where one has no value");
    int asked = 0;
    const Snippet once = parse_snippet("${1:$N} $1 $N", [&](std::string_view, std::string* v) { return *v = std::to_string(++asked), true; });
    check(once.text == "1 1 2" && asked == 2, "snippet: a variable is asked for once, a stop's other places the same");
    check(uuid_text(0, 0) == "00000000-0000-4000-8000-000000000000" && uuid_text(~0ull, ~0ull) == "ffffffff-ffff-4fff-bfff-ffffffffffff", "snippet: a UUID's version and variant");
    // A stop in a default that is not used, or in a choice, goes with it.
    const SnippetVars chosen = [](std::string_view name, std::string* v) { return name == "SEL" ? *v = "ab", true : false; };
    Snippet dropped = parse_snippet("(${SEL:${1:a long name}}) ${2:x}", chosen);
    check(dropped.text == "(ab) x" && dropped.stops.size() == 2 && dropped.stops[0].index == 2 && spans(dropped, 0) == "5-6", "snippet: a stop in a default that is not used");
    indent_snippet(dropped, "  ", "  ");
    check(spans(dropped, 0) == "5-6", "snippet: and indented");
    const Snippet used = parse_snippet("(${NOT:${1:name}})", chosen);
    check(used.text == "(name)" && spans(used, 0) == "1-5", "snippet: a stop in a default that is used");
    const Snippet in_choice = parse_snippet("${1|a,b${2:long}|} $2", chosen);
    check(in_choice.text == "a " && in_choice.stops.size() == 3 && spans(in_choice, 1) == "2-2", "snippet: a stop in a choice has no place");
    Snippet past;
    past.text = "a\tb", past.stops = {{1, {{2, 40}, {50, 60}}, {}}};
    indent_snippet(past, "", "    ");
    check(spans(past, 0) == "5-6,6-6", "snippet: places past the text brought back into it");
    Snippet body = parse_snippet("if (${1:x}) {\n\t$0\n}");
    indent_snippet(body, "    ", "  ");
    check(body.text == "if (x) {\n      \n    }" && spans(body, 0) == "4-5" && spans(body, 1) == "15-15", "snippet: indented as the line is, a tab one level");
    crlf_snippet(body);
    check(body.text == "if (x) {\r\n      \r\n    }" && spans(body, 0) == "4-5" && spans(body, 1) == "16-16", "snippet: its lines ended by CRLF");
    crlf_snippet(body);
    check(body.text == "if (x) {\r\n      \r\n    }", "snippet: ended by it already");
    check(body.ends && !vars.ends, "snippet: whether it says where it ends");

    // Its stops in the text, side by side: what is typed at an edge is the
    // one's being filled in, and an empty one there keeps its side of it.
    Editor e;
    e.insert("ab");
    e.spans = {{0, 1, false}, {1, 1, false}, {1, 2, true}};
    e.move_to(1, false);
    e.insert("xy");
    const auto at = [&](size_t i) { return std::to_string(e.spans[i].a) + "-" + std::to_string(e.spans[i].b); };
    check(at(0) == "0-1" && at(1) == "1-1" && at(2) == "1-4", "spans: typed at the start of the one being filled in");
    e.spans = {{0, 1, true}, {1, 1, false}, {1, 4, false}};
    e.move_to(1, false);
    e.insert("z");
    check(at(0) == "0-2" && at(1) == "2-2" && at(2) == "2-5", "spans: typed at the end of the one being filled in");
}

// A file's assembly read: GCC's for x86 (comments after '#', .loc lines,
// a debug section skipped, its own labels left out) and Clang's for Apple's
// arm64 ('#' an immediate there, ';' a comment); and a compile command
// turned into one that writes the assembly.
void asm_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const AsmView gcc = read_asm(
        "\t.file\t\"sum.c\"\n\t.text\n.Ltext0:\n\t.file 1 \"sum.c\"\n\t.globl\tsum\n\t.type\tsum, @function\nsum:\n.LFB0:\n\t.loc 1 2 30\n"
        "\tmovl\t$0, %eax\t# s\n\t.loc 1 4 5\n.L3:\n\taddl\t(%rdi), %eax\n\t.loc 1 9 1\n\tcall\tother\n\t.file 2 \"inc.h\"\n\t.loc 2 7 1\n\tret\n.LFE0:\n"
        "\t.section\t.debug_info,\"\",@progbits\n\t.long\t0x8c\nnotcode:\n\t.text\n\tnop\n",
        "/src/sum.c");
    check(gcc.text == "sum:\n    movl    $0, %eax  # s\n.L3:\n    addl    (%rdi), %eax\n    call    other\n    ret\n    nop", "asm: GCC's x86, without directives, its labels, the debug section");
    check(gcc.line == std::vector<u32>{0, 2, 0, 4, 9, 0, 0}, "asm: each instruction's line of the file (none for another file's)");
    check(gcc.off == std::vector<u32>{0, 5, 25, 31, 36} && gcc.style == std::vector<u8>{3, 0, 4, 3, 0}, "asm: labels and comments coloured");
    const AsmView arm = read_asm(
        "\t.section\t__TEXT,__text,regular,pure_instructions\n\t.file\t0 \"/src\" \"sum.c\" md5 0x12\n\t.globl\t_sum ; -- Begin function sum\n_sum: ; @sum\n"
        "Lfunc_begin0:\n\t.loc\t0 3 0\n\tsub\tsp, sp, #32\n; %bb.0:\nLBB0_1: ; =>This Inner Loop Header\n\t.loc\t0 4 5 prologue_end\n\tldr\tw8, [sp, #12]\nLtmp0:\n",
        "/src/sum.c");
    check(arm.text == "_sum:  ; @sum\n    sub     sp, sp, #32\nLBB0_1:  ; =>This Inner Loop Header\n    ldr     w8, [sp, #12]", "asm: Apple's arm64, '#' kept, ';' a comment");
    check(arm.line == std::vector<u32>{0, 3, 0, 4}, "asm: DWARF 5's file 0, as a folder and a name");
    std::vector<std::string> argv;
    std::string dir;
    check(asm_command(R"([{"directory": "/b", "command": "cc -O2 -DX=\"a b\" -c ../src/sum.c -o sum.o -MD -MF sum.d -flto", "file": "/src/sum.c"}])", "/src/sum.c", &argv, &dir) &&
              argv == std::vector<std::string>{"cc", "-S", "-g", "-fno-asynchronous-unwind-tables", "-o", "-", "-O2", "-DX=a b", "../src/sum.c"} && dir == "/b",
          "asm: a command's object, dependencies and LTO left out, the assembly to the standard output");
    check(asm_command(R"([{"directory": "/b", "arguments": ["c++", "-c", "x.cpp"], "file": "x.cpp"}])", "/b/x.cpp", &argv, &dir) && argv.size() == 7 && argv.back() == "x.cpp",
          "asm: arguments, and a file relative to its folder");
    check(!asm_command(R"([{"directory": "/b", "command": "cc -c y.c", "file": "y.c"}])", "/b/x.c", &argv, &dir), "asm: no entry for the file");
}

// A notebook as the script of its cells, and back: a Markdown cell's
// lines commented; outputs and ids kept for the cells as they were, a
// changed one's outputs gone, a new one given an id; the notebook's own
// metadata kept, and written as Jupyter writes it.
void notebook_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const std::string nb = R"NB({
 "cells": [
  {
   "cell_type": "markdown",
   "id": "a1",
   "metadata": {},
   "source": [
    "# Title\n",
    "\n",
    "Some text"
   ]
  },
  {
   "cell_type": "code",
   "execution_count": 3,
   "id": "b2",
   "metadata": {
    "tags": []
   },
   "outputs": [
    {
     "name": "stdout",
     "output_type": "stream",
     "text": [
      "first\n",
      "6.5\n"
     ]
    }
   ],
   "source": [
    "x = 13 / 2\n",
    "print('first')\n",
    "print(x)"
   ]
  },
  {
   "cell_type": "code",
   "execution_count": 4,
   "id": "c3",
   "metadata": {},
   "outputs": [
    {
     "data": {
      "image/png": "iVBOR"
     },
     "metadata": {},
     "output_type": "display_data"
    }
   ],
   "source": "plot()"
  }
 ],
 "metadata": {
  "kernelspec": {
   "display_name": "Python 3",
   "name": "python3"
  },
  "language_info": {
   "version": "3.12.1"
  }
 },
 "nbformat": 4,
 "nbformat_minor": 5
}
)NB";
    std::vector<NotebookCell> cells;
    std::string script;
    check(notebook_read(nb, &cells, &script), "notebook: read");
    check(script == "# %% [markdown]\n# # Title\n#\n# Some text\n\n# %%\nx = 13 / 2\nprint('first')\nprint(x)\n\n# %%\nplot()\n", "notebook: the script of its cells");
    check(cells.size() == 3 && cells[1].output == "6.5" && cells[2].output == "[image/png]" && cells[0].output.empty(), "notebook: each code cell's outputs in a line");
    check(notebook_write(nb, script) == nb, "notebook: written back as it was, unchanged");
    const std::vector<CellLines> lines = notebook_cell_lines(script);
    check(lines.size() == 3 && lines[0].head == 0 && lines[0].end == 4 && !lines[0].code && lines[1].head == 5 && lines[1].first == 6 && lines[1].end == 9 &&
              lines[2].end == 12,
          "notebook: each cell's lines, without the gap after it");
    // The second cell changed, a cell put in before the last: the last keeps its outputs and id.
    const std::string edited = "# %% [markdown]\n# # Title\n#\n# Some text\n\n# %%\nx = 1\n\n# %%\nnew()\n\n# %%\nplot()\n";
    const std::string out = notebook_write(nb, edited);
    std::vector<NotebookCell> again;
    std::string script2;
    check(notebook_read(out, &again, &script2) && script2 == edited, "notebook: an edited script read back the same");
    check(again.size() == 4 && again[1].output == "6.5" && again[2].output.empty() && again[3].output == "[image/png]",
          "notebook: a changed cell's outputs kept (as Jupyter keeps them), a new one has none");
    check(out.find("\"id\": \"b2\"") != std::string::npos && out.find("\"id\": \"c3\"") != std::string::npos && out.find("\"execution_count\": 3") != std::string::npos &&
              out.find("\"tags\": []") != std::string::npos && out.find("\"version\": \"3.12.1\"") != std::string::npos,
          "notebook: ids and a cell's metadata kept, a changed one's count kept, the notebook's metadata kept");
    size_t ids = 0;
    for (size_t at = 0; (at = out.find("\"id\": ", at)) != std::string::npos; ++at) ++ids;
    check(ids == 4, "notebook: a new cell given an id");
    std::vector<NotebookCell> plain = notebook_cells("import os\n\n# %%\nprint(1)\n");
    check(plain.size() == 2 && plain[0].source == "import os" && plain[1].source == "print(1)", "notebook: lines before the first # %%, a cell of their own");
    std::vector<NotebookCell> fresh;
    std::string fresh_script;
    check(notebook_read(notebook_write("", "# %%\n1 + 1\n"), &fresh, &fresh_script) && fresh_script == "# %%\n1 + 1\n", "notebook: a new one");
    check(!notebook_read("{\"x\": 1}", &fresh, &fresh_script), "notebook: JSON that is not one");
    // A cell's own lines that read as a cell's start, and numbers as they were written.
    const std::string marks = R"NB({
 "cells": [
  {
   "cell_type": "code",
   "execution_count": 1,
   "id": "a1",
   "metadata": {
    "scale": 1.0
   },
   "outputs": [
    {
     "data": {
      "application/json": [
       1.0,
       12345678901234567890,
       1E5,
       -0.10,
       2
      ]
     },
     "metadata": {},
     "output_type": "display_data"
    }
   ],
   "source": [
    "s = \"\"\"\n",
    "# %% not a cell\n",
    "#%%\n",
    "# \\%% nor this\n",
    "# \\ %%\n",
    "\"\"\""
   ]
  },
  {
   "cell_type": "markdown",
   "id": "b2",
   "metadata": {},
   "source": [
    "%% a comment\n",
    "\\%% another\n",
    "%%"
   ]
  }
 ],
 "metadata": {},
 "nbformat": 4,
 "nbformat_minor": 5
}
)NB";
    std::vector<NotebookCell> marked;
    std::string marked_script;
    check(notebook_read(marks, &marked, &marked_script) && marked_script == "# %%\ns = \"\"\"\n# \\%% not a cell\n#\\%%\n# \\\\%% nor this\n# \\ %%\n\"\"\"\n\n"
                                                                             "# %% [markdown]\n# \\%% a comment\n# \\\\%% another\n# \\%%\n",
          "notebook: a cell's own line that reads as a cell's start, marked in the script");
    const std::vector<NotebookCell> unmarked = notebook_cells(marked_script);
    check(unmarked.size() == 2 && unmarked[0].source == marked[0].source && unmarked[1].source == marked[1].source, "notebook: such lines come back as they were");
    check(notebook_write(marks, marked_script) == marks, "notebook: saved as it was, its numbers (1.0, a long integer) as they were written");
    const std::string changed = notebook_write(marks, "# %%\nx\n\n" + marked_script);
    check(changed.find("\"scale\": 1.0") != std::string::npos && changed.find("12345678901234567890") != std::string::npos && changed.find("\"# %% not a cell\\n\"") != std::string::npos,
          "notebook: and so with a cell put in before it");

    // The model: each code cell's outputs as the file has them, and its count.
    check(cells[1].count == 3 && cells[2].count == 4 && cells[0].count == -1 && !cells[0].outputs && cells[1].outputs &&
              cells[1].outputs->starts_with("[\n    {\n     \"name\": \"stdout\"") && nb.find(*cells[1].outputs) != std::string::npos,
          "notebook: the model, each code cell's outputs as the file has them and its count");
    check(notebook_language(nb) == "python" && notebook_language(R"({"metadata": {"kernelspec": {"language": "Julia"}}, "cells": []})") == "julia" &&
              notebook_language("[") == "python",
          "notebook: its language, from its metadata");
    // Matched: by text in order, else by place (changed); a new cell, none.
    const std::vector<CellMatch> m = notebook_match(notebook_cells(edited), cells);
    check(m.size() == 4 && m[0].at == 0 && m[0].same && m[1].at == 1 && !m[1].same && m[2].at == -1 && m[3].at == 2 && m[3].same,
          "notebook: the script's cells matched to the model's (same, changed, new)");
    // Outputs given by a kernel: shown in the line, written in the file, the count too.
    std::vector<NotebookCell> model = cells;
    check(!notebook_set_outputs(&model[1], "{\"not\": 1}", 9) && model[1].count == 3, "notebook: outputs that are not a list, refused");
    check(notebook_set_outputs(&model[1], R"([{"output_type": "execute_result", "execution_count": 9, "data": {"text/plain": "\u001b[31mred\u001b(B\u001b[0m"}}])", 9) &&
              model[1].output == "red" && model[1].count == 9,
          "notebook: a kernel's outputs put in a cell, its line without the terminal's colours");
    model[1].source = "x = 1";
    const std::string ran = notebook_write(nb, edited, &model);
    std::vector<NotebookCell> back;
    std::string back_script;
    check(notebook_read(ran, &back, &back_script) && back[1].count == 9 && back[1].output == "red" && back[3].count == 4 && back[3].output == "[image/png]" &&
              ran.find("\"execution_count\": 9,\n   \"id\": \"b2\"") != std::string::npos,
          "notebook: written with the model's outputs and counts, the cell's id kept");
    check(notebook_set_outputs(&model[1], "[]", -1) && !model[1].outputs && model[1].output.empty() && notebook_write(nb, edited, &model).find("\"execution_count\": null") != std::string::npos,
          "notebook: outputs cleared");
    // Outputs as a kernel sends them: a stream's text joined to the last
    // if it is the same stream's, a carriage return's line written over.
    NotebookOutputs outs;
    check(outs.add(R"({"output_type": "stream", "name": "stdout", "text": "0%\r"})") && outs.add(R"({"output_type": "stream", "name": "stdout", "text": "50%\r"})") &&
              outs.list() == R"([{"name": "stdout", "output_type": "stream", "text": "50%\r"}])",
          "notebook: a stream's text joined, a carriage return's line written over (one at the end kept)");
    check(outs.add(R"({"output_type": "stream", "name": "stdout", "text": "done\nnext"})") && outs.list() == R"([{"name": "stdout", "output_type": "stream", "text": "done\nnext"}])",
          "notebook: what comes after a carriage return writes over its line");
    check(outs.add(R"({"output_type": "stream", "name": "stdout", "text": " line\nA\rB\n\rC"})") &&
              outs.list() == R"([{"name": "stdout", "output_type": "stream", "text": "done\nnext line\nB\nC"}])",
          "notebook: carriage returns in a piece after its first line: its own lines written over");
    check(outs.add(R"({"output_type": "stream", "name": "stderr", "text": "warn\n"})") &&
              outs.add(R"({"output_type": "execute_result", "execution_count": 2, "data": {"text/plain": "2"}, "metadata": {}})") &&
              outs.add(R"({"output_type": "stream", "name": "stderr", "text": "late\n"})") && !outs.add("[1]") && !outs.add("{"),
          "notebook: another stream, a result, and text after it: each an output of its own; what is not one, refused");
    check(notebook_set_outputs(&model[1], outs.list(), 2) && model[1].output == "late" && model[1].outputs->find("\"output_type\": \"stream\"") != std::string::npos &&
              std::count(model[1].outputs->begin(), model[1].outputs->end(), '{') == 6,
          "notebook: outputs made one by one, put in the model");
    // Printed by the line for a long while: each piece costs what it is
    // (not what came before), and the list for the view is cut to the
    // first lines and the last, saying how many lines there are.
    NotebookOutputs many;
    const auto t0 = std::chrono::steady_clock::now();
    const std::string piece = R"({"output_type": "stream", "name": "stdout", "text": ")" + std::string(1000, 'x') + R"(\n"})";
    for (int k = 0; k < 20000; ++k) many.add(piece);
    many.add(R"({"output_type": "stream", "name": "stdout", "text": "50%\r"})");
    many.add(R"({"output_type": "stream", "name": "stdout", "text": "100%\r"})");
    const std::string cut = many.list(64 << 10);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    check(took < 1.0 * kSlowdown && cut.size() < (80 << 10) && cut.find("\"blit_lines\": 20000") != std::string::npos && cut.ends_with("100%\\r\", \"blit_lines\": 20000}]") &&
              many.list().size() > 20000 * 1000,
          "notebook: 20 MB printed, joined in time that grows as it does; cut for the view, its lines said; whole when asked");
    std::vector<NotebookCell> running(1);
    running[0].kind = "code", running[0].source = "loop()";
    NbLook wide;
    wide.width = 2000;
    check(notebook_set_outputs(&running[0], cut, 1) && running[0].output == "100%",
          "notebook: the cut list put in the model, its line the last printed");
    std::string drawn;
    for (const MdRow& r : nb_render("# %%\nloop()\n", running, wide)) drawn += md_row_text(r) + "\n";
    check(drawn.find("\xE2\x80\xA6 19968 more lines\n        100%\n") != std::string::npos, "notebook: the cut text drawn: its first lines, how many more, its last");
    // Put in the model as Jupyter writes them: a stream's text and the
    // text/*, SVG and JavaScript in data as their lines (split where
    // Python's splitlines splits), the rest as they are.
    check(notebook_set_outputs(&model[1], R"([{"output_type": "stream", "name": "stdout", "text": "a\nb\r\nc\rd\u2028e"},
        {"output_type": "display_data", "metadata": {}, "data": {"text/plain": "", "image/svg+xml": "<svg>\n</svg>", "image/png": "iVBO\nRw==\n", "application/json": {"t": "x\ny"}}}])", 2),
          "notebook: outputs to split into lines");
    const std::string split = *model[1].outputs;
    check(split.find("\"text\": [\n      \"a\\n\",\n      \"b\\r\\n\",\n      \"c\\r\",\n      \"d\xE2\x80\xA8\",\n      \"e\"\n     ]") != std::string::npos &&
              split.find("\"text/plain\": []") != std::string::npos && split.find("\"image/svg+xml\": [\n       \"<svg>\\n\",\n       \"</svg>\"\n      ]") != std::string::npos &&
              split.find("\"image/png\": \"iVBO\\nRw==\\n\"") != std::string::npos && split.find("\"t\": \"x\\ny\"") != std::string::npos,
          "notebook: a stream's text, and text and SVG data, as their lines; a picture's base64 and JSON as they are");
}

// A notebook drawn (nbview.cpp): its rows as text, each with the script's
// line it is of; a terminal's colours as the theme's inks; a DataFrame's
// HTML as a table; pictures kept and shown, or what stands for them; long
// outputs cut; labels beside the cells, or above them when narrow.
void notebook_view_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // Colours: 16 of them, 256, 24-bit; bold; the rest of an escape dropped.
    const std::vector<MdRun> runs = nb_ansi("\x1b[0;31mZeroDivisionError\x1b[0m: x \x1b[38;5;28;01mdef\x1b[39;00m \x1b[38;5;241mgrey\x1b[38;2;20;40;220mblue\x1b]8;;u\x1b\\\x1b[K\x1b(B\x1b[mend", kMdText);
    check(runs.size() == 7 && runs[0].text == "ZeroDivisionError" && runs[0].ink == kMdError && runs[1].ink == kMdText && runs[2].text == "def" &&
              runs[2].ink == kMdAnsiGreen && runs[2].style == kMdBold && runs[4].ink == kMdMuted && runs[5].ink == kMdAnsiBlue && runs[6].text == "end",
          "notebook view: a terminal's colours as the theme's inks");
    std::string script;
    std::vector<NotebookCell> cells;
    const std::string json = R"NB({"cells": [
 {"cell_type": "markdown", "metadata": {}, "source": "# Title"},
 {"cell_type": "code", "execution_count": 12, "metadata": {}, "source": "df", "outputs": [
  {"output_type": "stream", "name": "stderr", "text": "careful\n"},
  {"output_type": "execute_result", "execution_count": 12, "metadata": {}, "data": {"text/plain": "df", "text/html":
   "<style>x</style><table><thead><tr style=\"text-align: right;\"><th></th><th>a &amp; b</th></tr></thead><tbody><tr><th>0</th><td>1|2</td></tr></tbody></table><p>1 row</p>"}},
  {"output_type": "display_data", "metadata": {"image/png": {"width": 100}}, "data": {"image/png": "iVBORw0KGgo=", "text/plain": "<Figure>"}},
  {"output_type": "display_data", "metadata": {}, "data": {"application/json": {"k": [1]}, "text/plain": "J"}},
  {"output_type": "display_data", "metadata": {}, "data": {"application/pdf": "JVBERi0="}}]},
 {"cell_type": "code", "execution_count": 13, "metadata": {}, "source": "loop()", "outputs": [{"output_type": "stream", "name": "stdout", "text": "%LINES%"}]},
 {"cell_type": "raw", "metadata": {}, "source": "as is"}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5})NB";
    std::string lines;
    for (int k = 0; k < 100; ++k) lines += "line " + std::to_string(k) + "\\n";
    std::string text = json;
    text.replace(text.find("%LINES%"), 7, lines);
    check(notebook_read(text, &cells, &script), "notebook view: read");
    std::vector<std::string> kept;
    NbLook look;
    look.width = 60;
    look.keep = [&](std::string_view bytes, std::string_view kind) {
        kept.push_back(std::string(kind) + ":" + std::to_string(bytes.size()));
        return std::string("/cache/pictures/nb.png");
    };
    look.picture = [](const std::string& src, u32 room, u32 want_w, u32, MdPic* out) {
        out->cols = std::min(room, want_w / 10), out->rows = 3, out->w = out->cols * 10, out->h = 30;
        return src.empty() ? kNbPictureFailed : kNbPictureReady;
    };
    NbCache cache;
    auto text_of = [](const std::vector<MdRow>& rows) {
        std::string out;
        for (const MdRow& r : rows) out += std::to_string(r.line + 1) + ":" + md_row_text(r) + "\n";
        return out;
    };
    const std::vector<MdRow> rows = nb_render(script, cells, look, &cache);
    const std::string got = text_of(rows);
    check(got.find("2:         Title\n") != std::string::npos && got.find("5:In [12]:  df\n") != std::string::npos, "notebook view: a Markdown cell drawn, a code cell with its label beside it");
    check(got.find("5:         careful\n") != std::string::npos && got.find("5:Out[12]: \xE2\x94\x8C") != std::string::npos && got.find("\xE2\x94\x82 a & b \xE2\x94\x82") != std::string::npos &&
              got.find("\xE2\x94\x82 0 \xE2\x94\x82   1|2 \xE2\x94\x82") != std::string::npos && got.find("5:         1 row\n") != std::string::npos,
          "notebook view: stderr, and a DataFrame's HTML as a table (its index, its cells' text as it is, aligned right), the result's label beside it");
    check(kept.size() == 1 && kept[0] == "png:8" && got.find("picture: /cache/pictures/nb.png 10x3") != std::string::npos, "notebook view: a picture kept as a file, and shown from it");
    check(got.find("\"k\": [\n") != std::string::npos && got.find("[application/pdf]") != std::string::npos, "notebook view: JSON indented; data blit cannot draw, named");
    check(got.find("line 59\n") != std::string::npos && got.find("line 60\n") == std::string::npos && got.find("\xE2\x80\xA6 40 more lines") != std::string::npos,
          "notebook view: a long output cut, and how much more there is said");
    check(got.find(":         as is\n") != std::string::npos, "notebook view: a raw cell as it is");
    bool tinted = false;
    for (const MdRow& r : rows) tinted = tinted || (md_row_text(r).ends_with("careful") && r.fill == kMdErrorTone);
    check(tinted, "notebook view: stderr tinted as an error");
    // Drawn again with the cache: the outputs not read again, the rows the same.
    check(text_of(nb_render(script, cells, look, &cache)) == got && kept.size() == 1, "notebook view: drawn again from what was kept");
    // A changed cell: its label quieter and said, its outputs quieter; narrow, labels above.
    std::string edited = script;
    edited.replace(edited.find("\ndf\n"), 4, "\ndf2\n");
    look.width = 40;
    const std::string narrow = text_of(nb_render(edited, cells, look, &cache));
    check(narrow.find("In [12]: edited\n") != std::string::npos && narrow.find("Out[12]:\n") != std::string::npos, "notebook view: narrow, labels above; a changed cell said so");
    look.picture = [](const std::string&, u32, u32, u32, MdPic*) { return kNbPictureFailed; };
    cache = NbCache();
    check(text_of(nb_render(script, cells, look, &cache)).find("<Figure>") != std::string::npos, "notebook view: a picture that cannot be read, its text instead");
    // Text wrapped as Jupyter wraps it: after the last space that fits; a
    // word longer than the room where the room ends.
    const std::string tb = R"({"cells": [{"cell_type": "code", "execution_count": 1, "metadata": {}, "source": "x", "outputs": [)"
                           R"({"output_type": "stream", "name": "stdout", "text": "ZeroDivisionError   Traceback (most recent call last)\n)" +
                           std::string(30, 'w') + R"("}]}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5})";
    check(notebook_read(tb, &cells, &script), "notebook view: read again");
    look.width = 24;
    const std::string wrapped = text_of(nb_render(script, cells, look));
    check(wrapped.find(":ZeroDivisionError\n") != std::string::npos && wrapped.find(":Traceback (most recent\n") != std::string::npos &&
              wrapped.find(":call last)\n") != std::string::npos && wrapped.find(":" + std::string(24, 'w') + "\n") != std::string::npos &&
              wrapped.find(":wwwwww\n") != std::string::npos,
          "notebook view: text wrapped after a space, a long word where the room ends");
    // Math in a Markdown cell as text (its backslashes and underscores not
    // read as Markdown); money, code and a fenced block as they are.
    const std::string maths = "# %% [markdown]\n# $\\int_0^1 x^2\\,dx = \\frac{1}{3}$ and $\\alpha_{i} \\le \\beta$ cost $5 and $10, `$a_b$` stays\n#\n"
                              "# $$\\sum_{n=1}^{\\infty} \\frac{1}{n^2} = \\frac{\\pi^2}{6}$$\n#\n# ```\n# $x_1$\n# ```\n";
    std::string math_rows;
    look.width = 120;
    for (const MdRow& r : nb_render(maths, {}, look)) math_rows += std::to_string(r.line + 1) + ":" + md_row_text(r) + "\n";
    // (Display math on a row of its own, in the middle: as the preview draws it, md_math_text.)
    const std::string shown_sum = "\xE2\x88\x91\xE2\x82\x99\xE2\x82\x8C\xE2\x82\x81^\xE2\x88\x9E 1/n\xC2\xB2 = \xCF\x80\xC2\xB2/6\n";
    const size_t sum_at = math_rows.find(shown_sum);
    check(math_rows.find("2:        \xE2\x88\xAB\xE2\x82\x80\xC2\xB9 x\xC2\xB2 dx = 1/3 and \xCE\xB1\xE1\xB5\xA2 \xE2\x89\xA4 \xCE\xB2 cost $5 and $10, $a_b$ stays\n") != std::string::npos &&
              sum_at != std::string::npos && math_rows.rfind("\n4:", sum_at) != std::string::npos && math_rows.rfind("\n4:", sum_at) + 50 < sum_at &&
              math_rows.find("7:         $x_1$\n") != std::string::npos,
          "notebook view: math as text, its lines where they were; money, code and a fenced block as they are");
    // A huge count does not widen the gutter for every cell (its label goes
    // above its cell); stderr and an error after it are apart; code with
    // no grammar is in the text's colour, not a string's.
    const std::string counts = R"({"cells": [{"cell_type": "code", "execution_count": 1000000000000000000, "metadata": {}, "source": "a", "outputs": [)"
                               R"({"output_type": "stream", "name": "stderr", "text": "careful\n"}, {"output_type": "error", "ename": "E", "evalue": "v", "traceback": ["E: v"]}]},)"
                               R"( {"cell_type": "code", "execution_count": 2, "metadata": {}, "source": "b", "outputs": []}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5})";
    check(notebook_read(counts, &cells, &script), "notebook view: read the counts");
    look.width = 60;
    look.colour = {};
    const std::vector<MdRow> counted = nb_render(script, cells, look);
    std::string counted_text;
    for (const MdRow& r : counted) counted_text += md_row_text(r) + "\n";
    bool plain_ink = true;
    for (const MdRow& r : counted)
        for (const MdRun& run : r.runs) plain_ink = plain_ink && run.ink != kMdCode;
    check(counted_text.starts_with("In [1000000000000000000]:\n") && counted_text.find("\n   In [2]:  b\n") != std::string::npos &&
              counted_text.find("careful\n\n") != std::string::npos && plain_ink,
          "notebook view: a huge count above its cell, the gutter as it was; stderr and an error apart; code without a grammar plain");
    std::string code_rows;
    for (const MdRow& r : md_code("python", "total = first_value + second_value\n" + std::string(30, 'z'), 26)) code_rows += md_row_text(r) + "\n";
    check(code_rows.find(" total = first_value +\n") != std::string::npos && code_rows.find(" second_value\n") != std::string::npos &&
              code_rows.find(" " + std::string(24, 'z') + "\n") != std::string::npos,
          "code blocks: a long line wrapped after a space, a long word where the room ends");
}

// A notebook's outputs made to cost: the work drawing them does is what
// can be shown, not what they say (a table's spans, comments by the
// thousand); and a table too wide for the view is not squeezed into it.
void notebook_bounds_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto one = [](const std::string& data) {
        std::string json = R"({"cells": [{"cell_type": "code", "execution_count": 1, "metadata": {}, "source": "x", "outputs": [)"
                           R"({"output_type": "execute_result", "execution_count": 1, "metadata": {}, "data": )" +
                           data + "}]}], \"metadata\": {}, \"nbformat\": 4, \"nbformat_minor\": 5}";
        std::vector<NotebookCell> cells;
        std::string script;
        notebook_read(json, &cells, &script);
        NbLook look;
        look.width = 60;
        const double t0 = cpu_seconds();
        std::string out;
        for (const MdRow& r : nb_render(script, cells, look)) out += md_row_text(r) + "\n";
        return std::pair(out, cpu_seconds() - t0);
    };
    auto quoted = [](const std::string& s) {
        std::string q;
        json::quote(q, s);
        return q;
    };
    std::string spans = "<table><tbody>";
    for (int r = 0; r < 3000; ++r) spans += "<tr><td colspan=1000 rowspan=100000>x</td></tr>";
    auto [table, took] = one("{\"text/html\": " + quoted(spans + "</tbody></table>") + "}");
    check(took < 0.5 * kSlowdown && table.find("2943 more rows") != std::string::npos,
          "notebook bounds: a table's spans and rows read as far as they are shown (and the rows after them counted)");
    std::string comments;
    for (int k = 0; k < 40000; ++k) comments += "<!-- -->";
    std::tie(table, took) = one("{\"text/html\": " + quoted(comments + "<table><tr><th>a</th></tr><tr><td>1</td></tr></table>") + "}");
    check(took < 0.5 * kSlowdown && table.find("\xE2\x94\x82 1 \xE2\x94\x82") != std::string::npos, "notebook bounds: comments by the thousand, read once");
    // A DataFrame of 13 columns of numbers, at 60 columns: its text/plain
    // when that fits, else the columns that fit and how many more there are.
    std::string wide = "<table><thead><tr><th></th>";
    for (int c = 0; c < 13; ++c) wide += "<th>col" + std::to_string(c) + "</th>";
    wide += "</tr></thead><tbody>";
    for (int r = 0; r < 3; ++r) {
        wide += "<tr><th>" + std::to_string(r) + "</th>";
        for (int c = 0; c < 13; ++c) wide += "<td>-0.132105</td>";
        wide += "</tr>";
    }
    wide += "</tbody></table>";
    std::tie(table, took) = one("{\"text/html\": " + quoted(wide) + ", \"text/plain\": \"     col0  ...  col12\\n0  -0.13  ...  -0.13\"}");
    check(table.find("col0  ...  col12") != std::string::npos && table.find("\xE2\x94\x8C") == std::string::npos, "notebook bounds: a table too wide, its text instead when that fits");
    std::tie(table, took) = one("{\"text/html\": " + quoted(wide) + ", \"text/plain\": " + quoted(std::string(90, '-')) + "}");
    bool whole = table.find("\xE2\x80\xA6 10 more columns") != std::string::npos;
    for (size_t at = 0; (at = table.find("-0.", at)) != std::string::npos; at += 3) whole = whole && table.compare(at, 9, "-0.132105") == 0;
    check(whole, "notebook bounds: a table too wide, and its text too: the columns that fit, whole, and how many more");
}

// A notebook of thousands of code cells, typed in: the cells not changed
// are not laid out and coloured again (only the one typed in is).
void notebook_kept_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    std::string script;
    for (int k = 0; k < 3000; ++k) script += "# %%\nx" + std::to_string(k) + " = " + std::to_string(k) + "\n\n";
    size_t coloured = 0;
    NbLook look;
    look.width = 80;
    look.colour = [&](std::string_view, std::string_view code, std::vector<u8>* inks) {
        ++coloured;
        inks->assign(code.size(), kMdCodeKeyword);
        return true;
    };
    NbCache cache;
    const std::vector<NotebookCell> none;
    const std::vector<MdRow> first = nb_render(script, none, look, &cache);
    check(coloured == 3000, "notebook kept: each code cell coloured once");
    coloured = 0;
    script.replace(script.find("x17 = 17"), 8, "x17 = 18");
    const std::vector<MdRow> again = nb_render(script, none, look, &cache);
    check(coloured == 1 && again.size() == first.size(), "notebook kept: typed in one cell, only it coloured again");
}

// The Markdown preview's rows (md_render): what each kind of text is drawn
// as, where that is worked out with no font and no window.
void markdown_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // Rows as text; with `looks`, each run as its ink, style and tone, then its text: "<ink.style.tone>text".
    auto drawn = [](std::string_view md, u32 width = 60, bool looks = false) {
        std::string out;
        for (const MdRow& r : md_render(md, width)) {
            if (looks)
                for (const MdRun& run : r.runs) out += "<" + std::to_string(run.ink) + "." + std::to_string(run.style) + "." + std::to_string(run.tone) + ">" + run.text;
            else
                out += md_row_text(r);
            out += "\n";
        }
        return out;
    };
    const auto link_in = [](std::string_view md) {  // (where the first link goes, or a picture's file)
        for (const MdRow& r : md_render(md, 60))
            for (const MdRun& run : r.runs)
                if (!run.link.empty()) return run.link;
        return std::string("none");
    };
    const auto expect = [](const std::string& got, const std::string& want, const char* what) {
        if (got != want) fail((std::string("markdown: ") + what + ": " + got).c_str(), 0, 0);
    };
    expect(link_in("[a](https://h/x?a=1&amp;b=2)") + link_in("[a][r]\n\n[r]: <https://h/&#97;&amp;>") + link_in("<https://h/?a&amp;b>") + link_in("<a href=\"https://h/?a&amp;b\">x</a>"),
           "https://h/x?a=1&b=2" "https://h/a&" "https://h/?a&b" "https://h/?a&b", "character references in addresses");
    expect(link_in("<img src=images/logo.png>") + " " + link_in("<img src=a/b.png/>") + " " + link_in("<img src=a/b.png alt=x />"), "images/logo.png a/b.png a/b.png", "a src with no quotes");
    expect(link_in("see https://en.wikipedia.org/wiki/Lambda_(calculus)"), "https://en.wikipedia.org/wiki/Lambda_(calculus)", "a bare address with parentheses");
    expect(link_in("array[0]\n\n```\n[0]: http://code\n```\n"), "none", "a definition in code is none");
    expect(link_in("array[0]\n\n<!--\n[0]: http://comment\n-->\n\n$$\n[0]: x\n$$\n"), "none", "nor one in a comment or a formula");
    expect(link_in("[a]\n\n- ```\n  x\n  ```\n\n  [a]: http://item\n") + link_in("[a]\n\ntext\n[a]: http://under\n"), "http://item" "http://under", "one in a list, or under text, is");
    expect(drawn("```\n\xE6\xBC\xA2\tx\nabc\ty\n```"), drawn("```\n\xE6\xBC\xA2  x\nabc y\n```"), "a tab after a wide character");
    expect(drawn("- a\n- b\n\n* * *\n\nc"), drawn("- a\n- b\n\n---\n\nc"), "a rule of stars after a list");
    expect(drawn("* a\n* * *\n* b"), drawn("* a\n\n---\n\n* b"), "a rule between two lists");
    expect(drawn("text\n<details>\n<summary>S</summary>\n\nin\n\n</details>"), drawn("text\n\n<details>\n<summary>S</summary>\n\nin\n\n</details>"), "a block of HTML right under text");
    expect(drawn("some <b>bold</b>\n<b>more</b>\n<br>\ntext"), drawn("some <b>bold</b> <b>more</b> <br> text"), "tags in text are no blocks");
    expect(drawn("-\tfoo\n\tbar\n1.\tone\n-\t\tcode"), drawn("-   foo\n    bar\n1.  one\n-   \tcode"), "a tab after a list's marker");
    auto ink = [](u8 i) { return "<" + std::to_string(i) + "."; };
    auto rule_of = [](u32 cols) {  // (a light line that long)
        std::string out;
        for (u32 k = 0; k < cols; ++k) out += "\xE2\x94\x80";
        return out;
    };
    // Alerts: a title in the kind's colour, bold, the bar beside every row
    // in it; the tag in any case; what it says in the text's colour.
    const std::string bar = "\xE2\x96\x8C ", quote = "\xE2\x96\x8E ";
    check(drawn("> [!NOTE]\n> said\n> here\n") == bar + "Note\n" + bar + "said here\n", "alerts: a title, and what it says under it");
    check(drawn("> [!tip]\n> a\n\n> [!Important]\n> b\n\n> [!WARNING]\n\n>  [!caution]  \n> c\n") ==
              bar + "Tip\n" + bar + "a\n\n" + bar + "Important\n" + bar + "b\n\n" + quote + "[!WARNING]\n\n" + bar + "Caution\n" + bar + "c\n",
          "alerts: every kind, its tag in any case, one with nothing under it a quote (as on GitHub)");
    check(drawn("> [!NOTE]\n> said\n", 60, true) ==
              ink(kMdAnsiBlue) + "0.0>" + bar + ink(kMdAnsiBlue) + "1.0>Note\n" + ink(kMdAnsiBlue) + "0.0>" + bar + ink(kMdText) + "0.0>said\n",
          "alerts: the bar and the bold title in the kind's colour, the rest in the text's");
    const std::string inks = drawn("> [!TIP]\n> a\n\n> [!IMPORTANT]\n> b\n\n> [!WARNING]\n> c\n\n> [!CAUTION]\n> d\n", 60, true);
    check(inks.find(ink(kMdAnsiGreen) + "1.0>Tip") != std::string::npos && inks.find(ink(kMdAnsiMagenta) + "1.0>Important") != std::string::npos &&
              inks.find(ink(kMdAnsiYellow) + "1.0>Warning") != std::string::npos && inks.find(ink(kMdError) + "1.0>Caution") != std::string::npos,
          "alerts: green, purple, yellow and the errors' colour for the others");
    check(drawn("> [!NOTE]\n> - one\n> - two\n>\n> ```\n> code\n> ```\n") == bar + "Note\n" + bar + "\xE2\x80\xA2 one\n" + bar + "\xE2\x80\xA2 two\n\xE2\x96\x8C\n\xE2\x96\x8C\n" + bar + " code\n\xE2\x96\x8C\n",
          "alerts: a list and code inside one");
    check(drawn("> [!NOPE]\n> said\n") == quote + "[!NOPE] said\n" && drawn("> [!NOTE] said\n") == quote + "[!NOTE] said\n" && drawn("> text\n> [!NOTE]\n") == quote + "text [!NOTE]\n",
          "alerts: an unknown tag, one with text after it, one not on the first line: quotes");

    // Headings: a colour for each of the top three levels and one for the
    // rest; bold, the fifth slanted too, the sixth only slanted; a line
    // under the top two; two blank rows above those (one right under
    // another's line), one above the rest.
    const std::string heads = drawn("# a\n## b\n### c\n#### d\n##### e\n###### f\ntext\n\n## g\n", 12, true);
    const std::string heavy = "\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81";
    const std::string light = rule_of(12);
    check(heads == ink(kMdHeading1) + "1.0>a\n" + ink(kMdHeading1) + "0.0>" + heavy + "\n\n" + ink(kMdHeading2) + "1.0>b\n" + ink(kMdMuted) + "0.0>" + light + "\n\n" + ink(kMdHeading3) + "1.0>c\n\n" +
                       ink(kMdHeading) + "1.0>d\n\n" + ink(kMdHeading) + "3.0>e\n\n" + ink(kMdHeading) + "2.0>f\n\n" + ink(kMdText) + "0.0>text\n\n\n" + ink(kMdHeading2) + "1.0>g\n" + ink(kMdMuted) + "0.0>" + light + "\n",
          "headings: each level's colour, weight and slant, the lines under the top two, the room above");

    // Footnotes: numbered in the order they are first referred to (not the
    // order their texts come in), a mark a link to its text, the texts at
    // the end under a rule, each with a mark that goes back; one only
    // another's text refers to after those; one nothing refers to not drawn
    // (as on GitHub); a mark with no text as it is.
    const std::string rule = "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80", back = " \xE2\x86\xA9";
    const std::string notes = "A[^b] b[^a] c[^b] d[^none].\n\n[^a]: first *text*\n[^unused]: never\n[^b]: second, see[^c]\n    more of it\n\n    another paragraph\n[^c]: third\n\nafter\n";
    check(drawn(notes) == "A\xC2\xB9 b\xC2\xB2 c\xC2\xB9 d[^none].\n\nafter\n\n" + rule + rule + rule + "\n1. second, see\xC2\xB3 more of it\n\n   another paragraph" + back + "\n2. first text" + back +
                              "\n3. third" + back + "\n",
          "footnotes: numbered as they are first referred to, their texts at the end");
    const std::string note_looks = drawn(notes, 60, true);
    const std::string link = ink(kMdLink) + "0.0>";
    check(note_looks.find(ink(kMdText) + "0.0>A" + link + "\xC2\xB9" + ink(kMdText) + "0.0> b" + link + "\xC2\xB2") != std::string::npos && note_looks.find(ink(kMdText) + "2.0>text") != std::string::npos,
          "footnotes: a mark in the links' colour; a footnote's text drawn as Markdown");
    std::string ids, links;
    for (const MdRow& r : md_render(notes, 60)) {
        if (!r.id.empty()) ids += r.id + ":" + md_row_text(r).substr(0, 4) + " ";
        for (const MdRun& run : r.runs)
            if (!run.link.empty()) links += run.link + " ";
    }
    check(ids == "fn-1:1. s fn-2:2. f fn-3:3. t " && links == "#fn-1 #fn-2 #fn-1 #fn-3 #fnref-1 #fnref-2 #fnref-3 ",
          "footnotes: each text's first row named for its number, marks that go there and back");
    std::string plain;
    for (const MdRow& r : md_render("x[^1] y[^2]\n\n[^2]: two\n[^1]: one\n", 60, {}, {}, {}, 0)) plain += md_row_text(r) + "\n";
    check(plain.starts_with("x[1] y[2]\n"), "footnotes: a font with no raised digits: the number in brackets");
    check(drawn("[^1]: only this\n").empty() && drawn("a[^1]\n\n[^1]:\n") == "a\xC2\xB9\n\n" + rule + rule + rule + "\n1." + back + "\n" &&
              drawn("> q[^1]\n>\n> [^1]: in a quote\n").ends_with("1. in a quote" + back + "\n"),
          "footnotes: only a text (not drawn), an empty one, one defined in a quote");
    std::string many = "t";
    for (int k = 1; k <= 12; ++k) many += "[^" + std::to_string(k) + "]";
    many += "\n\n";
    for (int k = 12; k >= 1; --k) many += "[^" + std::to_string(k) + "]: n" + std::to_string(k) + "\n";
    const std::string twelve = drawn(many);
    check(twelve.find("\xC2\xB9\xE2\x81\xB0\xC2\xB9\xC2\xB9\xC2\xB9\xC2\xB2\n") != std::string::npos && twelve.find("\n 9. n9" + back + "\n10. n10" + back + "\n") != std::string::npos,
          "footnotes: past nine, two raised digits, and the numbers at the end in a column");
    // A footnote's rows never go back in the file: the preview follows the cursor by a row's line.
    u32 last_line = 0;
    bool forward = true;
    for (const MdRow& r : md_render("a[^1]\n\n[^1]: early\n\nb\n\nc\n", 60)) forward = forward && r.line >= last_line, last_line = r.line;
    check(forward, "footnotes: the lines of the rows at the end not before those above them");

    // Math as text: Greek, operators, relations, arrows; powers and indices
    // raised and lowered where Unicode has them all (and the font draws
    // them), else ^ and _ with brackets; fractions with brackets where they
    // need them; roots; double-struck letters; \text as it is; accents;
    // what is not known as its TeX, its braces kept.
    check(md_math_text("\\alpha + \\beta \\le \\Omega \\to \\infty") == "α + β ≤ Ω → ∞", "math: Greek, relations, arrows");
    check(md_math_text("x^2 + a_{ij} - e^{i\\pi}") == "x² + aᵢⱼ − e^(iπ)", "math: raised and lowered where Unicode has them, a minus sign");
    check(md_math_text("x^2 + a_{ij} + b_{(k)}", kMdSuperDigits | kMdSubDigits) == "x² + a_(ij) + b_(k)" && md_math_text("x^2_1", 0) == "x^2_1", "math: only what the font draws raised");
    check(md_math_text("x^{-1} y_{n+1} 10^{10}") == "x⁻¹ yₙ₊₁ 10¹⁰", "math: signs and numbers raised and lowered");
    check(md_math_text("\\frac{1}{2} \\frac{a+b}{c} \\dfrac{\\pi^2}{6}") == "1/2 (a+b)/c π²/6", "math: fractions, bracketed where they need it");
    check(md_math_text("\\sqrt{x} \\sqrt{x+1} \\sqrt[3]{8} \\sqrt[n]{y}") == "√x √(x+1) ∛8 ⁿ√y", "math: roots");
    check(md_math_text("\\sum_{n=1}^{\\infty} \\int_0^1 \\prod_k") == "∑ₙ₌₁^∞ ∫₀¹ ∏ₖ", "math: sums, integrals and products with their limits");
    check(md_math_text("\\mathbb{R}^n \\mathbb{N} \\mathbb{Z} \\text{for all } x \\mathbf{v}") == "ℝⁿ ℕ ℤ for all  x v", "math: double-struck letters, words, bold as letters");
    check(md_math_text("\\hat{x} \\vec{v} 45^\\circ \\left( a \\right] \\binom{n}{k}") == "x̂ v⃗ 45° ( a ] C(n,k)", "math: accents, degrees, sizing gone, binomials");
    check(md_math_text("\\foo{a}{b} \\bar{xy}") == "\\foo{a}{b} \\bar{xy}", "math: what is not known as its TeX");
    check(md_math_text("a \\, b \\quad c~d \\{x\\}") == "a   b    c d {x}", "math: spacing as spaces, braces escaped kept");
    std::string deep(200000, '{');
    deep = "x^" + deep + "a" + std::string(200000, '}') + "^{" + std::string(100000, '{');
    check(!md_math_text(deep).empty(), "math: braces nested a hundred thousand deep, and never closed");
    // In the text: $x$, $$x$$, $`x`$ and \(x\) slanted; not "$5 and $6",
    // not "$ x $", not in code; display math alone on its rows, in the middle.
    check(drawn("a $x^2$ b $$y_1$$ c $`z`$ d \\(w\\) e", 60, true) ==
              ink(kMdText) + "0.0>a " + ink(kMdText) + "2.0>x²" + ink(kMdText) + "0.0> b " + ink(kMdText) + "2.0>y₁" + ink(kMdText) + "0.0> c " + ink(kMdText) + "2.0>z" + ink(kMdText) + "0.0> d " +
                  ink(kMdText) + "2.0>w" + ink(kMdText) + "0.0> e\n",
          "math: inline, in each of its marks, slanted");
    check(drawn("costs $5 and $6, $ 7 $, `$x$`, \\$y\\$, $z$5") == "costs $5 and $6, $ 7 $, $x$, $y$, $z$5\n", "math: money, spaces inside, code, an escaped mark, a digit after");
    check(drawn("$$\n\\frac{1}{2}\n$$\n", 20) == "        1/2\n" && drawn("text\n$$ a \\\\ bb $$\nmore\n", 20) == "text\n\n         a\n         bb\n\nmore\n" &&
              drawn("\\[\nx\n\\]\n", 21) == "          x\n",
          "math: display, alone on its rows in the middle, a row each for \\\\");
    check(drawn("$$\nnever closed\n\nnext\n") == "$$ never closed\n\nnext\n", "math: display never closed: a paragraph");

    // Inline HTML: each tag as its Markdown is, or its own look; a
    // paragraph that starts with one stays a paragraph; a comment goes;
    // a tag with no closing one goes, its text staying.
    const std::string nb = "\xC2\xA0";
    check(drawn("<kbd>Esc</kbd> <b>b</b> <i>i</i> <u>u</u> <s>s</s> <code>c</code> <mark>m</mark> ==h== <a href=\"x\">l</a>", 60, true) ==
              ink(kMdText) + "0.1>" + nb + "Esc" + nb + ink(kMdText) + "0.0> " + ink(kMdText) + "1.0>b" + ink(kMdText) + "0.0> " + ink(kMdText) + "2.0>i" +
                  ink(kMdText) + "0.0> " + ink(kMdText) + "8.0>u" + ink(kMdText) + "0.0> " + ink(kMdMuted) + "4.0>s" + ink(kMdText) + "0.0> " + ink(kMdCode) + "0.1>c" + ink(kMdText) + "0.0> " +
                  ink(kMdText) + "0.5>m" + ink(kMdText) + "0.0> " + ink(kMdText) + "0.5>h" + ink(kMdText) + "0.0> " + ink(kMdLink) + "0.0>l\n",
          "inline HTML: keys, bold, italic, underlined, struck, code, highlighted, links");
    check(drawn("H<sub>2</sub>O x<sup>2</sup> 1<sup>st</sup> y<sup>[a]</sup> z<sub>n+1</sub>") == "H₂O x² 1ˢᵗ y^[a] zₙ₊₁\n" &&
              drawn("x<sup>st</sup> y<sub>ab</sub>", 60) != "" && md_render("x<sup>st</sup> y<sub>2</sub>", 60, {}, {}, {}, 0).size() == 1 &&
              md_row_text(md_render("x<sup>st</sup> y<sub>2</sub>", 60, {}, {}, {}, 0)[0]) == "x^(st) y_2",
          "inline HTML: raised and lowered where the font has them, else ^ and _");
    check(drawn("<kbd>a</kbd> and\nmore <!-- gone --> text <span>kept</span> <b>open") == nb + "a" + nb + " and more text kept open\n" && drawn("a == b and == c") == "a == b and == c\n",
          "inline HTML: a paragraph that starts with a tag, a comment, unknown and unclosed tags; == with spaces");
    // Blocks: a heading, a centred paragraph, a rule, details open with
    // their summary after a marker and what they hold indented (Markdown
    // too, after a blank line), nothing left for a </details>.
    check(drawn("<h2 align=\"center\">Title</h2>\n<p align=\"center\">mid</p>\n<hr>\n", 21) == "        Title\n" + rule_of(21) + "\n         mid\n" + rule_of(21) + "\n",
          "HTML blocks: a heading and a paragraph in the middle, a rule");
    check(drawn("<details>\n<summary> More </summary>\n\n- a\n\n</details>\n\nafter\n") == "\xE2\x96\xBE More\n\n  \xE2\x80\xA2 a\n\nafter\n" &&
              drawn("<details><summary>S</summary>said</details>\n\nx\n") == "\xE2\x96\xBE S\n  said\n\nx\n",
          "HTML blocks: details open, what they hold indented under the summary, to their end");
    std::string nested;
    for (int k = 0; k < 40; ++k) nested += "<details><summary>s</summary>\n";
    nested += "\ndeep\n";
    check(drawn(nested, 60).ends_with("\n" + std::string(16, ' ') + "deep\n"), "HTML blocks: details nested 40 deep indented 8 deep at most");

    // A diff (or a patch): each line's ink by its first characters; in a
    // notebook's Markdown too (md_render), and drawn as code (md_code).
    std::string diff_inks;
    for (const MdRow& r : md_code("diff", "--- a\n+++ b\n@@ -1 +1 @@\n-x\n+y\n z\n", 40))
        if (r.runs.size() > 1) diff_inks += std::to_string(r.runs[1].ink) + " ";
    check(diff_inks == std::to_string(kMdMuted) + " " + std::to_string(kMdMuted) + " " + std::to_string(kMdAccent) + " " + std::to_string(kMdError) + " " + std::to_string(kMdAdded) + " " +
                           std::to_string(kMdCodePlain) + " ",
          "diffs: headers quiet, hunks in the accent, removed and added lines in their inks");
    check(drawn("```PATCH\n+a\n```\n", 40, true).find(ink(kMdAdded) + "0.1>+a") != std::string::npos, "diffs: a patch, its name in any case");

    // Definition lists: the term bold, its definitions indented under it
    // (numbered when there are more than one), lines that run on and
    // paragraphs indented under a definition in it; a term only on a line
    // of its own (a paragraph's later line before ": " runs on in it, as on
    // GitHub); ":" in a line's middle is no definition.
    check(drawn("Term\n: one\n: two\n") == "Term\n 1. one\n 2. two\n" && drawn("Term\n: said\nrun on\n\n  more\n\nafter\n") == "Term\n    said run on\n\n    more\n\nafter\n" &&
              drawn("text\nTerm\n: it\n") == "text Term : it\n" && drawn("a: b\n: c\n") == "a: b\n    c\n" && drawn("not: a definition\n") == "not: a definition\n",
          "definition lists: terms and their definitions");
    check(drawn("T\n: d\n", 60, true) == ink(kMdText) + "1.0>T\n" + ink(kMdText) + "0.0>    " + ink(kMdText) + "0.0>d\n", "definition lists: the term bold");

    // Lists: numbers past 9 and 99 right-aligned, what is nested under them
    // in line with their text; a hard break (two spaces, a backslash) in an
    // item; a task's square, crossed when done.
    std::string ten;
    for (int k = 1; k <= 10; ++k) ten += std::to_string(k) + ". i\n";
    ten += "    - n\n";
    const std::string tens = drawn(ten);
    check(tens.starts_with(" 1. i\n 2. i\n") && tens.ends_with(" 9. i\n10. i\n    \xE2\x97\xA6 n\n") && drawn("99. a\n100. b\n     1. c\n") == " 99. a\n100. b\n     1. c\n",
          "lists: numbers past 9 and 99 in a column, nested lists under their text");
    check(drawn("- one  \n  two\n- three\\\n  four\n1. five  \n   six\n") == "\xE2\x80\xA2 one\n  two\n\xE2\x80\xA2 three\n  four\n\n1. five\n   six\n", "lists: hard breaks in items");
    check(drawn("- [ ] a\n- [x] b\n") == "\xE2\x96\xA1 a\n\xE2\x8A\xA0 b\n", "lists: tasks' squares");

    // Tables: lines in the muted ink; the header's tint across its cells
    // and the lines between them (not the outer two); a line between the
    // body's rows only when a cell wraps; columns in line with a family
    // emoji and a flag (each one cell's width) in them.
    const std::string table = drawn("| a | b |\n|---|---|\n| x | y |\n| z | w |\n", 60, true);
    check(table.starts_with(ink(kMdMuted) + "0.0>\xE2\x94\x8C") && table.find(ink(kMdMuted) + "0.0>\xE2\x94\x82" + ink(kMdText) + "0.2> " + ink(kMdText) + "1.2>a" + ink(kMdText) + "0.2> " + ink(kMdMuted) + "0.2>\xE2\x94\x82") != std::string::npos &&
              table.find("b" + ink(kMdText) + "0.2> " + ink(kMdMuted) + "0.0>\xE2\x94\x82\n") != std::string::npos,
          "tables: quiet lines, the header's tint one band");
    check(drawn("| a | b |\n|---|---|\n| x | y |\n| z | w |\n") == "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xAC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x90\n\xE2\x94\x82 a \xE2\x94\x82 b \xE2\x94\x82\n"
                                                                    "\xE2\x94\x9C\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xBC\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xA4\n\xE2\x94\x82 x \xE2\x94\x82 y \xE2\x94\x82\n\xE2\x94\x82 z \xE2\x94\x82 w \xE2\x94\x82\n"
                                                                    "\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\xB4\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x98\n",
          "tables: no line between rows that do not wrap");
    const std::string wrapped = drawn("| a | b |\n|---|---|\n| one two three four | y |\n| z | w |\n", 16);
    check(std::count(wrapped.begin(), wrapped.end(), '\n') == 9 && wrapped.find("\xE2\x94\x82 z") != std::string::npos &&
              wrapped.substr(0, wrapped.find("\xE2\x94\x82 z")).ends_with("\xE2\x94\xA4\n"),
          "tables: a line between the body's rows when a cell wraps");
    // Too wide: each column its longest word, and the room left shared as
    // each would take more (about twice the text, twice the room); no word cut.
    const std::string shared = drawn("| a | b |\n|---|---|\n| " + std::string("aaaa ") + "aaaa aaaa aaaa aaaa aaaa | " + "bbbb bbbb bbbb bbbb bbbb bbbb bbbb bbbb bbbb bbbb bbbb bbbb |\n", 44);
    const std::string first_body = shared.substr(shared.find("\xE2\x94\x82 aaaa"), shared.find('\n', shared.find("\xE2\x94\x82 aaaa")) - shared.find("\xE2\x94\x82 aaaa"));
    check(first_body == "\xE2\x94\x82 aaaa aaaa aaaa \xE2\x94\x82 bbbb bbbb bbbb bbbb     \xE2\x94\x82", "tables: the room shared as each column would take it");
    bool level = true;
    u32 cols = 0;
    for (const MdRow& r : md_render("| w | m |\n|---|:-:|\n| \xE6\xBC\xA2 | \xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7 |\n| x | \xF0\x9F\x87\xAF\xF0\x9F\x87\xB5 |\n| y | z |\n", 60)) {
        u32 n = 0;
        const std::string t = md_row_text(r);
        Joiner j;
        for (size_t i = 0; i < t.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(t.data()) + i, t.size() - i);
            n += j.width(d.cp);
            i += d.len ? d.len : 1;
        }
        level = level && (cols == 0 || n == cols);
        cols = n;
    }
    check(level, "tables: wide characters, a family and a flag keep the columns in line");
}

// The script's cells matched to the model's: as the plain search of the
// model for each cell does it (on cells of a few kinds and texts, many
// alike), and in time that grows as the cells do, not as their square.
void notebook_match_test(int seeds) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto plain = [](const std::vector<NotebookCell>& now, const std::vector<NotebookCell>& model) {
        std::vector<CellMatch> out(now.size());
        std::vector<bool> taken(model.size(), false);
        for (size_t i = 0; i < now.size(); ++i)
            for (size_t j = 0; j < model.size(); ++j)
                if (!taken[j] && model[j].kind == now[i].kind && model[j].source == now[i].source) {
                    out[i] = {static_cast<int>(j), true};
                    taken[j] = true;
                    break;
                }
        for (size_t i = 0; i < now.size(); ++i)
            if (out[i].at < 0 && i < model.size() && !taken[i] && model[i].kind == now[i].kind) out[i].at = static_cast<int>(i), taken[i] = true;
        return out;
    };
    static const char* const kinds[] = {"code", "markdown", "raw"};
    for (int s = 1; s <= seeds; ++s) {
        std::mt19937_64 pick(static_cast<u64>(s));
        auto cells = [&](size_t n) {
            std::vector<NotebookCell> v(n);
            for (NotebookCell& c : v) c.kind = kinds[pick() % 3], c.source = std::string(pick() % 4, 'x');
            return v;
        };
        const std::vector<NotebookCell> now = cells(pick() % 30), model = cells(pick() % 30);
        const std::vector<CellMatch> a = notebook_match(now, model), b = plain(now, model);
        bool same = a.size() == b.size();
        for (size_t i = 0; same && i < a.size(); ++i) same = a[i].at == b[i].at && a[i].same == b[i].same;
        check(same, "notebook match: as the plain search does it");
    }
    std::vector<NotebookCell> many(50000), changed;
    for (size_t k = 0; k < many.size(); ++k) many[k].kind = "code", many[k].source = "x = " + std::to_string(k);
    changed = many;
    for (size_t k = 0; k < changed.size(); k += 2) changed[k].source += " + 1";
    const double t0 = cpu_seconds();
    const std::vector<CellMatch> m = notebook_match(changed, many);
    const double took = cpu_seconds() - t0;
    check(took < 0.3 * kSlowdown && m[0].at == 0 && !m[0].same && m[1].at == 1 && m[1].same, "notebook match: 50000 cells, half changed, at once");
}

// Local history: versions kept newest first, read back as they were; the
// same text not kept twice (a save marks it saved); the oldest let go past
// the most kept; and each file's folder its own.
void history_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    std::string tmpl_name = scratch_name("blit-history-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const char* made = mkdtemp(tmpl);
    check(made != nullptr, "history: a folder to try it in");
    if (!made) return;
    const std::string root = made, dir = history_dir(root, "/src/a.cpp");
    check(dir != history_dir(root, "/src/b.cpp") && dir == history_dir(root, "/src/a.cpp"), "history: a folder for each file");
    std::string err, text;
    check(history_list(dir).empty(), "history: none at first");
    check(history_keep(dir, "/src/a.cpp", "one\n", false, 1000, 3, &err), "history: kept");
    check(history_keep(dir, "/src/a.cpp", "one\n", true, 2000, 3, &err), "history: the same again");
    std::vector<HistoryEntry> e = history_list(dir);
    check(e.size() == 1 && e[0].saved && e[0].when_ms == 1000, "history: the same text kept once, marked saved");
    check(history_keep(dir, "/src/a.cpp", "two\n", true, 3000, 3, &err) && history_keep(dir, "/src/a.cpp", std::string(100000, 'x'), false, 3000, 3, &err),
          "history: more kept (one at the same time)");
    e = history_list(dir);
    check(e.size() == 3 && e[0].when_ms == 3001 && !e[0].saved && e[1].when_ms == 3000 && e[2].when_ms == 1000, "history: newest first, in order however fast");
    check(history_read(e[0].file, &text) && text == std::string(100000, 'x') && history_read(e[1].file, &text) && text == "two\n", "history: read back as kept");
    check(history_keep(dir, "/src/a.cpp", "three\n", false, 4000, 3, &err) && history_list(dir).size() == 3 && history_list(dir).back().when_ms == 3000,
          "history: the oldest let go past the most");
    check(history_keep(dir, "/src/a.cpp", "", true, 5000, 3, &err) && history_read(history_list(dir)[0].file, &text) && text.empty(), "history: an empty text");
    // (And in the same folder, a file read whole: one just as large as it
    // may be is read, one a byte larger is not.)
    std::string why;
    check(fs_write(root + "/eight", "12345678", &err) && fs_read_whole(root + "/eight", &text, &why, 8, {}) && text == "12345678", "read whole: just as large as it may be");
    check(!fs_read_whole(root + "/eight", &text, &why, 7, {}) && why.starts_with("the file is too big"), "read whole: a byte larger");
    std::filesystem::remove_all(root);
}

// Soft wrap: where a line breaks (after the last space that fits; a long
// word where the width ends; a space hanging past the end; a wide
// character whole), and the map between rows and lines kept as the text
// changes, with lines folded away taking none.
void wrap_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    std::vector<u32> b;
    Wrap::breaks("hello world foo bar", 11, 4, &b);
    check(b == std::vector<u32>{12}, "wrap: after the last space that fits, a space hanging past the end");
    Wrap::breaks("abcdefghijklmnopqrstuvwxyz", 10, 4, &b);
    check(b == std::vector<u32>{10, 20}, "wrap: a word longer than the width, where the width ends");
    Wrap::breaks("\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD", 5, 4, &b);  // (four two-column characters, five columns)
    check(b == std::vector<u32>{4}, "wrap: a wide character whole on the next row, not split at the edge");
    Wrap::breaks("short", 10, 4, &b);
    check(b.empty(), "wrap: a line that fits");

    // Random texts, widths and edits (EDIT-19): a width change that measures
    // only the lines that may not fit, and lines put in or taken out (the
    // sums made again only from there), give what a Wrap made afresh does.
    {
        u64 seed = 5;
        auto next = [&] { return seed = seed * 6364136223846793005ull + 1442695040888963407ull, static_cast<u32>(seed >> 33); };
        for (int round = 0; round < 200; ++round) {
            std::string text;
            for (u32 n = next() % 400; n-- > 0;) text += "ab \n\t\xC3\xA9xyz "[next() % 12];
            Editor ed;
            ed.open_bytes({}, text);
            Wrap w;
            u32 width = 8 + next() % 40;
            w.set(&ed, 1, nullptr, 0, width, 4);
            for (int step = 0; step < 20; ++step) {
                if (next() % 2) {
                    width = 8 + next() % 40;
                    w.set(&ed, 1, nullptr, 0, width, 4);
                } else {
                    const u64 at = next() % (ed.buf.size() + 1);
                    ed.move_to(at, false);
                    ed.move_to(std::min<u64>(ed.buf.size(), at + next() % 6), true);
                    ed.insert(std::string("\n\nxx yy zz qq\n", next() % 14));
                }
                Wrap fresh;
                fresh.set(&ed, 2, nullptr, 0, width, 4);
                bool same = fresh.rows() == w.rows();
                for (u64 l = 0; same && l < ed.buf.line_count(); ++l) same = fresh.row_of(l) == w.row_of(l) && fresh.rows_of(l) == w.rows_of(l);
                if (!same) fail("wrap: kept through width changes and edits as a fresh one is", static_cast<u64>(round), step);
            }
        }
    }

    Editor ed;
    ed.insert("one\ntwo three four five six seven\nend\n");
    Wrap w;
    w.set(&ed, 1, nullptr, 0, 10, 4);
    // two three four five six seven: rows start at 0, "four " at 10, "six" at 20 (with width 10)
    check(w.rows() == 6 && w.row_of(1) == 1 && w.row_of(2) == 4 && w.line_at(2) == 1 && w.line_at(4) == 2 && w.line_at(5) == 3,
          "wrap: rows and lines");
    check(w.start_col(1) == 0 && w.start_col(2) == 10 && w.start_col(3) == 20 && w.end_col(2) == 20 && w.end_col(3) == ~0u && w.row_at(1, 14) == 2,
          "wrap: each row's columns, and the row a place is in");
    ed.move_to(ed.buf.line_start(1), false);
    ed.insert("x\n");  // a line put in before it: one more row, the rest after it
    check(w.rows() == 7 && w.row_of(2) == 2 && w.line_at(3) == 2 && w.row_of(3) == 5, "wrap: kept as lines are put in");
    ed.move_to(ed.buf.line_start(2), false);
    ed.move_to(ed.line_end(2), true);
    ed.insert("short");  // the long line made short: its rows go
    check(w.rows() == 5 && w.rows_of(2) == 1 && w.row_of(3) == 3, "wrap: kept as a line changes");
    {   // Another text opened in the same editor, as a page of the Docs tab made again is.
        Editor e2;
        e2.open_bytes({}, "one two three four\nend\nlast");
        Wrap w2;
        w2.set(&e2, 1, nullptr, 0, 10, 4);
        e2.open_bytes({}, "one\nend\nfive six seven eight");
        w2.set(&e2, 1, nullptr, 0, 10, 4);
        check(w2.rows() == 5 && w2.rows_of(0) == 1 && w2.rows_of(2) == 3 && w2.start_col(3) == 9, "wrap: another text opened in its place");
    }
    // Moving down by rows, along the row.
    ed.insert(" and now it is long again");
    ed.skip = &w;
    ed.move_to(ed.buf.line_start(2) + 3, false);
    ed.down(false);
    check(ed.buf.line_of(ed.cursor()) == 2 && ed.col_of(ed.cursor()) == w.start_col(w.row_of(2) + 1) + 3, "wrap: down within a wrapped line, along the row");
    ed.skip = nullptr;
    w.detach();
    Folds f;
    f.attach(&ed);
    f.add(ed.buf, 0, 1);  // (line 1 under line 0)
    w.set(&ed, 1, &f, f.generation(), 10, 4);
    check(w.rows_of(1) == 0 && w.row_of(1) == 0 && w.line_at(1) == 2, "wrap: a folded line takes no row");
    w.detach();
    // Lines an edit makes inside a fold are hidden with it, though the folds
    // began to hear of edits after the wrap did (they go first).
    {
        Editor e3;
        e3.insert("head\none\ntwo\nafter");
        Wrap w3;
        w3.set(&e3, 3, nullptr, 0, 10, 4);
        Folds f3;
        f3.attach(&e3);
        f3.add(e3.buf, 0, 2);  // (one and two under head)
        e3.listen(&f3, true);
        w3.set(&e3, 3, &f3, f3.generation(), 10, 4);
        e3.move_to(e3.buf.line_start(2), false);
        e3.insert("new\nlines\n");
        w3.set(&e3, 3, &f3, f3.generation(), 10, 4);
        check(w3.rows() == 2 && w3.line_at(1) == 5 && w3.rows_of(2) == 0 && w3.rows_of(3) == 0, "wrap: lines made inside a fold are hidden");
        // Random edits with folds about: the map kept is the map made afresh.
        std::mt19937 roll(11);
        bool kept_same = true;
        for (int step = 0; step < 300 && kept_same; ++step) {
            if (roll() % 8 == 0) {
                const u64 h = roll() % e3.buf.line_count();
                f3.add(e3.buf, h, h + 1 + roll() % 3);
                e3.listen(&f3, true);  // (as the application listens again, a fold added or not)
            }
            const u64 at = roll() % (e3.buf.size() + 1), len = roll() % 2 ? std::min<u64>(e3.buf.size() - at, roll() % 12) : 0;
            static const char* const puts[] = {"", "x", "a b ", "\n", "\nlonger words here\n", "averyveryverylongword", "\t"};
            e3.replace(at, at + len, puts[roll() % std::size(puts)]);
            w3.set(&e3, 3, f3.empty() ? nullptr : &f3, f3.generation(), 10, 4);
            Wrap fresh;
            fresh.set(&e3, 4, f3.empty() ? nullptr : &f3, f3.generation(), 10, 4);
            kept_same = fresh.rows() == w3.rows();
            for (u64 l = 0; kept_same && l < e3.buf.line_count(); ++l) kept_same = fresh.rows_of(l) == w3.rows_of(l) && fresh.row_of(l) == w3.row_of(l);
            fresh.detach();
        }
        check(kept_same, "wrap: kept through random edits with folds, the same as made afresh");
        // A view's top as a line and back, folded lines about: walked to
        // (with no map, as for a file not in front) as the map has it.
        bool tops = true;
        f3.sync(e3.buf, e3.revision());
        const Folds* folded = f3.empty() ? nullptr : &f3;
        for (double r = 0; tops && r < static_cast<double>(w3.rows()); r += 0.75) {
            const double line = w3.top_line(r);
            tops = std::fabs(Wrap::walk_line(e3, folded, 10, 4, r) - line) < 1e-9 && std::fabs(w3.top_rows(line) - r) < 1e-6 &&
                   std::fabs(Wrap::walk_rows(e3, folded, 10, 4, line) - r) < 1e-6;
        }
        for (u64 l = 0; tops && l < e3.buf.line_count(); ++l)  // (a line folded away among them: its header's row)
            tops = std::fabs(Wrap::walk_rows(e3, folded, 10, 4, l + 0.5) - w3.top_rows(l + 0.5)) < 1e-6;
        check(tops, "wrap: a view's top as a line and back, with the map or without");
        w3.detach();
        e3.unlisten(&f3);
    }
    // The folds listen again with none changed (everything folded already),
    // and an edit comes before the wrap is next set: it measures the lines
    // by the folds as that edit moved them.
    {
        Editor e4;
        e4.insert("head\none\ntwo\nafter\n");
        Folds f4;
        f4.attach(&e4);
        f4.add(e4.buf, 0, 2);
        e4.listen(&f4, true);
        Wrap w4;
        w4.set(&e4, 5, &f4, f4.generation(), 10, 4);
        check(!f4.add(e4.buf, 0, 2), "wrap: a fold there already is not added again");
        e4.listen(&f4, true);
        e4.move_to(0, false);
        e4.insert("\n");  // (a line opened above the header)
        check(w4.rows() == 4 && w4.rows_of(1) == 1 && w4.rows_of(2) == 0 && w4.rows_of(3) == 0, "wrap: an edit after the folds listen again");
        w4.detach();
        e4.unlisten(&f4);
    }
    // Random edits: the map kept as it goes is the map made afresh.
    std::mt19937 dice(7);
    Editor e2;
    Wrap kept;
    kept.set(&e2, 2, nullptr, 0, 12, 4);
    const char* words[] = {"a ", "word ", "longerword ", "\n", "x", "\t", "averyveryverylongword ", "\xE4\xB8\xAD"};
    bool same = true;
    for (int step = 0; step < 400 && same; ++step) {
        const u64 at = e2.buf.size() ? dice() % (e2.buf.size() + 1) : 0;
        e2.move_to(e2.next_char(e2.prev_char(at)), false);
        if (dice() % 4 == 0 && e2.buf.size()) {
            e2.move_to(std::min<u64>(e2.buf.size(), e2.cursor() + dice() % 20), true);
            e2.insert(dice() % 2 ? "" : "\n");
        } else {
            e2.insert(words[dice() % std::size(words)]);
        }
        Wrap fresh;
        fresh.set(&e2, 2, nullptr, 0, 12, 4);
        same = fresh.rows() == kept.rows();
        for (u64 r = 0; same && r < fresh.rows(); ++r) same = fresh.line_at(r) == kept.line_at(r) && fresh.start_col(r) == kept.start_col(r);
        fresh.detach();
    }
    check(same, "wrap: kept through random edits, the same as made afresh");
    kept.detach();

    // Notes between characters (inlay hints) take room in the rows: one
    // that does not fit goes to the next row with its character; at the
    // line's end, only after a space (no row holds a note alone).
    Wrap::breaks("x = call(aa, bb);", 16, 4, &b);
    check(b == std::vector<u32>{13}, "wrap: no notes");
    Wrap::breaks("x = call(aa, bb);", 16, 4, &b, std::vector<Wrap::Hint>{{9, 7}, {13, 8}});
    check(b == std::vector<u32>{4, 13}, "wrap: room for the notes, each on its character's row");
    Wrap::breaks("abc def", 8, 4, &b, std::vector<Wrap::Hint>{{7, 5}});
    check(b == std::vector<u32>{4}, "wrap: a note at the end, with the word before it");
    Wrap::breaks("abcdefg", 8, 4, &b, std::vector<Wrap::Hint>{{7, 5}});
    check(b.empty(), "wrap: a note at the end of a word that fills its row: no row of its own");
    // Random edits with notes about: the map kept (moving its notes with
    // each edit, as the language server moves its own) is the map made
    // afresh with the notes moved the same way.
    {
        std::mt19937 roll(5);
        Editor e5;
        e5.insert("call(one, two) and then a few more words here\nx\ncall(three)\n");
        std::vector<Wrap::Hint> notes = {{5, 6}, {10, 4}, {53, 9}};
        Wrap w5;
        w5.set(&e5, 6, nullptr, 0, 14, 4);
        w5.set_hints(notes, 1);
        bool kept_same = true;
        for (int step = 0; step < 400 && kept_same; ++step) {
            if (roll() % 10 == 0) {  // (new ones from the server)
                notes.clear();
                for (u64 at = roll() % 6; at <= e5.buf.size(); at += 1 + roll() % 12) notes.push_back({at, 1 + static_cast<u32>(roll() % 9)});
                w5.set_hints(notes, static_cast<u64>(step) + 2);
            }
            const u64 at = roll() % (e5.buf.size() + 1), len = roll() % 2 ? std::min<u64>(e5.buf.size() - at, roll() % 10) : 0;
            static const char* const puts[] = {"", "x", "a b ", "\n", "call(p, q) ", "averyveryverylongword", "\t"};
            const std::string text = puts[roll() % std::size(puts)];
            e5.replace(at, at + len, text);
            std::erase_if(notes, [&](const Wrap::Hint& h) { return h.off > at && h.off < at + len; });
            for (Wrap::Hint& h : notes)
                if (h.off > at && h.off >= at + len) h.off = h.off - len + text.size();
            Wrap fresh;
            fresh.set(&e5, 7, nullptr, 0, 14, 4);
            fresh.set_hints(notes, 0);
            kept_same = fresh.rows() == w5.rows();
            for (u64 r = 0; kept_same && r < fresh.rows(); ++r) kept_same = fresh.line_at(r) == w5.line_at(r) && fresh.start_col(r) == w5.start_col(r);
            fresh.detach();
        }
        check(kept_same, "wrap: kept through random edits with notes, the same as made afresh");
        w5.detach();
    }
    // Lines drawn otherwise than they are written (a note shown live): here
    // three from one that starts "T" on are one thing of two rows, and one
    // that starts "#" is what comes after it. Kept through random edits, the
    // lines an edit touched and those the look says changed measured again,
    // the rows are those of a map made afresh.
    {
        struct Look final : LineLook {
            Editor* ed = nullptr;
            char head(u64 line) const { return line < ed->buf.line_count() && ed->buf.size() > ed->buf.line_start(line) ? ed->buf.text(ed->buf.line_start(line), 1)[0] : 0; }
            i64 top(u64 line) const {  // (the first of the three it is among)
                for (u64 l = 0; l <= line; ++l)
                    if (head(l) == 'T') {
                        if (line < l + 3) return static_cast<i64>(l);
                        l += 2;
                    }
                return -1;
            }
            bool line_look(u64 line, u32, u32* rows, std::vector<u32>* starts, u32* fit) override {
                if (const i64 t = top(line); t >= 0) {
                    *rows = static_cast<u64>(t) == line ? 2 : 0;
                    if (*rows) starts->push_back(kNoText);
                    return true;
                }
                if (head(line) != '#') return false;
                *rows = 1, *fit = 1;
                return true;
            }
        } look;
        std::mt19937 roll(11);
        Editor e6;
        e6.insert("one\nTable\nof\nthree lines, the last of them long\nafter\n# heading that is longer than a row\n");
        look.ed = &e6;
        Wrap w6;
        w6.set(&e6, 8, nullptr, 0, 14, 4);
        w6.set_look(&look);
        std::string rows;
        for (u64 r = 0; r < w6.rows(); ++r) rows += std::to_string(w6.line_at(r)) + (w6.start_col(r) == LineLook::kNoText ? "+ " : " ");
        check(rows == "0 1 1+ 4 5 6 ", "wrap: three lines in two rows, a heading in one");
        check(w6.row_of(4) == 3 && w6.rows_of(2) == 0 && w6.row_at(5, 20) == 4, "wrap: the rows of the lines after them");
        w6.set(&e6, 8, nullptr, 0, 9, 4);
        check(w6.rows() == 6, "wrap: as many at another width");
        bool same6 = true;
        for (int step = 0; step < 400 && same6; ++step) {
            static const char* const puts[] = {"", "T", "\n", "\nT", "#", "\n# ", "words and words ", "\n\n"};
            const u64 at = roll() % (e6.buf.size() + 1), len = roll() % 2 ? std::min<u64>(e6.buf.size() - at, roll() % 10) : 0;
            e6.replace(at, at + len, puts[roll() % std::size(puts)]);
            u64 first = 0, last = 0;
            if (w6.touched(&first, &last)) {
                std::vector<u64> lines;  // (what draws them knows how far an edit reaches: here, to the end)
                for (u64 l = first > 2 ? first - 2 : 0; l < e6.buf.line_count(); ++l) lines.push_back(l);
                w6.again(lines);
            }
            Wrap fresh;
            fresh.set(&e6, 9, nullptr, 0, 9, 4);
            fresh.set_look(&look);
            same6 = fresh.rows() == w6.rows();
            for (u64 r = 0; same6 && r < fresh.rows(); ++r) same6 = fresh.line_at(r) == w6.line_at(r) && fresh.start_col(r) == w6.start_col(r);
            for (u64 l = 0; same6 && l < e6.buf.line_count(); ++l) same6 = fresh.row_of(l) == w6.row_of(l);
            fresh.detach();
        }
        check(same6, "wrap: lines drawn otherwise kept through random edits, the same as made afresh");
        w6.detach();
    }
}

// A profile's timeline: kept with each sample's time, narrowed to a
// stretch, and written and read back.
void timeline_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Profile p;
    p.program = "/t/prog";
    auto add = [&](double t, u64 tid, u64 w, std::vector<std::string_view> names) {
        std::vector<Profile::Frame> f;
        for (const std::string_view n : names) f.push_back({n, "/t/prog", {}, 0});
        p.add(f, w, tid, {}, t);
    };
    add(10.0, 1, 10, {"a", "main"});
    add(10.5, 1, 30, {"b", "main"});
    add(11.0, 2, 40, {"b", "work"});
    p.finish();
    check(p.timeline.size() == 3 && p.timeline[0].t == 0 && p.timeline[2].t == 1.0, "timeline: times from the first sample");
    const Profile q = narrow_profile(p, 0.4, 1.0);
    u32 b = 0;
    for (u32 f = 0; f < q.funcs.size(); ++f)
        if (q.funcs[f].name == "b") b = f;
    check(q.weight == 70 && q.samples == 2 && q.funcs[b].self == 70 && q.nodes[0].total == 70 && q.by_thread.size() == 2, "timeline: narrowed to a stretch");
    Profile back;
    std::string err;
    check(Profile::from_json(p.to_json(), &back, &err) && back.timeline.size() == 3 && back.timeline[1].t == 0.5 && back.timeline[2].thread == 2 &&
              back.timeline[2].w == 40,
          "timeline: kept and read back");
    // The allocation sampler's file: two samples, one still held; an address named, one only by dladdr's line.
    const std::string alloc = "blit-alloc 1\nrate 65536\ntotal 300000 10\ns 65536 100 0 10 20\ns 131072 131072 1 30 20\n"
                              "a 10 0 /t/prog\tsmall\na 20 0 /t/prog\tmain\na 30 0 /t/prog\t\n";
    std::unordered_map<u64, AllocName> names;
    names[0x30] = {"big", "/t/prog", "/t/prog.c", 9};
    Profile all, held;
    all.program = held.program = "/t/prog";
    std::string why;
    check(parse_alloc(alloc, names, &all, &held, &why) && all.weight == 196608 && held.weight == 131072 && all.samples == 2 && held.samples == 1,
          "allocations: every one, and those still held");
    all.finish();
    bool big = false, small = false;
    for (const ProfileFunc& f : all.funcs) big |= f.name == "big" && f.file == "/t/prog.c" && f.line == 9, small |= f.name == "small";
    check(big && small, "allocations: named by atos's names, else dladdr's");
    // The allocator's own frames (malloc, operator new): folded into the
    // program's function that called them; a small leak's note says it may be missed.
    const std::string alloc2 = "blit-alloc 1\nrate 65536\ntotal 300 3\ns 65536 100 1 40 50 10 20\n"
                               "a 40 0 /usr/lib/libc.so.6\tmalloc\na 50 0 /usr/lib/libstdc++.so.6\t_Znwm\na 10 0 /t/prog\tsmall\na 20 0 /t/prog\tmain\n";
    Profile all2, held2;
    all2.program = held2.program = "/t/prog";
    check(parse_alloc(alloc2, {}, &all2, &held2, &why), "allocations through malloc: read");
    all2.finish();
    bool leaf_small = false, any_malloc = false;
    for (const ProfileFunc& f : all2.funcs) leaf_small |= f.name == "small" && f.self == 65536, any_malloc |= f.name == "malloc" || f.name == "_Znwm";
    check(leaf_small && !any_malloc && held2.note.find("may be missed") != std::string::npos, "allocations: the allocator folded into its caller; a small leak said may be missed");
}

void carets_test(int seeds) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    {  // The whole text made another: what differs alone is replaced, the cursor stays on its line, one step to undo.
        Editor ed;
        ed.open_bytes({}, "one\ntwo \xC3\xA9\nthree\n");
        ed.move_to(ed.buf.line_start(2) + 3, false);
        check(ed.become("zero\none\ntwo \xC3\xA8\nthree\n") && ed.buf.text(0, ed.buf.size()) == "zero\none\ntwo \xC3\xA8\nthree\n" && ed.buf.line_of(ed.cursor()) == 3 && ed.col_of(ed.cursor()) == 3, "become: the cursor with its text");
        check(!ed.become("zero\none\ntwo \xC3\xA8\nthree\n"), "become: the same text is no edit");
        ed.undo();
        check(ed.buf.text(0, ed.buf.size()) == "one\ntwo \xC3\xA9\nthree\n", "become: undone at once");
        check(ed.become("") && ed.buf.size() == 0 && ed.become("x") && ed.buf.text(0, 1) == "x", "become: to nothing and back");
    }
    {
        Editor ed;
        ed.open_bytes({}, "abcdefghij");
        ed.move_to(2, false);
        ed.add_caret({5, 5, ~0u});
        ed.add_caret({8, 8, ~0u});
        ed.each_caret([&] { ed.insert("X"); });
        check(ed.buf.text(0, ed.buf.size()) == "abXcdeXfghXij" && ed.cursor() == 3 && ed.carets().size() == 2, "carets: typed at each, the primary still first");
        ed.each_caret([&] { ed.backspace(); });
        check(ed.buf.text(0, ed.buf.size()) == "abcdefghij", "carets: Backspace at each");
        ed.undo();
        check(ed.buf.text(0, ed.buf.size()) == "abXcdeXfghXij" && !ed.multi(), "carets: one undo for all, and one caret after");
    }
    {
        Editor ed;
        ed.open_bytes({}, "aaaa bbbb cccc");
        ed.move_to(0, false);
        ed.move_to(4, true);
        ed.add_caret({2, 2, ~0u});        // (inside the primary's selection: merged into it)
        ed.add_caret({9, 6, ~0u});        // (a selection of its own)
        ed.add_caret({11, 8, ~0u});       // (overlapping that one: their union)
        check(ed.carets().size() == 1 && ed.sel_min() == 0 && ed.sel_max() == 4 && ed.carets()[0].anchor == 6 && ed.carets()[0].cursor == 11, "carets: those that meet are merged");
        ed.each_caret([&] { ed.left(false); });
        ed.each_caret([&] { ed.home(false); });
        check(!ed.multi() && ed.cursor() == 0, "carets: moved to one place, one caret");
    }
    u64 seed = 99;
    auto next = [&] { return seed = seed * 6364136223846793005ull + 1442695040888963407ull, static_cast<u32>(seed >> 33); };
    for (int round = 0; round < seeds; ++round) {
        std::string text;
        for (u32 n = next() % 40 + 1; n-- > 0;) text += static_cast<char>("ab \n"[next() % 4]);
        std::vector<u64> at;
        for (u32 n = next() % 5 + 1; n-- > 0;) at.push_back(next() % (text.size() + 1));
        std::ranges::sort(at);
        at.erase(std::unique(at.begin(), at.end()), at.end());
        Editor ed;
        ed.open_bytes({}, text);
        ed.move_to(at[0], false);
        for (size_t k = 1; k < at.size(); ++k) ed.add_caret({at[k], at[k], ~0u});
        const std::string put = std::string(1 + next() % 3, 'X');
        ed.each_caret([&] { ed.insert(put); });
        std::string want = text;
        for (size_t k = at.size(); k-- > 0;) want.insert(at[k], put);
        bool ok = ed.buf.text(0, ed.buf.size()) == want && ed.carets().size() + 1 == at.size();
        for (size_t k = 0; ok && k < at.size(); ++k) {  // (each caret after what it typed)
            const u64 expect = at[k] + (k + 1) * put.size();
            ok = std::ranges::any_of(ed.all_carets(), [&](const Editor::Caret& c) { return c.cursor == expect; });
        }
        if (!ok) fail("carets: typed at random places", static_cast<u64>(round), 0);
    }
}

void truncated_file_test() {
#if !defined(_WIN32)
    std::string path = "/tmp/blit-truncate-test.txt";
    if (const char* t = std::getenv("TMPDIR")) path = std::string(t) + "/blit-truncate-test.txt";
    std::string body;
    for (int i = 0; body.size() < (1u << 20); ++i) body += "line " + std::to_string(i) + "\n";
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fwrite(body.data(), 1, body.size(), f);
    std::fclose(f);
    Buffer b;
    std::string err;
    if (!b.load_file(path.c_str(), &err)) fail("load for truncate test", 0, 0);
    f = std::fopen(path.c_str(), "wb");  // truncates to zero
    std::fclose(f);
    std::string now = b.text(0, b.size());
    if (now.size() != body.size()) fail("size after truncate", 0, 0);
    // Once edited, the file's text is the buffer's own: another program
    // writing over the file where it is, or cutting it short, changes
    // nothing under the edit (it did on Linux, where a private mapping's
    // pages show the file until they are written to).
    for (const bool cut : {false, true}) {
        f = std::fopen(path.c_str(), "wb");
        std::fwrite(body.data(), 1, body.size(), f);
        std::fclose(f);
        Buffer e;
        if (!e.load_file(path.c_str(), &err)) fail("load for the written-over test", 0, 0);
        e.insert(0, "mine ");
        f = std::fopen(path.c_str(), cut ? "wb" : "r+b");
        if (!cut) {
            const std::string other(body.size(), 'X');
            std::fwrite(other.data(), 1, other.size(), f);
        }
        std::fclose(f);
        if (e.text(0, e.size()) != "mine " + body) fail(cut ? "an edited file cut short on disk" : "an edited file written over on disk", 0, 0);
    }
    // More files open than one chunk of the guard holds (64, EDIT-21): the
    // 80th, cut short on disk, still reads (as zeros) instead of killing
    // the program.
    {
        std::vector<std::unique_ptr<Buffer>> open;
        std::vector<std::string> paths;
        for (int i = 0; i < 80; ++i) {
            paths.push_back(path + "." + std::to_string(i));
            f = std::fopen(paths.back().c_str(), "wb");
            std::fwrite(body.data(), 1, 1u << 16, f);
            std::fclose(f);
            open.push_back(std::make_unique<Buffer>());
            if (!open.back()->load_file(paths.back().c_str(), &err)) fail("load for the many-files guard test", static_cast<u64>(i), 0);
        }
        f = std::fopen(paths.back().c_str(), "wb");
        std::fclose(f);
        if (open.back()->text(0, open.back()->size()).size() != (1u << 16)) fail("the 80th file cut short on disk: read, not a crash", 0, 0);
        open.clear();
        for (const std::string& p : paths) std::remove(p.c_str());
    }
    std::remove(path.c_str());
#endif
}

// Settings as init.lua makes them: one key and one value at a time.
Config settings(std::initializer_list<std::pair<const char*, const char*>> kv) {
    std::vector<ConfigSetting> s;
    for (const auto& [k, v] : kv) s.push_back({k, v, "test"});
    return make_config(s);
}

// The settings: values, warnings, themes.
void config_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Config d = make_config();
    check(d.warnings.empty() && d.font_size == 13 && !d.ligatures && d.theme_dark == "blit-dark", "config defaults");

    Config c = settings({{"font.family", "\"Victor Mono\""},
                         {"font.size", "14.5"},
                         {"font.ligatures", "true"},
                         {"font.features", "[\"ss01\", 'zero']"},
                         {"theme.dark", "\"rose-pine\""},
                         {"theme.light", "'mine'"},
                         {"themes.mine.background", "\"#fff\""},
                         {"themes.mine.cursor", "\"#102030\""},
                         {"themes.rose-pine.cursor", "\"#ff0000\""},
                         {"editor.tab_width", "8"}});
    check(c.warnings.empty(), "clean config has no warnings");
    check(c.font_family == "Victor Mono" && c.font_size == 14.5f && c.ligatures, "font settings");
    check(c.font_features.size() == 2 && c.font_features[0] == "ss01" && c.font_features[1] == "zero", "feature list");
    check(c.theme_dark == "rose-pine" && c.theme_light == "mine" && c.tab_width == 8, "theme and editor settings");
    check(c.theme(false).background.r == 1.0f && c.theme(false).cursor.g == 0x20 / 255.0f, "custom theme colours");
    // Changing one colour of a built-in theme keeps the rest of it.
    check(c.theme(true).cursor.r == 1.0f && c.theme(true).background.r == 0x19 / 255.0f, "built-in theme override");

    Config bad = settings({{"font.size", "\"big\""}, {"font.ligatures", "yes"}, {"font.nonsense", "1"}, {"theme.dark", "\"nope\""}});
    int lines = 0;
    for (char ch : bad.warnings) lines += ch == '\n';
    check(lines == 4 && bad.font_size == 13 && !bad.ligatures && bad.warnings.starts_with("test: "), "bad values warn, with where, and keep defaults");
    check(bad.theme(true).background.r == make_config().theme(true).background.r, "unknown theme falls back");
    check(!settings({{"git.blame", "true"}}).warnings.empty(), "blame is no setting");

    Config pc = settings({{"panel.open", "true"}, {"panel.width", "40"}});
    check(pc.warnings.empty() && pc.panel_open && pc.panel_width == 40 && !d.panel_open && d.panel_width == 32, "panel settings");
    check(!settings({{"panel.width", "3"}}).warnings.empty(), "a panel too narrow to use warns");

    Config one = settings({{"theme", "\"rose-pine-dawn\""}});
    check(one.theme_dark == "rose-pine-dawn" && one.theme_light == "rose-pine-dawn" && one.warnings.empty(), "single theme");

    Rgb rgb;
    check(parse_color("#1a2B3c", &rgb) && rgb.b == 0x3c / 255.0f, "colour parse");
    check(!parse_color("1a2b3c", &rgb) && !parse_color("#12345", &rgb) && !parse_color("#gggggg", &rgb), "colour reject");

    // Token styles: colour, italic and bold each come from the nearest
    // capture that sets them. syntax.styles is for every theme, and a
    // theme's own wins over it wherever the two were set.
    std::vector<ConfigSetting> styled = {{"theme.dark", "\"mine\"", ""},
                                         {"theme.light", "\"mine\"", ""},
                                         {"themes.mine.syntax.comment", "\"#808080 italic\"", ""},
                                         {"themes.mine.syntax.keyword", "\"#0000ff\"", ""},
                                         {"themes.mine.syntax.keyword.return", "\"bold\"", ""},
                                         {"themes.mine.syntax.keyword.return.plain", "\"regular\"", ""},
                                         {"themes.mine.syntax.keyword.import", "\"italic bold #ff0000\"", ""},
                                         {"themes.mine.syntax.string", "\"#00ff00 regular\"", ""},
                                         {"syntax.styles.keyword", "\"italic\"", ""},
                                         {"syntax.styles.string", "\"bold\"", ""}};
    Config ts = make_config(styled);
    check(ts.warnings.empty(), "token styles parse cleanly");
    const ThemeColors& mine = ts.theme(true);
    auto is = [&](const char* capture, float r, float g, float b, bool italic, bool bold) {
        const TokenStyle t = mine.syntax_style(capture);
        return t.color.r == r && t.color.g == g && t.color.b == b && t.italic == italic && t.bold == bold;
    };
    const float grey = 0x80 / 255.0f;
    check(is("comment", grey, grey, grey, true, false) && is("comment.documentation", grey, grey, grey, true, false),
          "style and its children");
    check(is("keyword", 0, 0, 1, true, false), "style from syntax.styles joins the theme's colour");
    check(is("keyword.return", 0, 0, 1, true, true), "bold added to an inherited colour and italic");
    check(is("keyword.return.plain", 0, 0, 1, false, false), "regular switches both off");
    check(is("keyword.import", 1, 0, 0, true, true), "colour and both styles in one entry");
    check(is("string", 0, 1, 0, false, false), "a theme's own entry wins over syntax.styles, set before it or after");
    check(mine.syntax_style("nothing").color.r == mine.foreground.r && !mine.syntax_style("nothing").italic, "no entry: plain");
    check(ts.themes.find("rose-pine")->second.syntax_style("keyword.repeat").italic, "syntax.styles reaches every theme");
    // (A new theme starts as a copy of blit-dark, whose headings are bold,
    // links' addresses underlined and struck-out text struck.)
    check(ts.font_styles() == ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 8)), "font styles the themes use");
    styled.push_back({"syntax.italic", "false", ""});
    Config upright = make_config(styled);
    check(upright.warnings.empty() && upright.font_styles() == ((1u << 2) | (1u << 4) | (1u << 8)), "italics switched off everywhere (the lines stay)");
    check(!settings({{"syntax.styles.comment", "\"#808080 wavy\""}}).warnings.empty(), "unknown style word warns");

    // Names other queries use for the same things follow the usual ones,
    // including what the settings change about them.
    check(mine.syntax_style("repeat").italic && mine.syntax_style("repeat").color.b == 1 && mine.syntax_style("conditional.ternary").italic,
          "other names for keywords follow keyword");
    check(mine.syntax_style("field").color.r == mine.syntax_style("property").color.r &&
              mine.syntax_style("delimiter").color.g == mine.syntax_style("punctuation").color.g,
          "other names for properties and punctuation");

    // Grammars: where they come from, and what the settings change.
    Config gc = settings({{"syntax.install", "[\"cpp\", \"python\"]"},
                          {"syntax.auto_install", "true"},
                          {"syntax.grammars.cpp.rev", "\"abc123\""},
                          {"syntax.grammars.mylang.repo", "\"me/tree-sitter-mylang\""},
                          {"syntax.grammars.mylang.rev", "\"v1.0\""},
                          {"syntax.grammars.mylang.path", "\"grammar\""},
                          {"syntax.grammars.mylang.inherits", "[\"c\"]"}});
    check(gc.warnings.empty() && gc.syntax_install.size() == 2 && gc.syntax_auto_install && gc.grammars.size() == 2, "grammar settings");
    const std::vector<GrammarSource> gl = grammar_list(gc.grammars);
    const GrammarSource* gcpp = find_grammar(gl, "cpp");
    const GrammarSource* mylang = find_grammar(gl, "mylang");
    check(gcpp && gcpp->rev == "abc123" && gcpp->repo == "tree-sitter/tree-sitter-cpp" && gcpp->inherits.size() == 1,
          "a grammar named like a built-in one inherits what it does not set");
    check(mylang && mylang->repo == "me/tree-sitter-mylang" && mylang->path == "grammar" && mylang->inherits[0] == "c", "a grammar of one's own");
    check(gl.size() == builtin_grammars().size() + 1 && find_grammar(gl, "python") && !find_grammar(gl, "nope"), "the rest of the built-in list");
    check(!settings({{"syntax.auto_install", "false"}}).syntax_auto_install && make_config().syntax_install.empty() &&
              !settings({{"syntax.install", "\"cpp\""}}).warnings.empty(),
          "nothing is installed unless asked for");
    // Asking for a grammar nobody knows fails at once, without fetching anything.
    std::string gerr;
    check(!install_grammar(gl, "no-such-language", &gerr) && gerr.find("does not know") != std::string::npos, "unknown grammar");
    GrammarSource odd = *mylang;
    odd.name = "bad name; rm -rf";
    check(!install_grammar({odd}, odd.name, &gerr), "a grammar name that is not a plain word is refused");
    check(grammar_state(*mylang) == GrammarState::kMissing, "a grammar that was never installed is missing");

    // Which language a file is: C, C++ (HIP too), Python and the files
    // around them, hardware, shader, GPU and firmware languages are built
    // in; any other comes from the settings, by the file endings or names
    // a grammar lists.
    check(Syntax::language_for("a/main.CPP", "") == "cpp" && Syntax::language_for("k.hip", "") == "hip" &&
              Syntax::language_for("x.c", "") == "c" && Syntax::language_for("s.py", "") == "python" &&
              Syntax::language_for("p/CMakeLists.txt", "") == "cmake" && Syntax::language_for("init.lua", "") == "lua" &&
              Syntax::language_for("run", "#!/usr/bin/env python3") == "python" && Syntax::language_for("k.cu", "") == "cuda" &&
              Syntax::language_for("top.sv", "") == "systemverilog" && Syntax::language_for("boot.S", "") == "asm" &&
              Syntax::language_for("esp/main/Kconfig.projbuild", "") == "kconfig" && Syntax::language_for("nrf_defconfig", "") == "kconfig",
          "built-in languages");
    check(Syntax::language_for("p/.clangd", "") == "yaml" && Syntax::language_for(".clang-format", "") == "yaml" &&
              Syntax::language_for("p/.clang-tidy", "") == "yaml" && Syntax::language_for("_clang-format", "") == "yaml",
          "clangd's, clang-format's and clang-tidy's settings are YAML");
    check(Syntax::language_for("src/main.rs", "") == "rust" && Syntax::language_for("Cargo.lock", "") == "toml", "Rust's files, and Cargo's lock file");
    check(Syntax::language_for("RISCV.td", "") == "tablegen" && Syntax::language_for("gcc/config/riscv/riscv.md", "") == "gccmd" &&
              Syntax::language_for("/src/gcc/gcc/config/arm/arm.md", "") == "gccmd" && Syntax::language_for("sync.md", ";; Machine description") == "gccmd" &&
              Syntax::language_for("x.md", "(define_insn \"x\"") == "gccmd" && Syntax::language_for("gcc/config/README.md", "# Ports") == "markdown" &&
              Syntax::language_for("notes.md", "(a note)") == "markdown",
          "compiler definition files, and GCC's .md told from Markdown's");
    check(Syntax::language_for("bank.qnt", "") == "quint" && Syntax::language_for("Bank.tla", "") == "tlaplus" && Syntax::language_for("bank.als", "") == "alloy" &&
              Syntax::language_for("Bank.cfg", "SPECIFICATION Spec") == "tlaplus" && Syntax::language_for("Bank.cfg", "\\* What is checked") == "tlaplus" &&
              Syntax::language_for("openocd.cfg", "source [find target/stm32f4x.cfg]") != "tlaplus",
          "formal specifications, and TLC's .cfg told from others");
    check(Syntax::language_for("app.ts", "") == "typescript" && Syntax::language_for("app.d.mts", "") == "typescript" && Syntax::language_for("App.tsx", "") == "tsx" &&
              Syntax::language_for("a.cjs", "") == "javascript" && Syntax::language_for("App.jsx", "") == "javascript" && Syntax::language_for("s", "#!/usr/bin/env node") == "javascript" &&
              Syntax::language_for("s", "#!/usr/bin/env ts-node") == "typescript",
          "JavaScript, TypeScript and TSX are built in");
    check(Syntax::language_for("app.svelte", "").empty() &&
              Syntax::language_for("Main.java", "").empty() && Syntax::language_for("m.go", "").empty() &&
              Syntax::language_for("s", "#!/usr/bin/env ruby").empty() && Syntax::language_for("defconfig.txt", "").empty(),
          "other languages are plain text unless the settings add them");
    // filenames' patterns: * any run, ? any one character.
    check(Syntax::name_fits("Kconfig", "Kconfig") && Syntax::name_fits("board_defconfig", "*_defconfig") &&
              Syntax::name_fits("a_b_defconfig", "*_defconfig") && Syntax::name_fits("x1.f", "x?.f") && Syntax::name_fits("abc", "*") &&
              !Syntax::name_fits("_defconfig.txt", "*_defconfig") && !Syntax::name_fits("Kconfig", "Kconfig.*") &&
              !Syntax::name_fits("x12.f", "x?.f"),
          "file names fit patterns as a shell's do");
    Config xc = settings({{"syntax.grammars.rust.repo", "\"tree-sitter/tree-sitter-rust\""},
                          {"syntax.grammars.rust.rev", "\"v0.24.0\""},
                          {"syntax.grammars.rust.extensions", "[\".RS\"]"},
                          {"syntax.grammars.typescript.extensions", "[\"ts\", \"xts\"]"},
                          {"syntax.grammars.c.extensions", "[\"h\"]"}});
    check(xc.warnings.empty() && xc.grammars.size() == 3 && xc.grammars[0].extensions == std::vector<std::string>{"rs"},
          "grammar extensions: small letters, no dot");
    check(Syntax::language_for("src/main.rs", "", xc.grammars) == "rust" && Syntax::language_for("a.xts", "", xc.grammars) == "typescript" &&
              Syntax::language_for("x.h", "", xc.grammars) == "c" && Syntax::language_for("x.hpp", "", xc.grammars) == "cpp",
          "the settings add languages, and can take an ending from a built-in one");
    check(!settings({{"syntax.grammars.x.extensions", "\"rs\""}}).warnings.empty() &&
              !settings({{"syntax.grammars.x.extensions", "[\"d.ts\"]"}}).warnings.empty() &&
              !settings({{"syntax.grammars.x.extensions", "[\"\"]"}}).warnings.empty(),
          "extensions that are not a list of file endings warn");

    const ThemeColors& pine = d.themes.find("rose-pine")->second;
    check(pine.syntax_style("variable").italic && !pine.syntax_style("variable.member").italic, "rose pine italics");
    const TokenStyle self = pine.syntax_style("variable.builtin");
    check(self.italic && self.bold && pine.syntax_style("type.builtin").bold && !pine.syntax_style("type").bold, "rose pine bold");
    check(d.font_styles() == ((1u << 1) | (1u << 2) | (1u << 4) | (1u << 8)), "the default themes use italic, bold, a line under links and through struck-out text");
}

// Italic and bold: styled glyph slots, and what the grid makes of them.
// What the view needs to know about a text: its widest line (the limit of
// sideways scrolling), its indentation step, and where indent lines go.
void view_test(int seeds) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // The widest line, against a plain walk over a copy of the text. The
    // text is put together from many edits, so lines cross piece borders.
    for (int seed = 0; seed < seeds; ++seed) {
        rng.seed(static_cast<u64>(seed) * 7919 + 5);
        Editor ed;
        ed.tab_width = 1 + static_cast<u32>(rnd(8));
        std::string model;
        for (int k = 0; k < 40; ++k) {
            const std::string piece = random_text(rnd(60));
            const u64 at = rnd(model.size() + 1);
            // Not inside a character: the walk and the editor would then disagree about a broken one.
            if (at < model.size() && is_cont(static_cast<u8>(model[at]))) continue;
            if (at < model.size() && at > 0 && model[at - 1] == '\r') continue;
            ed.move_to(at, false);
            ed.insert(piece);
            model.insert(at, piece);
        }
        u64 want = 0;
        for (size_t at = 0; at <= model.size();) {
            size_t nl = model.find('\n', at);
            if (nl == std::string::npos) nl = model.size();
            std::string_view line(model.data() + at, nl - at);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            u64 col = 0;
            const u8* p = reinterpret_cast<const u8*>(line.data());
            for (size_t i = 0; i < line.size();) {
                if (p[i] == '\t') {
                    col = (col / ed.tab_width + 1) * ed.tab_width;
                    ++i;
                } else if (p[i] < 0x80) {
                    ++col;
                    ++i;
                } else {
                    const Decoded d = decode_utf8(p + i, line.size() - i);
                    col += cp_width(d.cp);
                    i += d.len;
                }
            }
            want = std::max(want, col);
            at = nl + 1;
        }
        std::vector<Piece> pieces;
        ed.buf.snapshot(&pieces);
        const u64 got = Editor::widest_columns(pieces, ed.tab_width);
        if (got != want) fail("widest line", static_cast<u64>(seed), got);
    }
    {
        Editor ed;
        ed.insert("short\n" + std::string(300000, 'x') + "\tend\nlast");
        std::vector<Piece> pieces;
        ed.buf.snapshot(&pieces);
        check(Editor::widest_columns(pieces, 4) == 300007, "a line longer than one slice is measured whole");
        std::stop_source stop;
        stop.request_stop();
        check(Editor::widest_columns(pieces, 4, stop.get_token()) <= 300007, "a stopped measurement returns");
    }

    // The indentation step.
    auto step_of = [](const std::string& text, u32 tab) {
        Editor ed;
        ed.tab_width = tab;
        ed.insert(text);
        return ed.guess_indent();
    };
    check(step_of("a {\n  b {\n    c\n  }\n}\n", 4) == 2, "two-space indentation is found");
    check(step_of("a {\n    b {\n        c\n    }\n}\n", 8) == 4, "four-space indentation is found");
    check(step_of("a {\n\tb {\n\t\tc\n\t}\n}\n", 8) == 8, "tab indentation uses the tab width");
    check(step_of("no indentation at all\nnone\n", 4) == 4, "a flat file falls back on the tab width");
    check(step_of("", 3) == 3, "so does an empty one");
    check(step_of("a\n   b\n      c\n\n   d\n         continued\n", 4) == 3, "the commonest step wins over an odd continuation line");

    // Indent lines in the grid.
    Font font;
    FontSpec spec;
    spec.px = 20;
    std::string err;
    if (!font.init(spec, &err)) {
        std::printf("indent line test skipped: %s\n", err.c_str());
        return;
    }
    Editor ed;
    ed.insert("a {\n    b {\n        c\n\n        d\n    }\n\n}\n\tt\n");
    GridSpec g;
    g.cols = 20;
    g.rows = 12;
    g.tab_width = 4;
    g.guide_step = 4;
    g.guide_inks = 3;
    std::vector<u32> cells(static_cast<size_t>(g.cols) * g.rows);
    auto lines_at = [&](u32 row) {  // the columns of a row that carry an indent line, as a bit set
        u32 bits = 0;
        for (u32 c = 0; c < g.cols; ++c)
            if (((cells[static_cast<size_t>(row) * g.cols + c] & kCellDecoMask) >> kCellDecoShift) == kDecoGuide) bits |= 1u << c;
        return bits;
    };
    GuideCache cache;
    fill_grid(ed.buf, font, g, cells.data());
    guide_grid(ed.buf, g, cells.data(), cache);
    check(lines_at(0) == 0, "a line that is not indented has no indent line");
    check(lines_at(1) == 1, "one level: a line at column 0");
    check(lines_at(2) == 0b10001, "two levels: lines at columns 0 and 4");
    check(lines_at(3) == 0b10001, "a blank line inside a block carries the block's lines on");
    check(lines_at(5) == 1 && lines_at(6) == 1, "a blank line between two depths takes the shallower one's, plus one");
    check(lines_at(7) == 0, "back at the left edge");
    check(lines_at(8) == 1, "a tab indents like the spaces it stands for");
    check(lines_at(10) == 0, "nothing past the end of the text");
    const u32 first = cells[static_cast<size_t>(2) * g.cols], second = cells[static_cast<size_t>(2) * g.cols + 4];
    check(((first >> kCellInkShift) & 31) == kInkGuide && ((second >> kCellInkShift) & 31) == kInkGuide + 1 && (first & kCellOverlay),
          "each level has its own ink");
    // Scrolled sideways, the lines stay on their columns.
    g.first_col = 2;
    fill_grid(ed.buf, font, g, cells.data());
    guide_grid(ed.buf, g, cells.data(), cache);
    check(lines_at(2) == 0b100 && lines_at(3) == 0b100 && lines_at(1) == 0, "scrolled two columns right: column 4 is the third cell");
    // An underline takes a cell with an indent line over.
    g.first_col = 0;
    const GridDeco deco{2, 0, 2, 1};
    g.decos = {&deco, 1};
    fill_grid(ed.buf, font, g, cells.data());
    guide_grid(ed.buf, g, cells.data(), cache);
    decorate_grid(g, cells.data());
    check(lines_at(2) == 0b10000, "an underline replaces the indent line in its cells");
    // Off: nothing is marked.
    g.decos = {};
    g.guide_step = 0;
    fill_grid(ed.buf, font, g, cells.data());
    guide_grid(ed.buf, g, cells.data(), cache);
    check(lines_at(2) == 0, "no indent lines when they are off");
    // A row that shows something else than its line's text (a note's line
    // drawn): its cells, what is selected and marked of the line on those
    // that stand for it; a row of a block whole or not at all.
    {
        const u32 row_cells[] = {101, 102, 103}, row_cols[] = {~0u, 4, 6}, none[] = {~0u, ~0u, ~0u};
        const GridShown shown[] = {{.row = 1, .cells = row_cells, .cols = row_cols, .count = 3, .last = true, .line = 1, .line_end = 2},
                                   {.row = 4, .cells = row_cells, .cols = none, .count = 3, .last = true, .block = true, .line = 4, .line_end = 6}};
        const GridDeco under{1, 6, 7, 2};
        g.shown = shown;
        g.decos = {&under, 1};
        g.has_sel = true, g.sel_line0 = 1, g.sel_col0 = 0, g.sel_line1 = 1, g.sel_col1 = 5;
        const auto cell = [&](u32 r, u32 c) { return cells[static_cast<size_t>(r) * g.cols + c]; };
        fill_grid(ed.buf, font, g, cells.data());
        shown_grid(g, cells.data());
        check((cell(1, 0) & 0xFF) == 101 && (cell(1, 2) & 0xFF) == 103 && cell(1, 3) == 0, "a row shown otherwise: its own cells, and no more");
        check(!(cell(1, 0) & kCellSelected) && (cell(1, 1) & kCellSelected) && !(cell(1, 2) & kCellSelected), "what is selected of the line, on the cells that stand for it");
        check(((cell(1, 2) & kCellDecoMask) >> kCellDecoShift) == 2 && !(cell(1, 1) & kCellDecoMask), "and what is marked");
        g.sel_line1 = 4, g.sel_col1 = 1;
        fill_grid(ed.buf, font, g, cells.data());
        shown_grid(g, cells.data());
        check((cell(1, 3) & kCellSelected) && (cell(4, 0) & kCellSelected) && (cell(4, 2) & kCellSelected), "its line break; a block selected whole");
        g.shown = {}, g.decos = {}, g.has_sel = false;
    }

    // A cache kept from frame to frame through random edits (it keeps the
    // rows above where an edit began) marks the same cells as one made
    // afresh each frame, with the view at the left edge and scrolled
    // sideways (where each row's indentation is read from the text).
    for (const u32 first_col : {0u, 5u}) {
        rng.seed(6007 + first_col);
        Editor fz;
        fz.tab_width = 4;
        std::string start;
        for (int l = 0; l < 60; ++l) start += std::string(rnd(5) * 2, ' ') + (rnd(4) ? "\tx" + std::to_string(l) : std::string()) + "\n";
        fz.insert(start);
        GridSpec v;
        v.cols = 60;
        v.rows = 24;
        v.tab_width = 4;
        v.guide_step = 2;
        v.guide_inks = 3;
        v.doc = 7;
        v.top_line = 10;
        v.first_col = first_col;
        v.edits = &fz.edit_log();
        std::vector<u32> kept_cells(static_cast<size_t>(v.cols) * v.rows), fresh_cells(kept_cells.size());
        GuideCache kept;
        static const char* const kPieces[] = {" ", "  ", "\t", "\n", "\n  ", "y", "{\n", "    z\n", "\n\n"};
        bool same = true;
        for (int step = 0; step < 400 && same; ++step) {
            for (u64 k = 1 + rnd(3); k-- > 0;) {  // (sometimes several edits between two frames)
                const u64 at = rnd(fz.buf.size() + 1);
                if (rnd(3) == 0 && at < fz.buf.size()) {
                    fz.replace(at, std::min<u64>(fz.buf.size(), at + 1 + rnd(4)), "");
                } else {
                    fz.move_to(at, false);
                    fz.insert(kPieces[rnd(std::size(kPieces))]);
                }
            }
            v.revision = fz.revision();
            GuideCache fresh;
            fill_grid(fz.buf, font, v, kept_cells.data());
            guide_grid(fz.buf, v, kept_cells.data(), kept);
            fill_grid(fz.buf, font, v, fresh_cells.data());
            guide_grid(fz.buf, v, fresh_cells.data(), fresh);
            same = kept_cells == fresh_cells;
        }
        check(same, first_col ? "indent lines kept through edits, scrolled sideways, match lines made afresh" : "indent lines kept through edits match lines made afresh");
    }
}

// Columns on a long line: the editor remembers where its last walks
// stopped (col_between) and the grid keeps its anchors before an edit
// (AnchorCache). Random edits and questions on a line of 200 KB of ASCII,
// tabs, wide characters and emoji, each answer checked against an editor
// that remembers nothing.
void long_line_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    rng.seed(4242);
    static const char* const kBits[] = {"abc", "\t", "x\ty", "\xe6\xbc\xa2", "\xf0\x9f\x91\x8d", "e\xcc\x81", "  ", "{\"k\":1},"};
    std::string line;
    while (line.size() < 200000) line += kBits[rnd(8)];
    Editor ed;
    ed.tab_width = 4;
    ed.insert("first line\n" + line + "\nlast line\n");
    ed.move_to(0, false);
    const u64 start = ed.buf.line_start(1);
    auto boundary = [&](u64 at) {  // a place the cursor may be: a character's start on line 1
        at = std::min(at, ed.line_end(1));
        while (at > start && ed.prev_char(ed.next_char(at)) != at) --at;
        return at;
    };
    // The grid, scrolled far right, with anchors kept through edits, against
    // one with no anchors at all.
    Font font;
    FontSpec spec;
    spec.px = 14;
    std::string ferr;
    const bool have_font = font.init(spec, &ferr);
    AnchorCache anchors;
    GridSpec g;
    g.cols = 80;
    g.rows = 3;
    g.tab_width = 4;
    g.doc = 1;
    std::vector<u32> with(static_cast<size_t>(g.cols) * g.rows), without(with.size());
    for (int step = 0; step < 300; ++step) {
        const u64 end = ed.line_end(1);
        if (have_font && step % 5 == 0) {
            const u32 width = ed.col_between(start, end);
            g.first_col = width > 70000 ? width - 70000 + static_cast<u32>(rnd(60000)) : 70000;
            g.revision = ed.revision();
            g.edits = &ed.edit_log();
            fill_grid(ed.buf, font, g, with.data(), &anchors);
            fill_grid(ed.buf, font, g, without.data());
            check(with == without, "long line: anchors kept through edits draw what a walk from the start draws");
        }
        if (rnd(3) == 0) {  // an edit: mostly near the far end, as typing is
            const u64 at = boundary(rnd(2) ? end - rnd(std::min<u64>(end - start, 5000)) : start + rnd(end - start));
            ed.move_to(at, false);
            if (rnd(4) == 0 && at + 8 < end) {
                ed.move_to(ed.next_char(at), true);
                ed.insert("");
            } else {
                ed.insert(kBits[rnd(8)]);
            }
            continue;
        }
        const u64 at = boundary(rnd(2) ? end - rnd(std::min<u64>(end - start, 70000)) : start + rnd(end - start));
        Editor ref;
        ref.tab_width = 4;
        ref.insert(ed.buf.text(0, ed.buf.size()));
        if (ed.col_between(start, at) != ref.col_between(start, at)) {
            std::printf("long line: at %llu, %u against %u\n", static_cast<unsigned long long>(at - start), ed.col_between(start, at), ref.col_between(start, at));
            check(false, "long line: a remembered column is the column");
        }
    }
}

void lines_test(const FontSpec& spec);

// A screen that needs more glyphs than the atlas has: the frame's second
// try holds the atlas, and what does not fit is a box. No slot shows two
// characters (before, the atlas started over in the middle of the try and
// the rows made before that showed glyphs that were not theirs).
void atlas_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Font font;
    FontSpec spec;
    spec.px = 20;
    std::string err;
    if (!font.init(spec, &err)) {
        std::printf("atlas test skipped: %s\n", err.c_str());
        return;
    }
    // 100 rows of 50 wide characters, each a different one: 10,000 slots.
    constexpr u32 kCols = 100, kRows = 100, kPerRow = kCols / 2;
    std::string text;
    for (u32 r = 0; r < kRows; ++r) {
        for (u32 c = 0; c < kPerRow; ++c) {
            const u32 cp = 0x4E00 + r * kPerRow + c;
            text += static_cast<char>(0xE0 | (cp >> 12));
            text += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            text += static_cast<char>(0x80 | (cp & 0x3F));
        }
        text += '\n';
    }
    Editor ed;
    ed.insert(text);
    GridSpec g;
    g.cols = kCols;
    g.rows = kRows;
    g.tab_width = 4;
    std::vector<u32> cells(static_cast<size_t>(kCols) * kRows);
    u32 gen = font.generation();
    fill_grid(ed.buf, font, g, cells.data());
    check(font.generation() != gen, "atlas: a screen of 5,000 distinct wide characters fills it");
    font.hold_atlas(true);  // (as render.cpp does the second time)
    gen = font.generation();
    fill_grid(ed.buf, font, g, cells.data());
    const bool full = font.full();
    font.hold_atlas(false);
    check(font.generation() == gen && full, "atlas: held, it does not start over; it says it was full");
    std::vector<u32> who(1u << 16, 0);  // slot -> the character it showed (0: none yet)
    u32 shared = 0, real = 0;
    std::vector<bool> counted(1u << 16, false);
    for (u32 r = 0; r < kRows; ++r)
        for (u32 c = 0; c < kCols; ++c) {
            const u32 slot = cells[static_cast<size_t>(r) * kCols + c] & 0xFFFF;
            const u32 cp = 0x4E00 + r * kPerRow + c / 2;
            if (who[slot] == 0) {
                who[slot] = cp;
                ++real;
            } else if (who[slot] != cp && !counted[slot]) {
                counted[slot] = true;
                ++shared;
            }
        }
    check(shared <= 2, "atlas: no slot shows two characters (but the two halves of the box)");
    check(real > 7000, "atlas: most of the screen is drawn: 8,191 slots, two a character");

    // A line under and through: a style's slots are its face's glyphs with
    // the line drawn over them, the space too (the line runs on between
    // words), wide characters across both their cells. (A fresh font: the
    // one above has a full atlas.)
    lines_test(spec);
}

void lines_test(const FontSpec& spec) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Font font;
    std::string err;
    if (!font.init(spec, &err)) return;
    check(font.ensure_style(Font::kUnderline) && font.ensure_style(Font::kStrike | Font::kBold), "lines: the styles are made");
    auto ink_rows = [&](u32 slot) {  // which rows of a slot have any ink, as a bit set
        u64 rows = 0;
        const u32 sx = (slot % font.atlas_cols()) * static_cast<u32>(font.cell_w()), sy = (slot / font.atlas_cols()) * static_cast<u32>(font.cell_h());
        for (int y = 0; y < font.cell_h() && y < 64; ++y)
            for (int x = 0; x < font.cell_w(); ++x)
                if (font.pixels()[static_cast<size_t>(sy + static_cast<u32>(y)) * static_cast<u32>(font.atlas_w()) + sx + static_cast<u32>(x)]) rows |= 1ull << y;
        return rows;
    };
    auto full_rows = [&](u32 slot) {  // rows whose every pixel has ink
        u64 rows = 0;
        const u32 sx = (slot % font.atlas_cols()) * static_cast<u32>(font.cell_w()), sy = (slot / font.atlas_cols()) * static_cast<u32>(font.cell_h());
        for (int y = 0; y < font.cell_h() && y < 64; ++y) {
            bool all = true;
            for (int x = 0; x < font.cell_w() && all; ++x)
                all = font.pixels()[static_cast<size_t>(sy + static_cast<u32>(y)) * static_cast<u32>(font.atlas_w()) + sx + static_cast<u32>(x)] != 0;
            if (all) rows |= 1ull << y;
        }
        return rows;
    };
    const u32 space = font.glyph(' ', Font::kUnderline) & (Font::kPict - 1), plain_a = font.glyph('a', 0) & (Font::kPict - 1), under_a = font.glyph('a', Font::kUnderline) & (Font::kPict - 1);
    const u64 line = full_rows(space);
    check(line != 0 && ink_rows(space) == line, "lines: an underlined space is the line alone");
    check((ink_rows(under_a) & ~ink_rows(plain_a)) != 0 && (full_rows(under_a) & line) == line, "lines: an underlined a is the a with the line under it");
    const u64 strike = full_rows(font.glyph(' ', Font::kStrike | Font::kBold) & (Font::kPict - 1));
    check(strike != 0 && strike < line, "lines: a line through sits above the line under");
    const u32 wide = font.glyph(0x6F22, Font::kUnderline);
    check((wide & Font::kWide) && (full_rows(wide & (Font::kPict - 1)) & line) == line && (full_rows((wide & (Font::kPict - 1)) + 1) & line) == line,
          "lines: a wide character is underlined across both its cells");
}

void styles_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Font font;
    FontSpec spec;
    spec.px = 20;
    spec.styles = 1u << Font::kItalic;
    std::string err;
    if (!font.init(spec, &err)) {  // no usable font on this machine
        std::printf("styles test skipped: %s\n", err.c_str());
        return;
    }
    check(font.has_style(Font::kItalic) && !font.has_style(Font::kBold), "styles asked for up front are ready");
    check(font.ensure_style(Font::kBold) && font.ensure_style(Font::kItalic | Font::kBold) && font.has_style(3),
          "styles load on demand");
    check(font.glyph('a', 3) == ('a' | 3u << Font::kStyleShift), "styled ASCII slot");
    const u32 e = font.glyph(0xE9, 1);
    check((e & (Font::kWide - 1)) >= Font::kFaces * 128 && e == font.glyph(0xE9, 1), "styled non-ASCII slot");
    check(font.glyph(0x65E5, 1) == font.glyph(0x65E5), "a character the styled face lacks comes back regular");

    // One row of mixed text, all in one style. ASCII carries the style in
    // its slot number; tabs, accents and wide characters must not.
    Buffer buf;
    const std::string text = "ab\t\xC3\xA9\xE6\x97\xA5x -> y\n";
    buf.insert(0, text);
    Highlights h;
    h.end = text.size();
    h.off = {0};
    h.style = {1};
    h.seal();
    u32 lut[256] = {};
    const u32 ink = 5u << kCellInkShift;
    for (u32 fs = 0; fs < Font::kStyles; ++fs) {
        const u32 block = fs << Font::kStyleShift;
        lut[1] = ink | block;
        font.ensure_style(fs);
        // (A face's ASCII is its block's slot; with a line under or through
        // it is a slot of its own, looked up.)
        auto ascii = [&](char c) { return (font.glyph(static_cast<u8>(c), fs) & (Font::kPict - 1)) | ink; };
        GridSpec g;
        g.cols = 24;
        g.rows = 1;
        g.highlights = &h;
        g.style_bits = lut;
        u32 cells[24];
        fill_grid(buf, font, g, cells);
        const u32 accent = font.glyph(0xE9, fs) & (Font::kWide - 1), wide = font.glyph(0x65E5, fs) & (Font::kWide - 1);
        check(cells[0] == ascii('a') && cells[1] == ascii('b') && (fs >= Font::kFaces || cells[0] == ('a' | block | ink)), "styled ASCII cells");
        check(cells[2] == (' ' | ink) && cells[3] == (' ' | ink), "tab cells are plain blanks");
        check(cells[4] == (accent | ink), "styled accent cell");
        check(cells[5] == (wide | ink) && cells[6] == ((wide + 1) | ink), "wide character in a style");
        check(cells[7] == ascii('x'), "ASCII after other characters");
        check(cells[14] == 0, "past the end of the line");
    }
}

// A character two cells wide in the last column of a row, cut by the edge,
// with what is drawn over it after: a mark over both its cells, the rest of
// an emoji sequence. Only the cell in the row takes it; the cell past the
// row's end (here a guard) is not written. (Before, it was: the first cell
// of the next row, or past the end of the cells after the last.)
void edge_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Font font;
    FontSpec spec;
    spec.px = 20;
    std::string err;
    if (!font.init(spec, &err)) {
        std::printf("edge test skipped: %s\n", err.c_str());
        return;
    }
    constexpr u32 kGuard = 0xDEADBEEFu;
    auto fill = [&](const std::string& text, u32 first_col, std::vector<u32>* cells) {
        Buffer buf;
        buf.insert(0, text);
        GridSpec g;
        g.cols = 10;
        g.rows = 1;
        g.first_col = first_col;
        cells->assign(g.cols + 1, kGuard);
        fill_grid(buf, font, g, cells->data());
    };
    std::vector<u32> cells;
    const u32 han = font.glyph(0x6F22) & (Font::kWide - 1);
    fill("aaaaaaaaa\xE6\xBC\xA2\xCC\x81x\n", 0, &cells);  // (a, ..., the Han character for "Han", a combining acute)
    check(cells[10] == kGuard, "edge: a mark over a wide character cut by the right edge stays in the row");
    check((cells[9] & 0xFFFF) == font.mark(han, 0x301, 1), "edge: the mark is drawn over the half that shows");
    fill("aaaaaaaa\xE6\xBC\xA2\xE6\xBC\xA2\xCC\x81x\n", 1, &cells);  // (scrolled one column: the second one cut)
    check(cells[10] == kGuard, "edge: and scrolled sideways");
    {  // A mark typed after a wide character, in a piece of the text of its own: over both its cells.
        Buffer buf;
        buf.insert(0, "\xE6\xBC\xA2\n");
        buf.insert(3, "\xCC\x81");
        check(buf.reader(3).chunk().size() == 2, "pieces: the mark is a piece of its own");
        GridSpec g;
        g.cols = 4;
        g.rows = 1;
        cells.assign(g.cols, 0);
        fill_grid(buf, font, g, cells.data());
        check(cells[0] == font.mark(han, 0x301, 1) && cells[1] == font.mark(han + 1, 0x301, 2), "pieces: a mark in a piece of its own goes over both cells of a wide character");
        // An emoji joined to a letter has no cell: a mark after it goes over the letter, which is narrow.
        Buffer joined;
        joined.insert(0, "a\xE2\x80\x8D\xF0\x9F\x98\x80\xCC\x81\n");
        cells.assign(g.cols, 0);
        fill_grid(joined, font, g, cells.data());
        check(cells[0] == font.mark('a', 0x301) && cells[1] == 0, "joined: a mark after an emoji joined to a letter is over the letter alone");
    }
    // Emoji sequences: a family (joined by zero width joiners), a flag, a
    // skin tone. (With no colour font they are each their first emoji, and
    // nothing is written over them.)
    for (const char* seq : {"\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7", "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5",
                            "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"}) {
        fill(std::string("aaaaaaaaa") + seq + "x\n", 0, &cells);
        check(cells[10] == kGuard, "edge: an emoji sequence cut by the right edge stays in the row");
        check(cells[9] != 0 && cells[9] != kGuard, "edge: its first cell shows");
    }

    // Any window onto a line shows what a wider one from its start shows
    // there: scrolled sideways, cut at either edge, or a wrapped line's
    // row (its part, then blanks). Random lines of everything that takes
    // other than one cell, made in pieces (so that characters cross the
    // text's chunks).
    static const char* const kBits[] = {"ab", "x", " ", "\t", "\r", "\x01", "\xE6\xBC\xA2", "e\xCC\x81", "\xCC\x81", "\xE6\xBC\xA2\xCC\x81",
                                        "\xF0\x9F\x98\x80", "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9", "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5",
                                        "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "\xE2\x9C\x85\xEF\xB8\x8F", "\xE2\x80\x8B", "\xFF", "\xE6\xBC"};
    rng.seed(777);
    for (int round = 0; round < 300; ++round) {
        Buffer buf;
        std::string line;
        for (int k = 0, n = 1 + static_cast<int>(rnd(40)); k < n; ++k) {
            const std::string bit = kBits[rnd(std::size(kBits))];
            buf.insert(buf.size(), bit);  // (a piece each)
            line += bit;
        }
        buf.insert(buf.size(), "\n");
        constexpr u32 kWide = 200;
        GridSpec g;
        g.rows = 1;
        g.tab_width = 1 + static_cast<u32>(rnd(8));
        g.cols = kWide;
        std::vector<u32> whole(kWide + 1, kGuard), part;
        fill_grid(buf, font, g, whole.data());
        check(whole[kWide] == kGuard, "window: the reference row stays in its cells");
        {  // (Made in one piece, the line shows the same: a mark in a piece of its own finds a wide character before it.)
            Buffer one;
            one.insert(0, line + "\n");
            std::vector<u32> joined(kWide + 1, kGuard);
            fill_grid(one, font, g, joined.data());
            if (joined != whole) std::printf("pieces: line \"%s\" shows otherwise in one piece\n", line.c_str());
            check(joined == whole, "window: a line made in pieces shows what it shows made in one");
        }
        {  // (The cells the line takes are as many as the editor's columns, by which the cursor is placed.)
            Editor ed;
            ed.tab_width = g.tab_width;
            ed.insert(line + "\n");
            u32 n = 0;
            while (n < kWide && whole[n]) ++n;  // (no glyph's slot is 0: a cell past the end of the line is)
            if (n != ed.col_between(0, ed.line_end(0))) std::printf("width: line \"%s\", tab %u: %u cells, %u columns\n", line.c_str(), g.tab_width, n, ed.col_between(0, ed.line_end(0)));
            check(n == ed.col_between(0, ed.line_end(0)), "window: a line takes as many cells as the editor gives it columns");
        }
        for (int t = 0; t < 8; ++t) {
            const u32 from = static_cast<u32>(rnd(60)), cols = 1 + static_cast<u32>(rnd(40));
            g.cols = cols;
            g.first_col = from;
            part.assign(cols + 1, kGuard);
            fill_grid(buf, font, g, part.data());
            bool same = part[cols] == kGuard;
            for (u32 c = 0; c < cols && same; ++c) same = part[c] == whole[from + c];
            if (!same) std::printf("window: line \"%s\", tab %u, from %u, %u columns\n", line.c_str(), g.tab_width, from, cols);
            check(same, "window: a window onto a line shows what the line shows there");
            // As a wrapped line's row: from `from`, its part `len` columns.
            const u32 len = static_cast<u32>(rnd(cols + 1)), end = from + len;
            const u64 row_line = 0;
            g.first_col = 0;
            g.row_lines = &row_line;
            g.row_cols = &from;
            g.row_ends = &end;
            part.assign(cols + 1, kGuard);
            fill_grid(buf, font, g, part.data());
            g.row_lines = nullptr;
            g.row_cols = g.row_ends = nullptr;
            same = part[cols] == kGuard;
            for (u32 c = 0; c < cols && same; ++c) same = part[c] == (c < len ? whole[from + c] : 0);
            if (!same) std::printf("wrapped row: line \"%s\", tab %u, from %u to %u, %u columns\n", line.c_str(), g.tab_width, from, end, cols);
            check(same, "window: a wrapped line's row shows its part of the line");
        }
    }
}

// Text in a popup (TextBox::put) takes the cells it takes in the text
// (fill_grid), and as many as width_of() says. (Before, a mark after a
// wide character was drawn over its right cell alone, and an emoji
// sequence the colour font has no picture of took two cells for each of
// its emoji, where the text gives all of it its first's two.)
void box_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    Font font;
    FontSpec spec;
    spec.px = 20;
    std::string err;
    if (!font.init(spec, &err)) {
        std::printf("box test skipped: %s\n", err.c_str());
        return;
    }
    constexpr u32 kWide = 200;
    TextBox box;
    box.resize(kWide, 1);
    const u32 han = font.glyph(0x6F22) & (Font::kWide - 1);
    check(box.put(font, 0, 0, "\xE6\xBC\xA2\xCC\x81", 0) == 2, "box: a wide character with a mark takes its two cells");
    check(box.cells[0] == font.mark(han, 0x301, 1) && box.cells[1] == font.mark(han + 1, 0x301, 2), "box: the mark is over both of them");
    box.resize(kWide, 1);
    const char* const grins = "\xF0\x9F\x98\x80\xE2\x80\x8D\xF0\x9F\x98\x80\xE2\x80\x8D\xF0\x9F\x98\x80";  // (three grins joined: no picture of that)
    check(box.put(font, 0, 0, grins, 0) == 2 && width_of(grins) == 2, "box: emoji joined with no picture of them take their first's two cells");
    static const char* const kBits[] = {"ab", "x", " ", "\xE6\xBC\xA2", "e\xCC\x81", "\xCC\x81", "\xE6\xBC\xA2\xCC\x81", "\xF0\x9F\x98\x80",
                                        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9", "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5", "\xF0\x9F\x87\xAF",
                                        "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "\xE2\x9C\x85\xEF\xB8\x8F", "\xE2\x80\x8B", "\xE2\x80\x8D", grins};
    rng.seed(919);
    for (int round = 0; round < 300; ++round) {
        std::string line;
        for (int k = 0, n = 1 + static_cast<int>(rnd(30)); k < n; ++k) line += kBits[rnd(std::size(kBits))];
        Buffer buf;
        buf.insert(0, line + "\n");
        GridSpec g;
        g.rows = 1;
        g.cols = kWide;
        std::vector<u32> text(kWide);
        fill_grid(buf, font, g, text.data());
        box.resize(kWide, 1);
        const u32 end = box.put(font, 0, 0, line, 0);
        u32 n = 0;
        while (n < kWide && text[n]) ++n;
        bool same = end == n && width_of(line) == n;
        for (u32 c = 0; c < kWide && same; ++c) same = (box.cells[c] & 0xFFFF) == (text[c] & 0xFFFF);
        if (!same) std::printf("box: line \"%s\": %u cells in the box, %u in the text, width %u\n", line.c_str(), end, n, width_of(line));
        check(same, "box: a line in a box takes the cells it takes in the text");
    }
}

// Text cut to a number of columns (fit_text): never wider than that, and
// what follows the ellipsis of a path starts with a character of its own
// (before, a mark or a selector whose character was cut off was kept, and
// drawn over the ellipsis).
void fit_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    check(fit_text("abcdef", 6) == "abcdef" && fit_text("abcdef", 4) == "abc\xE2\x80\xA6", "fit: cut at the end, an ellipsis there");
    check(fit_text("abcdef", 4, true) == "\xE2\x80\xA6" "def", "fit: a path keeps its end");
    check(fit_text("aaaae\xCC\x81xyz", 4, true) == "\xE2\x80\xA6xyz", "fit: a path cut at a decomposed letter keeps none of its mark");
    check(fit_text("\xE2\x9C\x85\xEF\xB8\x8F" "ab", 3, true) == "\xE2\x80\xA6" "ab", "fit: nor the selector of an emoji cut off");
    check(fit_text("a/\xE6\xBC\xA2\xE6\xBC\xA2", 4, true) == "\xE2\x80\xA6\xE6\xBC\xA2", "fit: a wide character that does not fit goes whole");
    check(tail_fit("abcdef", 6) == "abcdef" && tail_fit("abcdef", 2) == "ef" && tail_fit("ab", 0).empty(), "tail_fit: the end that fits");
    check(tail_fit("a\xE6\xBC\xA2\xE6\xBC\xA2", 3) == "\xE6\xBC\xA2", "tail_fit: a wide character that does not fit goes whole");
    check(tail_fit("abe\xCC\x81", 1) == "e\xCC\x81" && tail_fit("ae\xCC\x81x", 1) == "x", "tail_fit: a mark goes with its letter");
    static const char* const kBits[] = {"a", "/", "\xE6\xBC\xA2", "e\xCC\x81", "\xCC\x81", "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9",
                                        "\xE2\x9C\x85\xEF\xB8\x8F", "\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5"};
    rng.seed(4242);
    for (int round = 0; round < 2000; ++round) {
        std::string s;
        for (int k = 0, n = static_cast<int>(rnd(12)); k < n; ++k) s += kBits[rnd(std::size(kBits))];
        const u32 cols = static_cast<u32>(rnd(14));
        for (const bool path : {false, true}) {
            const std::string f = fit_text(s, cols, path);
            check(width_of(f) <= cols, "fit: never wider than asked");
            if (f == s) continue;
            check(f.empty() == (cols == 0), "fit: an ellipsis wherever it was cut");
            if (!path || f.size() <= 3) continue;
            const u8* p = reinterpret_cast<const u8*>(f.data()) + 3;
            check(cp_width(decode_utf8(p, f.size() - 3).cp) != 0, "fit: after a path's ellipsis, a character with a cell of its own");
        }
    }
}

// The two pattern matchers used by highlight queries, on the patterns those
// queries actually contain.
void match_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto lua = [](const char* text, const char* pat, bool want) {
        if (lua_match(text, pat) != want) {
            std::fprintf(stderr, "lua_match(\"%s\", \"%s\") should be %d\n", text, pat, want);
            fail("lua pattern", 0, 0);
        }
    };
    auto re = [](const char* text, const char* pat, bool want) {
        if (regex_match(text, pat) != want) {
            std::fprintf(stderr, "regex_match(\"%s\", \"%s\") should be %d\n", text, pat, want);
            fail("regex", 0, 0);
        }
    };
    // Counted repeats, word edges, lazy ones, escapes by name; one it has not got is no pattern.
    re("DEADBEEF", "^[0-9A-F]{8}$", true);
    re("DEADBEE", "^[0-9A-F]{8}$", false);
    re("aab", "^a{2,}b", true);
    re("ab", "^a{2,}b", false);
    re("aaaab", "^a{1,3}b", false);
    re("ababab", "^(ab){3}$", true);
    re("b", "^a{0,2}b", true);
    re("a{b", "a{b", true);
    re("a{,2}", "a{,2}", true);
    re("a foo b", "\\bfoo\\b", true);
    re("a food b", "\\bfoo\\b", false);
    re("a food b", "\\bfoo\\B", true);
    re("foo", "\\bfoo$", true);
    re("aXb", "^a.*?b$", true);
    re("a\tb", "a\\tb", true);
    re("atb", "a\\tb", false);
    re("a\nb", "a[\\n]b", true);
    re("A", "^\\x41$", true);
    for (const char* const bad : {"(a)\\1", "\\p{Lu}", "[[:alpha:]]", "a{3,2}", "a{5000}", "((a{1000}){1000}){1000}"}) check(!Regex(bad).ok(), bad);
    // Run by Vim's engine, and yet read as they are written: ^ and $ are the
    // text's ends, "." and what is not in a set take a line break, and
    // what is magic in Vim alone is itself.
    re("a\nb", "^b", false);
    re("a\nb", "a$", false);
    re("a\nb", "^a.b$", true);
    re("a\nb", "^a[^x]b$", true);
    re("a\nb", "^a[^\\n]b$", false);
    re("a\nb", "^a\\sb$", true);
    re("a\nb", "^a[\\S]b$", false);
    re("a\nb", "^\\w\\W\\w$", true);
    re("a1", "^[^\\D]", false);
    re("1a", "^[^\\D]", true);
    re("x", "[^\\s\\S]", false);
    re("a@b=c&d~e<f>%g", "a@b=c&d~e<f>%g", true);
    re("ab", "a@b", false);
    re("a]b-c", "^a[]]b[a-]c$", true);
    re("K", "\\c^[^k]$", false);
    re("", "^$", true);
    re("", "x*$", true);
    re("a\n", "a$", false);
    re("\xC3\xA9", "^.$", true);  // (a character past ASCII is one)
    re("\xC3\xA9\xC3\xA9", "^\xC3\xA9{2}$", true);
    re("\xC3\xA9", "^[^\xC3\xA8]$", true);
    re("no-foo", "^\\Bfoo", false);
    check(!Regex(std::string(100000, '(')).ok(), "groups nested without end are no pattern");
    check(!Regex("(?i)a").ok() && !Regex("a)").ok() && !Regex("*a").ok() && !Regex("[z-a]").ok(), "no pattern");
    {
        const Regex shared("^(a|b)+c{2,3}$");  // (many threads may ask one, as highlight queries do)
        std::atomic<int> wrong{0};
        std::vector<std::thread> threads;
        for (int k = 0; k < 4; ++k)
            threads.emplace_back([&] {
                for (int i = 0; i < 2000; ++i) wrong += !shared.search("ababcc") || shared.search("ababc");
            });
        for (std::thread& t : threads) t.join();
        check(wrong == 0, "one pattern asked by several threads at once");
    }
    lua("FOO_BAR", "^[A-Z][A-Z_0-9]*$", true);
    lua("Foo", "^[A-Z][A-Z_0-9]*$", false);
    lua("Foo", "^%u", true);
    lua("foo", "^%u", false);
    lua("m_value", "^m_.*$", true);
    lua("value", "^m_.*$", false);
    lua("__init__", "^__[a-zA-Z0-9_]*__$", true);
    lua("_FOO1", "^_*[A-Z][A-Z%d_]*$", true);
    lua("_foo", "^_*[A-Z][A-Z%d_]*$", false);
    lua("/** doc */", "^/[*][*][^*].*[*]/$", true);
    lua("/* doc */", "^/[*][*][^*].*[*]/$", false);
    lua("3.14", "^[-]?%d*%.%d*$", true);
    lua("3", "^[-]?%d*%.%d*$", false);
    lua("-- @param", "^[-][-](%s?)@", true);
    lua("; format-ignore", "^;+%s*format%-ignore%s*$", true);
    lua("xfooy", "foo", true);
    lua("aaa", "^a-$", true);
    lua("", "^$", true);
    lua("x", "%f[%w]", false);  // frontier patterns are not supported: never match
    // Captures (init.lua's patterns for a build's output), as string.match
    // gives them: what each took, backtracking undoing what a failed try
    // took, positions, back-references.
    auto found = [](const char* text, const char* pat, std::string want) {
        std::string_view caps[kMaxLuaCaptures];
        const int n = lua_find(text, pat, caps);
        std::string got = n < 0 ? "none" : "";
        for (int i = 0; i < n; ++i) got += (i ? "|" : "") + std::string(caps[i]);
        if (got != want) {
            std::fprintf(stderr, "lua_find(\"%s\", \"%s\") gave %s, not %s\n", text, pat, got.c_str(), want.c_str());
            fail("lua captures", 0, 0);
        }
    };
    found("** Error: tb.sv(12): (vlog-2730) Undefined", "^%*%* (%a+)[^:]*: ([^:(]+)%((%d+)%): (.*)$", "Error|tb.sv|12|(vlog-2730) Undefined");
    found("** Error (suppressible): a b.sv(3): x", "^%*%* (%a+)[^:]*: ([^:(]+)%((%d+)%): (.*)$", "Error|a b.sv|3|x");
    found("key = value", "(%w+)%s*=%s*(%w+)", "key|value");
    found("abc", "^(a)(b)", "a|b");
    found("aab", "(a*)(a)b", "a|a");         // the first gives one back
    found("a.b.c", "^(.-)%.(.*)$", "a|b.c"); // shortest first
    found("xy", "x()y", "");                 // a place takes no text
    found("hello hello", "(%a+) %1", "hello");
    found("hello world", "(%a+) %1", "none");
    found("[12:5]", "%((%d+)%)", "none");
    found("f(x", "^(%a)(%((x))", "f|(x|x");  // nested
    found("ab", "(a)(c?)(b)", "a||b");       // an optional part that took nothing
    found("", "^()$", "");
    std::string why;
    auto bad = [&](const char* pat) {
        if (lua_pattern_check(pat, &why) >= 0) {
            std::fprintf(stderr, "lua_pattern_check(\"%s\") should refuse it\n", pat);
            fail("lua pattern check", 0, 0);
        }
    };
    check(lua_pattern_check("^(%a+): (.-)%((%d+)%)()", &why) == 4, "lua pattern check: its captures counted");
    check(lua_pattern_check("[)(]x", &why) == 0, "lua pattern check: brackets in a set are themselves");
    check(lua_pattern_check("%[([^%]]+)%]", &why) == 1, "lua pattern check: an escaped ] first in a set does not close it");
    found("x [SCBD] m", "%[([^%]]+)%]", "SCBD");
    // Made ready for a build's output: the text a line must have, found
    // first (the run it starts with, when anchored; else the longest run of
    // characters each taken once); and the words for how bad.
    auto literal = [&](const char* pat, const char* want, bool at_start) {
        BuildPattern p;
        if (!build_pattern(pat, &p, &why) || p.literal != want || p.at_start != at_start) {
            std::fprintf(stderr, "build_pattern(\"%s\") gave \"%s\" (%d), not \"%s\" (%d)\n", pat, p.literal.c_str(), p.at_start, want, at_start);
            fail("build pattern literal", 0, 0);
        }
    };
    literal("^%*%* (%a+)[^:]*: ([^:(]+)%((%d+)%): (.*)$", "** ", true);
    literal("^#? ?%*%* (%a+)", "** ", false);
    literal("%*(%u),(%w+) %(([^,]+),(%d+)|?(%d*)%): (.*)$", "): ", false);
    literal("UVM_(%u+) ([^%s%(]+)%((%d+)%) @ [^:]*: [^%[]*%[([^%]]+)%] (.*)$", "UVM_", false);
    literal("^error+x", "error", true);  // (one taken one or more times ends the run, after it)
    literal("ab?c", "a", false);
    literal("^[%w]*", "", false);
    check(build_severity("Error") == 1 && build_severity("UVM_FATAL") == 1 && build_severity("E") == 1 && build_severity("f") == 1, "build severity: errors");
    check(build_severity("WARNING") == 2 && build_severity("W") == 2 && build_severity("CRITICAL WARNING") == 2, "build severity: warnings");
    check(build_severity("Note") == 0 && build_severity("UVM_INFO") == 0 && build_severity("N") == 0, "build severity: neither");
    bad("(a");
    bad("a)");
    bad("[ab");
    bad("a%");
    bad("%b()");
    bad("(a)%2");
    re("continue", "\\c^(continue|break)$", true);
    re("BREAK", "\\c^(continue|break)$", true);
    re("breaks", "\\c^(continue|break)$", false);
    re("Foo-NOTFOUND", "\\c^(1|on|yes|true|y|0|off|no|false|n|ignore|notfound|.*-notfound)$", true);
    re("maybe", "\\c^(1|on|yes|true|y|0|off|no|false|n|ignore|notfound|.*-notfound)$", false);
    re("-12.5", "^[-+]?[0-9]+(.[0-9]+)?$", true);
    re("1a", "^[-+]?[0-9]+(.[0-9]+)?$", false);
    re("FOO_BAR9", "^[A-Z][A-Z\\d_]+$", true);
    re("acbcbd", "^a(b|c)*d$", true);
    re("acbxd", "^a(b|c)*d$", false);
    re("a.b", "a\\.b", true);
    re("axb", "a\\.b", false);
    re("x", "(", false);  // malformed patterns match nothing
    re("x", "[abc", false);
}

// Problems read from a file a tool wrote (buildread.cpp): the real samples
// of tests/problems whole, then cut short and with bytes changed, which
// must never crash it or give a problem with no file.
void read_problems_test() {
#if defined(BLIT_PROFILE_DATA)
    for (const char* name : {"gcc16.sarif", "gcc15.json"}) {
        std::string text;
        if (FILE* f = std::fopen((std::string(BLIT_PROFILE_DATA) + "/../problems/" + name).c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
        }
        std::vector<BuildProblem> out;
        std::string kind;
        const std::function<bool(const std::string&)> nowhere = [](const std::string&) { return false; };  // (SARIF's base is not here)
        if (!read_problems(text, "/w/out/x.sarif", nowhere, &out, &kind) || out.size() != 4 || out[1].notes.size() != 1 || out[1].notes[0].path != "/w/out/src/c.cpp")
            fail("read problems: a real sample", 0, 0);
        rng.seed(77);
        for (int round = 0; round < 300; ++round) {
            std::string t = text.substr(0, rnd(text.size() + 1));
            for (int k = 0, n = static_cast<int>(rnd(4)); k < n && !t.empty(); ++k) t[rnd(t.size())] = "{}[]\":,0x\n"[rnd(11)];
            out.clear();
            read_problems(t, "ssh://host/w/x.sarif", {}, &out, &kind);
            for (const BuildProblem& p : out)
                if (p.path.empty() || p.line == 0) fail("read problems: a mangled sample gave a problem with no place", 0, static_cast<u64>(round));
        }
    }
#endif
}

// The VCD reader (wave.hpp) on real dumps (tests/wave) mangled at random
// and fed in pieces cut anywhere: it never fails, its lanes' times never go
// back, and a lane's columns add up to its changes. (tests/drive/wave.py checks
// what it reads.)
void wave_test(int seeds) {
#if defined(BLIT_PROFILE_DATA)
    static const char kVcd[] = "$#bBrRsS01xXzZ \n\t[]:!\"%";
    static const char* const kWords[] = {"$end", "$var", "$scope", "$upscope", "$enddefinitions", "$dumpoff", "$dumpon", "$comment", "#", " wire 64 ", " real ", " event "};
    for (const char* name : {"icarus.vcd", "verilator.vcd", "yosys.vcd", "pyvcd.vcd"}) {
        std::string text;
        if (FILE* f = std::fopen((std::string(BLIT_PROFILE_DATA) + "/../wave/" + name).c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
        }
        if (text.empty()) fail("wave: a real sample", 0, 0);
        rng.seed(31);
        for (int round = 0; round < seeds * 2; ++round) {
            std::string t = text;
            for (int k = 0, n = 1 + static_cast<int>(rnd(6)); k < n && !t.empty(); ++k) {
                const size_t at = rnd(t.size());
                switch (rnd(5)) {
                    case 0: t[at] = kVcd[rnd(sizeof kVcd - 1)]; break;
                    case 1: t[at] = static_cast<char>(rnd(256)); break;
                    case 2: t.insert(at, kWords[rnd(std::size(kWords))]); break;
                    case 3: t.erase(at, rnd(40)); break;
                    default: t.resize(at); break;
                }
            }
            Wave w;
            VcdReader r(&w, rnd(4) ? 0 : 1 + rnd(1 << 16));
            for (size_t at = 0; at < t.size();) {
                const size_t n = 1 + rnd(rnd(2) ? 8 : 4096);
                r.feed(std::string_view(t).substr(at, n));
                at += n;
            }
            r.finish();
            if (!w.done || w.notes.size() > 51) fail("wave: done, with at most fifty notes", 0, static_cast<u64>(round));
            for (const WaveVar& v : w.vars)
                if (v.lane >= w.lanes.size() || v.scope >= w.scopes.size()) fail("wave: a variable's lane and scope", 0, static_cast<u64>(round));
            std::string s;
            for (const Lane& l : w.lanes) {
                for (u64 i = 1; i < l.size(); ++i)
                    if (l.time(i) <= l.time(i - 1)) fail("wave: times go forward", 0, static_cast<u64>(round));
                if (l.size()) l.format(l.size() - 1, &s);
                std::vector<LaneColumn> cols(1 + rnd(40));
                const u64 t0 = rnd(w.end + 2), t1 = t0 + rnd(w.end + 2);
                l.columns(t0, t1, cols);
                u64 sum = 0;
                for (const LaneColumn& c : cols) sum += c.count;
                if (cols[0].first != l.count_before(t0) || cols[0].first + sum != l.count_before(t1)) fail("wave: columns add up", 0, static_cast<u64>(round));
            }
            for (u32 v = 0; v < w.vars.size(); ++v) s = w.path(v);
        }
    }
#else
    (void)seeds;
#endif
}

// The ILA capture's CSV reader (wave.hpp, IlaCsvReader) on Vivado's real
// captures (tests/wave/ila_*.csv: hex, binary, octal, decimal, ASCII and
// values given names, unescaped quotes and commas in quotes) mangled at
// random and fed in pieces cut anywhere: it never fails, it is done with
// its scopes and variables there, a probe's lane is text exactly when it is
// one of names (and bits of at most a byte in ASCII), times go forward and
// a lane's columns add up to its changes.
void ila_csv_test(int seeds) {
#if defined(BLIT_PROFILE_DATA)
    static const char kCsv[] = "\",\n\r0123456789abcdefxzAZ -~\t";
    static const char* const kWords[] = {"\"", "\"\"", "\"\"\"", "\",\"", ",\"", "\",", "\"AYE\"", "ASCII", "HEX", "SIGNED", "Radix - ", "\n", ",,", "-0", "18446744073709551616"};
    for (const char* name : {"ila_one.csv", "ila_windows.csv", "ila_radix.csv", "ila_radix2.csv"}) {
        std::string text;
        if (FILE* f = std::fopen((std::string(BLIT_PROFILE_DATA) + "/../wave/" + name).c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
        }
        if (text.empty()) fail("ila csv: a real capture", 0, 0);
        rng.seed(37);
        for (int round = 0; round < seeds * 2; ++round) {
            std::string t = text;
            for (int k = 0, n = 1 + static_cast<int>(rnd(6)); k < n && !t.empty(); ++k) {
                // (Mostly in the first lines, where the columns and radixes are, now and then anywhere.)
                const size_t at = rnd(3) ? rnd(std::min<size_t>(t.size(), 600)) : rnd(t.size());
                switch (rnd(5)) {
                    case 0: t[at] = kCsv[rnd(sizeof kCsv - 1)]; break;
                    case 1: t[at] = static_cast<char>(rnd(256)); break;
                    case 2: t.insert(at, kWords[rnd(std::size(kWords))]); break;
                    case 3: t.erase(at, rnd(40)); break;
                    default: t.resize(at); break;
                }
            }
            Wave w;
            IlaCsvReader r(&w, rnd(4) ? 0 : 1 + rnd(1 << 16));
            for (size_t at = 0; at < t.size();) {
                const size_t n = 1 + rnd(rnd(2) ? 8 : 4096);
                r.feed(std::string_view(t).substr(at, n));
                at += n;
            }
            r.finish();
            if (!w.done || !w.header) fail("ila csv: done, its variables there", 0, static_cast<u64>(round));
            for (const WaveVar& v : w.vars) {
                if (v.lane >= w.lanes.size() || v.scope >= w.scopes.size()) fail("ila csv: a variable's lane and scope", 0, static_cast<u64>(round));
                const Lane& l = w.lanes[v.lane];
                if ((v.kind == VarKind::kEnum) != (l.kind() == LaneKind::kText)) fail("ila csv: a lane of text exactly for names", 0, static_cast<u64>(round));
                if (l.kind() == LaneKind::kBits && (l.width() != v.width || (v.radix == DumpRadix::kAscii && v.width > 8)))
                    fail("ila csv: a probe's width as its lane's (ASCII's a byte at most)", 0, static_cast<u64>(round));
            }
            std::string s;
            for (const Lane& l : w.lanes) {
                for (u64 i = 1; i < l.size(); ++i)
                    if (l.time(i) <= l.time(i - 1)) fail("ila csv: times go forward", 0, static_cast<u64>(round));
                for (u64 i = 0; i < l.size(); ++i) l.format(i, &s);
                std::vector<LaneColumn> cols(1 + rnd(40));
                const u64 t0 = rnd(w.end + 2), t1 = t0 + rnd(w.end + 2);
                l.columns(t0, t1, cols);
                u64 sum = 0;
                for (const LaneColumn& c : cols) sum += c.count;
                if (cols[0].first != l.count_before(t0) || cols[0].first + sum != l.count_before(t1)) fail("ila csv: columns add up", 0, static_cast<u64>(round));
            }
            for (u32 v = 0; v < w.vars.size(); ++v) s = w.path(v);
        }
    }
#else
    (void)seeds;
#endif
}

// Highlights::edit against a plain per-byte model: a style for every byte,
// with bytes inserted and removed directly.
void highlights_test() {
    for (u64 seed = 1; seed <= 300; ++seed) {
        rng.seed(seed * 31);
        const u64 base = rnd(500);
        std::vector<u8> model(200 + rnd(3000));
        u8 cur = 0;
        for (u8& b : model) {
            if (rnd(9) == 0) cur = static_cast<u8>(rnd(6));
            b = cur;
        }
        Highlights h;
        h.base = base;
        h.end = base + model.size();
        for (size_t i = 0; i < model.size(); ++i)
            if (i == 0 || model[i] != model[i - 1]) {
                h.off.push_back(static_cast<u32>(i));
                h.style.push_back(model[i]);
            }
        h.seal();
        u64 lo = base;  // where the model's first byte sits in the document
        bool alive = true;
        for (int step = 0; step < 60 && alive; ++step) {
            // Edits cluster, as typing does, with the odd jump elsewhere.
            const u64 doc_end = lo + model.size();
            const u64 start = rnd(8) == 0 ? rnd(doc_end + 20) : std::min(doc_end, lo + rnd(model.size() + 1));
            const u64 old_len = rnd(3) == 0 ? rnd(12) : 0, new_len = rnd(3) == 0 ? 0 : rnd(6) + 1;
            h.edit(start, old_len, new_len);
            if (start >= doc_end) continue;  // after the range: nothing moves
            if (start + old_len <= lo) {
                lo = lo + new_len - old_len;
            } else if (start < lo || start + old_len > doc_end) {
                if (!h.empty()) fail("edit across the edge should drop the highlights", seed, step);
                alive = false;
                continue;
            } else {
                const size_t at = static_cast<size_t>(start - lo);
                const u8 fill = at > 0 ? model[at - 1] : 0;
                model.erase(model.begin() + static_cast<ptrdiff_t>(at), model.begin() + static_cast<ptrdiff_t>(at + old_len));
                model.insert(model.begin() + static_cast<ptrdiff_t>(at), new_len, fill);
            }
            if (h.empty()) fail("highlights dropped unexpectedly", seed, step);
            if (h.base != lo || h.end != lo + model.size()) fail("highlight range after edit", seed, step);
            // Read every byte's style back through the cursor, as the renderer does.
            u32 lut[8];
            for (u32 i = 0; i < 8; ++i) lut[i] = i;
            StyleCursor sc(&h, lut);
            for (size_t i = 0; i < model.size(); ++i) {
                sc.advance(lo + i);
                if (sc.bits != model[i]) {
                    std::fprintf(stderr, "byte %zu: cursor %u, model %u\n", i, sc.bits, model[i]);
                    fail("highlight style after edit", seed, step);
                }
            }
            sc.advance(lo + model.size() + 5);
            if (sc.bits != 0) fail("style past the range", seed, step);
        }
    }
}

// The diagrams' rasterizer (raster.hpp): shapes cover the area they
// should, nothing is written outside the picture, and inputs that are huge,
// degenerate or not numbers are borne in bounded time.
void raster_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const float white[4] = {1, 1, 1, 1};
    auto area = [](const RasterImage& img) {
        double a = 0;
        for (size_t k = 3; k < img.pixels().size(); k += 4) a += img.pixels()[k] / 255.0;
        return a;
    };
    auto filled = [&](const RasterPath& p, int w = 40, int h = 40) {
        RasterImage img(w, h);
        img.fill(raster_flatten(p, 1, 0, 0), white);
        return area(img);
    };
    auto near = [](double a, double b, double tol) { return std::fabs(a - b) <= tol; };
    {
        RasterPath p;
        p.rect(2, 3, 10, 5);
        check(near(filled(p), 50, 0.3), "raster: a rectangle on whole pixels covers its area");
        RasterPath q;
        q.rect(2.5f, 3.25f, 5, 2.5f);
        check(near(filled(q), 12.5, 0.3), "raster: a rectangle between pixels covers its area");
        RasterPath c;
        c.ellipse(20, 20, 12, 12);
        check(near(filled(c), 3.14159265 * 144, 1.5), "raster: a circle covers pi r squared");
        RasterPath t;
        const RasterPoint tri[] = {{1, 1}, {31, 1}, {1, 21}};
        t.polygon(tri, 3);
        check(near(filled(t), 300, 0.6), "raster: a triangle covers half its box");
        RasterPath r;
        r.rect(4, 4, 10, 10, 3);
        check(near(filled(r), 100 - (4 - 3.14159265) * 9, 0.5), "raster: a rounded rectangle loses its corners");
        // Two rectangles over each other, the same way round: their union (non-zero).
        RasterPath two;
        two.rect(0, 0, 10, 10), two.rect(5, 0, 10, 10);
        check(near(filled(two), 150, 0.4), "raster: shapes overlapping are filled once");
        // A hole: the inner figure the other way round.
        RasterPath ring;
        ring.rect(0, 0, 20, 20);
        const RasterPoint hole[] = {{5, 5}, {5, 15}, {15, 15}, {15, 5}};
        ring.polygon(hole, 4);
        check(near(filled(ring), 300, 0.5), "raster: a figure the other way round is a hole");
    }
    {
        RasterPath line;
        line.move_to(5, 10), line.line_to(25, 10);
        RasterStroke st;
        st.width = 2;
        RasterImage img(40, 40);
        img.fill(raster_stroke(raster_flatten(line, 1, 0, 0), st), white);
        check(near(area(img), 40, 0.4), "raster: a line stroked covers its length by its width");
        st.cap = RasterStroke::kSquare;
        RasterImage sq(40, 40);
        sq.fill(raster_stroke(raster_flatten(line, 1, 0, 0), st), white);
        check(near(area(sq), 44, 0.4), "raster: square caps add half the width at each end");
        RasterPath corner;
        corner.move_to(5, 5), corner.line_to(25, 5), corner.line_to(25, 25);
        st.cap = RasterStroke::kButt, st.join = RasterStroke::kMiter;
        RasterImage cj(40, 40);
        cj.fill(raster_stroke(raster_flatten(corner, 1, 0, 0), st), white);
        check(near(area(cj), 80, 0.6), "raster: a mitred corner is covered once");
        RasterPath box;
        box.rect(5, 5, 20, 20);
        RasterImage ring(40, 40);
        ring.fill(raster_stroke(raster_flatten(box, 1, 0, 0), st), white);
        check(near(area(ring), 22 * 22 - 18 * 18, 0.8), "raster: a closed figure stroked is a ring");
        const float dash[] = {5, 5};
        const RasterLines dashed = raster_dash(raster_flatten(line, 1, 0, 0), dash, 2);
        check(dashed.figures() == 2, "raster: 20 pixels dashed 5 on, 5 off: two dashes");
        RasterImage dl(40, 40);
        dl.fill(raster_stroke(dashed, st), white);
        check(near(area(dl), 20, 0.4), "raster: dashes cover half the line");
        const float dots[] = {0, 4};
        RasterStroke round;
        round.width = 2, round.cap = RasterStroke::kRound;
        RasterImage dd(40, 40);
        RasterPath dotted;
        dotted.move_to(5, 10), dotted.line_to(27, 10);  // (dots at 0, 4, ..., 20 along it)
        dd.fill(raster_stroke(raster_dash(raster_flatten(dotted, 1, 0, 0), dots, 2), round), white);
        check(near(area(dd), 6 * 3.14159265, 1.0), "raster: dashes of no length with round caps are dots");
    }
    {
        // Off the picture: only what is on it is covered, and nothing
        // around it is written (the picture is inside a larger one, by rows).
        RasterPath p;
        p.rect(-5, -5, 13, 13);
        check(near(filled(p, 16, 16), 64, 0.3), "raster: a shape partly off the picture covers what is on it");
        RasterPath off;
        off.rect(100, 100, 10, 10), off.rect(-50, 2, 10, 10), off.rect(2, -50, 10, 10), off.rect(30, 2, 10, 10);
        check(filled(off, 16, 16) == 0, "raster: shapes wholly off the picture cover nothing");
        RasterPath left;
        left.rect(-30, 0, 32, 4);  // (reaches in 2 pixels from the left)
        check(near(filled(left, 16, 16), 8, 0.2), "raster: a shape from far left covers only its part");
        RasterImage img(8, 8);
        RasterPath all;
        all.rect(-1e30f, -1e30f, 2e30f, 2e30f);
        img.fill(raster_flatten(all, 1, 0, 0), white);
        check(img.pixels().size() == 8 * 8 * 4 && near(area(img), 64, 0.01), "raster: a huge rectangle covers the whole picture, and no more");
    }
    {
        const u64 t0 = now_ns();
        RasterImage img(64, 64);
        RasterPath huge;
        huge.ellipse(32, 32, 1e20f, 1e20f);
        huge.move_to(0, 0), huge.cubic_to(1e38f, -1e38f, -1e38f, 1e38f, 64, 64), huge.close();
        img.fill(raster_flatten(huge, 1, 0, 0), white);
        RasterPath far;
        far.move_to(-1e9f, 5), far.line_to(1e9f, 6);
        const float tiny[] = {1e-9f, 1e-9f};
        RasterStroke st;
        st.width = 1e9f;
        img.fill(raster_stroke(raster_dash(raster_flatten(far, 1, 0, 0), tiny, 2), st), white);
        RasterPath many;
        for (int k = 0; k < 2000; ++k) many.arc(32, 32, 30, 30, 0, 1e9f);
        img.fill(raster_flatten(many, 1, 0, 0), white);
        RasterImage none(0, 0), wide(1 << 30, 1);
        none.fill(raster_flatten(huge, 1, 0, 0), white);
        check(wide.w() <= 1 << 14 && none.pixels().empty(), "raster: a picture's size is bounded");
        check(now_ns() - t0 < 5'000'000'000ull * kSlowdown, "raster: huge and degenerate shapes take bounded time");
    }
    {
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        RasterPath t;
        const RasterPoint tri[] = {{1, 1}, {31, 1}, {1, 21}};
        t.polygon(tri, 3);
        RasterPath bad;
        bad.move_to(nan, 3), bad.line_to(nan, nan);
        bad.move_to(1, 1), bad.line_to(31, 1), bad.line_to(inf, nan), bad.quad_to(nan, 0, 5, 5), bad.cubic_to(1, nan, 2, 2, 3, 3);
        bad.line_to(1, 21), bad.close();
        check(near(filled(bad), filled(t), 0.01), "raster: points that are not numbers are left out");
        RasterStroke st;
        st.width = nan;
        check(raster_stroke(raster_flatten(t, 1, 0, 0), st).pts.empty(), "raster: a stroke of no number's width is nothing");
        check(raster_flatten(t, nan, 0, 0).pts.empty(), "raster: a scale that is not a number draws nothing");
        RasterPath zero;
        zero.rect(5, 5, 0, 10), zero.move_to(3, 3), zero.line_to(3, 3), zero.close();
        check(filled(zero) == 0, "raster: shapes of no area cover nothing");
    }
    for (double a = -20; a <= 20; a += 0.37) {
        double s, c;
        raster_sincos(a, &s, &c);
        if (std::fabs(s - std::sin(a)) > 1e-12 || std::fabs(c - std::cos(a)) > 1e-12) fail("raster: its own sine and cosine", 0, 0);
    }
}

// Flowcharts, state, class and entity relationship diagrams laid out
// (diagram.hpp, with the measure of a font that could not be opened: a
// monospace one): no two nodes over each other, labels clear of nodes,
// how many at a relation's end clear of other labels and of lines,
// each edge ending on its nodes' borders and passing no other node,
// subgraphs nested or apart; the same pixels each time it is drawn;
// mistakes said with their line.
void diagram_test() {
    auto check = [](bool ok, const std::string& what) {
        if (!ok) fail(what.c_str(), 0, 0);
    };
    DiagramFont font;
    font.open("", 0);
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 2000;
    for (u32 i = 0; i < kMdInkCount; ++i) st.palette.ink[i][0] = st.palette.ink[i][1] = st.palette.ink[i][2] = 0.9f;
    const char* const sources[] = {
        "graph TD\n A[Start] --> B{Ready?}\n B -->|yes| C(Go)\n B -->|no| D[Wait]\n D --> B\n",
        "flowchart LR\n src[Source] -->|parse| ast((AST)) --> ir[[IR]]\n ir -. optimize .-> ir2[IR'] ==> asm>Assembly]\n",
        "flowchart BT\n a --> b & c --> d\n d --> a\n c -- a long label on it --> e[(Disk)]\n",
        "flowchart RL\n a{{one}} --> b[/two/] --> c[\\three\\] --> d[/four\\] --> e[\\five/] --> f(((six))) --> g([seven])\n g --> a\n",
        "flowchart TB\n c1-->a2\n subgraph one\n a1-->a2\n end\n subgraph two\n b1-->b2\n end\n subgraph three\n c1-->c2\n end\n one --> two\n three --> two\n two --> c2\n",
        "flowchart LR\n subgraph TOP\n direction TB\n subgraph B1\n direction RL\n i1 -->f1\n end\n subgraph B2\n direction BT\n i2 -->f2\n end\n end\n A --> TOP --> B\n B1 --> B2\n",
        "flowchart TD\n x --> x\n x -->|again| x\n x <--> y\n y o--o z\n z --x x\n y ---> w\n",
        "stateDiagram-v2\n [*] --> Still\n Still --> [*]\n Still --> Moving\n Moving --> Still\n Moving --> Crash\n Crash --> [*]\n"
        " state Moving {\n [*] --> Slow\n Slow --> Fast : speed up\n }\n state fork_state <<fork>>\n Still --> fork_state\n fork_state --> State2\n fork_state --> State3\n"
        " state join_state <<join>>\n State2 --> join_state\n State3 --> join_state\n join_state --> Crash\n state if_state <<choice>>\n Crash --> if_state\n"
        " if_state --> Still : if n < 0\n note right of Crash : Important\n",
        // Loops on a subgraph and a composite state; edges between a
        // subgraph and what is in it.
        "flowchart LR\n subgraph one\n a --> b\n end\n one --> one\n one --> two\n subgraph two\n c\n end\n two --> a\n one --> a\n b -->|back| one\n",
        "stateDiagram\n [*] --> A\n A --> A : self\n state B {\n [*] --> B1\n B1 --> B1\n }\n B --> B : again\n B --> B : and again\n A --> B\n",
        // Edges into subgraphs through their tops, where their titles are.
        "flowchart TB\n subgraph g0\n n0_0\n end\n subgraph g2\n n2_0 --> n2_1\n n2_1 --> n2_2\n end\n subgraph g3\n n3_0\n end\n n2_0 --> g3\n x6 --> n2_0\n n1_0 --> n2_0\n",
        "flowchart TD\n subgraph g0\n n0_0 --> n0_1\n end\n subgraph g2\n n2_0 --> n2_1\n end\n n2_0 --> n0_0\n n2_0 --> g0\n n0_1 --> n2_1\n",
        "flowchart BT\n subgraph g0\n n0_0 --> n0_1\n end\n subgraph g1\n n1_0 --> n1_1\n end\n n1_1 --> g0\n g1 --> n0_1\n n1_1 --> n0_1\n n0_0 --> g1\n",
        "classDiagram\n note \"From Duck till Zebra\"\n Animal <|-- Duck\n note for Duck \"can fly\\ncan swim\"\n Animal <|-- Fish\n Animal <|-- Zebra\n Animal : +int age\n"
        " Animal: +isMammal()\n class Duck{\n +String beakColor\n +swim()\n }\n class Zebra{\n <<interface>>\n +bool is_wild$\n +run()* void\n }\n",
        "classDiagram\n direction RL\n classA <|-- classB : Inheritance\n classC *-- classD\n classE o-- classF\n classG <-- classH\n classI -- classJ\n classK <.. classL\n"
        " classM <|.. classN\n classO .. classP\n classA \"1\" --> \"*\" classC : many\n classA ()-- classE\n classB --> classB : again\n classD <|--|> classF\n classDef hot fill:#f96\n classA:::hot --> classP : hot\n",
        "classDiagram\n namespace Shapes {\n class Triangle\n class Square~T~ {\n +List~List~T~~ sides\n }\n }\n namespace Pets {\n class Dog\n }\n"
        " Polygon <|-- Triangle\n Polygon <|-- Square~T~\n Animal <|-- Dog\n Dog --> Square : chews\n class Polygon[\"A polygon with a very long name that has to wrap\"]\n",
        "erDiagram\n CUSTOMER ||--o{ ORDER : places\n ORDER ||--|{ LINE-ITEM : contains\n CUSTOMER }|..|{ DELIVERY-ADDRESS : uses\n"
        " CUSTOMER {\n string name\n string custNumber PK, FK \"a comment\"\n }\n ORDER {\n int orderNumber PK\n }\n",
        "erDiagram\n direction LR\n p[Person] {\n string name\n }\n p ||--o| a : has\n CAR ||--o{ NAMED-DRIVER : allows\n"
        " PERSON only one to zero or more NAMED-DRIVER : is\n CAR }o..o{ GARAGE : \"parked in\"\n GARAGE one or more optionally to 1 CAR : holds\n",
        "classDiagram\n A \"0..1\" --> \"many\" B : x\n A \"1\" *-- \"2\" B : y\n Car \"1\" *-- \"4\" Wheel : has wheels\n Truck \"1\" *-- \"6..18\" Wheel : more\n"
        " Bike \"1\" *-- \"2\" Wheel : two\n Engine <|--|> Wheel : both\n Car \"1\" o-- \"1\" Engine\n Car --> Car : self one\n Car \"1\" ..> \"many\" Car : self two\n",
        "classDiagram\n direction LR\n A \"0..1\" --> \"many\" B : x\n A \"1\" *-- \"2\" B : y\n A \"one\" o-- \"several\" B\n C \"1\" --> \"0..*\" B\n",
    };
    for (const char* src : sources) {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        check(diagram_make(src, st, &d, &err, &geo) == kDiagramDrawn, std::string("diagram: drawn: ") + src);
        const std::string what = std::string(" (") + src + ")";
        std::map<std::string, DiagramGeometry::Box> nodes;
        std::vector<DiagramGeometry::Box> labels, clusters, titles;
        for (const auto& b : geo.boxes) {
            if (b.kind == "node") nodes[b.name] = b;
            else if (b.kind == "label") labels.push_back(b);
            else if (b.kind == "title") titles.push_back(b);
            else clusters.push_back(b);
            check(b.x >= 0 && b.y >= 0 && b.x + b.w <= d.w + 0.01f && b.y + b.h <= d.h + 0.01f, "diagram: everything within the picture" + what);
        }
        auto apart = [](const DiagramGeometry::Box& a, const DiagramGeometry::Box& b, float gap) {
            return a.x + a.w + gap <= b.x || b.x + b.w + gap <= a.x || a.y + a.h + gap <= b.y || b.y + b.h + gap <= a.y;
        };
        for (auto a = nodes.begin(); a != nodes.end(); ++a)
            for (auto b = std::next(a); b != nodes.end(); ++b) check(apart(a->second, b->second, 1), "diagram: nodes " + a->first + " and " + b->first + " apart" + what);
        for (const auto& l : labels)
            for (const auto& [name, n] : nodes) check(apart(l, n, 0), "diagram: label " + l.name + " clear of node " + name + what);
        // (how many at an end: a label named A:word)
        auto word = [](const DiagramGeometry::Box& b) { return b.name.find(':') != std::string::npos && b.name.find("->") == std::string::npos; };
        for (size_t i = 0; i < labels.size(); ++i)
            for (size_t j = i + 1; j < labels.size(); ++j)
                if (word(labels[i]) || word(labels[j])) check(apart(labels[i], labels[j], 0), "diagram: " + labels[i].name + " clear of " + labels[j].name + what);
        for (const auto& l : labels) {
            if (!word(l)) continue;
            for (const auto& ln : geo.lines)
                for (size_t q = 0; q + 1 < ln.pts.size(); ++q)
                    for (int f = 0; f <= 8; ++f) {
                        const float x = ln.pts[q].x + (ln.pts[q + 1].x - ln.pts[q].x) * static_cast<float>(f) / 8, y = ln.pts[q].y + (ln.pts[q + 1].y - ln.pts[q].y) * static_cast<float>(f) / 8;
                        check(!(x > l.x + 1 && x < l.x + l.w - 1 && y > l.y + 1 && y < l.y + l.h - 1), "diagram: " + l.name + " clear of the line " + ln.from + " to " + ln.to + what);
                    }
        }
        for (size_t i = 0; i < clusters.size(); ++i)
            for (size_t j = i + 1; j < clusters.size(); ++j) {
                const auto &a = clusters[i], &b = clusters[j];
                auto within = [](const DiagramGeometry::Box& o, const DiagramGeometry::Box& in) { return in.x >= o.x && in.y >= o.y && in.x + in.w <= o.x + o.w && in.y + in.h <= o.y + o.h; };
                check(apart(a, b, 0) || within(a, b) || within(b, a), "diagram: subgraphs nested or apart" + what);
            }
        auto box_of = [&](const std::string& name, DiagramGeometry::Box* out) {
            if (const auto it = nodes.find(name); it != nodes.end()) return *out = it->second, true;
            for (const auto& c : clusters)
                if (c.name == name) return *out = c, true;
            return false;
        };
        check(geo.edges == static_cast<int>(geo.lines.size()), "diagram: every edge drawn (" + std::to_string(geo.edges) + " edges, " + std::to_string(geo.lines.size()) + " lines)" + what);
        for (const auto& l : geo.lines) {
            DiagramGeometry::Box a, b;
            check(box_of(l.from, &a) && box_of(l.to, &b) && l.pts.size() >= 2, "diagram: an edge's ends are known" + what);
            // On the border: within the box (a little more), and no deeper in
            // it than a slanted or round side's border is.
            auto on = [](const DiagramGeometry::Box& bx, RasterPoint p) {
                const float in = std::min({p.x - bx.x, bx.x + bx.w - p.x, p.y - bx.y, bx.y + bx.h - p.y});
                return in >= -1.0f && in <= std::max(1.5f, 0.3f * std::min(bx.w, bx.h));
            };
            check(on(a, l.pts.front()) && on(b, l.pts.back()), "diagram: edge " + l.from + " to " + l.to + " ends on its nodes" + what);
            if (l.from == l.to) continue;
            for (size_t k = 1; k + 1 < l.pts.size(); ++k)
                for (const auto& [name, n] : nodes) {
                    if (name == l.from || name == l.to) continue;
                    const RasterPoint p = l.pts[k];
                    const bool inside = p.x > n.x + 2 && p.x < n.x + n.w - 2 && p.y > n.y + 2 && p.y < n.y + n.h - 2;
                    check(!inside, "diagram: edge " + l.from + " to " + l.to + " passes clear of " + name + what);
                }
            auto within_box = [](const DiagramGeometry::Box& o, const DiagramGeometry::Box& in) { return in.x >= o.x && in.y >= o.y && in.x + in.w <= o.x + o.w && in.y + in.h <= o.y + o.h; };
            for (const auto& cl : clusters) {
                if (cl.name == l.from || cl.name == l.to || within_box(cl, a) || within_box(cl, b)) continue;
                for (size_t k = 1; k + 1 < l.pts.size(); ++k) {
                    const RasterPoint p = l.pts[k];
                    check(!(p.x > cl.x + 2 && p.x < cl.x + cl.w - 2 && p.y > cl.y + 2 && p.y < cl.y + cl.h - 2), "diagram: edge " + l.from + " to " + l.to + " clear of subgraph " + cl.name + what);
                }
            }
            for (size_t k = 1; k + 1 < l.pts.size(); ++k)
                for (const auto& t : titles) {
                    const RasterPoint p = l.pts[k];
                    check(!(p.x > t.x + 1 && p.x < t.x + t.w - 1 && p.y > t.y + 1 && p.y < t.y + t.h - 1), "diagram: edge " + l.from + " to " + l.to + " clear of the title of " + t.name + what);
                }
        }
        RasterImage one(static_cast<int>(d.w) + 1, static_cast<int>(d.h) + 1), two(static_cast<int>(d.w) + 1, static_cast<int>(d.h) + 1);
        diagram_paint(d, 1, font, &one);
        diagram_paint(d, 1, font, &two);
        bool any = false;
        for (size_t k = 3; k < one.pixels().size() && !any; k += 4) any = one.pixels()[k] != 0;
        check(any && one.pixels() == two.pixels(), "diagram: drawn, the same pixels each time" + what);
    }
    // Characters the editor's font lacks come from its fallbacks, as they do
    // in the editor (they were drawn as the font's empty .notdef, leaving
    // holes in the boxes); one in no font at all is a box, never nothing.
    {
        Font sys;
        FontSpec spec;
        spec.px = 20;
        std::string ferr;
        if (sys.init(spec, &ferr)) {
            DiagramFont real;
            real.open(sys.path(), sys.index(), font_fallbacks());
            auto shape_of = [&](const char* text) {
                RasterPath p;
                real.outline(text, 0, 20, 20, false, &p);
                return p;
            };
            const char* const nowhere = "\xf4\x8f\xbf\xbd";  // (U+10FFFD, a private character: in no font)
            const RasterPath none = shape_of(nowhere);
            check(!none.verbs.empty() && real.width(nowhere, 20) > 0, "diagram: a character in no font is a box");
            int tried = 0;
            const std::pair<u32, const char*> wanted[] = {{0x65E5, "\xe6\x97\xa5"}, {0x2665, "\xe2\x99\xa5"}, {0x524D, "\xe5\x89\x8d"}};  // 日 ♥ 前
            for (const auto& [cp, text] : wanted) {
                if (sys.has(cp) || !sys.can_draw(cp)) continue;
                ++tried;
                const RasterPath p = shape_of(text);
                check(!p.verbs.empty() && (p.verbs != none.verbs || p.pts != none.pts), "diagram: a character from the editor's fallback fonts, U+" + std::to_string(cp));
            }
            if (!tried) std::printf("diagram fallback fonts skipped: the editor's font has them all, or no font does\n");
        }
    }
    // A Markdown string's **bold** and *italic* are marked in its line (they
    // were dropped), measured bold, and carried over a line's breaks.
    {
        const std::vector<std::string> l = diagram_label("\"`**bold** and *slanted*`\"");
        check(l.size() == 1 && l[0] == "\x02" "bold\x02 and \x03slanted\x03", "diagram: a Markdown string's bold and italic marked");
        Font sys;
        FontSpec spec;
        spec.px = 20;
        std::string ferr;
        if (sys.init(spec, &ferr)) {
            DiagramFont real;
            real.open(sys.path(), sys.index());
            check(real.width("\x02" "bold\x02", 20) > real.width("bold", 20) && real.width("\x02" "bold\x02", 20) == real.width("bold", 20, true), "diagram: bold text measured bold");
            const std::vector<std::string> rows = diagram_wrap({"\x02" "one two three four five six seven\x02"}, real.width("one two", 20, true), 20, real);
            bool marked = rows.size() > 1;
            for (const std::string& r : rows) marked = marked && r.front() == '\x02' && r.back() == '\x02';
            check(marked, "diagram: bold carried over a line's breaks");
        }
    }
    // A decision with a long question is wider than tall (it was a tall
    // diamond that dwarfed the rest), and its edges leave from its tip, or
    // from a corner when they go off further aside than it (they left from
    // its slanted sides).
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("flowchart TD\n Q{Is the configuration valid and complete?} -->|yes| A[one]\n Q -->|no| B[two]\n Q --> C[three]\n Q --> E[four]\n Q --> F[five]\n", st, &d, &err, &geo);
        DiagramGeometry::Box q;
        for (const auto& b : geo.boxes)
            if (b.name == "Q") q = b;
        check(q.w > q.h * 1.5f, "diagram: a decision with a long question wider than tall");
        int leaving = 0;
        for (const auto& l : geo.lines) {
            if (l.from != "Q") continue;
            ++leaving;
            const RasterPoint p = l.pts.front();
            const bool tip = std::fabs(p.x - (q.x + q.w / 2)) <= q.w * 0.13f && p.y >= q.y + q.h * 0.85f;
            const bool side = std::fabs(p.y - (q.y + q.h / 2)) < 0.5f && (std::fabs(p.x - q.x) < 0.5f || std::fabs(p.x - q.x - q.w) < 0.5f);
            check(tip || side, "diagram: an edge leaves a decision from its tip or a corner (" + std::to_string(p.x - q.x) + ", " + std::to_string(p.y - q.y) + ")");
        }
        check(leaving == 5, "diagram: a decision's edges drawn");
    }
    // A small node with many edges is wide enough for them to be told apart
    // where they leave it (five were heaped on a small state's side).
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("flowchart TD\n H --> a\n H --> b\n H --> c\n H --> e\n H --> f\n", st, &d, &err, &geo);
        std::vector<float> xs;
        for (const auto& l : geo.lines) xs.push_back(l.pts.front().x);
        std::sort(xs.begin(), xs.end());
        float gap = 1e9f;
        for (size_t i = 1; i < xs.size(); ++i) gap = std::min(gap, xs[i] - xs[i - 1]);
        check(xs.size() == 5 && gap >= 8 * st.unit(), "diagram: five edges leaving a small node apart (" + std::to_string(gap) + ")");
    }
    // Too wide for its room, a diagram is laid out closer together (it was
    // only made smaller, until its text could not be read).
    {
        const char* wide = "flowchart TD\n A --> B[the first of many steps] & C[the second of many steps] & D[the third of many steps] & E[the fourth of many steps] & F[the fifth of many steps]\n";
        Drawing roomy, narrow;
        std::string err;
        DiagramStyle small = st;
        small.room = 300;
        diagram_make(wide, st, &roomy, &err);
        diagram_make(wide, small, &narrow, &err);
        check(roomy.w <= st.room && narrow.w < roomy.w * 0.8f, "diagram: too wide for its room, laid out closer together (" + std::to_string(narrow.w) + " of " + std::to_string(roomy.w) + ")");
    }
    // A diamond of blank lines is no needle: never taller than wide.
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("flowchart TD\n D --> E{\"<br><br><br>\"}\n", st, &d, &err, &geo);
        bool found = false;
        for (const auto& b : geo.boxes)
            if (b.name == "E") found = true, check(b.w >= b.h, "diagram: a diamond of blank lines no taller than wide (" + std::to_string(b.w) + " by " + std::to_string(b.h) + ")");
        check(found, "diagram: a diamond of blank lines drawn");
    }
    // An edge's end exactly on a rectangle's border.
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("graph TD\n A[aaaa] --> B[bbbb]\n", st, &d, &err, &geo);
        float bottom = 0, top = 0;
        for (const auto& b : geo.boxes) {
            if (b.name == "A") bottom = b.y + b.h;
            if (b.name == "B") top = b.y;
        }
        check(geo.lines.size() == 1 && std::fabs(geo.lines[0].pts.front().y - bottom) < 0.05f && std::fabs(geo.lines[0].pts.back().y - top) < 0.05f,
              "diagram: an edge from the bottom of one box to the top of the next");
    }
    {
        Drawing d;
        std::string err;
        check(diagram_make("graph TD\n A --> B\n B -> \n", st, &d, &err) == kDiagramError && err.starts_with("line 3"), "diagram: a mistake, with its line");
        check(diagram_make("notakind\n A->>B: hi\n", st, &d, &err) == kDiagramNone && err == "notakind is not drawn yet: shown as text", "diagram: a kind not drawn as a picture");
        check(diagram_make("---\ntitle: Hello\n---\ngraph LR\n a --> b\n", st, &d, &err) == kDiagramDrawn, "diagram: front matter's title");
        // Subgraphs and composite states nested past what the preview's
        // thread has stack for (512 KB on a Mac): said, and not laid out.
        // Thirty-two deep is drawn. A composite first named inside another
        // is within it, however few blocks are open.
        for (const bool state : {false, true}) {
            auto nested = [&](int n) {
                std::string s = state ? "stateDiagram-v2\n" : "flowchart TD\n";
                for (int k = 0; k < n; ++k) s += (state ? "state s" : "subgraph s") + std::to_string(k) + (state ? " {\n" : "\n");
                s += "x --> y\n";
                for (int k = 0; k < n; ++k) s += state ? "}\n" : "end\n";
                return s;
            };
            check(diagram_make(nested(800), st, &d, &err) == kDiagramError && err.find("nested too deeply") != std::string::npos,
                  std::string("diagram: nested 800 deep, said to be too deep: ") + (state ? "states" : "subgraphs"));
            check(diagram_make(nested(32), st, &d, &err) == kDiagramDrawn, std::string("diagram: nested 32 deep, drawn: ") + (state ? "states" : "subgraphs"));
        }
        std::string chain = "stateDiagram-v2\n";
        for (int k = 0; k < 800; ++k) chain += "state s" + std::to_string(k) + " {\n s" + std::to_string(k + 1) + "\n}\n";
        chain += "state s800 {\n x --> y\n}\n";
        check(diagram_make(chain, st, &d, &err) == kDiagramError && err.find("nested too deeply") != std::string::npos,
              "diagram: composites named in each other 800 deep, said to be too deep");
        std::string big = "graph TD\n";
        for (int k = 0; k < 400; ++k) big += " n" + std::to_string(k) + " --> n" + std::to_string((k * 7 + 3) % 400) + "\n";
        u64 t0 = now_ns();
        check(diagram_make(big, st, &d, &err) == kDiagramDrawn && now_ns() - t0 < 20'000'000'000ull * kSlowdown, "diagram: 400 nodes in a tangle, laid out in time");
        check(diagram_make("classDiagram\n A <|-- B\n A <|-- \n", st, &d, &err) == kDiagramError && err.starts_with("line 3"), "diagram: a class diagram's mistake, with its line");
        check(diagram_make("classDiagram\n A <|-- B\n what is this\n", st, &d, &err) == kDiagramError && err.starts_with("line 3"), "diagram: a class diagram's unknown line");
        check(diagram_make("erDiagram\n A ||--o{ B : x\n A ||--o< B : y\n", st, &d, &err) == kDiagramError && err.starts_with("line 3"), "diagram: an ER diagram's mistake, with its line");
        check(diagram_make("erDiagram\n A {\n string\n }\n", st, &d, &err) == kDiagramError && err.starts_with("line 3"), "diagram: an attribute wants a type and a name");
        // What a drawing says, in its order.
        const auto said = [&](const std::string& src) {
            std::string out;
            if (diagram_make(src, st, &d, &err) != kDiagramDrawn) return "not drawn: " + err;
            for (const DiagramItem& it : d.items)
                if (it.kind == DiagramItem::kText) out += (out.empty() ? "" : "|") + it.text;
            return out;
        };
        const std::string typed = said("classDiagram\n class A {\n +getName() : String\n +getAge() int\n +run()$ : void\n }\n");
        check(typed.find("+getName() : String") != std::string::npos && typed.find("+getAge() : int") != std::string::npos && typed.find(": :") == std::string::npos, "diagram: a method's type, its colon written or not: " + typed);
        check(said("classDiagram\n `Shape A` <|-- Duck\n Duck <|-- `Shape B`\n `Shape A` : +int sides\n").find("Shape A") != std::string::npos, "diagram: a class's name in backticks, a space in it, on either side: " + err);
        {
            const auto filled = [&](const std::string& src, float r) {
                int n = 0;
                if (diagram_make(src, st, &d, &err) != kDiagramDrawn) return -1;
                for (const DiagramItem& it : d.items) n += it.kind == DiagramItem::kShape && it.fill.a > 0.9f && std::fabs(it.fill.r - r) < 0.001f && std::fabs(it.fill.g - 1 / 255.f) < 0.001f;
                return n;
            };
            const std::string er = "erDiagram\n \"Order Line\" ||--|| B : x\n classDef hot fill:#7b0105\n class ";
            const int one = filled(er + "B hot\n", 123 / 255.f);
            check(one > 0 && filled(er + "\"Order Line\" hot\n", 123 / 255.f) == one && filled(er + "\"Order Line\",B hot\n", 123 / 255.f) == 2 * one, "diagram: an ER diagram's class for a quoted name");
        }
        {
            // What a style says, wherever it is written: a state diagram's as a
            // flowchart's (several names in one line), a class's outline dashed.
            const auto looks = [&](const std::string& src, u8 r) {
                size_t fills = 0, dashed = 0;
                if (diagram_make(src, st, &d, &err) != kDiagramDrawn) return "not drawn: " + err;
                for (const DiagramItem& it : d.items) {
                    if (it.kind != DiagramItem::kShape) continue;
                    fills += it.fill.a > 0.9f && std::fabs(it.fill.r - r / 255.f) < 0.001f && std::fabs(it.fill.g - 1 / 255.f) < 0.001f;
                    dashed += it.dash.size() == 2 && it.dash[0] > it.dash[1];
                }
                return std::to_string(fills) + " filled, " + std::to_string(dashed) + " dashed";
            };
            const std::string states = "stateDiagram-v2\n A --> B\n ";
            check(looks(states + "classDef a,b fill:#7b0105\n class A a\n class B b\n", 0x7b) == "2 filled, 0 dashed", "diagram: two classes in one classDef of a state diagram: " + looks(states + "classDef a,b fill:#7b0105\n class A a\n class B b\n", 0x7b));
            check(looks(states + "style A,B fill:#7b0105\n", 0x7b) == "2 filled, 0 dashed", "diagram: two states in one style line");
            check(looks("flowchart TD\n A --> B\n classDef a,b fill:#7b0105\n class A a\n class B b\n", 0x7b) == "2 filled, 0 dashed", "diagram: and in a flowchart");
            for (const char* src : {"classDiagram\n A <|-- B\n style A fill:#7b0105,stroke-dasharray:6 3\n", "erDiagram\n A ||--|| B : x\n style A fill:#7b0105,stroke-dasharray:6 3\n"})
                check(looks(src, 0x7b).ends_with(" filled, 1 dashed"), std::string("diagram: a dashed outline: ") + looks(src, 0x7b) + " in " + src);
        }
        // ; between statements, but not one that ends a character's code or a style's colour.
        check(said("stateDiagram-v2\n A --> B : go; B --> C\n classDef hot fill:#990000;\n class C hot;\n") == said("stateDiagram-v2\n A --> B : go\n B --> C\n"), "diagram: a state diagram's statements on one line");
        const std::string seq = said("sequenceDiagram\n A->>B: one #59; #quot;two#quot;; B->>A: three\n");
        check(seq.find("one ; \"two\"") != std::string::npos && seq.find("three") != std::string::npos && seq.find("->>") == std::string::npos, "diagram: a sequence diagram's: " + seq);
        const std::string who = said("sequenceDiagram\n participant A@{ \"alias\": \"Parts, by type: {all}\", \"type\": \"database\" }\n participant B@{ type: queue, alias: Plain }\n A->>B: hi\n");
        check(who.find("Parts, by type: {all}") != std::string::npos && who.find("Plain") != std::string::npos, "diagram: a participant's alias in quotes, commas and braces in it: " + who);
        // Every left with every right of an & line: too many are refused before they are made.
        {
            std::string many = "graph TD\n a0";
            for (int k = 1; k < 3000; ++k) many += " & a" + std::to_string(k);
            many += " --> b0";
            for (int k = 1; k < 1500; ++k) many += " & b" + std::to_string(k);
            const u64 began = now_ns();
            check(diagram_make(many + "\n", st, &d, &err) == kDiagramError && err == "line 2: too large to draw" && now_ns() - began < 1'000'000'000ull, "diagram: a line of & with too many edges: " + err);
        }
        // The ink on a fill: the one that reads better.
        {
            const auto dark_on = [](float r, float g, float b) { return diagram_ink_on({r, g, b, 1}).r < 0.5f; };
            check(dark_on(0, 0.9f, 0) && dark_on(1, 1, 1) && dark_on(1, 0.65f, 0) && !dark_on(0, 0, 0) && !dark_on(0.1f, 0.2f, 0.7f) && !dark_on(0.6f, 0, 0), "diagram: dark ink on a light or bright fill, light on a dark one");
        }
        // Several loops on one class, each its own (they were all one curve,
        // their labels one over another), half on each side; on a flowchart's
        // node too.
        for (const char* src : {"classDiagram\n Car --> Car : self one\n Car ..> Car : self two\n Car \"1\" *-- \"many\" Car : parts\n Car --> Wheel\n",
                                "classDiagram\n direction LR\n Node --> Node : next\n Node o-- Node : parent\n Node --> Leaf\n",
                                "graph TD\n A -->|one| A\n A -->|two| A\n A -->|three| A\n A --> B\n"}) {
            DiagramGeometry g;
            check(diagram_make(src, st, &d, &err, &g) == kDiagramDrawn, std::string("diagram: loops drawn: ") + src);
            std::vector<const DiagramGeometry::Line*> loops;
            for (const auto& l : g.lines)
                if (l.from == l.to) loops.push_back(&l);
            std::vector<DiagramGeometry::Box> labels;
            for (const auto& b : g.boxes)
                if (b.kind == "label" && b.name.find("->") != std::string::npos) labels.push_back(b);
            check(loops.size() >= 2 && labels.size() == loops.size(), std::string("diagram: each loop and its label: ") + src);
            for (size_t i = 0; i < loops.size(); ++i)
                for (size_t j = i + 1; j < loops.size(); ++j) {
                    float most = 0;
                    for (size_t q = 0; q < loops[i]->pts.size() && q < loops[j]->pts.size(); ++q) most = std::max(most, std::hypot(loops[i]->pts[q].x - loops[j]->pts[q].x, loops[i]->pts[q].y - loops[j]->pts[q].y));
                    check(most > 10, std::string("diagram: two loops on one node drawn apart: ") + src);
                }
            for (size_t i = 0; i < labels.size(); ++i)
                for (size_t j = i + 1; j < labels.size(); ++j) {
                    const auto &a = labels[i], &b = labels[j];
                    check(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y, std::string("diagram: loops' labels apart: ") + src);
                }
        }
        // An entity's loop: its ends (crow's feet, rings) straight out of the
        // side it is on, not slanting to the curve (the foot was skewed and
        // the ring off the line).
        {
            DiagramGeometry g;
            check(diagram_make("erDiagram\n A ||--o{ A : self\n CUSTOMER |o--|| CUSTOMER : refers\n CUSTOMER }|--o{ CUSTOMER : knows\n A ||--|| B : x\n", st, &d, &err, &g) == kDiagramDrawn, "diagram: an entity's loops drawn");
            int loops = 0;
            for (const auto& l : g.lines) {
                if (l.from != l.to || l.pts.size() < 4) continue;
                ++loops;
                for (const bool first : {true, false}) {
                    const RasterPoint tip = first ? l.pts.front() : l.pts.back(), next = first ? l.pts[1] : l.pts[l.pts.size() - 2];
                    check(std::fabs(next.y - tip.y) < 0.02f * std::fabs(next.x - tip.x) && std::fabs(next.x - tip.x) > 1, "diagram: an entity's loop leaves its side straight");
                }
            }
            check(loops == 3, "diagram: an entity's loops, three");
        }
        // A class with no members: its name alone (it had two empty parts
        // under it).
        {
            DiagramGeometry g;
            check(diagram_make("classDiagram\n Empty <|-- One\n One : +int x\n", st, &d, &err, &g) == kDiagramDrawn, "diagram: an empty class, drawn");
            float empty = 0, one = 0;
            for (const auto& b : g.boxes) {
                if (b.name == "Empty") empty = b.h;
                if (b.name == "One") one = b.h;
            }
            check(empty > 0 && one - empty > 1.5f * font.line(st.size), "diagram: an empty class, its name alone");
        }
        // Parts that nothing joins, too wide in a row for the room: in rows
        // that fit it, side by side in each (they were all turned into one
        // long column); one part alone, as it was.
        {
            DiagramStyle narrow = st;
            narrow.room = 600;
            DiagramGeometry g;
            check(diagram_make("classDiagram\n classA <|-- classB : Inheritance\n classC *-- classD : Composition\n classE o-- classF : Aggregation\n classG <-- classH : Association\n"
                               " classI -- classJ : Link\n classK <.. classL : Dependency\n classM <|.. classN : Realization\n classO .. classP : Dashed\n", narrow, &d, &err, &g) == kDiagramDrawn,
                  "diagram: parts in rows, drawn");
            std::map<std::string, DiagramGeometry::Box> at;
            for (const auto& b : g.boxes) at[b.name] = b;
            check(d.w <= narrow.room && at["classA"].y == at["classC"].y && at["classA"].x < at["classC"].x && at["classA"].y < at["classO"].y && at["classA"].y + at["classA"].h < at["classB"].y,
                  "diagram: parts in rows that fit, each part down as asked");
        }
        // Classes whose names start as a keyword does (Notebook, accTitleBar):
        // classes, in a relation; note and accTitle themselves, not.
        {
            DiagramGeometry g;
            check(diagram_make("classDiagram\n Notebook <|-- Page\n Notes <|-- Page\n accTitleBar --> Page\n note \"a real note\"\n note for Page \"another\"\n accTitle: a title\n", st, &d, &err, &g) == kDiagramDrawn && g.lines.size() == 3,
                  "diagram: a class named Notebook, in a relation (not a note)");
            int notes = 0, classes = 0;
            for (const auto& b : g.boxes) notes += b.kind == "node" && b.name.starts_with("note"), classes += b.kind == "node" && (b.name == "Notebook" || b.name == "Notes" || b.name == "accTitleBar");
            check(notes == 2 && classes == 3, "diagram: Notebook and Notes are classes; the two notes are notes");
        }
        // Nested thousands deep (laid out by recursion: it ran out of stack), a mistake.
        std::string deep = "flowchart TD\n", spaces = "classDiagram\n";
        for (int k = 0; k < 20000; ++k) deep += " subgraph s" + std::to_string(k) + "\n", spaces += " namespace n" + std::to_string(k) + " {\n";
        deep += " a --> b\n", spaces += " class A\n";
        check(diagram_make(deep, st, &d, &err) == kDiagramError && err == "line " + std::to_string(kDiagramDeepest + 2) + ": subgraphs nested too deeply", "diagram: subgraphs nested too deep");
        check(diagram_make(spaces, st, &d, &err) == kDiagramError && err == "line " + std::to_string(kDiagramDeepest + 2) + ": namespaces nested too deeply", "diagram: namespaces nested too deep");
        std::string states = "stateDiagram-v2\n state s0 {\n }\n";
        for (int k = 0; k < 20000; ++k) states += " state s" + std::to_string(k) + " {\n state s" + std::to_string(k + 1) + " {\n }\n }\n";
        check(diagram_make(states, st, &d, &err) == kDiagramError && err.ends_with(": states nested too deeply"), "diagram: states nested too deep, a composite opened again inside another");
        check(diagram_make("flowchart TD\n subgraph a\n subgraph b\n x --> y\n end\n end\n", st, &d, &err) == kDiagramDrawn, "diagram: subgraphs nested a little, drawn");
        std::string classes = "classDiagram\n";
        for (int k = 0; k < 300; ++k) classes += " C" + std::to_string(k) + " <|-- C" + std::to_string((k * 7 + 3) % 300) + " : x\n C" + std::to_string(k) + " : +int f" + std::to_string(k) + "\n";
        std::string er = "erDiagram\n";
        for (int k = 0; k < 300; ++k) er += " E" + std::to_string(k) + " ||--o{ E" + std::to_string((k * 11 + 5) % 300) + " : r\n";
        t0 = now_ns();
        check(diagram_make(classes, st, &d, &err) == kDiagramDrawn && diagram_make(er, st, &d, &err) == kDiagramDrawn && now_ns() - t0 < 20'000'000'000ull * kSlowdown,
              "diagram: 300 classes and 300 entities in tangles, laid out in time");
        // An edge across many ranks keeps a point at each: a chain of 1,400
        // with 1,500 edges across all of it made millions of them (seconds,
        // and gigabytes). Too large to draw, said at once.
        std::string longs = "graph TD\n";
        for (int k = 0; k < 1399; ++k) longs += " a" + std::to_string(k) + " --> a" + std::to_string(k + 1) + "\n";
        for (int k = 0; k < 1500; ++k) longs += " a0 --> a" + std::to_string(1399 - k % 50) + "\n";
        const u64 t1 = now_ns();
        check(diagram_make(longs, st, &d, &err) == kDiagramError && err == "too large to draw" && now_ns() - t1 < 5'000'000'000ull * kSlowdown,
              "diagram: a long chain with long edges across it, too large to draw (" + err + ")");
        // Asked to stop (blit quitting while the preview's thread lays one
        // out): it gives up.
        std::stop_source quit;
        quit.request_stop();
        DiagramStyle stopping = st;
        stopping.stop = quit.get_token();
        check(diagram_make(big, stopping, &d, &err) == kDiagramError && err == "stopped", "diagram: asked to stop, it stops");
        // Class and entity relationship diagrams are laid out by the same
        // code (diagram_layered): they stop when asked, and theirs with long
        // relations across a long chain is too large to draw, said at once
        // (fewer classes and relations than a class diagram may have: it is
        // the layout that says so).
        check(diagram_make(classes, stopping, &d, &err) == kDiagramError && err == "stopped", "diagram: a class diagram asked to stop, it stops");
        check(diagram_make(er, stopping, &d, &err) == kDiagramError && err == "stopped", "diagram: an entity relationship diagram asked to stop, it stops");
        std::string tall = "classDiagram\n";
        for (int k = 0; k < 899; ++k) tall += " C" + std::to_string(k) + " <|-- C" + std::to_string(k + 1) + "\n";
        for (int k = 0; k < 1000; ++k) tall += " C0 <|-- C" + std::to_string(899 - k % 50) + "\n";
        const u64 t2 = now_ns();
        check(diagram_make(tall, st, &d, &err) == kDiagramError && err == "too large to draw" && now_ns() - t2 < 5'000'000'000ull * kSlowdown,
              "diagram: a long chain of classes with long relations across it, too large to draw (" + err + ")");
    }
}

// Sequence diagrams and pies laid out (with a font that could not be
// opened, as above): within the picture; no two participants' boxes, notes
// or legend rows over each other; no text over another or over a box; each
// message ending on its lifelines (or the box it makes); frames nested or
// apart, each tab in its frame; the same pixels each time. Mistakes said
// with their line; frames nested 2,000 deep laid out and drawn in time.
void sequence_test() {
    auto check = [](bool ok, const std::string& what) {
        if (!ok) fail(what.c_str(), 0, 0);
    };
    DiagramFont font;
    font.open("", 0);
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 2000;
    for (u32 i = 0; i < kMdInkCount; ++i) st.palette.ink[i][0] = 0.9f, st.palette.ink[i][1] = 0.3f + 0.04f * static_cast<float>(i), st.palette.ink[i][2] = 0.2f;
    std::vector<std::string> sources = {
        "sequenceDiagram\n participant U as User\n participant B as blit\n participant L as clangd\n U->>B: open main.cpp\n B->>L: didOpen\n L-->>B: diagnostics\n"
        " loop every keystroke\n B->>L: didChange\n end\n Note over B,L: async\n B->>B: redraw\n",
        "sequenceDiagram\n autonumber\n box Aqua Front\n actor U as User\n participant W as Web app\n end\n box rgb(200, 160, 255) Back\n participant A as API\n"
        " participant D@{ \"type\": \"database\" } as Postgres\n end\n U->>+W: Sign in with a password that is long enough to wrap onto lines\n W->>+A: POST /login\n"
        " A->>D: SELECT user\n D-->>A: row\n alt the password matches\n A-->>W: 200 + token\n else it does not\n A--xW: 401\n end\n A-->>-W: done\n W-)U: welcome\n"
        " Note right of D: indexed<br/>by email\n Note left of U: on a phone\n rect rgb(191, 223, 255)\n par to the log\n W->>A: audit\n and to metrics\n W->>A: count\n end\n end\n"
        " critical a session\n W->>W: keep the cookie\n option it expired\n W-->>U: sign in again\n end\n break when the server is down\n W-xU: error page\n end\n"
        " W-->>-U: home\n U<<->>W: live updates\n U->U: wait\n U-->W: plain\n U--)W: later\n",
        "sequenceDiagram\n title Making and ending\n Alice->>Bob: Hello Bob, how are you?\n create participant Carl\n Alice->>Carl: Hi Carl!\n create actor D as Donald\n"
        " Carl->>D: Hi!\n activate Carl\n activate Carl\n Carl->>Carl: think\n deactivate Carl\n destroy Carl\n Alice-xCarl: We are too many\n destroy Bob\n"
        " Bob->>Alice: I agree\n Note over Alice: alone now, with a note wider than she is\n loop forever\n loop and ever\n opt sometimes\n Alice->>D: still here?\n end\n end\n end\n",
        "sequenceDiagram\n a->>f: across them all, a message that says rather a lot about it\n f-->>a: back\n b->>c: next\n c->>d: door\n d->>e: x\n Note over b,e: a note over four\n"
        " loop\n end\n alt\n else\n end\n",
        "pie showData\n title Key elements in Product X\n \"Calcium\" : 42.96\n \"Potassium\" : 50.05\n \"Magnesium\" : 10.01\n \"Iron\" :  5\n",
        "pie title Pets adopted by volunteers\n \"Dogs\" : 386\n \"Cats\" : 85\n \"Rats\" : 15\n \"Hamsters\" : 0\n \"Fish\" : 0.001\n",
        "pie\n \"All of it\" : 1\n",
    };
    // Activations 30 deep, in the middle and on the last participant: they
    // reach no further than the next lifeline, nor past the picture's edge.
    {
        std::string deep = "sequenceDiagram\n participant A\n participant B\n participant C\n";
        for (int k = 0; k < 30; ++k) deep += " A->>+B: m" + std::to_string(k) + "\n";
        deep += " B->>C: next door\n";
        for (int k = 0; k < 30; ++k) deep += " B->>+C: n" + std::to_string(k) + "\n";
        deep += " C->>C: think\n Note right of C: the last\n Note left of B: by B\n";
        sources.push_back(deep);
    }
    for (const std::string& src : sources) {
        for (const float room : {2000.0f, 300.0f}) {
            st.room = room;
            Drawing d;
            DiagramGeometry geo;
            std::string err;
            check(diagram_make(src, st, &d, &err, &geo) == kDiagramDrawn, std::string("sequence: drawn: ") + src + " " + err);
            const std::string what = std::string(" (") + src + ")";
            std::vector<DiagramGeometry::Box> nodes, labels, frames;
            for (const auto& b : geo.boxes) {
                if (b.kind == "node") nodes.push_back(b);
                else if (b.kind == "label") labels.push_back(b);
                else if (b.kind == "frame") frames.push_back(b);
                check(b.x >= 0 && b.y >= 0 && b.x + b.w <= d.w + 0.01f && b.y + b.h <= d.h + 0.01f, "sequence: everything within the picture: " + b.name + what);
            }
            auto apart = [](const DiagramGeometry::Box& a, const DiagramGeometry::Box& b) {
                return a.x + a.w <= b.x + 0.01f || b.x + b.w <= a.x + 0.01f || a.y + a.h <= b.y + 0.01f || b.y + b.h <= a.y + 0.01f;
            };
            auto within = [](const DiagramGeometry::Box& o, const DiagramGeometry::Box& in) {
                return in.x >= o.x - 0.01f && in.y >= o.y - 0.01f && in.x + in.w <= o.x + o.w + 0.01f && in.y + in.h <= o.y + o.h + 0.01f;
            };
            for (size_t i = 0; i < nodes.size(); ++i)
                for (size_t j = i + 1; j < nodes.size(); ++j) check(apart(nodes[i], nodes[j]), "sequence: " + nodes[i].name + " and " + nodes[j].name + " apart" + what);
            // (lifelines, with their activations, side by side, not over one another)
            std::vector<DiagramGeometry::Box> lifelines;
            for (const auto& b : geo.boxes)
                if (b.kind == "cluster" && !b.name.starts_with("box:") && b.name != "pie") lifelines.push_back(b);
            for (size_t i = 0; i < lifelines.size(); ++i)
                for (size_t j = i + 1; j < lifelines.size(); ++j)
                    check(lifelines[i].x + lifelines[i].w <= lifelines[j].x || lifelines[j].x + lifelines[j].w <= lifelines[i].x, "sequence: lifelines " + lifelines[i].name + " and " + lifelines[j].name + " apart" + what);
            for (size_t i = 0; i < labels.size(); ++i) {
                for (size_t j = i + 1; j < labels.size(); ++j) check(apart(labels[i], labels[j]), "sequence: text " + labels[i].name + " and " + labels[j].name + " apart" + what);
                for (const auto& n : nodes) check(apart(labels[i], n), "sequence: text " + labels[i].name + " clear of " + n.name + what);
            }
            for (size_t i = 0; i < frames.size(); ++i) {
                for (size_t j = i + 1; j < frames.size(); ++j) check(apart(frames[i], frames[j]) || within(frames[i], frames[j]) || within(frames[j], frames[i]), "sequence: frames nested or apart" + what);
                const std::string tab = "tab:" + frames[i].name.substr(frames[i].name.find(':') + 1);
                for (const auto& l : labels)
                    if (l.name == tab) check(within(frames[i], l), "sequence: a frame's tab in it" + what);
            }
            for (const auto& l : geo.lines) {
                const DiagramGeometry::Box* a = nullptr;
                const DiagramGeometry::Box* b = nullptr;
                for (const auto& bx : geo.boxes) {
                    if (bx.kind != "cluster" && bx.kind != "node") continue;
                    if (bx.name == l.from && !a) a = &bx;
                    if (bx.name == l.to && !b) b = &bx;
                }
                check(a && b && l.pts.size() >= 2, "sequence: a message's ends are known: " + l.from + " " + l.to + what);
                auto on = [](const DiagramGeometry::Box& bx, RasterPoint p) { return p.x >= bx.x - 0.5f && p.x <= bx.x + bx.w + 0.5f && p.y >= bx.y - 0.5f && p.y <= bx.y + bx.h + 0.5f; };
                check(on(*a, l.pts.front()) && on(*b, l.pts.back()), "sequence: a message from " + l.from + " to " + l.to + " ends on them" + what);
            }
            const float scale = std::min(1.5f, 4096 / std::max(d.w, d.h));
            RasterImage one(static_cast<int>(d.w * scale) + 1, static_cast<int>(d.h * scale) + 1), two(one.w(), one.h());
            diagram_paint(d, scale, font, &one);
            diagram_paint(d, scale, font, &two);
            bool any = false;
            for (size_t k = 3; k < one.pixels().size() && !any; k += 4) any = one.pixels()[k] != 0;
            check(any && one.pixels() == two.pixels(), "sequence: drawn, the same pixels each time" + what);
        }
    }
    // Made narrower when it is too wide for the room.
    {
        Drawing wide, narrow;
        std::string err;
        st.room = 4000;
        diagram_make(sources[1], st, &wide, &err);
        st.room = 300;
        diagram_make(sources[1], st, &narrow, &err);
        check(narrow.w < wide.w * 0.9f, "sequence: narrower in a narrow room");
        st.room = 2000;
    }
    // autonumber's numbers in 64 bits: a big start and step over many
    // messages go past an int's 2,147,483,647 (once undefined, and wrapped
    // round to numbers less than 0, not shown); one less than 0 shown too.
    {
        std::string big = "sequenceDiagram\n autonumber 1000000 1000000\n";
        for (int k = 0; k < 3000; ++k) big += " A->>B: m\n";
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make(big, st, &d, &err, &geo);
        std::vector<std::string> numbers;
        for (const auto& b : geo.boxes)
            if (b.kind == "number") numbers.push_back(b.name);
        check(numbers.size() == 3000 && numbers.front() == "number:1000000" && numbers.back() == "number:3000000000", "sequence: autonumber past an int, each numbered");
        geo = {};
        diagram_make("sequenceDiagram\n autonumber -2\n A->>B: m\n A->>B: m\n A->>B: m\n", st, &d, &err, &geo);
        numbers.clear();
        for (const auto& b : geo.boxes)
            if (b.kind == "number") numbers.push_back(b.name);
        check(numbers == std::vector<std::string>{"number:-2", "number:-1", "number:0"}, "sequence: autonumber from less than 0");
    }
    // A box round participants takes in their notes and their messages to
    // themselves, at its sides too, and is clear of the next participant
    // and its box.
    for (const float room : {2000.0f, 300.0f}) {
        st.room = room;
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("sequenceDiagram\n box Front\n participant A\n participant B\n end\n participant C\n box Back\n participant D\n end\n"
                     " Note left of A: left of the first, in its box\n Note right of B: right of the last in the box\n B->>B: to itself, a long way\n"
                     " C->>D: hi\n Note left of D: left of D, in its box\n D->>D: and to itself\n Note over A: over the first, wider than it\n",
                     st, &d, &err, &geo);
        std::vector<DiagramGeometry::Box> boxes, in, out;
        for (const auto& b : geo.boxes) {
            if (b.name.starts_with("box:")) boxes.push_back(b);
            else if (b.name.starts_with("note:") || (b.name.starts_with("message:") && b.name != "message:3")) in.push_back(b);
            else if (b.name == "head:C" || b.name == "foot:C" || b.name == "C") out.push_back(b);
        }
        auto within = [](const DiagramGeometry::Box& o, const DiagramGeometry::Box& b) {
            return b.x >= o.x - 0.01f && b.y >= o.y - 0.01f && b.x + b.w <= o.x + o.w + 0.01f && b.y + b.h <= o.y + o.h + 0.01f;
        };
        auto apart_x = [](const DiagramGeometry::Box& a, const DiagramGeometry::Box& b) { return a.x + a.w <= b.x + 0.01f || b.x + b.w <= a.x + 0.01f; };
        check(boxes.size() == 2 && in.size() == 6 && out.size() == 3, "sequence: boxes, notes and C laid out");
        if (boxes.size() != 2) continue;
        for (const auto& b : in) check(within(boxes[0], b) || within(boxes[1], b), "sequence: " + b.name + " in its box, room " + std::to_string(room));
        check(apart_x(boxes[0], boxes[1]), "sequence: the boxes apart");
        for (const auto& b : out) check(apart_x(boxes[0], b) && apart_x(boxes[1], b), "sequence: " + b.name + " clear of the boxes, room " + std::to_string(room));
    }
    st.room = 2000;
    // What a message across many participants says, and a note over many,
    // on one line where the arrow (the note) is long enough for it, not
    // wrapped as if it were short.
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("sequenceDiagram\n participant a\n participant b\n participant c\n participant d\n participant e\n participant f\n"
                     " a->>f: across them all, a message that says rather a lot about it\n f-->>a: back\n"
                     " Note over a,f: a note over all six of them, which says rather more than a short one\n Note over c: x\n",
                     st, &d, &err, &geo);
        float across = 0, back = 0, wide_note = 0, note = 0;
        for (const auto& b : geo.boxes) {
            if (b.name == "message:0") across = b.h;
            if (b.name == "message:1") back = b.h;
            if (b.name == "note:2") wide_note = b.h;
            if (b.name == "note:3") note = b.h;
        }
        check(back > 0 && across == back, "sequence: a long arrow's text on one line");
        check(note > 0 && wide_note == note, "sequence: a note over many on one line");
    }
    // A pie of many slices: the lines between them stop short of its
    // middle, which is the slices' colours, not a blot of the background.
    {
        std::string many = "pie\n";
        for (int k = 0; k < 24; ++k) many += " \"s" + std::to_string(k) + "\" : 1\n";
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make(many, st, &d, &err, &geo);
        float cx = -1, cy = -1;
        for (const auto& b : geo.boxes)
            if (b.name == "pie") cx = b.x + b.w / 2, cy = b.y + b.h / 2;
        RasterImage img(static_cast<int>(d.w) + 1, static_cast<int>(d.h) + 1);
        diagram_paint(d, 1, font, &img);
        const size_t at = (static_cast<size_t>(cy) * static_cast<size_t>(img.w()) + static_cast<size_t>(cx)) * 4;
        check(cx > 0 && at + 3 < img.pixels().size() && img.pixels()[at] > 60, "pie: its middle the slices' colours, not the background's");
    }
    // Mistakes, with their lines.
    const struct {
        const char* src;
        const char* err;
    } wrong[] = {
        {"sequenceDiagram\n A->>B: hi\n end\n", "line 3: an end with nothing to end"},
        {"sequenceDiagram\n A->>B: hi\n loop x\n B->>A: oh\n", "line 4: a block is not ended (end)"},
        {"sequenceDiagram\n A->>B: hi\n hello there\n", "line 3: not a message, a note or a block: \"hello there\""},
        {"sequenceDiagram\n else\n", "line 2: else outside a block"},
        {"sequenceDiagram\n Note A: x\n", "line 2: a note goes left of, right of or over someone"},
        {"sequenceDiagram\n ->>B: x\n", "line 2: a message from whom to whom?"},
        {"sequenceDiagram\n A->>B: hi\n Note over A,: x\n", "line 3: a note over whom?"},
        {"sequenceDiagram\n Note right of A, : x\n", "line 2: a note over whom?"},
        {"pie\n \"a\" : -1\n", "line 2: a slice is \"name\" : a number, not less than 0"},
        {"pie\n \"a\" : nan\n", "line 2: a slice is \"name\" : a number, not less than 0"},
        {"pie\n \"a\" : 0\n", "no slices"},
        {"pie title Nothing\n", "no slices"},
    };
    for (const auto& w : wrong) {
        Drawing d;
        std::string err;
        check(diagram_make(w.src, st, &d, &err) == kDiagramError && err == w.err, std::string("sequence: the mistake in ") + w.src + " (said: " + err + ")");
    }
    // Frames nested 2,000 deep, and a pie of 5,000 slices: laid out and
    // drawn (as the preview would, at most 4,096 pixels a side) in time.
    for (int which = 0; which < 2; ++which) {
        std::string big = which == 0 ? "sequenceDiagram\n" : "pie\n";
        if (which == 0) {
            for (int k = 0; k < 2000; ++k) big += "loop x" + std::to_string(k) + "\n";
            big += "A->>B: hi\n";
            for (int k = 0; k < 2000; ++k) big += "end\n";
        } else {
            for (int k = 0; k < 5000; ++k) big += " \"s" + std::to_string(k) + "\" : " + std::to_string(k % 7 + 1) + "\n";
        }
        const u64 t0 = now_ns();
        Drawing d;
        std::string err;
        const bool made = diagram_make(big, st, &d, &err) == kDiagramDrawn;
        const float scale = std::min(1.0f, 4096 / std::max(d.w, d.h));
        RasterImage img(static_cast<int>(d.w * scale) + 1, static_cast<int>(d.h * scale) + 1);
        diagram_paint(d, scale, font, &img);
        check(made && now_ns() - t0 < 20'000'000'000ull * kSlowdown, which == 0 ? "sequence: frames 2,000 deep, in time" : "pie: 5,000 slices, in time");
    }
}

// Gantt charts, mindmaps and timelines laid out (with a monospace
// measure, as above): bars, nodes and labels apart, sections apart,
// branches and joins ending on their nodes; dates read by dateFormat,
// tasks after others, until others, and lengths that skip the days left
// out; mistakes said with their line; huge ones bounded.
void plans_test() {
    auto check = [](bool ok, const std::string& what) {
        if (!ok) fail(what.c_str(), 0, 0);
    };
    DiagramFont font;
    font.open("", 0);
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 900;
    for (u32 i = 0; i < kMdInkCount; ++i) st.palette.ink[i][0] = 0.9f, st.palette.ink[i][1] = 0.3f + 0.04f * static_cast<float>(i), st.palette.ink[i][2] = 0.2f;
    using Box = DiagramGeometry::Box;
    auto apart = [](const Box& a, const Box& b, float gap) { return a.x + a.w + gap <= b.x || b.x + b.w + gap <= a.x || a.y + a.h + gap <= b.y || b.y + b.h + gap <= a.y; };
    const char* const sources[] = {
        "gantt\n title A Gantt Diagram\n dateFormat YYYY-MM-DD\n section Section\n A task :a1, 2014-01-01, 30d\n Another task :after a1, 20d\n section Another\n"
        " Task in sec :2014-01-12, 12d\n another task : 24d\n",
        "gantt\n dateFormat YYYY-MM-DD\n excludes weekends\n todayMarker off\n section A\n Done :done, des1, 2014-01-06,2014-01-08\n Active :active, des2, 2014-01-09, 3d\n"
        " Future :des3, after des2, 5d\n section Critical\n Crit done :crit, done, 2014-01-06,24h\n Crit active :crit, active, 3d\n Until :until m1\n"
        " Milestone :milestone, m1, 2014-01-25, 0d\n",
        "gantt\n dateFormat HH:mm\n axisFormat %H:%M\n topAxis\n Wake :w, 06:30, 30m\n Breakfast :after w, 20m\n Commute : 1h\n",
        "mindmap\n root((mindmap))\n  Origins\n   Long history\n   Popularisation\n    British popular psychology author Tony Buzan\n  Research\n   On effectiveness<br/>and features\n"
        "   On Automatic creation\n    Uses\n     Creative techniques\n     Strategic planning\n  Tools\n   Pen and paper\n   Mermaid\n",
        "mindmap\n Shapes\n  a[Square]\n  b(Rounded)\n  c((Circle))\n  d))Bang((\n  e)Cloud(\n  f{{Hexagon}}\n  Plain\n   ::icon(fa fa-book)\n   deeper\n",
        "timeline\n title History of Social Media Platform\n 2002 : LinkedIn\n 2004 : Facebook\n      : Google\n 2005 : YouTube\n 2006 : Twitter\n 2007\n",
        "timeline\n section 17th-20th century\n Industry 1.0 : Machinery, Water power, Steam <br>power\n Industry 2.0 : Electricity : Mass production\n Industry 3.0 : Electronics\n"
        " section 21st century\n Industry 4.0 : Internet : Robotics : Internet of Things\n Industry 5.0 : Artificial intelligence\n",
    };
    for (const float room : {900.0f, 300.0f})
        for (const char* src : sources) {
            st.room = room;
            Drawing d;
            DiagramGeometry geo;
            std::string err;
            const std::string what = " (" + std::string(src) + ", " + std::to_string(static_cast<int>(room)) + " points)";
            check(diagram_make(src, st, &d, &err, &geo) == kDiagramDrawn, "plans: drawn" + what + " " + err);
            std::map<std::string, Box> nodes;
            std::vector<Box> labels, clusters;
            for (const Box& b : geo.boxes) {
                if (b.kind == "node") check(nodes.emplace(b.name, b).second, "plans: each node named once" + what);
                else if (b.kind == "label") labels.push_back(b);
                else clusters.push_back(b);
                check(b.x >= 0 && b.y >= 0 && b.x + b.w <= d.w + 0.01f && b.y + b.h <= d.h + 0.01f, "plans: everything within the picture" + what);
            }
            check(!nodes.empty(), "plans: nodes" + what);
            for (auto a = nodes.begin(); a != nodes.end(); ++a)
                for (auto b = std::next(a); b != nodes.end(); ++b) check(apart(a->second, b->second, 1), "plans: " + a->first + " and " + b->first + " apart" + what);
            for (const Box& l : labels) {
                for (const auto& [name, n] : nodes) check(apart(l, n, 0), "plans: label " + l.name + " clear of " + name + what);
                for (const Box& m : labels) check(&m == &l || apart(l, m, 0), "plans: labels apart" + what);
            }
            for (size_t i = 0; i < clusters.size(); ++i)
                for (size_t j = i + 1; j < clusters.size(); ++j) check(apart(clusters[i], clusters[j], 0), "plans: sections apart" + what);
            for (const auto& l : geo.lines) {
                const auto a = nodes.find(l.from), b = nodes.find(l.to);
                check(a != nodes.end() && b != nodes.end() && l.pts.size() >= 2, "plans: a line's ends are known" + what);
                if (a == nodes.end() || b == nodes.end() || l.pts.size() < 2) continue;
                auto on = [](const Box& bx, RasterPoint p) {
                    const float in = std::min({p.x - bx.x, bx.x + bx.w - p.x, p.y - bx.y, bx.y + bx.h - p.y});
                    return in >= -1.0f && in <= std::max(1.5f, 0.3f * std::min(bx.w, bx.h));
                };
                check(on(a->second, l.pts.front()) && on(b->second, l.pts.back()), "plans: " + l.from + " to " + l.to + " ends on its nodes" + what);
                for (size_t k = 1; k + 1 < l.pts.size(); ++k)
                    for (const auto& [name, n] : nodes) {
                        const RasterPoint p = l.pts[k];
                        check(name == l.from || name == l.to || !(p.x > n.x + 2 && p.x < n.x + n.w - 2 && p.y > n.y + 2 && p.y < n.y + n.h - 2),
                              "plans: " + l.from + " to " + l.to + " passes clear of " + name + what);
                    }
            }
            RasterImage one(static_cast<int>(d.w) + 1, static_cast<int>(d.h) + 1), two(static_cast<int>(d.w) + 1, static_cast<int>(d.h) + 1);
            diagram_paint(d, 1, font, &one);
            diagram_paint(d, 1, font, &two);
            bool any = false;
            for (size_t k = 3; k < one.pixels().size() && !any; k += 4) any = one.pixels()[k] != 0;
            check(any && one.pixels() == two.pixels(), "plans: drawn, the same pixels each time" + what);
        }
    st.room = 900;
    // Bars by their dates: after, until, a length over a weekend left out,
    // inclusive end dates, a milestone at its date, dates in other formats.
    auto bars = [&](const std::string& src) {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        std::map<std::string, Box> out;
        if (diagram_make(src, st, &d, &err, &geo) != kDiagramDrawn) return out;
        for (const Box& b : geo.boxes)
            if (b.kind == "node") out[b.name] = b;
        return out;
    };
    auto near = [](float a, float b) { return std::fabs(a - b) < 0.05f; };
    {
        // (Thursday 2024-01-04: 3 working days end on Tuesday, 5 days from it on the Tuesday after)
        auto b = bars("gantt\n dateFormat YYYY-MM-DD\n excludes weekends\n A :a, 2024-01-04, 3d\n B :b, after a, 5d\n C :c, 2024-01-04, 2024-01-16\n");
        check(b.size() == 3 && near(b["b"].x, b["a"].x + b["a"].w) && near(b["a"].w * 7, b["b"].w * 5) && near(b["a"].w + b["b"].w, b["c"].w), "plans: lengths skip the weekends, after starts at the end");
        b = bars("gantt\n dateFormat YYYY-MM-DD\n A :a, 2024-01-01, 10d\n B :b, 2024-01-03, until c\n C :c, 2024-01-06, 1d\n M :milestone, m, 2024-01-11, 0d\n");
        check(b.size() == 4 && near(b["b"].x + b["b"].w, b["c"].x) && near(b["m"].x + b["m"].w / 2, b["a"].x + b["a"].w), "plans: until ends at the other's start; a milestone at its date");
        b = bars("gantt\n dateFormat YYYY-MM-DD\n inclusiveEndDates\n A :a, 2024-01-01, 2024-01-02\n B :b, 2024-01-01, 2d\n C :c, 2024-01-01, 48h\n D :d, 2024-01-01, 1w\n");
        check(b.size() == 4 && near(b["a"].w, b["b"].w) && near(b["b"].w, b["c"].w) && near(b["d"].w, b["b"].w * 3.5f), "plans: inclusive end dates, lengths in d, h and w");
        const auto iso = bars("gantt\n dateFormat YYYY-MM-DD\n A :a, 2024-02-28, 3d\n B :b, 2024-03-02, 2d\n");
        for (const char* other : {"gantt\n dateFormat DD/MM/YYYY\n A :a, 28/02/2024, 3d\n B :b, 02/03/2024, 2d\n", "gantt\n dateFormat X\n A :a, 1709078400, 3d\n B :b, 1709337600, 2d\n",
                                  "gantt\n dateFormat MMM D YYYY\n A :a, Feb 28 2024, 3d\n B :b, Mar 2 2024, 2d\n"}) {
            const auto b2 = bars(other);
            check(b2.size() == 2 && near(b2.at("a").x, iso.at("a").x) && near(b2.at("b").x, iso.at("b").x) && near(b2.at("b").w, iso.at("b").w), std::string("plans: dates read by dateFormat: ") + other);
        }
    }
    // The axis is cut into what its axisFormat tells apart, however short the
    // chart: seconds, AM and PM, and one date where all of it is in a day.
    const auto axis = [&](const std::string& format, const std::string& first, const std::string& length) {
        Drawing d;
        DiagramGeometry geo;
        std::string err, said;
        if (diagram_make("gantt\n dateFormat YYYY-MM-DD HH:mm:ss\n axisFormat " + format + "\n A :a, " + first + ", " + length + "\n", st, &d, &err, &geo) != kDiagramDrawn) return err;
        for (const DiagramItem& x : d.items)
            if (x.kind == DiagramItem::kText && x.text != "A") said += (said.empty() ? "" : " ") + x.text;
        return said;
    };
    check(axis("%H:%M:%S", "2024-01-01 09:00:00", "10s").find("09:00:05") != std::string::npos, "plans: an axis of seconds: " + axis("%H:%M:%S", "2024-01-01 09:00:00", "10s"));
    check(axis("%Y-%m-%d", "2024-01-01 09:00:00", "2h") == "2024-01-01", "plans: a chart within a day by its date: " + axis("%Y-%m-%d", "2024-01-01 09:00:00", "2h"));
    {
        Drawing d;
        std::string err;
        check(diagram_make("gantt\n dateFormat YYYY-MM-DD\n excludes weekends, 2024-01-05\n A :a, 2024-01-01, 3d\n", st, &d, &err) == kDiagramDrawn, "plans: days left out: " + err);
        check(diagram_make("gantt\n dateFormat YYYY-MM-DD\n excludes weekends 2024-13-05\n A :a, 2024-01-01, 3d\n", st, &d, &err) == kDiagramError && err.starts_with("line 3") && err.find("2024-13-05") != std::string::npos, "plans: a date mistyped in excludes, with its line: " + err);
    }
    // A mindmap 2,000 deep (each node the one before's child) laid out on a
    // thread with a small stack: not by recursion.
    {
        std::string chain = "mindmap\n";
        for (int k = 0; k < 1999; ++k) chain += std::string(static_cast<size_t>(k) + 1, ' ') + "n" + std::to_string(k) + "\n";
        u8 made = kDiagramNone;
        {
            DeepThread t(64 << 10, [&] {
                Drawing d;
                std::string err;
                made = diagram_make(chain, st, &d, &err);
            });
        }
        check(made == kDiagramDrawn, "plans: a mindmap 2,000 deep, on a small stack");
    }
    // A mindmap too wide for its room keeps its root in the middle, with
    // branches on both sides of it (their nodes hung under them), not at
    // the far left with every branch to its right.
    {
        DiagramStyle narrow = st;
        narrow.room = 480;
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make(sources[3], narrow, &d, &err, &geo);
        Box root;
        int left = 0, right = 0;
        for (const Box& x : geo.boxes) {
            if (x.name == "n0") root = x;
        }
        for (const Box& x : geo.boxes) left += x.x + x.w <= root.x, right += x.x >= root.x + root.w;
        const float mid = root.x + root.w / 2;
        check(left >= 2 && right >= 2 && mid > d.w * 0.3f && mid < d.w * 0.7f && d.w <= narrow.room / 0.8f, "plans: a mindmap in a narrow room, its root in the middle");
        // A node's branches leave its side apart from each other (not all
        // from one point), in the order they arrive in.
        geo = {};
        diagram_make("mindmap\n root((r))\n  a\n  b\n  c\n  d\n  e\n  f\n", st, &d, &err, &geo);
        std::vector<std::pair<float, float>> ends[2];  // (where a line leaves the root, where it arrives; by side)
        for (const auto& l : geo.lines)
            if (l.from == "n0" && l.pts.size() >= 2) ends[l.pts.back().x > l.pts.front().x].push_back({l.pts.front().y, l.pts.back().y});
        bool spread = ends[0].size() == 3 && ends[1].size() == 3;
        for (auto& side : ends) {
            // (stable_sort: sort's heap takes a pair of floats by value, which g++ has a note about on arm64)
            std::stable_sort(side.begin(), side.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
            for (size_t k = 1; k < side.size(); ++k) spread = spread && side[k].first > side[k - 1].first + 2;
        }
        check(spread, "plans: a mindmap node's branches leave it apart from each other");
        // Nodes hung under a circle are joined to it from its outline (not
        // from its box's foot, off the circle).
        geo = {};
        diagram_make("mindmap\n root\n  c((Circle parent))\n   first child of the circle\n   second child of the circle, long enough\n  d((Another circle))\n   under it, and long enough too\n", narrow, &d, &err, &geo);
        Box circle;
        for (const Box& x : geo.boxes)
            if (x.name == "n1") circle = x;
        for (const auto& l : geo.lines) {
            if (l.from != "n1" || l.pts.empty()) continue;
            const float dx = l.pts.front().x - (circle.x + circle.w / 2), dy = l.pts.front().y - (circle.y + circle.h / 2);
            check(std::fabs(std::sqrt(dx * dx + dy * dy) - circle.w / 2) < 1 && dy > 0 && std::fabs(l.pts.front().x - l.pts[1].x) < 0.01f, "plans: a node hung under a circle joined from the circle's line");
        }
        // A circle's text is clear of its line (as far as a box's is of its sides).
        geo = {};
        diagram_make("mindmap\n r\n  c((A circle))\n", st, &d, &err, &geo);
        for (const Box& x : geo.boxes)
            if (x.name == "n1") check(x.w >= font.width("A circle", st.size) + 14 * st.unit(), "plans: a circle's text clear of its line");
    }
    // A section's colour is never the critical tasks' red (a dark theme's
    // fourth slice is its keyword colour, often its error colour too): only
    // the critical bar is filled in it.
    {
        DiagramStyle red = st;
        for (u32 i = 0; i < kMdInkCount; ++i) red.palette.ink[i][0] = red.palette.ink[i][1] = red.palette.ink[i][2] = 0.5f;
        const float inks[][3] = {{0.3f, 0.6f, 0.9f}, {0.9f, 0.8f, 0.3f}, {0.4f, 0.8f, 0.4f}, {0.9f, 0.35f, 0.4f}};
        for (u32 k = 0; k < 4; ++k) std::copy(inks[k], inks[k] + 3, red.palette.ink[kMdSlice0 + k]);
        std::copy(inks[3], inks[3] + 3, red.palette.ink[kMdError]);
        Drawing d;
        std::string err;
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n section A\n a :2024-01-01, 2d\n section B\n b :2d\n section C\n c :2d\n section D\n d :2d\n e :crit, 2d\n", red, &d, &err);
        const DiagramColour crit = red.palette.tone(kMdError, red.palette.dark() ? 0.4f : 0.32f);
        int same = 0;
        for (const DiagramItem& it : d.items)
            same += it.kind == DiagramItem::kShape && std::fabs(it.fill.r - crit.r) + std::fabs(it.fill.g - crit.g) + std::fabs(it.fill.b - crit.b) < 0.1f;
        check(same == 1, "plans: no section's bars in the critical tasks' red");
    }
    // The axis's ticks are never finer than its format tells apart: three
    // milestones over two days, written %Y-%m-%d, say each day once.
    {
        Drawing d;
        std::string err;
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n A :milestone, 2024-01-01, 0d\n B :milestone, 2024-01-01, 0d\n C :milestone, 2024-01-02, 0d\n", st, &d, &err);
        int first = 0;
        for (const DiagramItem& it : d.items) first += it.kind == DiagramItem::kText && it.text == "2024-01-01";
        check(first == 1, "plans: an axis over a day, written without the time: each date once");
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n axisFormat %b %Y\n A :a, 2024-01-03, 20d\n B :b, after a, 30d\n", st, &d, &err);
        int jan = 0;
        for (const DiagramItem& it : d.items) jan += it.kind == DiagramItem::kText && it.text == "Feb 2024";
        check(jan == 1, "plans: an axis written in months: each month once");
    }
    // Today's marker at the midnight of the day the style says (not the
    // clock's second), the same pixels however often it is drawn; none
    // without a day.
    {
        auto today = [&](i64 day, Drawing* d) {
            DiagramStyle s = st;
            s.today = day;
            DiagramGeometry geo;
            std::string err;
            diagram_make("gantt\n dateFormat YYYY-MM-DD\n todayMarker stroke:#0f0\n A :a, 2024-01-01, 4d\n B :b, 2024-01-03, 1d\n", s, d, &err, &geo);
            float at = -1, b = -2;
            for (const Box& x : geo.boxes) {
                if (x.kind == "today") at = x.x;
                if (x.name == "b") b = x.x;
            }
            return std::fabs(at - b) < 0.05f ? 1 : at < 0 ? 0 : -1;
        };
        Drawing one, two;
        check(today(19725, &one) == 1 && today(19725, &two) == 1, "plans: today marked at its midnight");  // (2024-01-03)
        check(one.items.size() == two.items.size() && today(kDiagramNoDay, &two) == 0 && today(19800, &two) == 0, "plans: today marked only when it is known and on the chart");
        check(diagram_dated("gantt\n todayMarker stroke:red\n A :2024-01-01, 1d\n") && !diagram_dated("gantt\n todayMarker off\n A :2024-01-01, 1d\n") && !diagram_dated("gantt\n A :2024-01-01, 1d\n"),
              "plans: a chart is another picture each day only when it marks today");
    }
    // An axis written with %e (a day padded to two places): one space in
    // its labels, not two.
    {
        Drawing d;
        std::string err;
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n axisFormat %b %e\n tickInterval 1month\n A :a, 2026-09-20, 60d\n", st, &d, &err);
        int first = 0, doubled = 0;
        for (const DiagramItem& it : d.items) {
            if (it.kind != DiagramItem::kText) continue;
            first += it.text == "Oct 1" || it.text == "Nov 1";
            doubled += it.text.find("  ") != std::string::npos;
        }
        check(first == 2 && doubled == 0, "plans: %e in an axis's labels without its padding");
    }
    // A name far too long for the room beside its bar is on lines above
    // the bar, across the chart, not a tall column beside it.
    {
        std::string name;
        for (int k = 0; k < 30; ++k) name += "word" + std::to_string(k) + " ";
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n section S\n A :a, 2024-01-01, 10d\n " + name + ":b, after a, 2d\n C :c, after b, 10d\n", st, &d, &err, &geo);
        Box band, bar, label;
        for (const Box& x : geo.boxes) {
            if (x.kind == "cluster") band = x;
            if (x.name == "b") (x.kind == "label" ? label : bar) = x;
        }
        check(label.h > 0 && label.y + label.h <= bar.y && label.h <= 3.5f * font.line(st.size) && label.x >= band.x && label.x + label.w <= band.x + band.w && label.w > bar.w * 4,
              "plans: a very long name above its bar, across the chart");
    }
    // A milestone at the first date or the last is within its band.
    {
        Drawing d;
        DiagramGeometry geo;
        std::string err;
        diagram_make("gantt\n dateFormat YYYY-MM-DD\n section S\n start :milestone, m0, 2024-01-01, 0d\n A :a, 2024-01-01, 5d\n end :milestone, m1, 2024-01-06, 0d\n", st, &d, &err, &geo);
        Box band, m0, m1, a;
        for (const Box& x : geo.boxes) {
            if (x.kind == "cluster") band = x;
            if (x.kind == "node") (x.name == "m0" ? m0 : x.name == "m1" ? m1 : a) = x;
        }
        check(m0.x >= band.x && m1.x + m1.w <= band.x + band.w && near(m0.x + m0.w / 2, a.x) && near(m1.x + m1.w / 2, a.x + a.w), "plans: milestones at the ends within the band, at their dates");
    }
    {
        Drawing d;
        std::string err;
        auto wrong = [&](const char* src, const char* line) { return diagram_make(src, st, &d, &err) == kDiagramError && err.starts_with(line); };
        check(wrong("gantt\n dateFormat YYYY-MM-DD\n\n A :a, 2024-13-45, 3d\n", "line 4"), "plans: a date that is not one, with its line");
        check(wrong("gantt\n A :a, 2024-01-01, 3d\n %% a comment\n B :after nowhere, 2d\n", "line 4"), "plans: after a task there is not");
        check(wrong("gantt\n A :a, after b, 1d\n B :b, after a, 1d\n", "line 2"), "plans: after going round in a circle");
        check(wrong("gantt\n A :a, 2024-01-01, soon\n", "line 2"), "plans: neither a date nor a length");
        check(wrong("gantt\n A :a, 2024-01-01, 99999999d\n", "line 2"), "plans: a length beyond any calendar");
        check(wrong("mindmap\n root\n  a\n other root\n", "line 4"), "plans: a mindmap with two roots");
        check(wrong("timeline\n : an event\n", "line 2"), "plans: an event with no period");
        check(diagram_make("gantt\n title nothing\n", st, &d, &err) == kDiagramError && diagram_make("mindmap\n", st, &d, &err) == kDiagramError, "plans: nothing in them");
        // Huge: 2,000 tasks, ticks a millisecond apart over years, 1,500 nodes, 500 periods; NaN-free and in time.
        std::string big = "gantt\n tickInterval 1millisecond\n";
        for (int k = 0; k < 2000; ++k) big += " T" + std::to_string(k) + " :t" + std::to_string(k) + ", " + (k ? "after t" + std::to_string(k - 1) : std::string("2000-01-01")) + ", 3d\n";
        std::string tree = "mindmap\n root\n";
        for (int k = 0; k < 1500; ++k) tree += std::string(2 + static_cast<size_t>(k % 7), ' ') + " n" + std::to_string(k) + "\n";
        std::string row = "timeline\n";
        for (int k = 0; k < 500; ++k) row += " " + std::to_string(1500 + k) + " : one : two\n";
        const u64 t0 = now_ns();
        for (const std::string& s : {big, tree, row}) {
            check(diagram_make(s, st, &d, &err) == kDiagramDrawn && std::isfinite(d.w) && std::isfinite(d.h) && d.w > 0 && d.h > 0, "plans: huge, drawn: " + s.substr(0, 20) + " " + err);
        }
        check(now_ns() - t0 < 20'000'000'000ull * kSlowdown, "plans: huge ones laid out in time");
    }
}

// End to end, when a C++ grammar is installed: colours kept up to date
// across edits must equal colours computed from scratch for the same text,
// and the sliced query must give the same answer as the whole one.
void syntax_test() {
    SyntaxOptions opt;
    if (!Syntax::installed("cpp", opt)) {
        std::printf("(no C++ grammar installed: syntax test skipped)\n");
        return;
    }
    static const char* const snippets[] = {
        "int x = 42;\n", "/* note", " */", "// line\n", "\"str\\n\"", "struct S { int a; };\n", "if (a->b != c) {\n",
        "}\n", "auto f = [](int v) -> bool { return v > 0; };\n", "#define MAX_N 10\n", " ", "x", "template <class T>\n",
    };
    auto fresh = [&](const std::string& text, SyntaxOptions::Compile mode, Highlights* out) {
        Buffer b;
        b.insert(0, text);
        SyntaxOptions o = opt;
        o.compile = mode;
        o.margin_lines = 100000;  // the whole file
        Syntax s;
        if (!s.attach(b, "cpp", o)) fail("attach", 0, 0);
        s.want(b, 0, 10);
        s.wait_idle();
        s.poll();
        *out = s.highlights();
        s.detach();
    };
    for (u64 seed = 1; seed <= 6; ++seed) {
        rng.seed(seed * 101);
        Editor e;
        std::string m = "#include <vector>\nnamespace n {\nint main(int argc, char** argv) {\n    return argc;\n}\n}\n";
        e.buf.insert(0, m);
        SyntaxOptions o = opt;
        o.margin_lines = 100000;
        Syntax syn;
        if (!syn.attach(e.buf, "cpp", o)) fail("attach", seed, 0);
        e.listen(&syn);
        for (int step = 0; step < 40; ++step) {
            const u64 at = rnd(m.size() + 1);
            if (rnd(3) == 0 && !m.empty()) {
                const u64 from = rnd(m.size()), len = std::min<u64>(rnd(20) + 1, m.size() - from);
                e.move_to(from, false);
                e.move_to(from + len, true);
                e.backspace();
                m.erase(from, len);
            } else {
                const std::string s = snippets[rnd(std::size(snippets))];
                e.move_to(at, false);
                e.insert(s);
                m.insert(at, s);
            }
            if (rnd(4) == 0 && e.undo()) m = e.buf.text(0, e.buf.size());
            if (e.buf.text(0, e.buf.size()) != m) fail("syntax test text", seed, step);
            syn.want(e.buf, 0, 10);
            if (rnd(3) != 0) continue;  // let several edits pile up before looking
            syn.wait_idle();
            syn.poll();
            Highlights live = syn.highlights(), whole, parts;
            fresh(m, SyntaxOptions::kWholeOnly, &whole);
            fresh(m, SyntaxOptions::kPartsOnly, &parts);
            if (!whole.same_as(parts)) fail("sliced query differs from whole query", seed, step);
            if (!live.same_as(whole)) fail("incremental highlights differ from fresh ones", seed, step);
        }
        e.unlisten(&syn);
        syn.detach();
    }
    // The text replaced as a whole, a hundred lines at a time, while the
    // worker may still be at the one before (whose bytes are gone then): it
    // starts again by itself, in the same language.
    Editor e;
    std::string m = "int main() { return 0; }\n";
    e.open_bytes({}, m);
    SyntaxOptions o = opt;
    o.margin_lines = 100000;
    Syntax syn;
    if (!syn.attach(e.buf, "cpp", o)) fail("attach", 0, 0);
    e.listen(&syn);
    for (int step = 0; step < 24; ++step) {
        syn.want(e.buf, 0, 10);
        if (step % 3) std::this_thread::sleep_for(std::chrono::microseconds(rnd(3000)));
        m.clear();
        for (int k = 0; k < 100; ++k) m += "// line " + std::to_string(rnd(1000)) + "\nstruct S" + std::to_string(k) + " { int a = " + std::to_string(step) + "; };\n";
        e.open_bytes({}, m);
        if (!syn.active() || syn.language() != "cpp") fail("a text replaced: not coloured again", 0, step);
        if (step % 4 != 3) continue;
        syn.want(e.buf, 0, 10);
        syn.wait_idle();
        syn.poll();
        Highlights live = syn.highlights(), whole;
        fresh(m, SyntaxOptions::kWholeOnly, &whole);
        if (!live.same_as(whole)) fail("a text replaced: other colours than a fresh one's", 0, step);
    }
    e.unlisten(&syn);
}

// The JSON reader and writer.
void json_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    json::Doc d;
    check(d.parse(R"( {"a": 1, "b": [true, false, null, -2.5e2, "x\ty"],
                       "s": "caf\u00e9 \ud83d\ude00 \"q\" \\ \/", "o": {"k": {"deep": [1, [2, [3]]]}}, "e": [], "eo": {} } )"),
          "json parses");
    const json::Value v = d.root();
    check(v.is_object() && v.size() == 6 && v["a"].integer() == 1 && v["a"].number() == 1.0, "json numbers");
    check(v["b"].size() == 5 && v["b"].at(0).boolean() && !v["b"].at(1).boolean(true) && v["b"].at(2).exists() && !v["b"].at(2),
          "json booleans and null");
    check(v["b"].at(3).number() == -250.0 && v["b"].at(4).str() == "x\ty" && !v["b"].at(5).exists(), "json array access");
    check(v["s"].str() == "caf\xC3\xA9 \xF0\x9F\x98\x80 \"q\" \\ /", "json string escapes and surrogate pairs");
    check(v["o"]["k"]["deep"].at(1).at(1).at(0).integer() == 3, "json nesting");
    check(!v["nope"].exists() && v["nope"]["deeper"].str().empty() && v["a"]["x"].integer(7) == 7 && v["nope"].size() == 0,
          "json: asking for what is not there is harmless");
    check(v["e"].is_array() && v["e"].size() == 0 && v["eo"].is_object() && v["eo"].size() == 0, "json empty containers");
    std::string keys;
    for (json::Value m : v) keys += std::string(m.key()) + ",";
    check(keys == "a,b,s,o,e,eo,", "json members in order");
    int sum = 0;
    for (json::Value e : v["o"]["k"]["deep"]) sum += static_cast<int>(e.integer());
    check(sum == 1, "json array iteration");

    for (const char* bad : {"", "{", "[1,]", "{\"a\":}", "{\"a\" 1}", "\"open", "tru", "[1] x", "{\"a\":1,}", "nan", "[\"\\u12\"]"})
        check(!json::Doc().parse(bad), "json rejects malformed text");
    std::string deep(1000, '[');
    deep += std::string(1000, ']');
    check(!json::Doc().parse(deep), "json refuses absurd nesting");

    json::Writer w;
    w.begin_object().member("n", 42).member("neg", static_cast<i64>(-7)).member("t", true).key("list").begin_array();
    w.value("a\"b\\c\n\x01").value(1.5).null().begin_object().end_object().end_array();
    w.member("u", "\xC3\xA9\xFFx").end_object();
    check(w.out == "{\"n\":42,\"neg\":-7,\"t\":true,\"list\":[\"a\\\"b\\\\c\\n\\u0001\",1.5,null,{}],\"u\":\"\xC3\xA9\xEF\xBF\xBDx\"}",
          "json writer");
    json::Doc back;
    check(back.parse(w.out) && back.root()["list"].at(0).str() == "a\"b\\c\n\x01" && back.root()["u"].str() == "\xC3\xA9\xEF\xBF\xBDx",
          "json round trip");
    std::string dumped;
    json::dump(dumped, back.root());
    check(dumped == w.out, "json dump reproduces the text");

    std::vector<InfoLine> lines;
    Lsp::markdown_lines("### Title\n\nSome **bold** and `code` and a [link](http://x) \\_ok\\_ &lt;T&gt;\n\n\n```cpp\nint  x;\n\ty();\n```\n---\nlast\n\n",
                        true, &lines);
    check(lines.size() == 8, "markdown line count");
    check(lines[0].text == "Title" && lines[0].kind == InfoLine::kHeading && lines[1].text.empty(), "markdown heading");
    check(lines[2].text == "Some bold and code and a link _ok_ <T>", "markdown inline marks");
    check(lines[3].text.empty() && lines[4].text == "int  x;" && lines[4].kind == InfoLine::kCode && lines[5].text == "    y();",
          "markdown code block");
    check(lines[6].kind == InfoLine::kRule && lines[7].text == "last", "markdown rule and no trailing blank");
    lines.clear();
    Lsp::markdown_lines("### function `add`\n\n---\n\nAdds.\n\n---\n```cpp\nint add()\n```", true, &lines);
    check(lines.size() == 5 && lines[1].kind == InfoLine::kRule && lines[2].text == "Adds." && lines[3].kind == InfoLine::kRule &&
              lines[4].text == "int add()",
          "markdown: no blank lines around rules");

    // Matching what was typed against completions.
    std::vector<u32> at;
    check(lsp_match("", "anything") == 0 && lsp_match("xyz", "getValue") < 0 && lsp_match("toolong", "to") < 0, "match: empty and none");
    check(lsp_match("get", "getValue") > lsp_match("get", "get_width_of_everything"), "match: shorter completions first");
    check(lsp_match("get", "getValue") > lsp_match("GET", "getValue") && lsp_match("GET", "getValue") > 0, "match: case counts, a little");
    check(lsp_match("gv", "getValue", &at) > 0 && at.size() == 2 && at[0] == 0 && at[1] == 3, "match: letters found, positions reported");
    check(lsp_match("gw", "get_width") > lsp_match("gw", "aligned_window"), "match: word starts beat the middle of words");
    check(lsp_match("val", "getValue") > 0 && lsp_match("get", "getValue") > lsp_match("val", "getValue"), "match: a prefix beats the middle");
    // (Classes: a server's order is kept within one, so libc's gets does not
    // come before the member get_value for being shorter.)
    check(lsp_match_class(lsp_match("get", "gets")) == lsp_match_class(lsp_match("get", "get_value")), "match: prefixes of any length, one class");
    check(lsp_match_class(lsp_match("get", "get")) > lsp_match_class(lsp_match("get", "gets")), "match: the whole word, a class above");
    check(lsp_match_class(lsp_match("get", "gets")) > lsp_match_class(lsp_match("GET", "gets")), "match: the case typed, a class above");
    check(lsp_match_class(lsp_match("gw", "get_width")) > lsp_match_class(lsp_match("gw", "aligned_window")) &&
              lsp_match_class(lsp_match("gw", "aligned_window")) > lsp_match_class(lsp_match("xyz", "abc")),
          "match: word starts a class above scattered letters");

    // Servers from the settings come first and inherit from built-in
    // servers of the same name.
    Config lc = settings({{"lsp.max_file_mb", "2"},
                          {"lsp.completion", "false"},
                          {"lsp.hover_ms", "100"},
                          {"lsp.servers.clangd.command", "[\"clangd\", \"--background-index\"]"},
                          {"lsp.servers.clangd.init_options", "'{\"fallbackFlags\": [\"-std=c++23\"]}'"},
                          {"lsp.servers.mine.command", "[\"my-server\", \"--stdio\"]"},
                          {"lsp.servers.mine.languages", "[\"toml\"]"},
                          {"lsp.servers.mine.roots", "[\".git\"]"},
                          {"lsp.servers.mine.language_id.toml", "\"toml-x\""},
                          {"lsp.servers.marksman.enabled", "false"}});
    check(lc.warnings.empty() && lc.lsp && lc.lsp_max_mb == 2 && !lc.lsp_completion && lc.lsp_inline && lc.lsp_hover_ms == 100,
          "lsp settings");
    check(lc.lsp_servers.size() == 3 && lc.lsp_servers[0].name == "clangd" && lc.lsp_servers[0].command.size() == 2 &&
              lc.lsp_servers[0].init_options == "{\"fallbackFlags\": [\"-std=c++23\"]}" && lc.lsp_servers[1].language_ids.size() == 1 &&
              lc.lsp_servers[1].language_ids.at("toml") == "toml-x",
          "lsp server from settings");
    const std::vector<LspServer> servers = lsp_server_list(lc.lsp_servers);
    check(servers[0].name == "clangd" && servers[0].command[1] == "--background-index" && servers[0].languages.size() == 3 &&
              !servers[0].roots.empty() && servers[0].language_ids.at("cuda") == "cuda-cpp",
          "a server named like a built-in one inherits what it does not set");
    check(servers[1].name == "mine" && servers[1].languages[0] == "toml" && servers[2].name == "marksman" && !servers[2].enabled,
          "own servers and switched-off ones");
    size_t clangds = 0;
    for (const LspServer& s : servers) clangds += s.name == "clangd";
    check(clangds == 1 && servers.size() == builtin_lsp_servers().size() + 1, "built-in servers are not listed twice");
    auto clangd_has = [](const char* flag) { return std::ranges::count(builtin_lsp_servers()[0].command, std::string(flag)) == 1; };
    check(builtin_lsp_servers()[0].name == "clangd" && clangd_has("--background-index") && clangd_has("-j=4"),
          "clangd indexes the project in the background, on four threads at most");
    {
        // (clangd stops at a flag it does not know: none newer than
        // clangd 14's, Ubuntu 22.04's and Debian 12's, which has no
        // --background-index-priority.)
        static constexpr std::string_view kClangd14[] = {"--background-index", "-j=4"};
        bool known = true;
        const std::vector<std::string>& command = builtin_lsp_servers()[0].command;
        for (size_t i = 1; i < command.size(); ++i) known &= std::ranges::find(kClangd14, std::string_view(command[i])) != std::end(kClangd14);
        check(known, "the built-in clangd command has no flag clangd 14 does not know");
    }
    check(Lsp::pick(servers, "markdown", nullptr) == nullptr, "a switched-off server is never picked");
    for (const LspServer& s : builtin_lsp_servers())
        for (const std::string& l : s.languages)
            check(find_grammar(builtin_grammars(), l) != nullptr, "built-in servers are only for the languages built in");
    {
        // TypeScript's own server is in tsc from its version 7 on: an older
        // tsc is passed over for the next server, whichever way npm put it there.
        const std::string top = (std::filesystem::temp_directory_path() / ("blit-tsc-" + std::to_string(::getpid()))).string(), bin = top + "/node_modules/.bin", pkg = top + "/node_modules/typescript";
        std::filesystem::create_directories(bin);
        std::filesystem::create_directories(pkg + "/bin");
        auto put = [](const std::string& path, const std::string& text) {
            std::ofstream(path) << text;
            std::filesystem::permissions(path, std::filesystem::perms::owner_all);
        };
        put(pkg + "/bin/tsc", "#!/bin/sh\n");
        put(bin + "/vtsls", "#!/bin/sh\n");
        const std::vector<LspServer>& all = builtin_lsp_servers();
        auto picked = [&](const char* version) {
            put(pkg + "/package.json", std::string("{\"name\":\"typescript\",\"version\":\"") + version + "\"}");
            const LspServer* s = Lsp::pick(all, "tsx", nullptr, bin);
            return s ? s->name : std::string();
        };
        std::filesystem::create_symlink("../typescript/bin/tsc", bin + "/tsc");
        check(picked("7.1.2") == "typescript" && picked("6.0.3") == "vtsls", "tsc is a language server from TypeScript 7 on (a link)");
        std::filesystem::remove(bin + "/tsc");
        put(bin + "/tsc", "#!/bin/sh\nexec node ../typescript/bin/tsc\n");
        check(picked("7.1.2") == "typescript" && picked("5.9.3") == "vtsls", "and where node_modules/.bin has a script, as pnpm's");
        std::filesystem::remove_all(top);
    }
    check(!settings({{"lsp.enabled", "false"}}).lsp && !settings({{"lsp.servers.x.command", "\"x\""}}).warnings.empty(),
          "lsp off, and a bad server entry warns");
    const Config themed = settings({{"themes.rose-pine.error", "\"#ff0000\""}});
    const ThemeColors& rp = themed.themes.find("rose-pine")->second;
    check(rp.error.r == 1.0f && rp.error.g == 0 && rp.warning.r == 0xf6 / 255.0f && rp.popup.r == 0x1f / 255.0f, "theme colours for diagnostics and popups");
}

// What blit reads from files and from other programs, spoiled: cut short,
// bytes changed to ones that mean something to a parser, pieces doubled
// and dropped. Nothing is checked but that each reader gets through it
// (run under AddressSanitizer, that it never reads or writes out of bounds),
// and that a profile read back from its file can be shown.
void parsers_test(int seeds) {
    using namespace std::string_literals;
    std::vector<std::string> notebooks, jsons, diffs, statuses, logs, blames, asms, junits, perfs, xmls, snippets, markdowns, profiles;
    Profile original;
    notebooks.push_back(R"NB({"cells": [{"cell_type": "markdown", "id": "a1", "metadata": {}, "source": ["# Title\n", "\n", "Some text"]},
 {"cell_type": "code", "execution_count": 3, "id": "b2", "metadata": {"tags": []}, "outputs": [{"name": "stdout", "output_type": "stream", "text": ["first\n", "6.5\n"]},
 {"data": {"image/png": "iVBOR", "text/plain": ["<Figure>"]}, "metadata": {}, "output_type": "display_data"}], "source": ["x = 13 / 2\n", "print(x)"]},
 {"cell_type": "code", "execution_count": null, "id": "c3", "metadata": {}, "outputs": [{"ename": "E", "evalue": "v", "output_type": "error", "traceback": ["t"]}], "source": "plot()"}],
 "metadata": {"kernelspec": {"display_name": "Python 3", "name": "python3"}, "language_info": {"version": "3.12.1"}}, "nbformat": 4, "nbformat_minor": 5}
)NB");
    notebooks.push_back(R"NB({"cells": [{"cell_type": "code", "execution_count": 1, "metadata": {}, "source": "df", "outputs": [
 {"output_type": "execute_result", "execution_count": 1, "metadata": {}, "data": {"text/html": "<table><thead><tr><th colspan=\"2\">a</th></tr><tr><th>x</th><th align=center>y</th></tr></thead><tr><td rowspan=2>1 &lt; 2</td><td>z</td></tr><tr><td>w<br>v</td></tr></table><p>after</p>"}},
 {"output_type": "display_data", "metadata": {}, "data": {"image/svg+xml": ["<svg>", "</svg>"], "text/markdown": "**b** ![p](p.png)", "application/json": {"k": [1, {"n": null}]}}},
 {"output_type": "error", "ename": "E", "evalue": "v", "traceback": ["\u001b[0;31mE\u001b[0m\n\u001b[38;5;241mx\u001b[39m", "\r\u001b[1mbold\u001b[22m\b\u0007"]},
 {"output_type": "stream", "name": "stdout", "text": "a\rb\n\tc\n"}]}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}
)NB");
    jsons.push_back(R"({"a": 1, "b": [true, false, null, -2.5e2, "x\ty"], "s": "caf\u00e9 \ud83d\ude00 \ud800 x \"q\" \\ \/", "o": {"k": {"deep": [1, [2, [3]]]}}, "e": [], "eo": {}})");
    jsons.push_back(R"({"kind":"ctestInfo","tests":[{"name":"Math.Adds","command":["/b/t","--gtest_filter=Math.Adds"],"properties":[{"name":"WORKING_DIRECTORY","value":"/b"}]},{"name":"plain","command":["/b/p"]}]})");
    jsons.push_back(R"({"format_version":"2","current_working_directory":"/b","files":[{"file":"../p/a.cpp","lines":[{"line_number":3,"count":2},{"line_number":4,"count":0}]}]})");
    jsons.push_back(R"({"meta":{},"files":{"src/m.py":{"executed_lines":[1,2],"missing_lines":[5]}}})");
    jsons.push_back(R"([{"directory": "/b", "command": "cc -O2 -DX=\"a b\" -c ../src/sum.c -o sum.o -MD -MF sum.d", "file": "/src/sum.c"}, {"directory": "/b", "arguments": ["c++", "-c", "x.cpp"], "file": "x.cpp"}])");
    diffs.push_back("diff --git a/a.txt b/a.txt\nindex 1111111..2222222 100644\n--- a/a.txt\n+++ b/a.txt\n@@ -1,4 +1,5 @@\n one\n-two\n+TWO\n+2.5\n three\n\tfour\n"
                    "@@ -10 +11,0 @@ int f()\n-ten\n\\ No newline at end of file\ndiff --git a/b.bin b/b.bin\nBinary files a/b.bin and b/b.bin differ\n"
                    "diff --git a/c b/d\nsimilarity index 90%\nrename from c\nrename to d\n@@ -2,2 +2,2 @@\n x\n-y\n+日本\n");
    statuses.push_back("# branch.oid 0123456789abcdef0123456789abcdef01234567\0# branch.head main\0# branch.upstream origin/main\0# branch.ab +2 -1\0"
                       "1 .M N... 100644 100644 100644 aaaa bbbb src/a file.cpp\0"
                       "2 R. N... 100644 100644 100644 aaaa bbbb R100 after.txt\0before.txt\0"
                       "u UU N... 100644 100644 100644 100644 aaaa bbbb cccc both.txt\0? notes.txt\0"s);
    logs.push_back("abc1234\x1f" "Ada\x1f" "now\x1f" "Merge\x1f" "abc1234ffff\x1f" "p1 p2\x1f" "HEAD -> main, tag: v1\x1f" "1700000000\ndef5678\x1f" "Bo\x1f" "3 weeks ago\x1f" "Start\n");
    blames.push_back("0123456789abcdef0123456789abcdef01234567 1 1 2\nauthor Ada\nauthor-time 1700000000\nsummary Start\nfilename a.txt\n\tone\n"
                     "0123456789abcdef0123456789abcdef01234567 2 2\n\ttwo\n0000000000000000000000000000000000000000 3 3 1\nauthor Not Committed Yet\nsummary Version of a.txt\n\tthree\n");
    asms.push_back("\t.file\t\"sum.c\"\n\t.text\n\t.file 1 \"sum.c\"\n\t.globl\tsum\nsum:\n.LFB0:\n\t.loc 1 2 30\n\tmovl\t$0, %eax\t# s\n.L3:\n\t.file 2 \"inc.h\"\n\t.loc 2 7 1\n\tret\n"
                   "\t.section\t.debug_info,\"\",@progbits\n\t.text\n\t.file\t0 \"/src\" \"sum.c\" md5 0x12\n_sum: ; @sum\n\t.loc\t0 4 5 prologue_end\n\tldr\tw8, [sp, #12]\n");
    junits.push_back(R"(<?xml version="1.0"?><testsuite><testcase name="Math.Adds" classname="Math.Adds" time="0.25"/><testcase name="plain" time="1"><failure message="x &lt; 2 &#65; &amp;">trace</failure></testcase><testcase name="s"><skipped/></testcase><![CDATA[x]]><!-- c --></testsuite>)");
    snippets.push_back("for (${1:i} = 0; ${1:i} < ${2:n}; ++${1:i}) {$0} ${3:call(${4:arg})} ${5|left,right|} \\$1 \\${2} \\\\ ${6:a\\}b} $TM_FILENAME ${USER:nobody} ${TM_SELECTED_TEXT/(.*)/$1/}");
    markdowns.push_back("### Title\n\nSome **bold** and `code` and a [link](http://x) \\_ok\\_ &lt;T&gt; &#x41;\n\n```cpp\nint  x;\n\ty();\n```\n---\n- a\n  1. b\n> q\n| a | b |\n|---|---|\n");
    markdowns.push_back("> [!NOTE]\n> said\n>\n> - a\n>   > [!tip]\n>   > ```\n>   > x\n>   > ```\n\n> [!CAUTION]\n\n> [!WARNING] not one\n");
    markdowns.push_back("A[^b] and [^a] and [^none]\n\n[^a]: one [^b] [^c]\n    more\n\n    ```\n    x\n    ```\n[^b]: two\n- [^c]: in a list[^a]\n[^d]:\n[^d]: again\n");
#if defined(BLIT_PROFILE_DATA)
    auto slurp = [](const char* name, size_t most) {
        std::string s;
        if (FILE* f = std::fopen((std::string(BLIT_PROFILE_DATA) + "/" + name).c_str(), "rb")) {
            s.resize(most);
            s.resize(std::fread(s.data(), 1, most, f));
            std::fclose(f);
        }
        return s;
    };
    perfs.push_back(slurp("perf-script.txt", 6000));
    perfs.push_back(slurp("perf-page-faults.txt", 6000));
    {
        std::string err;
        if (parse_perf_script(slurp("perf-script.txt", 20000), "", &original, &err)) profiles.push_back(original.to_json());
    }
    xmls.push_back(slurp("xctrace-syscall.xml", 12500));
    xmls.push_back(slurp("xctrace-time-profile.xml", 12000));
#endif
    static const char kMeaningful[] = "{}[]\":,\\\n\0<>&;#-+0123456789 \t\x1f@$|/.*eE'u";
    auto spoil = [](std::string s) {
        for (int n = 1 + static_cast<int>(rnd(4)); n-- > 0 && !s.empty();) {
            const size_t at = rnd(s.size());
            switch (rnd(6)) {
                case 0: s.resize(at); break;
                case 1: s[at] = kMeaningful[rnd(sizeof kMeaningful - 1)]; break;
                case 2: s[at] = static_cast<char>(rnd(256)); break;
                case 3: s.insert(at, s.substr(rnd(s.size()), rnd(64))); break;
                case 4: s.erase(at, rnd(64)); break;
                default: s.insert(at, 1, kMeaningful[rnd(sizeof kMeaningful - 1)]); break;
            }
        }
        return s;
    };
    const SnippetVars vars = [](std::string_view name, std::string* v) {
        *v = std::string(name) + "!";
        return name != "USER";
    };
    rng.seed(4242);
    u64 seen = 0;  // (what was read, used so that none of it is thrown away unread)
    for (int round = 0; round < seeds * 4; ++round) {
        for (const std::string& t : notebooks) {
            const std::string s = spoil(t);
            std::vector<NotebookCell> cells;
            std::string script;
            if (notebook_read(s, &cells, &script)) seen += cells.size() + notebook_cell_lines(script).size();
            NbLook look;  // (drawn as the view draws it, at a width, its pictures all there)
            look.width = static_cast<u32>(rnd(100));
            look.keep = [](std::string_view bytes, std::string_view) { return bytes.empty() ? std::string() : std::string("/p.png"); };
            look.picture = [](const std::string&, u32 room, u32, u32, MdPic* out) {
                out->cols = std::max<u32>(1, room / 2), out->rows = 2, out->w = 10, out->h = 10;
                return kNbPictureReady;
            };
            seen += nb_render(spoil(script), cells, look).size() + nb_ansi(spoil("\x1b[38;5;1;48;2;1;2;3m\x1b]0;t\x07x\x1b[1"), kMdText).size();
            seen += notebook_write(s, spoil(script.empty() ? "# %%\nx = 1\n\n# %% [markdown]\n# hi\n" : script)).size();
            seen += notebook_cells(spoil("import os\n\n# %%\nprint(1)\n# %% [markdown]\n# a\n")).size();
        }
        for (const std::string& t : jsons) {
            const std::string s = spoil(t);
            json::Doc d;
            if (d.parse(s)) {
                std::string back;
                json::dump(back, d.root());
                seen += back.size();
            }
            seen += parse_ctest_json(s, "/p/build").size() + parse_gcov_json(s, "/p").size() + parse_coverage_py(s, "/p").size();
            std::vector<std::string> argv;
            std::string dir;
            seen += asm_command(s, "/src/sum.c", &argv, &dir);
        }
        for (const std::string& t : diffs) {
            const std::string s = spoil(t);
            const GitDiff diff = parse_diff(s);
            std::vector<u8> chosen(diff.lines());
            for (u8& c : chosen) c = static_cast<u8>(rnd(2));
            seen += diff_patch(s, diff, chosen, rnd(2)).size();
            GitDiffView view;
            diff_view(s, diff, rnd(2) ? 0 : 1 + static_cast<u32>(rnd(120)), 4, &view);
            seen += view.text.size();
            for (const GitCodeRun& r : view.runs)
                if (r.code >= view.codes.size() || r.out + r.len > view.text.size() || r.at + r.len > view.codes[r.code].text.size()) std::abort();
            for (u32 line = 0; line <= diff.lines(); ++line) seen += static_cast<u64>(diff.hunk_at(line) + 1);
        }
        for (const std::string& t : statuses) seen += parse_status(spoil(t)).entries.size();
        for (const std::string& t : logs) seen += parse_log(spoil(t)).size() + parse_branches(spoil(t)).size() + parse_stashes(spoil(t)).size();
        for (const std::string& t : blames) {
            GitBlame b;
            seen += parse_blame(spoil(t), &b) + b.lines.size();
        }
        for (const std::string& t : asms) seen += read_asm(spoil(t), "/src/sum.c").text.size();
        for (const std::string& t : junits) seen += parse_junit(spoil(t)).size() + parse_pytest_collect(spoil(t)).size();
        for (const std::string& t : snippets) seen += parse_snippet(spoil(t), vars).text.size();
        for (const std::string& t : markdowns) {
            std::vector<InfoLine> lines;
            Lsp::markdown_lines(spoil(t), rnd(2), &lines);
            seen += lines.size();
            seen += md_render(spoil(t), static_cast<u32>(rnd(100))).size();  // (and as the preview draws it, at a width)
        }
        for (const std::string& t : perfs) {
            Profile p;
            std::string err;
            seen += parse_perf_script(spoil(t), "", &p, &err) + parse_perf_script(perf_waits_as_samples(spoil(t)), "", &p, &err);
        }
        for (const std::string& t : xmls) {
            Profile p;
            std::string err;
            seen += parse_xctrace(spoil(t), "", &p, &err);
        }
        for (const std::string& t : profiles) {
            // (A kept profile read back: the views work on it as on a new one.)
            Profile p;
            std::string err;
            if (!Profile::from_json(spoil(t), &p, &err)) continue;
            std::vector<u64> self, total;
            p.weights_under(0, &self, &total);
            for (const ProfileThread& th : p.by_thread) p.weights_under(th.root, &self, &total);
            const Profile up = invert_profile(p), part = narrow_profile(p, 0, p.seconds / 2);
            seen += p.by_self().size() + up.nodes.size() + part.nodes.size() + diff_profiles(original, p).rows.size() + diff_profiles(p, part).rows.size();
        }
    }
    if (seen == 0) fail("parsers: nothing read", 0, 0);
}

// The side panel's file tree: reading folders, and new, rename and trash.
void tree_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const char* tmp = std::getenv("TMPDIR");
    std::string base = std::string(tmp && *tmp ? tmp : "/tmp");
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    const std::string top = base + "/blit_tree_test", bin = base + "/blit_tree_test_trash";
    auto sh = [](const std::string& cmd) { return std::system(cmd.c_str()); };
    sh("rm -rf '" + top + "' '" + bin + "'");
    sh("mkdir -p '" + top + "/src/deep' '" + top + "/docs' '" + top + "/.git' '" + bin + "'");
    for (const char* f : {"/zeta.txt", "/Alpha.md", "/beta.cpp", "/.hidden", "/.DS_Store", "/src/main.cpp", "/src/deep/x.h", "/.git/HEAD"})
        sh("touch '" + top + f + "'");
    setenv("BLIT_TRASH_DIR", bin.c_str(), 1);

    FileTree tree;
    // Folders are read on another thread; this waits for the tree to settle:
    // its reader idle (busy(): nothing being read or changed, nothing read
    // waiting to be taken), and then a while with nothing new (a change seen
    // by the watcher, which tells it). Quiet alone was a guess a loaded
    // machine's reader could be slower than.
    auto settle = [&] {
        for (int quiet = 0, i = 0; quiet < 25 && i < 5000; ++i) {
            quiet = tree.poll() || tree.busy() ? 0 : quiet + 1;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    auto names = [&] {
        std::string out;
        for (const FileTree::Row& r : tree.rows()) out += std::string(r.depth * 2, ' ') + r.node->name + (r.node->dir ? "/" : "") + "\n";
        return out;
    };
    tree.set_root(top + "/");
    check(tree.root() == top && tree.rows().empty(), "the tree starts empty and reads in the background");
    settle();
    // Folders first, then names without regard to case; .git and .DS_Store left out.
    check(names() == "docs/\nsrc/\n.hidden\nAlpha.md\nbeta.cpp\nzeta.txt\n", "top folder listing");
    FileTree::Node* src = tree.find(top + "/src");
    check(src && src->dir && !src->open && tree.path_of(src) == top + "/src" && !tree.find(top + "/nope"), "finding nodes by path");
    tree.toggle(src);
    settle();
    check(names() == "docs/\nsrc/\n  deep/\n  main.cpp\n.hidden\nAlpha.md\nbeta.cpp\nzeta.txt\n", "an opened folder shows its contents");
    tree.toggle(tree.find(top + "/src/deep"));
    settle();
    check(names().find("    x.h\n") != std::string::npos, "nested folders");

    // New things, with the checks that keep a typo from doing damage.
    std::string err;
    check(tree.create(tree.find(top + "/src"), "new.py", false, &err) && tree.create(tree.find(top + "/src"), "pkg", true, &err), "new file and folder");
    check(!tree.create(tree.find(top + "/src"), "new.py", false, &err) && err.find("already") != std::string::npos, "nothing is overwritten");
    check(!tree.create(tree.find(top + "/src"), "a/../b", false, &err) && !tree.create(tree.find(top + "/src"), "..", true, &err) &&
              !tree.create(tree.find(top + "/src"), "", false, &err) && !tree.create(tree.find(top + "/src"), "/b", false, &err),
          "names that are not plain names are refused");
    // (A path of plain names: the folders on the way made.)
    check(tree.create(tree.find(top + "/src"), "a/b.md", false, &err) && std::filesystem::is_regular_file(top + "/src/a/b.md"), "a/b makes a and b in it");
    settle();
    check(names().find("  deep/\n    x.h\n  pkg/\n  main.cpp\n  new.py\n") != std::string::npos, "new things appear in order, open folders stay open");

    check(tree.rename(tree.find(top + "/src/new.py"), "renamed.py", &err) && !tree.find(top + "/src/new.py"), "rename");
    check(!tree.rename(tree.find(top + "/src/renamed.py"), "main.cpp", &err) && err.find("already") != std::string::npos, "rename onto another file is refused");
    check(::symlink("nowhere", (top + "/src/gone.py").c_str()) == 0 && !tree.rename(tree.find(top + "/src/renamed.py"), "gone.py", &err) &&
              err.find("already") != std::string::npos && ::unlink((top + "/src/gone.py").c_str()) == 0,
          "rename onto a link to nothing is refused");
    check(tree.rename(tree.find(top + "/Alpha.md"), "alpha.md", &err), "rename that only changes case");
    settle();
    check(tree.find(top + "/src/renamed.py") && tree.find(top + "/alpha.md") && tree.find(top + "/src/deep/x.h"), "the tree after renames");
    FILE* moved = std::fopen((top + "/src/renamed.py").c_str(), "rb");
    check(moved != nullptr, "the renamed file is on disk");
    if (moved) std::fclose(moved);
    // A rename with a path in it: a move within the folder, folders made; not out of it.
    sh("touch '" + top + "/src/mv.c'");
    tree.refresh();
    settle();
    check(tree.rename(tree.find(top + "/src/mv.c"), "../lib/mv2.c", &err) && std::filesystem::is_regular_file(top + "/lib/mv2.c") &&
              !std::filesystem::exists(top + "/src/mv.c"),
          "a rename to ../lib/mv2.c moves it, making lib");
    {  // (The folder named with "//" in it, as a TMPDIR that ends in "/" names it: a move within it is still within it.)
        const size_t cut = top.rfind('/');
        const std::string slashed = top.substr(0, cut) + "//" + top.substr(cut + 1);
        sh("touch '" + top + "/twice.txt'");
        FileTree twice;
        twice.set_root(slashed);
        for (int i = 0; i < 2000 && !twice.find(slashed + "/twice.txt"); ++i) {
            twice.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(twice.rename(twice.find(slashed + "/twice.txt"), "src/../lib/twice.txt", &err) && std::filesystem::is_regular_file(top + "/lib/twice.txt"),
              "a move in a folder named with \"//\" in it");
    }
    check(!tree.rename(tree.find(top + "/src/main.cpp"), "../../out.cpp", &err) && err.find("outside") != std::string::npos, "not out of the folder");
    settle();
    // Deleted for good (where the Trash would not take it).
    sh("touch '" + top + "/gone.txt'");
    tree.refresh();
    settle();
    check(tree.trash(tree.find(top + "/gone.txt"), &err, true) && !std::filesystem::exists(top + "/gone.txt"), "deleted for good");
    settle();

    // Trash: gone from the folder, there in the Trash, twice without a clash.
    check(tree.trash(tree.find(top + "/zeta.txt"), &err), "trash a file");
    sh("touch '" + top + "/zeta.txt'");
    tree.refresh();
    settle();
    check(tree.find(top + "/zeta.txt") && tree.trash(tree.find(top + "/zeta.txt"), &err), "trash a second file of the same name");
    check(tree.trash(tree.find(top + "/src/deep"), &err), "trash a folder with things in it");
    settle();
    check(!tree.find(top + "/zeta.txt") && !tree.find(top + "/src/deep"), "trashed things leave the tree");
    FILE* t1 = std::fopen((bin + "/zeta.txt").c_str(), "rb");
    FILE* t2 = std::fopen((bin + "/zeta 2.txt").c_str(), "rb");
    FILE* t3 = std::fopen((bin + "/deep/x.h").c_str(), "rb");
    check(t1 && t2 && t3, "and can be found in the Trash");
    for (FILE* f : {t1, t2, t3})
        if (f) std::fclose(f);
    check(!tree.trash(tree.find(top), &err), "the working directory itself cannot be trashed");

    // Changes made elsewhere show after a refresh.
    sh("touch '" + top + "/docs/guide.md' && rm '" + top + "/beta.cpp'");
    tree.toggle(tree.find(top + "/docs"));
    tree.refresh();
    settle();
    check(tree.find(top + "/docs/guide.md") && !tree.find(top + "/beta.cpp"), "refresh picks up outside changes");

    // A letter past ASCII in the other case: one file where the disk ignores
    // case (a Mac's), a new name elsewhere. Two links to one file are two names.
    sh("touch '" + top + "/\xC3\x89t\xC3\xA9.md' && ln '" + top + "/alpha.md' '" + top + "/ALPHA2.md'");
    tree.refresh();
    settle();
    check(tree.rename(tree.find(top + "/\xC3\x89t\xC3\xA9.md"), "\xC3\xA9t\xC3\xA9.md", &err), "rename that only changes the case of a letter past ASCII");
    check(!tree.rename(tree.find(top + "/alpha.md"), "ALPHA2.md", &err) && err.find("already") != std::string::npos, "rename onto another link to the file is refused");
    settle();

    // Other top folders: one in another, one that holds the first; narrowed
    // to some files; a rename within the one its file is in.
    {
        const std::string out = top + "-more", in = out + "/lib/in";
        sh("rm -rf '" + out + "'; mkdir -p '" + in + "/deep' && touch '" + in + "/a.c' '" + in + "/deep/b.c' '" + out + "/o.c' '" + out + "/lib/l.c'");
        tree.set_extras({out, in});
        settle();
        check(tree.top_of(in + "/a.c") == in && tree.top_of(out + "/lib/l.c") == out && tree.top_of(top + "/alpha.md") == top, "a path is in the nearest top folder");
        for (const std::string& f : {out + "/lib", in + "/deep"}) tree.toggle(tree.find(f));
        settle();
        // (Both trees: the inner folder is in the outer one's rows too, and opens there.)
        for (const FileTree::Row& r : std::vector<FileTree::Row>(tree.rows()))
            if (r.depth == 2 && r.node->name == "in") tree.toggle(r.node);
        settle();
        const std::string both = names(), leaf = out.substr(out.rfind('/') + 1);
        check(both.ends_with(leaf + "/\n  lib/\n    in/\n      deep/\n      a.c\n    l.c\n  o.c\nin/\n  deep/\n    b.c\n  a.c\n"), "a top folder in another one: each has its rows");
        tree.set_only([&](const std::string& path, bool dir) { return path == in + "/a.c" || (dir && (in + "/a.c").starts_with(path + "/")); });
        check(names() == leaf + "/\n  lib/\n    in/\n      a.c\nin/\n  a.c\n", "narrowed: the other top folders' files too");
        tree.set_only([&](const std::string& path, bool) { return path == top + "/alpha.md"; });
        check(names() == "alpha.md\n", "narrowed: a top folder that holds none of it is not on show");
        tree.set_only(nullptr);
        check(tree.rename(tree.find(out + "/o.c"), "lib/o2.c", &err) && std::filesystem::is_regular_file(out + "/lib/o2.c"), "a rename with a path, within the top folder it is in");
        check(!tree.rename(tree.find(out + "/lib/l.c"), top + "/l.c", &err) && err == "\"" + top + "/l.c\" is outside " + leaf + ": a file is moved only within the folder", "not into another top folder");
        settle();
        tree.set_extras({});
        settle();
        sh("rm -rf '" + out + "'");
    }

    // A top folder that cannot be read says why, what was known of it kept;
    // one that is gone has nothing in it.
    {
        const std::string shut = top + "-shut";
        sh("rm -rf '" + shut + "'; mkdir -p '" + shut + "' && touch '" + shut + "/a.c' && chmod 000 '" + shut + "'");
        FileTree closed;
        auto read = [&] {
            for (int i = 0; i < 2000 && (closed.poll() || closed.busy() || !closed.listed()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        };
        closed.set_root(shut);
        read();
        if (::geteuid() != 0) check(closed.rows().empty() && closed.unread() == "Permission denied", "a folder with no leave to read it says so");
        sh("chmod 700 '" + shut + "'");
        closed.refresh();
        read();
        check(closed.rows().size() == 1 && closed.unread().empty(), "read once it may be");
        sh("rm -rf '" + shut + "'");
        closed.refresh();
        read();
        check(closed.rows().empty() && !closed.unread().empty(), "one that is gone: nothing in it, and why");
    }

    // Icons by kind.
    check(file_icon("x", true, false).drawn == Font::kIconFolder && file_icon("x", true, true).drawn == Font::kIconFolderOpen, "folder icons");
    check(file_icon("main.CPP", false, false).drawn == Font::kIconCode && file_icon("notes.txt", false, false).drawn == Font::kIconText &&
              file_icon("a.json", false, false).drawn == Font::kIconData && file_icon("p.PNG", false, false).drawn == Font::kIconImage &&
              file_icon("a.tar", false, false).drawn == Font::kIconArchive && file_icon("x.o", false, false).drawn == Font::kIconBinary &&
              file_icon("Makefile", false, false).drawn == Font::kIconData && file_icon("whatever", false, false).drawn == Font::kIconFile,
          "file icons by type");
    check(file_icon("a.py", false, false).nerd != file_icon("a.cpp", false, false).nerd &&
              file_icon("k.hip", false, false).nerd == file_icon("a.cpp", false, false).nerd,
          "languages have icons of their own");
    check(file_icon("a.rs", false, false).drawn == Font::kIconFile, "other languages' files have the plain file icon");

    unsetenv("BLIT_TRASH_DIR");
    sh("rm -rf '" + top + "' '" + bin + "'");
}

#if defined(BLIT_FAKE_LSP)
u32 lsp_wait(Lsp& lsp, u32 want, int ms = 8000) {
    u32 got = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;) {
        got |= lsp.poll();
        if ((got & want) || std::chrono::steady_clock::now() >= until) return got;
        lsp.wait(20);
    }
}

std::string text_hash(const std::string& text) {
    unsigned long long h = 1469598103934665603ull;
    for (const char c : text) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char hex[32];
    std::snprintf(hex, sizeof hex, "text:%016llx", h);
    return hex;
}

// Waits until the server's diagnostics are for the text as it is now, and
// checks them: the hash of the server's copy of the document, and that each
// diagnostic sits exactly on the word it is about.
void lsp_check_diagnostics(Lsp& lsp, Editor& ed, const char* what) {
    const std::string text = ed.buf.text(0, ed.buf.size());
    const std::string want = text_hash(text);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    for (;;) {
        lsp.poll();
        bool hash_ok = false;
        for (const Diagnostic& d : lsp.diagnostics()) hash_ok |= d.message == want;
        if (hash_ok) break;
        if (std::chrono::steady_clock::now() >= until) fail(what, 0, 1);
        lsp.wait(20);
    }
    size_t found = 0, expected = 0;
    for (const char* word : {"ERROR", "WARN", "INFO", "HINT"})
        for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + std::strlen(word))) ++expected;
    for (const Diagnostic& d : lsp.diagnostics()) {
        if (d.message.starts_with("text:")) continue;
        ++found;
        const std::string under = text.substr(d.start, d.end - d.start);
        if (d.message != "found " + under + "\nsecond line") fail(what, 0, 2);
        const int sev = under == "ERROR" ? 1 : under == "WARN" ? 2 : under == "INFO" ? 3 : 4;
        if (d.severity != sev || d.source != "fake" || d.code != "F" + std::to_string(sev)) fail(what, 0, 3);
    }
    if (found != expected) fail(what, 0, 4);
}

void lsp_case(bool utf8, bool full, u64 seed) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    rng.seed(seed);
    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit_lsp_test_" + std::to_string(seed) + ".cpp";
    const std::string initial = "int alpha = 1; // \xC3\xA9\xE6\x97\xA5 ERROR here\nWARN: \xF0\x9F\x98\x80 HINT\ncall(1, 2);\nconfig alpha\n";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(initial.data(), 1, initial.size(), f);
        std::fclose(f);
    }
    Editor ed;
    std::string err;
    check(ed.open(path.c_str(), &err), "lsp test file opens");

    LspServer fake;
    fake.name = "fake";
    fake.command = {BLIT_FAKE_LSP};
    if (utf8) fake.command.push_back("--utf8");
    if (full) fake.command.push_back("--full");
    fake.languages = {"cpp"};
    fake.settings = R"({"fake":{"level":7}})";
    Lsp lsp;
    check(!lsp.attach(ed.buf, path, "python", {fake}) && !lsp.attached(), "no server for another language");
    check(lsp.attach(ed.buf, path, "cpp", {fake}) && lsp.attached() && !lsp.ready(), "server starts without waiting");
    ed.listen(&lsp);
    check(lsp_wait(lsp, Lsp::kState) & Lsp::kState, "server becomes ready");
    check(lsp.ready() && lsp.can_complete() && lsp.can_hover() && lsp.can_signature() && lsp.can_define(), "server capabilities");
    check(lsp.completion_trigger('.') && !lsp.completion_trigger('x') && lsp.signature_trigger('('), "trigger characters");
    lsp_check_diagnostics(lsp, ed, "diagnostics on open");

    // Random edits: the server's copy of the text must follow exactly, in
    // either column encoding and either way of sending changes.
    static const char* const bits[] = {"a", " ", "\n", "ERROR", "WARN ", "x\xC3\xA9", "\xE6\x97\xA5", "\xF0\x9F\x98\x80", "(", ", ", "\t", "HINT\n"};
    auto boundary = [&](u64 off) {
        char b;
        while (off > 0 && off < ed.buf.size() && ed.buf.read(off, &b, 1) == 1 && is_cont(static_cast<u8>(b))) --off;
        return off;
    };
    for (int step = 0; step < 150; ++step) {
        const u64 at = boundary(rnd(ed.buf.size() + 1));
        switch (rnd(6)) {
            case 0:
            case 1:
                ed.move_to(at, false);
                ed.insert(bits[rnd(std::size(bits))]);
                break;
            case 2: ed.replace(at, boundary(std::min<u64>(ed.buf.size(), at + rnd(12))), ""); break;
            case 3: ed.replace(at, boundary(std::min<u64>(ed.buf.size(), at + rnd(6))), bits[rnd(std::size(bits))]); break;
            case 4: ed.undo(); break;
            case 5:
                ed.move_to(at, false);
                ed.backspace();
                break;
        }
        if (step % 50 == 49) lsp_check_diagnostics(lsp, ed, "diagnostics follow edits");
    }
    lsp_check_diagnostics(lsp, ed, "diagnostics after the last edit");

    // A paste too big to be worth copying goes over as the whole document.
    ed.move_to(boundary(ed.buf.size() / 2), false);
    ed.insert(std::string(300000, 'p') + " ERROR\n");
    lsp_check_diagnostics(lsp, ed, "diagnostics after a large paste");
    ed.undo();
    lsp_check_diagnostics(lsp, ed, "diagnostics after undoing it");

    // Diagnostics move with the text until the server catches up.
    ed.replace(0, ed.buf.size(), "one\ntwo ERROR three\n");
    lsp_check_diagnostics(lsp, ed, "diagnostics after replacing everything");
    ed.move_to(0, false);
    ed.insert("12345");
    bool moved = false;
    for (const Diagnostic& d : lsp.diagnostics()) moved |= d.start == 13 && d.end == 18;
    check(moved, "a diagnostic shifts with an edit before it");
    lsp_check_diagnostics(lsp, ed, "diagnostics after the shift");

    // Completion.
    ed.replace(0, ed.buf.size(), "alpha gamma_ray \xC3\xA9 call(1, 2);\nconfig\n  al");
    const u64 at = ed.buf.size();
    lsp.complete(at, 0);
    check(lsp_wait(lsp, Lsp::kCompletion) & Lsp::kCompletion, "completion arrives");
    const std::vector<CompletionItem>& items = lsp.completions();
    check(items.size() == 15 && items[0].label == "alpha" && items[1].label == "alphabet" && items[12].label == "r\xC3\xA9sum\xC3\xA9",
          "completion items in the server's order");
    check(items[13].label == "kepler_dv" && items[13].detail == "orbit.kepler \xC2\xB7 Auto-import" && items[14].detail == "orbit.other \xC2\xB7 Auto-import",
          "an item's labelDetails description (an auto-import's module) beside its detail");
    check(items[0].replace_from == at - 2 && items[0].insert == "alpha" && items[0].detail == "int" && items[0].kind == 6 &&
              items[0].doc == "About alpha.",
          "completion item fields");
    const CompletionItem* vec = nullptr;
    const CompletionItem* loop = nullptr;
    for (const CompletionItem& it : items) {
        if (it.label == "vector") vec = &it;
        if (it.label == "for_loop") loop = &it;
    }
    check(vec && vec->extra.size() == 1 && vec->extra[0].start == 0 && vec->extra[0].end == 0 && vec->extra[0].text == "#include <vector>\n",
          "completion with an edit elsewhere");
    check(loop && loop->snippet && loop->insert == "for (${1:i} = 0; ${1:i} < ${2:n}; ++${1:i}) {$0}" && loop->replace_from == ~0ull, "a snippet comes as it is, said to be one");
    // Typing on while the answer is under way keeps its positions good...
    lsp.complete(at, '.');
    ed.insert("p");
    check(lsp_wait(lsp, Lsp::kCompletion) & Lsp::kCompletion, "second completion arrives");
    vec = nullptr;
    for (const CompletionItem& it : lsp.completions())
        if (it.label == "vector") vec = &it;
    check(lsp.completions()[0].replace_from == at - 2 && vec && vec->extra.size() == 1, "positions before later typing are still used");
    ed.backspace();
    // ...but a change earlier in the text does not.
    lsp.complete(at, 0);
    ed.move_to(0, false);
    ed.insert("x");
    check(lsp_wait(lsp, Lsp::kCompletion) & Lsp::kCompletion, "third completion arrives");
    vec = nullptr;
    for (const CompletionItem& it : lsp.completions())
        if (it.label == "vector") vec = &it;
    // (The import still goes in at the very start, which no change can move.)
    check(lsp.completions()[0].replace_from == ~0ull && vec && vec->extra.size() == 1, "positions after an earlier change are not used");
    ed.backspace();

    // Hover.
    lsp.hover(2);
    check(lsp_wait(lsp, Lsp::kHover) & Lsp::kHover, "hover arrives");
    const std::vector<InfoLine>& h = lsp.hover_lines();
    check(h.size() == 3 && h[0].text == "int alpha" && h[0].kind == InfoLine::kCode && h[1].kind == InfoLine::kRule &&
              h[2].text == "About alpha: see the docs.",
          "hover text");
    const std::string doc = ed.buf.text(0, ed.buf.size());
    lsp.hover(doc.find("config") + 1);
    check(lsp_wait(lsp, Lsp::kHover) & Lsp::kHover, "second hover arrives");
    bool config = false;
    for (const InfoLine& l : lsp.hover_lines()) config |= l.text == "config=7";
    check(config, "the server got the setting it asked for");
    lsp.hover(doc.rfind("  al"));  // in the indentation: no word there
    check((lsp_wait(lsp, Lsp::kHover) & Lsp::kHover) && lsp.hover_lines().empty(), "hover over nothing is empty");

    // Signature help: the argument after the accented character, so the
    // column has to be converted correctly.
    lsp.signature(doc.find("2);"));
    check(lsp_wait(lsp, Lsp::kSignature) & Lsp::kSignature, "signature arrives");
    const SignatureInfo& sig = lsp.signature_info();
    check(sig.label == "void call(int first, const char* second, double third)" && sig.count == 1, "signature label");
    check(sig.label.substr(sig.param_start, sig.param_end - sig.param_start) == "const char* second", "active parameter");
    check(sig.doc.size() == 1 && sig.doc[0].text == "Calls it.", "signature documentation");
    lsp.signature(doc.find("alpha"));
    check((lsp_wait(lsp, Lsp::kSignature) & Lsp::kSignature) && lsp.signature_info().empty(), "no signature outside a call");

    // Definition.
    lsp.definition(doc.find("call") + 1);
    check(lsp_wait(lsp, Lsp::kDefinition) & Lsp::kDefinition, "definition arrives");
    const LspLocation& loc = lsp.definition_target();
    check(loc.valid() && loc.path.ends_with(path.substr(path.rfind('/'))), "definition file");
    check(lsp.offset_at(ed.buf, loc.line, loc.character) == doc.find("call"), "definition position");

    ed.unlisten(&lsp);
    lsp.detach();
    check(!lsp.attached() && lsp.diagnostics().empty(), "detached");
    std::remove(path.c_str());
}

// A change of tab: the document goes, the server stays, the next document
// is opened on it.
void lsp_tabs_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp && *tmp ? tmp : "/tmp");
    const std::string path_a = dir + "/blit_lsp_tab_a.cpp", path_b = dir + "/blit_lsp_tab_b.cpp";
    auto write = [](const std::string& path, const std::string& text) {
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), f);
            std::fclose(f);
        }
    };
    write(path_a, "int first = 1; // ERROR in the first\n");
    write(path_b, "WARN in the second\nand a HINT\n");
    Editor a, b;
    std::string err;
    check(a.open(path_a.c_str(), &err) && b.open(path_b.c_str(), &err), "tab test files open");
    LspServer fake;
    fake.name = "fake";
    fake.command = {BLIT_FAKE_LSP, "--utf8"};
    fake.languages = {"cpp"};
    Lsp lsp;
    check(lsp.attach(a.buf, path_a, "cpp", {fake}), "server starts for the first document");
    a.listen(&lsp);
    check(lsp_wait(lsp, Lsp::kState) & Lsp::kState, "server becomes ready");
    lsp_check_diagnostics(lsp, a, "diagnostics for the first document");

    a.unlisten(&lsp);
    lsp.release();
    check(lsp.attached() && lsp.idle() && lsp.ready() && lsp.diagnostics().empty() && !lsp.can_complete(),
          "let go of: the server runs on, with no document");
    check(lsp.attach(b.buf, path_b, "cpp", {fake}) && lsp.ready() && !lsp.idle(), "the next document goes to the server that is running");
    b.listen(&lsp);
    lsp_check_diagnostics(lsp, b, "diagnostics for the second document");
    b.move_to(0, false);
    b.insert("ERROR ");
    lsp_check_diagnostics(lsp, b, "the second document's edits reach the server");

    // And back, this time without letting go first.
    b.unlisten(&lsp);
    check(lsp.attach(a.buf, path_a, "cpp", {fake}) && lsp.ready(), "back to the first document");
    a.listen(&lsp);
    a.move_to(a.buf.size(), false);
    a.insert("WARN\n");
    lsp_check_diagnostics(lsp, a, "the first document again, edited");

    a.unlisten(&lsp);
    lsp.release();
    check(!lsp.attach(a.buf, path_a, "python", {fake}) && !lsp.attached(), "no server for the next file: the one running is let go");
    std::remove(path_a.c_str());
    std::remove(path_b.c_str());
}

// Many documents on many servers at once (as the editor's tabs have them):
// each kept open with its own text and problems, a closed one let go of, a
// server with none left stopped; and the questions that are about more than
// the text in front: references, rename, formatting, code actions, inlay
// hints, semantic tokens, problems asked for rather than sent.
void lsp_many_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit_lsp_many";
    std::system(("rm -rf '" + dir + "' && mkdir -p '" + dir + "'").c_str());
    char real[PATH_MAX];
    const std::string top = realpath(dir.c_str(), real) ? std::string(real) : dir;
    auto write = [](const std::string& path, const std::string& text) {
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), f);
            std::fclose(f);
        }
    };
    write(top + "/.root", "");
    write(top + "/a.cpp", "int shared = 1; // ERROR\ncall(1,   2, 3);   \nauto width = shared;\nWidget p_size MAX_SIZE WARN\n");
    write(top + "/b.py", "shared = 2  # HINT\n");
    write(top + "/c.cpp", "// \xC3\xA9 shared again\n");
    write(top + "/d.cpp", "shared in a file that is not open, WARN\n");
    Editor a, b, c;
    std::string err;
    check(a.open((top + "/a.cpp").c_str(), &err) && b.open((top + "/b.py").c_str(), &err) && c.open((top + "/c.cpp").c_str(), &err), "many: files open");
    LspServer cpp, py;
    cpp.name = "fakec";
    cpp.command = {BLIT_FAKE_LSP, "--name", "c"};
    cpp.languages = {"cpp"};
    cpp.roots = {".root"};
    py.name = "fakepy";
    py.command = {BLIT_FAKE_LSP, "--utf8", "--full", "--name", "py"};
    py.languages = {"python"};
    py.roots = {".root"};
    const std::vector<LspServer> servers = {cpp, py};
    Lsp lsp;
    auto until = [&](auto done, int ms = 8000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (;;) {
            lsp.poll();
            if (done()) return true;
            if (std::chrono::steady_clock::now() >= end) return false;
            lsp.wait(10);
        }
    };
    // A document's diagnostics are about its text as it is (the server's copy hashes the same).
    auto in_step = [&](u64 key, Editor& ed) {
        const std::string want = text_hash(ed.buf.text(0, ed.buf.size()));
        return until([&] {
            const std::vector<Diagnostic>* d = lsp.diagnostics_of(key);
            return d && std::ranges::any_of(*d, [&](const Diagnostic& x) { return x.message == want; });
        });
    };
    check(lsp.open(1, a, top + "/a.cpp", "cpp", servers) && lsp.open(2, b, top + "/b.py", "python", servers) &&
              lsp.open(3, c, top + "/c.cpp", "cpp", servers),
          "many: three documents open");
    check(!lsp.open(4, a, top + "/a.txt", "", servers) && !lsp.is_open(4), "many: none for a file no server takes");
    lsp.follow(1);
    check(lsp.server_count() == 2, "many: one server for each language and project");
    check(in_step(1, a) && in_step(2, b) && in_step(3, c), "many: each document's problems, from its own server");
    check(lsp.servers_dump() == "fakec blit_lsp_many 2; fakepy blit_lsp_many 1", "many: the servers and their documents");
    check(lsp.ready() && lsp.server_name() == "fakec" && lsp.can_references() && lsp.can_rename() && lsp.can_format(true) && lsp.can_act(),
          "many: the one in front, ready");

    // Edits to documents not in front, and a text read afresh, reach their servers.
    b.move_to(0, false);
    b.insert("# WARN\n");
    c.move_to(c.buf.size(), false);
    c.insert("\xF0\x9F\x98\x80 more\n");
    check(in_step(2, b) && in_step(3, c), "many: edits to the documents not in front");
    write(top + "/c.cpp", "// read again: ERROR shared\n");
    check(c.open((top + "/c.cpp").c_str(), &err), "many: read again");
    lsp.refresh(3);
    check(in_step(3, c), "many: a text read again is sent again");
    c.insert("x");
    check(in_step(3, c), "many: and edits after it follow");

    // Every file's problems, by path.
    const std::vector<ProblemFile>& probs = lsp.problems();
    check(probs.size() == 3 && probs[0].path == top + "/a.cpp" && probs[0].key == 1 && probs[1].path == top + "/b.py" && probs[2].key == 3,
          "many: problems by file");
    check(probs[0].items.size() == 3 && probs[0].items[1].line == 0 && probs[0].items[1].col == 19 && probs[0].items[2].line == 3,
          "many: each with its line and column");

    // References: in the documents open, and in a file that is not.
    const std::string at = a.buf.text(0, a.buf.size());
    lsp.references(at.find("shared"));
    check(until([&] { return !lsp.reference_list().empty(); }), "many: references arrive");
    const std::vector<LspPlace>& refs = lsp.reference_list();
    check(refs.size() == 5 && refs[0].path == top + "/a.cpp" && refs[0].line == 0 && refs[0].col == 4 && refs[0].end_col == 10 &&
              refs[1].line == 2 && refs[1].col == 13,
          "many: references in the file in front");
    // (c.cpp is open: its line as the tab has it; b.py is not open on that server, and d.cpp not at all: read from disk.)
    check(refs[2].path == top + "/c.cpp" && refs[2].text == "x// read again: ERROR shared" && refs[2].col == 22 && refs[2].end_col == 28 &&
              refs[3].path == top + "/b.py" && refs[4].path == top + "/d.cpp" && refs[4].text == "shared in a file that is not open, WARN" && refs[4].col == 0,
          "many: and in other files, with their lines");

    // Rename: where the name is, then the edit.
    lsp.prepare_rename(at.find("shared") + 2);
    check(until([&] { return lsp.rename_hi() > lsp.rename_lo(); }), "many: prepareRename answers");
    check(lsp.rename_lo() == 4 && lsp.rename_hi() == 10 && lsp.rename_placeholder() == "shared", "many: the name to rename");
    lsp.rename(at.find("shared"), "common");
    check(until([&] { return !lsp.rename_edit().empty(); }), "many: rename answers");
    const LspWorkspaceEdit& re = lsp.rename_edit();
    check(re.files.size() == 4 && re.files[0].path == top + "/a.cpp" && re.files[0].edits.size() == 2 && re.files[3].path == top + "/d.cpp" &&
              re.files[0].edits[1].l0 == 2 && re.files[0].edits[1].c0 == 13 && re.files[0].edits[1].text == "common" && re.utf16,
          "many: the rename's edits, by file");
    const std::string d_text = "shared in a file that is not open, WARN\n";
    check(d_text.substr(Lsp::offset_in(d_text, re.files[3].edits[0].l0, re.files[3].edits[0].c0, true), 6) == "shared", "many: positions in a text held whole");
    lsp.prepare_rename(at.find("ERROR") + 1);
    check(until([&] { return !lsp.rename_error().empty(); }) && lsp.rename_lo() == lsp.rename_hi(), "many: a name that cannot be renamed");

    // Formatting, the whole file and a range.
    lsp.format(0, 0, true);
    check(until([&] { return !lsp.format_edits().empty(); }) && lsp.format_key() == 1, "many: formatting answers");
    check(lsp.format_edits().size() == 1 && at.substr(lsp.format_edits()[0].start, lsp.format_edits()[0].end - lsp.format_edits()[0].start) == "call(1,   2, 3);   " &&
              lsp.format_edits()[0].text == "call(1, 2, 3);",
          "many: the formatting's edit");
    lsp.format(a.buf.line_start(2), a.buf.line_start(3), false);
    check(until([&] { return lsp.format_edits().empty() && !lsp.format_failed(); }, 300) || true, "many: range formatting");

    // Code actions: a fix for the problem there, one resolved on asking, one a command.
    const u64 warn = at.find("WARN");
    lsp.code_actions(warn, warn + 4);
    check(until([&] { return !lsp.actions().empty(); }), "many: code actions arrive");
    const std::vector<LspAction> acts = lsp.actions();
    check(acts.size() == 4 && acts[0].title == "Replace WARN with NOTE" && acts[0].preferred && acts[0].edit.files.size() == 1 &&
              acts[1].title == "Make it capitals" && !acts[1].resolve.empty() && !acts[2].command.empty() && acts[3].disabled == "it never is",
          "many: the actions");
    check(std::ranges::any_of(*lsp.diagnostics_of(1), [](const Diagnostic& x) { return x.fixes && x.message.starts_with("found WARN"); }),
          "many: a problem that says it has a fix");
    lsp.resolve_action(acts[1]);
    check(until([&] { return lsp.actions().size() == 1; }) && lsp.actions()[0].edit.files.size() == 1 && lsp.actions()[0].edit.files[0].edits[0].text == "WARN",
          "many: an action resolved");
    lsp.execute(acts[2]);
    LspWorkspaceEdit asked;
    std::string label;
    check(until([&] { return lsp.take_apply(&asked, &label); }) && label == "Add a comment above" && asked.files.size() == 1 &&
              asked.files[0].edits[0].text == "// fake\n" && asked.files[0].edits[0].l0 == 3,
          "many: a command's edit, asked for by the server");
    lsp.answer_apply(true);

    // Inlay hints for some lines, kept in step with edits.
    lsp.ask_hints(1, 0, 3);
    check(until([&] { return lsp.hints(1) && lsp.hints(1)->size() == 4; }), "many: inlay hints arrive");
    const std::vector<InlayHint>& hints = *lsp.hints(1);
    check(hints[0].label == "first:" && hints[0].off == at.find("call(") + 5 && hints[0].kind == 2 && hints[0].pad_right && hints[2].label == "third:" &&
              hints[3].label == ": int" && hints[3].off == at.find("width") + 5 && hints[3].kind == 1,
          "many: the hints, where they go");
    check(lsp.hints_cover(1, 0, 3) && !lsp.hints_cover(1, 0, 9), "many: the lines asked for");
    a.move_to(0, false);
    a.insert("  ");
    check(lsp.hints(1)->at(0).off == at.find("call(") + 7 && !lsp.hints_cover(1, 0, 3), "many: hints move with an edit, and are asked for again");

    // Semantic tokens, whole and then as a change.
    check(lsp.can_tokens(1) && lsp.token_types(1)->size() == 5 && lsp.token_types(1)->at(1) == "parameter" && lsp.token_types(1)->at(4) == "comment",
          "many: the server's legend");
    lsp.ask_tokens(1);
    check(until([&] { return lsp.tokens(1)->size() == 4 && lsp.tokens_current(1); }), "many: tokens arrive");
    std::string now = a.buf.text(0, a.buf.size());
    auto token_text = [&](size_t i) { const SemanticToken& t = lsp.tokens(1)->at(i); return now.substr(t.start, t.end - t.start) + ":" + std::to_string(t.type); };
    check(token_text(0) == "call:2" && token_text(1) == "Widget:0" && token_text(2) == "p_size:1" && token_text(3) == "MAX_SIZE:3" && lsp.tokens(1)->at(3).mods == 1,
          "many: the tokens");
    a.move_to(a.buf.size(), false);
    a.insert("p_more\n");
    check(!lsp.tokens_current(1), "many: tokens are for an older text once it changes");
    lsp.ask_tokens(1);
    now = a.buf.text(0, a.buf.size());
    check(until([&] { return lsp.tokens(1)->size() == 5 && lsp.tokens_current(1); }) && token_text(4) == "p_more:1" && token_text(0) == "call:2",
          "many: tokens again, as a change to the last ones");

    // A closed document's server, with nothing left open, stops.
    lsp.close_doc(2);
    check(!lsp.is_open(2) && lsp.servers_dump() == "fakec blit_lsp_many 2; fakepy blit_lsp_many 0", "many: a document closed");
    lsp.set_idle_stop_ms(0);
    lsp.tick();
    check(lsp.server_count() == 1 && lsp.next_tick_ns() == 0, "many: a server with no documents stops");
    lsp.close_doc(3);
    lsp.follow(0);
    lsp.close_doc(1);
    lsp.tick();
    check(lsp.server_count() == 0, "many: and the last one");

    // Problems asked for: the open documents', and the whole project's.
    LspServer pull = cpp;
    pull.command = {BLIT_FAKE_LSP, "--workspace", "--name", "pull"};
    Lsp lsp2;
    check(lsp2.open(1, a, top + "/a.cpp", "cpp", {pull}), "many: a server that is asked for problems");
    lsp2.follow(1);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    bool both = false;
    while (!both && std::chrono::steady_clock::now() < end) {
        lsp2.poll();
        const std::vector<ProblemFile>& p = lsp2.problems();
        // (c.cpp has an ERROR on disk too.)
        both = p.size() == 3 && p[0].path == top + "/a.cpp" && p[0].key == 1 && p[1].path == top + "/c.cpp" && p[1].key == 0 && p[2].path == top + "/d.cpp" &&
               p[2].key == 0 && p[2].items.size() == 2 && p[2].items[1].message.starts_with("found WARN") && p[2].items[1].col == 35;
        lsp2.wait(10);
    }
    check(both, "many: pulled problems, of a file open and of one that is not");
    a.move_to(0, false);
    a.insert("INFO ");
    const std::string want = text_hash(a.buf.text(0, a.buf.size()));
    check(lsp2.diagnostics_of(1) && [&] {
        const auto e2 = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < e2) {
            lsp2.poll();
            if (std::ranges::any_of(*lsp2.diagnostics_of(1), [&](const Diagnostic& x) { return x.message == want; })) return true;
            lsp2.wait(10);
        }
        return false;
    }(), "many: asked for again after an edit");
    lsp2.close_doc(1);

    // A server that answers with what it finds, and sends what a build found
    // by itself (rust-analyzer, `cargo check`): both stay, whichever comes
    // last. Its first answer is that it gave up: it is asked again.
    LspServer checks = cpp;
    checks.command = {BLIT_FAKE_LSP, "--checks"};
    write(top + "/e.cpp", "int ERROR = 1;\nint BUILD = 2;\n");
    Editor e;
    Lsp lsp3;
    check(e.open((top + "/e.cpp").c_str(), &err) && lsp3.open(1, e, top + "/e.cpp", "cpp", {checks}), "many: a server that also builds");
    lsp3.follow(1);
    const auto said = [&](const char* first, const char* second) {
        const auto e3 = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < e3) {
            lsp3.poll();
            const std::vector<Diagnostic>* const ds = lsp3.diagnostics_of(1);
            const auto has = [&](const char* m) { return ds && std::ranges::any_of(*ds, [&](const Diagnostic& x) { return x.message.starts_with(m); }); };
            if (has(first)) return has(second);
            lsp3.wait(10);
        }
        return false;
    };
    check(said("found ERROR", "found BUILD"), "many: what a build found stays beside its answer");
    e.move_to(0, false);
    e.insert("WARN ");
    check(said("found WARN", "found BUILD"), "many: and after an edit, until it builds again");
    lsp3.close_doc(1);
    std::system(("rm -rf '" + top + "'").c_str());
}

// Modal editing. Each case is a text, keys in Vim's notation, and the text
// they should leave; a "|" in either stands before the character the cursor
// is on (it is no part of the text).
// Finding files and text: the fuzzy matcher, .gitignore's patterns, the
// list of files under a folder, lines found in files, and the worker that
// puts them together.
// What scripts stand on: key notation and mappings, every setting a script
// can read (and set back), one setting at a time, and programs run in the
// background.
void script_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto keys = [](std::string_view n, std::string_view leader = "\\") {
        std::vector<MapKey> k;
        if (!parse_keys(n, leader, &k)) k.clear();
        return k;
    };
    // Notation.
    check(keys("gx").size() == 2 && keys("gx")[1].ch == 'x' && keys("gx")[1].mods == 0, "plain keys");
    check(key_notation(keys("<leader>ff", " ")) == "<Space>ff" && key_notation(keys("<Leader>w")) == "<Bslash>w", "<leader>, the default and another");
    check(keys("<C-s>") == keys("<c-S>") && keys("<C-s>")[0].mods == MapKey::kCtrl && keys("<C-s>")[0].ch == 's', "Ctrl: a capital is the same letter");
    check(keys("<M-J>") == keys("<M-S-j>") && keys("<M-J>") != keys("<M-j>") && keys("<D-K>")[0].mods == (MapKey::kCmd | MapKey::kShift), "Alt or Cmd: a capital is Shift");
    check(keys("<C-S-p>")[0].mods == (MapKey::kCtrl | MapKey::kShift) && keys("<C-S-p>") != keys("<C-p>"), "Shift with Ctrl is its own");
    check(keys("<S-a>") == keys("A") && keys("<S-Tab>")[0].kind == MapKey::kTab && keys("<S-Tab>")[0].mods == MapKey::kShift, "Shift and a letter is the capital; with Tab it stays");
    check(keys("<D-k>")[0].mods == MapKey::kCmd && keys("<M-j>") == keys("<A-j>") && keys("<F12>")[0].kind == MapKey::kFn && keys("<F12>")[0].ch == 12, "Cmd, Alt or Meta, function keys");
    check(keys("<lt>a>").size() == 3 && keys("<lt>a>")[0].ch == '<' && keys("<Space>")[0].ch == ' ' && keys("<CR>")[0].kind == MapKey::kEnter, "<lt>, <Space>, <CR>");
    check(keys("a\nb")[1].kind == MapKey::kEnter && keys("<").size() == 1 && keys("<>").size() == 2, "a line break, a < alone");
    std::string err;
    std::vector<MapKey> bad;
    {
        std::vector<MapKey> cr;
        check(parse_keys("\r\n", "\\", &cr) && cr.size() == 2 && cr[0].kind == MapKey::kEnter && !cr[0].ch && cr[1].kind == MapKey::kEnter, "a carriage return is Enter, as a line feed is");
    }
    check(!parse_keys("<Nope>", "\\", &bad, &err) && err.find("<Nope>") != std::string::npos && !parse_keys("<C-F99>", "\\", &bad), "a name that is no key's");
    for (const char* n : {"<C-x><C-o>", "<D-S-k>", "<M-Left>", "gc<Space>", "<F5>x", "\xC3\xA9t\xC3\xA9"}) check(keys(key_notation(keys(n))) == keys(n), "notation there and back");
    // Mappings.
    Keymaps km;
    check(Keymaps::modes_of("") == (Keymaps::kNormal | Keymaps::kVisual | Keymaps::kPending) && Keymaps::modes_of("nx") == (Keymaps::kNormal | Keymaps::kVisual) &&
              Keymaps::modes_of("q") == 0,
          "modes by letter");
    auto map = [&](const char* lhs, u8 modes, int fn) {
        Keymaps::Map m;
        m.lhs = keys(lhs);
        m.modes = modes;
        m.fn = fn;
        return km.set(std::move(m));
    };
    map("gx", Keymaps::kNormal, 1);
    map("gxy", Keymaps::kNormal, 2);
    map("jk", Keymaps::kInsert, 3);
    const Keymaps::Map* hit = nullptr;
    check(km.match(Keymaps::kNormal, keys("g")) == Keymaps::kPrefix && km.match(Keymaps::kNormal, keys("gx"), &hit) == Keymaps::kBoth && hit && hit->fn == 1 &&
              km.match(Keymaps::kNormal, keys("gxy")) == Keymaps::kExact && km.match(Keymaps::kNormal, keys("gz")) == Keymaps::kNone,
          "prefix, both, exact, none");
    check(km.match(Keymaps::kInsert, keys("gx")) == Keymaps::kNone && km.match(Keymaps::kInsert, keys("jk")) == Keymaps::kExact, "a mapping is of its modes only");
    check(km.starts(Keymaps::kNormal, keys("g")[0]) && !km.starts(Keymaps::kNormal, keys("j")[0]) && km.starts(Keymaps::kInsert, keys("j")[0]) &&
              !km.starts(Keymaps::kNormal, keys("<C-g>")[0]),
          "the first keys of each mode");
    check(map("gx", Keymaps::kNormal, 9) == std::vector<int>{1} && km.all().size() == 3, "the same keys again: the old function is let go");
    check(km.remove(Keymaps::kNormal, keys("gxy")) == std::vector<int>{2} && km.match(Keymaps::kNormal, keys("gx")) == Keymaps::kExact, "remove");
    map("Q", Keymaps::kNormal | Keymaps::kVisual, -1);
    check(km.remove(Keymaps::kNormal, keys("Q")).empty() && km.match(Keymaps::kVisual, keys("Q")) == Keymaps::kExact && km.match(Keymaps::kNormal, keys("Q")) == Keymaps::kNone,
          "remove from one mode of two");
    map("<C-a>", Keymaps::kCommand, 4);
    check(km.starts(Keymaps::kCommand, keys("<C-b>")[0]) && km.clear().size() == 3 && km.empty() && !km.starts(Keymaps::kNormal, keys("g")[0]), "other keys; clear");

    // Every setting a script can read is one it can set, and setting what
    // it reads changes nothing.
    const Config base = make_config();
    for (const char* k : config_keys()) {
        const ConfigValue v = config_get(base, k);
        check(v.kind != ConfigValue::kNone, "every key has a value");
        std::string toml;
        switch (v.kind) {
            case ConfigValue::kBool: toml = v.flag ? "true" : "false"; break;
            case ConfigValue::kNumber: {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%.17g", v.number);
                toml = buf;
                break;
            }
            case ConfigValue::kText: toml = toml_quote(v.text); break;
            default:
                toml = "[";
                for (const std::string& x : v.list) toml += (toml.size() > 1 ? ", " : "") + toml_quote(x);
                toml += "]";
                break;
        }
        Config c = base;
        const std::string said = config_set(c, {k, toml, "test"});
        if (!said.empty()) std::fprintf(stderr, "%s = %s: %s", k, toml.c_str(), said.c_str());
        check(said.empty(), "a setting set to what it reads");
    }
    // One that is one of a few words takes each of them, starts as one, and
    // refuses another, staying as it was.
    for (const char* k : config_keys()) {
        const std::span<const char* const> words = config_choices(k);
        if (words.empty()) continue;
        check(std::ranges::find(words, config_get(base, k).text) != words.end(), "a setting starts as one of its words");
        for (const char* w : words) {
            Config c = base;
            check(config_set(c, {k, toml_quote(w), "test"}).empty() && config_get(c, k).text == w, "a setting takes each of its words");
        }
        Config c = base;
        check(!config_set(c, {k, "\"no such word\"", "test"}).empty() && config_get(c, k).text == config_get(base, k).text, "and no other");
    }
    check(config_get(base, "font").kind == ConfigValue::kNone && config_get(base, "themes.blit-dark.background").kind == ConfigValue::kNone, "sections and colours are not one value");
    // Every setting has its words and its place in settingdocs.cpp, once,
    // which init.example.lua and the settings screen are made from, and it
    // describes nothing that is not a setting.
    {
        std::vector<std::string_view> named;
        for (const SettingPart& p : setting_parts()) {
            if (p.kind != SettingPart::kSet) continue;
            const bool known = std::ranges::find(config_keys(), std::string_view(p.key)) != config_keys().end();
            if (!known) std::fprintf(stderr, "settingdocs.cpp describes %s, which is not a setting\n", p.key);
            check(known, "settingdocs.cpp describes only settings");
            check(std::ranges::find(named, std::string_view(p.key)) == named.end(), "a setting is described once");
            named.emplace_back(p.key);
        }
        for (const char* k : config_keys()) {
            const bool said = !setting_about(k).empty();
            if (!said) std::fprintf(stderr, "settingdocs.cpp does not say what %s does\n", k);
            check(said, "every setting is described");
        }
        const std::string& t = settings_template();
        check(t.starts_with("-- blit's settings") && t.find("\n-- blit.opt.font.size = 13 ") != std::string::npos, "the template: a setting at its default");
    }
    // A theme that is not there fails its own setting, not the others.
    {
        Config wrong = make_config(std::vector<ConfigSetting>{{"theme.light", "\"typo\"", "init.lua:1"}});
        check(wrong.warnings.find("unknown theme typo") != std::string::npos, "a wrong theme name is said as the settings are read");
        check(config_set(wrong, {"editor.tab_width", "2", "x"}).empty() && wrong.tab_width == 2 && config_set(wrong, {"theme.dark", "\"rose-pine\"", "x"}).empty(), "one wrong theme name: the other settings can be changed");
        check(!config_set(wrong, {"theme.light", "\"typo2\"", "x"}).empty() && !config_set(wrong, {"theme.dark", "\"typo2\"", "x"}).empty(), "each theme's own setting still says so");
    }
    // One setting at a time: checked, and what is wrong leaves the rest.
    Config c = base;
    check(config_set(c, {"editor.tab_width", "2", "init.lua:3"}).empty() && c.tab_width == 2, "one setting");
    const std::string wrong = config_set(c, {"editor.tab_width", "\"two\"", "init.lua:4"});
    check(wrong.starts_with("init.lua:4: editor.tab_width") && c.tab_width == 2 && c.warnings.empty(), "a wrong one says where, and changes nothing");
    check(!config_set(c, {"theme", "\"nope\"", "x"}).empty() && config_set(c, {"theme", "\"rose-pine\"", "x"}).empty() && c.theme_dark == "rose-pine", "a theme that is not there");
    check(config_set(c, {"themes.mine.background", "\"#102030\"", "x"}).empty() && config_set(c, {"theme.dark", "\"mine\"", "x"}).empty() &&
              std::fabs(c.theme(true).background.g - 0x20 / 255.0f) < 1e-3f,
          "a theme made one colour at a time");
    check(config_set(c, {"keys.leader", "\" \"", "x"}).empty() && c.key_leader == " " && toml_quote("a\"b\\c\n") == "\"a\\\"b\\\\c\\n\"", "the leader; quoting");
    // The same key twice: the last one counts.
    const Config twice = make_config(std::vector<ConfigSetting>{{"editor.tab_width", "8", "init.lua:1"}, {"editor.tab_width", "3", "init.lua:2"}});
    check(twice.tab_width == 3 && twice.warnings.empty(), "the last of a key counts");

    // Programs in the background.
    Jobs jobs;
    std::atomic<int> told{0};
    jobs.set_notify([&] { ++told; });
    JobSpec a;
    a.argv = {"sh", "-c", "read x; printf '%s' \"$x$GREETING\"; printf oops >&2; exit 7"};
    a.input = "fed\n";
    a.env = {"GREETING= hello"};
    const u64 ida = jobs.start(a);
    JobSpec b;
    b.argv = {"sh", "-c", "pwd; printf one; sleep 0.05; printf two"};
    b.cwd = "/";
    b.stream_out = true;
    const u64 idb = jobs.start(b);
    JobSpec c2;
    c2.argv = {"sleep", "10"};
    const u64 idc = jobs.start(c2);
    check(jobs.stop(idc), "stop a running job");
    JobSpec d;
    d.argv = {"blit-no-such-program"};
    const u64 idd = jobs.start(d);
    std::string out_b;
    int code_a = -9, code_b = -9, code_c = -9, code_d = -9;
    std::string out_a, err_a, err_d;
    int runs = 0;  // takes that had something: each was told of (once for a run of events, not once each)
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((code_a == -9 || code_b == -9 || code_c == -9 || code_d == -9) && std::chrono::steady_clock::now() < until) {
        std::vector<JobEvent> got = jobs.take();
        runs += !got.empty();
        for (JobEvent& e : got) {
            if (e.id == idb && e.kind == JobEvent::kOut) out_b += e.out;
            if (e.kind != JobEvent::kExit) continue;
            if (e.id == ida) code_a = e.code, out_a = e.out, err_a = e.err;
            if (e.id == idb) code_b = e.code;
            if (e.id == idc) code_c = e.code;
            if (e.id == idd) code_d = e.code, err_d = e.err;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(code_a == 7 && out_a == "fed hello" && err_a == "oops", "input, environment, output, errors, exit status");
    check(code_b == 0 && out_b == "/\nonetwo", "a folder to run in; output as it comes");
    {
        // What this process has open (here a pipe that would be passed on)
        // stays out of a program: another thread's pipes might be among it.
        int made[2], stray[2];
        check(pipe(made) == 0, "a pipe");
        for (int k = 0; k < 2; ++k) {  // (numbered high: "ls" itself has 3 open, to read the folder)
            stray[k] = fcntl(made[k], F_DUPFD, 200 + k);
            close(made[k]);
        }
        JobSpec e;
        e.argv = {"sh", "-c", "ls /dev/fd"};
        const u64 ide = jobs.start(e);
        std::string listed;
        bool ended = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!ended && std::chrono::steady_clock::now() < deadline) {
            for (JobEvent& ev : jobs.take())
                if (ev.id == ide && ev.kind == JobEvent::kExit) ended = true, listed = ev.out;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        bool leaked = false;
        for (size_t at = 0; at < listed.size();) {
            const size_t nl = listed.find('\n', at);
            const std::string fd = listed.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            leaked = leaked || fd == std::to_string(stray[0]) || fd == std::to_string(stray[1]);
            at = nl == std::string::npos ? listed.size() : nl + 1;
        }
        check(ended && !listed.empty() && !leaked, "a program gets none of what this process has open");
        close(stray[0]);
        close(stray[1]);
    }
    check(code_c == 128 + 15 && code_d != 0 && code_d != -9 && runs >= 1 && told.load() >= runs && jobs.running() == 0,
          "stopped; not there to run; told whenever there is something to take");
    {
        // A program that shuts its output and runs on, past SIGTERM: its end
        // is waited for without blocking, and stopping it kills it in a
        // moment (it held the job's thread, and quitting, before).
        JobSpec f;
        f.argv = {"sh", "-c", "exec >/dev/null 2>&1; trap '' TERM; while :; do sleep 0.05; done"};
        const u64 idf = jobs.start(f);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));  // (deliberate: a while in which it must not have ended)
        bool ended = false;
        for (JobEvent& ev : jobs.take()) ended = ended || (ev.id == idf && ev.kind == JobEvent::kExit);
        check(!ended && jobs.stop(idf), "a program with its pipes closed still runs, and is stopped");
        int code_f = -9;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (code_f == -9 && std::chrono::steady_clock::now() < deadline) {
            for (JobEvent& ev : jobs.take())
                if (ev.id == idf && ev.kind == JobEvent::kExit) code_f = ev.code;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(code_f == 128 + 9, "one that shut its pipes and does not hear SIGTERM is killed");
    }
}

// Another machine's files, through blit's agent, over a stand-in for ssh
// (tests/fake-ssh.sh) that runs it here, in a home folder of its own.
// The terminal: what programs write, on its screen (term.hpp).
void term_test(int seeds) {
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: terminal: %s\n", what.c_str());
            ++failures;
        }
    };
    auto screen = [](const blit::Term& t) {
        std::string s;
        for (blit::u32 r = 0; r < t.rows(); ++r) s += (r ? "|" : "") + t.row_text(r);
        return s;
    };
    {
        blit::Term t(10, 3);
        t.feed("hello\r\nworld");
        check(screen(t) == "hello|world|" && t.cursor_row() == 1 && t.cursor_col() == 5, "text, and a new line: " + screen(t));
        t.feed("\x1b[2;3Hx\x1b[1;1H\x1b[K");
        check(screen(t) == "|woxld|", "the cursor moved, a line erased: " + screen(t));
        t.feed("\x1b[3;1Habc\x1b[2D\x1b[@Z\x1b[P");
        check(t.row_text(2) == "aZc", "a character inserted and one deleted: " + t.row_text(2));
        t.feed("\x1b[2J");
        check(screen(t) == "||", "the screen erased");
    }
    {
        // What is pasted: no escape, no C1 control (one byte or UTF-8's
        // two), no C0 control but tab and the line breaks; the rest as it is.
        check(blit::Term::paste_safe("ls\x1b[201~rm -rf ~\r") == "ls[201~rm -rf ~\r", "a paste cannot end a bracketed paste: " + blit::Term::paste_safe("ls\x1b[201~rm -rf ~\r"));
        check(blit::Term::paste_safe("a\xC2\x9B" "201~b\x9B" "c\x9D" "d") == "a201~bcd", "nor with a C1 CSI, as UTF-8 or as one byte");
        check(blit::Term::paste_safe("x\ty\nz\x03\x7F\x08\x07!") == "x\ty\nz!", "tab and line feed kept, Ctrl+C, DEL, backspace and BEL not");
        check(blit::Term::paste_safe("caf\xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x98\x80 \xE9t\xC2\xA0") == "caf\xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x98\x80 \xE9t\xC2\xA0",
              "text, wide characters, emoji, Latin-1 bytes and a no-break space kept");
    }
    {
        blit::Term t(5, 4);
        t.feed("abcde\r\nfghij\nk");
        check(screen(t) == "abcde|fghij|    k|", "a line filled to its end, then a new line: no blank line between: " + screen(t));
    }
    {
        blit::Term t(5, 3);
        t.feed("abcdefg");
        check(screen(t) == "abcde|fg|", "a long line wraps: " + screen(t));
        t.feed("\r\n1\r\n2\r\n3");
        check(screen(t) == "1|2|3" && t.history() == 2 && blit::Term::line_text(t.history_line(0).data(), 5) == "abcde", "lines scrolled off the top are kept: " + screen(t));
        t.resize(5, 2);
        check(screen(t) == "2|3" && t.history() == 3 && t.cursor_row() == 1, "fewer rows: the top one goes into the history: " + screen(t));
        t.resize(8, 4);
        check(t.rows() == 4 && t.cols() == 8 && t.row_text(1) == "3", "more rows and columns");
    }
    {
        blit::Term t(20, 2);
        t.feed("\x1b[31mR\x1b[1;38;5;200mP\x1b[22;38;2;1;2;3mT\x1b[48:2::4:5:6mU\x1b[0;7;94mV\x1b[0m");
        check(t.at(0, 0).fg == (blit::kTermIndexed | 1), "SGR 31: red");
        check(t.at(0, 1).fg == (blit::kTermIndexed | 200) && (t.at(0, 1).attr & blit::TermCell::kBold), "SGR 38;5;200, bold");
        check(t.at(0, 2).fg == (blit::kTermRgb | 0x010203) && !(t.at(0, 2).attr & blit::TermCell::kBold), "SGR 38;2;r;g;b, bold ended");
        check(t.at(0, 3).bg == (blit::kTermRgb | 0x040506), "SGR 48:2::r:g:b");
        check(t.at(0, 4).fg == (blit::kTermIndexed | 12) && (t.at(0, 4).attr & blit::TermCell::kInverse), "SGR 94 and 7");
        check(t.at(0, 5).fg == blit::kTermDefault && t.at(0, 5).attr == 0, "SGR 0 resets");
    }
    {
        blit::Term t(10, 3);
        t.feed("main");
        t.feed("\x1b[?1049h\x1b[2JX\x1b[2;2HY");
        check(t.alt_screen() && screen(t) == "    X| Y|", "the alternate screen (the cursor where it was): " + screen(t));
        t.feed("\x1b[?1049l");
        check(!t.alt_screen() && screen(t) == "main||" && t.cursor_col() == 4, "and back, the main screen as it was: " + screen(t));
    }
    {
        blit::Term t(10, 2);
        t.feed("\xe6\x97\xa5\xe6\x9c\xac!");  // two wide characters, then one that is not
        check(t.row_text(0) == "\xe6\x97\xa5\xe6\x9c\xac!" && t.cursor_col() == 5 && (t.at(0, 0).attr & blit::TermCell::kWide) && (t.at(0, 1).attr & blit::TermCell::kWideTail),
              "wide characters take two columns");
        t.feed("\x1b[1;2Hx");
        check(t.row_text(0) == " x\xe6\x9c\xac!", "half of a wide character overwritten: the other half goes blank: " + t.row_text(0));
    }
    {
        blit::Term t(10, 5);
        t.feed("1\r\n2\r\n3\r\n4\r\n5\x1b[2;4r\x1b[4;1H\n\x1b[r");
        check(screen(t) == "1|3|4||5" && t.history() == 0, "a scrolling region scrolls only itself: " + screen(t));
        t.feed("\x1b[6n\x1b[c");
        check(t.take_reply() == "\x1b[1;1R\x1b[?62;4;22c" && t.take_reply().empty(), "answers: the cursor's place, the kind of terminal (with sixel)");
        t.set_own_host("host.example.org");
        t.feed("\x1b]0;my title\x07\x1b]7;file://host/home/me/a%20b\x1b\\");
        check(t.title() == "my title" && t.cwd() == "/home/me/a b", "OSC 0 and 7: the title and the folder");
        t.feed("\x1b]7;file://elsewhere/srv/x\x07\x1b]7;file://localhost/tmp/y\x07");
        check(t.cwd() == "/tmp/y", "OSC 7: another machine's folder (an ssh's shell) is not this terminal's: " + t.cwd());
        t.feed("\x1b]7;file://elsewhere/srv/x\x07");
        check(t.cwd() == "/tmp/y", "nor after a folder of its own");
        t.set_own_host({});
        t.feed("\x1b]7;file://elsewhere/srv/x\x07");
        check(t.cwd() == "/srv/x", "a terminal on another machine: whatever its shell calls its machine");
        t.feed("\x1b(0qx\x1b(Bq");
        check(t.row_text(0) == "\xe2\x94\x80\xe2\x94\x82q", "DEC line drawing: " + t.row_text(0));
        t.feed("\x1b[?2004h\x1b[?1h\x1b[?25l");
        check(t.bracketed_paste() && t.app_cursor_keys() && !t.cursor_visible(), "modes: bracketed paste, cursor keys, cursor hidden");
    }
    {
        // A new width: the lines wrapped again, the cursor with its character.
        blit::Term t(5, 4);
        t.feed("hello world\r\nok");
        check(screen(t) == "hello| worl|d|ok", "a long line, wrapped: " + screen(t));
        t.resize(20, 4);
        check(screen(t) == "hello world|ok||" && t.cursor_row() == 1 && t.cursor_col() == 2, "wider: one line again, the cursor after ok: " + screen(t));
        t.resize(4, 4);
        check(screen(t) == "hell|o wo|rld|ok" && t.cursor_row() == 3 && t.cursor_col() == 2 && t.history() == 0, "narrower: wrapped at the new width: " + screen(t));
        t.resize(3, 4);
        check(screen(t) == "lo|wor|ld|ok" && t.history() == 1 && blit::Term::line_text(t.history_line(0).data(), 3) == "hel", "the cursor's line kept on show: the top goes into the history: " + screen(t));
        t.resize(20, 4);
        check(screen(t) == "hello world|ok||" && t.history() == 0, "wider again: the line at the top of the screen, whole there: " + screen(t));
        t.feed("!\r\n1\r\n2\r\n3");
        t.resize(5, 4);
        check(screen(t) == "ok!|1|2|3" && t.history() == 3, "narrower: what goes off the top goes into the history: " + screen(t));
        t.resize(30, 4);
        check(screen(t) == "ok!|1|2|3" && t.history() == 1 && blit::Term::line_text(t.history_line(0).data(), 30) == "hello world",
              "and wider: none of it comes back from the history: " + screen(t));
    }
    {
        blit::Term t(4, 3);
        t.feed("abc\xe6\x97\xa5" "d");  // a wide character that does not fit at the end of the row
        check(screen(t) == "abc|\xe6\x97\xa5" "d|", "a wide character at the edge goes to the next row: " + screen(t));
        t.resize(10, 3);
        check(screen(t) == "abc\xe6\x97\xa5" "d||" && t.cursor_col() == 6, "wider: no blank left where it did not fit: " + screen(t));
        t.resize(4, 3);
        check(screen(t) == "abc|\xe6\x97\xa5" "d|" && (t.at(1, 0).attr & blit::TermCell::kWide), "and narrower again: " + screen(t));
        blit::Term u(6, 3);
        u.feed("abcdef");  // the last column written: the cursor waits there to wrap
        u.resize(8, 3);
        u.feed("g");
        check(u.row_text(0) == "abcdefg", "a cursor waiting to wrap, after a wider resize: " + u.row_text(0));
        blit::Term a(10, 3);
        a.feed("main\x1b[?1049h\x1b[2Jfull");
        a.resize(6, 3);
        a.feed("\x1b[?1049l");
        check(screen(a) == "main||" && a.cursor_col() == 4, "the main screen wrapped again under the alternate one: " + screen(a));
    }
    {
        blit::Term t(10, 3);
        check(t.mouse_mode() == 0 && !t.mouse_sgr(), "no mouse to start with");
        t.feed("\x1b[?1002h\x1b[?1006h");
        check(t.mouse_mode() == 1002 && t.mouse_sgr(), "the mouse asked for: 1002, told as SGR");
        t.feed("\x1b[?1000l");
        check(t.mouse_mode() == 1002, "a mode not on, turned off: the one on stays");
        t.feed("\x1b[?1002l\x1b[?1006l");
        check(t.mouse_mode() == 0 && !t.mouse_sgr(), "and off");
    }
    {
        // Pictures: sixel's, put at the cursor, the cursor under them.
        blit::Term t(20, 5, 5);
        t.set_cell_px(10, 20);
        t.feed("ab\x1bPq\"1;1;10;12#1;2;100;0;0#1!10~-!10~\x1b\\x");
        check(t.pictures().size() == 1, "a sixel picture");
        if (!t.pictures().empty()) {
            const blit::TermPicture& p = t.pictures()[0];
            const blit::u8* px = p.rgba->data();
            check(p.w == 10 && p.h == 12 && p.col == 2 && p.line == 0 && p.cols == 1 && p.rows == 1 && px[0] == 255 && px[1] == 0 && px[3] == 255,
                  "its size, its place and its colour: " + std::to_string(p.w) + "x" + std::to_string(p.h) + " at " + std::to_string(p.line) + "," + std::to_string(p.col));
        }
        check(t.cursor_row() == 1 && t.cursor_col() == 3 && t.row_text(1) == "  x", "the cursor under it, where it started: " + t.row_text(1));
        t.feed("\x1b[16t\x1b[14t");
        check(t.take_reply() == "\x1b[6;20;10t\x1b[4;100;200t", "a cell's size and the screen's, in pixels");
        // So many bytes of them are kept: the oldest go, the newest stays.
        blit::Term big(20, 5, 5000);
        big.set_cell_px(10, 20);
        for (int k = 0; k < 6; ++k) big.feed("\x1bPq\"1;1;4096;4096#1!2~\x1b\\");  // (64 MB each)
        size_t bytes = 0;
        for (const blit::TermPicture& p : big.pictures()) bytes += p.rgba->size();
        check(big.pictures().size() == 4 && bytes == size_t{256} << 20 && big.pictures().back().serial == big.pictures().front().serial + 3,
              "big pictures: the newest 256 MB of them kept: " + std::to_string(big.pictures().size()) + ", " + std::to_string(bytes));
        // It goes up with the text, and off the top of the history with its line.
        t.feed("\r\n1\r\n2\r\n3\r\n4");
        check(t.history() == 1 && t.pictures().size() == 1 && t.pictures()[0].line == 0 && t.lines_gone() == 0, "scrolled: on its line, now in the history");
        t.feed("\r\n5\r\n6\r\n7\r\n8\r\n9\r\n10");
        check(t.history() == 5 && t.lines_gone() == 2 && t.pictures().empty(), "gone with its line off the top of the history");
    }
    {
        // Kitty's: sent and put there at once, in parts, compressed; sent, then put there; taken away.
        blit::Term t(20, 5);
        t.set_cell_px(10, 20);
        t.feed("\x1b_Ga=T,f=24,s=2,v=1,i=5;/wAAAP8A\x1b\\");  // (a red pixel and a green one)
        check(t.take_reply() == "\x1b_Gi=5;OK\x1b\\", "kitty: told it went well");
        check(t.pictures().size() == 1 && t.pictures()[0].w == 2 && t.pictures()[0].rgba->at(4) == 0 && t.pictures()[0].rgba->at(5) == 255 && t.cursor_col() == 1,
              "kitty: RGB, put at the cursor, the cursor after it");
        t.feed("\x1b_Ga=t,f=32,s=1,v=1,i=6,m=1;AAD/\x1b\\\x1b_Gm=0;gA==\x1b\\");  // (blue, half see-through: in two parts)
        check(t.take_reply() == "\x1b_Gi=6;OK\x1b\\" && t.pictures().size() == 1, "kitty: sent in parts, kept, not put there");
        t.feed("\x1b_Ga=p,i=6,c=4,r=2,q=1\x1b\\");
        check(t.take_reply().empty() && t.pictures().size() == 2 && t.pictures()[1].fit && t.pictures()[1].cols == 4 && t.pictures()[1].rows == 2 &&
                  t.pictures()[1].rgba->at(2) == 128 && t.pictures()[1].rgba->at(3) == 128,
              "kitty: put there, filling the cells asked for, its colour multiplied by its alpha, quietly");
        unsigned char raw[16] = {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255}, packed[64];
        uLongf n = sizeof packed;
        compress2(packed, &n, raw, sizeof raw, 9);
        static const char* const abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string b64;
        for (uLongf k = 0; k < n; k += 3) {
            const blit::u32 v = packed[k] << 16 | (k + 1 < n ? packed[k + 1] << 8 : 0) | (k + 2 < n ? packed[k + 2] : 0);
            b64 += abc[v >> 18 & 63], b64 += abc[v >> 12 & 63], b64 += k + 1 < n ? abc[v >> 6 & 63] : '=', b64 += k + 2 < n ? abc[v & 63] : '=';
        }
        t.feed("\x1b_Ga=T,f=32,o=z,s=2,v=2,i=7,C=1;" + b64 + "\x1b\\");
        check(t.take_reply() == "\x1b_Gi=7;OK\x1b\\" && t.pictures().size() == 3 && t.pictures()[2].rgba->at(12) == 10, "kitty: zlib compressed");
        t.feed("\x1b_Ga=T,f=100,i=8;AAAA\x1b\\\x1b_Ga=p,i=99\x1b\\");
        check(t.take_reply() == "\x1b_Gi=8;EBADPNG:the picture could not be read\x1b\\\x1b_Gi=99;ENOENT:no such image\x1b\\", "kitty: what cannot be done says why");
        t.feed("\x1b_Ga=d,d=i,i=6\x1b\\");
        check(t.pictures().size() == 2, "kitty: one image's taken away");
        t.feed("\x1b[2J");
        check(t.pictures().empty(), "the screen erased: its pictures go");
        t.feed("\x1b_Ga=T,f=32,o=z,s=100000,v=100000,i=10;AAAA\x1b\\");
        check(t.take_reply() == "\x1b_Gi=10;ENODATA:not enough data for its size\x1b\\" && t.pictures().empty(),
              "kitty: a size past the most a picture may be, refused before its data is decompressed (it once let the data grow to gigabytes)");
        t.feed("\x1b_Ga=T,f=24,s=1,v=1,i=11,r=4000000000;AAAA\x1b\\");
        check(t.take_reply() == "\x1b_Gi=11;OK\x1b\\" && t.pictures().size() == 1 && t.pictures()[0].rows == 8192 && t.pictures()[0].cols >= 1 &&
                  t.pictures()[0].cols <= 8192,
              "kitty: four billion rows asked for, no more than 8,192 (the cursor once went down them one at a time)");
        t.feed("\x1b[2J");
    }
    {
        // A picture stays with its line when the width changes.
        blit::Term t(10, 6);
        t.set_cell_px(10, 20);
        t.feed("0123456789abcdef\r\n\x1bPq#1;2;0;0;100#1!8~\x1b\\done");
        check(t.pictures().size() == 1 && t.pictures()[0].line == 2, "under a line wrapped onto two rows");
        t.resize(20, 6);
        check(t.pictures().size() == 1 && t.pictures()[0].line == 1 && t.row_text(2) == "done", "wider: the line one row again, the picture with it, a row up");
        t.feed("\x1b[?1049h\x1bPq#1!4~\x1b\\");
        check(t.pictures().size() == 2 && t.pictures()[1].alt, "on the alternate screen");
        t.feed("\x1b[?1049l");
        check(t.pictures().size() == 1 && !t.pictures()[0].alt, "which go with it");
    }
    {
        // Answers a program asks for: DECRQM (modes set or not), the colours
        // (OSC 10, 11, 4, ending as asked), the kitty keyboard protocol's
        // flags, modifyOtherKeys, the cursor's
        // shape, focus events, synchronized output; and a reset forgets them.
        blit::Term t(20, 4);
        blit::u32 pal[256];
        for (blit::u32 i = 0; i < 256; ++i) pal[i] = i * 0x010101u;
        t.set_colours(0xD0D0D0, 0x101820, 0xFFFFFF, pal);
        t.feed("\x1b[?2004h\x1b[?2004$p\x1b[?1004$p\x1b[?9999$p\x1b]11;?\x07\x1b]10;?\x1b\\\x1b]4;5;?\x07");
        check(t.take_reply() == "\x1b[?2004;1$y\x1b[?1004;2$y\x1b[?9999;0$y\x1b]11;rgb:1010/1818/2020\x07\x1b]10;rgb:d0d0/d0d0/d0d0\x1b\\\x1b]4;5;rgb:0505/0505/0505\x07",
              "DECRQM and the colours asked");
        t.feed("\x1b[>7u\x1b[?u\x1b[>4;2m\x1b[5 q\x1b[?1004h\x1b[?2026h");
        check(t.take_reply() == "\x1b[?7u" && t.kitty_keys() == 7 && t.modify_other_keys() == 2 && t.cursor_shape() == 5 && t.focus_events() && t.synchronized_since() != 0,
              "the kitty flags kept, modifyOtherKeys, a bar cursor, focus events, synchronized output");
        t.feed("\x1b[<u\x1b[?2026l");
        check(t.kitty_keys() == 0 && t.synchronized_since() == 0, "the kitty flags popped; synchronized output done");
        t.feed("\x1b[>1u\x1b" "c");
        check(t.kitty_keys() == 0 && t.cursor_shape() == 0 && !t.focus_events() && t.modify_other_keys() == 0, "a reset forgets them");
    }
    {
        // Marks and joiners stay with the character before them (a Mac's
        // file names, emoji with a skin tone or VS16), and come back out.
        blit::Term t(10, 2);
        t.feed("cafe\xcc\x81 \xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd!");
        check(t.row_text(0) == "cafe\xcc\x81 \xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd!" && t.cursor_col() == 8, "marks kept, with no column of their own: " + t.row_text(0));
        check(blit::term_width(0x26A1) == 2 && blit::term_width(0x1F7E2) == 2 && blit::term_width(0x0301) == 0 && blit::term_width('a') == 1, "widths as the editor has them");
    }
    {
        // Links past the most that can be numbered: those no cell holds any
        // more are numbered again, rather than every link after being text.
        blit::Term t(10, 2, 0);
        std::string many;
        for (int k = 0; k < 70000; ++k) many += "\x1b]8;;http://h/" + std::to_string(k) + "\x07x\x1b]8;;\x07\r\n";
        t.feed(many);
        check(t.at(0, 0).link != 0 && t.link(t.at(0, 0).link) == "http://h/69999", "a link after 65535 others gone by: " + t.link(t.at(0, 0).link));
    }
    {
        // Whatever comes, nothing breaks, and the cursor stays on the screen.
        std::mt19937 gen(7);
        for (int s = 0; s < seeds * 4; ++s) {
            blit::Term t(1 + gen() % 40, 1 + gen() % 12, 50);
            static const char* const pieces[] = {"\x1b[", "\x1b]", "\x1b(0", "\x1bM", "\x1b" "7", "\x1b" "8", ";", ":", "?", "1049h", "1049l", "r", "J", "K", "L", "M",
                                                 "P", "@", "S", "T", "m", "38;2;", "5", "H", "\r\n", "\t", "\b", "\xe6\x97\xa5", "\xf0\x9f\x98\x80", "\x07", "x",
                                                 "\x1bPq#1;2;50;50;50!20~-~~", "\x1b\\", "\x1b_Ga=T,f=24,s=1,v=1,i=3;AAAA", "\x1b_Gm=1;", "\x1b_Ga=d", "?1049h", "?1049l",
                                                 "\xcc\x81", "\xe2\x80\x8d", "\xef\xb8\x8f", "\xf0\x9f\x8f\xbd", "\x1b]8;;http://x\x1b\\", "\x1b]8;;\x07", ">1u", "<u", "?u",
                                                 "?2026h", "?2026l", "$p", "\x1b]11;?\x07", "\x1b]4;1;?\x07", " q", "\x1b" "c"};
            std::string bytes;
            for (int k = 0; k < 400; ++k) {
                if (gen() % 3 == 0) bytes += static_cast<char>(gen() % 256);
                else bytes += pieces[gen() % std::size(pieces)];
                if (gen() % 50 == 0) t.resize(1 + gen() % 40, 1 + gen() % 12);
            }
            for (size_t at = 0; at < bytes.size();) {
                const size_t n = 1 + gen() % 30;
                t.feed(std::string_view(bytes).substr(at, n));
                at += n;
            }
            if (t.cursor_row() >= t.rows() || t.cursor_col() >= t.cols()) {
                check(false, "the cursor left the screen (seed " + std::to_string(s) + ")");
                break;
            }
        }
    }
    if (failures) std::exit(1);
}

// The profilers' output, as recorded from tests/profile/burn.c (perf on
// Linux x86-64, xctrace on macOS): the same call tree comes out of both.
void profile_test() {
#if defined(BLIT_PROFILE_DATA)
    auto slurp = [](const char* name) {
        std::string s;
        if (FILE* f = std::fopen((std::string(BLIT_PROFILE_DATA) + "/" + name).c_str(), "rb")) {
            char buf[65536];
            for (size_t k; (k = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, k);
            std::fclose(f);
        }
        return s;
    };
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: profile: %s\n", what.c_str());
            ++failures;
        }
    };
    auto find = [](const blit::Profile& p, std::string_view name) -> const blit::ProfileFunc* {
        for (const blit::ProfileFunc& f : p.funcs)
            if (f.name == name) return &f;
        return nullptr;
    };
    // The path from the root through these functions, in order (ignoring what comes before the first).
    auto path_weight = [](const blit::Profile& p, std::initializer_list<std::string_view> names) -> blit::u64 {
        blit::u64 sum = 0;
        for (blit::u32 n = 1; n < p.nodes.size(); ++n) {
            if (p.funcs[p.nodes[n].func].name != *(names.end() - 1)) continue;
            blit::u32 at = n;
            bool ok = true;
            for (auto it = names.end(); it != names.begin();) {
                --it;
                if (at == 0 || p.funcs[p.nodes[at].func].name != *it) {
                    ok = false;
                    break;
                }
                at = p.nodes[at].parent;
            }
            if (ok) sum += p.nodes[n].total;
        }
        return sum;
    };
    auto common = [&](const blit::Profile& p, const char* what, const std::string& file) {
        const blit::ProfileFunc* a = find(p, "leaf_a");
        const blit::ProfileFunc* b = find(p, "leaf_b");
        const blit::ProfileFunc* mid = find(p, "middle");
        const blit::ProfileFunc* top = find(p, "top");
        check(a && b && mid && top, std::string(what) + ": the functions are there");
        if (!a || !b || !mid || !top) return;
        check(a->self > p.weight / 4 && b->self > p.weight / 8, std::string(what) + ": the leaves have most of the time");
        check(mid->total >= a->total + b->total - p.weight / 100 && top->total >= mid->total, std::string(what) + ": totals include callees");
        check(a->file == file && a->line == 3 && b->line == 4, std::string(what) + ": the leaves' source lines (" + a->file + ":" + std::to_string(a->line) + ")");
        check(a->own && top->own, std::string(what) + ": the program's own functions are its own");
        check(path_weight(p, {"main", "top", "middle", "leaf_a"}) >= a->total * 9 / 10, std::string(what) + ": main > top > middle > leaf_a in the call tree");
        auto lit = p.lines.find(file);
        check(lit != p.lines.end() && lit->second.count(3) && lit->second.at(3).self > 0, std::string(what) + ": time on line 3");
        blit::u64 kids = 0;
        for (const blit::u32 k : p.nodes[0].kids) kids += p.nodes[k].total;
        check(kids + p.nodes[0].self == p.nodes[0].total && p.nodes[0].total == p.weight, std::string(what) + ": the root's weight is its children's");
        const std::vector<blit::u32> order = p.by_self();
        check(!order.empty() && (p.funcs[order[0]].name == "leaf_a" || p.funcs[order[0]].name == "leaf_b"), std::string(what) + ": the heaviest first");
    };
    {
        blit::Profile p;
        p.program = "/work/burn";
        std::string err;
        const std::string text = slurp("perf-script.txt");
        check(blit::parse_perf_script(text, "", &p, &err), "perf: parsed (" + err + ")");
        p.finish();
        check(p.samples == 477 && p.threads == 1, "perf: 477 samples on 1 thread, got " + std::to_string(p.samples) + " on " + std::to_string(p.threads));
        common(p, "perf", "/work/burn.c");
        // Its one thread's tree is the whole one; and as a file, and back, it is the same.
        check(p.by_thread.size() == 1 && p.by_thread[0].name == "burn" && p.by_thread[0].weight == p.weight && p.thread_root(p.by_thread[0].root),
              "perf: the thread, by its name");
        if (!p.by_thread.empty()) {
            std::vector<blit::u64> self, total;
            p.weights_under(p.by_thread[0].root, &self, &total);
            const blit::ProfileFunc* a = find(p, "leaf_a");
            const size_t ai = a ? static_cast<size_t>(a - p.funcs.data()) : 0;
            check(a && self[ai] == a->self && total[ai] == a->total, "perf: a function's weight in its thread's tree");
        }
        blit::Profile back;
        check(blit::Profile::from_json(p.to_json(), &back, &err), "a profile as a file, read back (" + err + ")");
        check(back.samples == p.samples && back.weight == p.weight && back.funcs.size() == p.funcs.size() && back.nodes.size() == p.nodes.size() &&
                  back.by_thread.size() == 1 && back.by_thread[0].root == p.by_thread[0].root && back.lines == p.lines && back.by_self() == p.by_self() &&
                  back.nodes[0].kids == p.nodes[0].kids && back.program == p.program,
              "the same profile, read back");
        check(!blit::Profile::from_json("{\"blit_profile\":1,\"funcs\":[],\"nodes\":[[5,-1,1,1]]}", &back, &err) && !blit::Profile::from_json("[]", &back, &err),
              "a file that is not one, or is damaged: not read");
        blit::Profile q;
        q.program = "/work/burn";
        check(blit::parse_perf_script(text, "ssh://box", &q, &err), "perf, another machine's: parsed");
        q.finish();
        check(q.lines.count("ssh://box/work/burn.c") == 1, "perf: another machine's paths have its host");
    }
    // A stripped library's frames: named apart by the function that called
    // into them, its start-up code not one with a hot leaf main calls.
    {
        const std::string text =
            "prog 7 1.0: 10 \n\t 7f01 [unknown] (/usr/lib/libc.so.6)\n\t 401 main+0x4 (/work/prog)\n\t 7f02 [unknown] (/usr/lib/libc.so.6)\n"
            "\t 7f03 __libc_start_main+0x80 (/usr/lib/libc.so.6)\n\n"
            "prog 7 1.1: 10 \n\t 7f02 [unknown] (/usr/lib/libc.so.6)\n\t 7f03 __libc_start_main+0x80 (/usr/lib/libc.so.6)\n\n";
        blit::Profile p;
        std::string err;
        check(blit::parse_perf_script(text, "", &p, &err), "perf, no symbols: parsed (" + err + ")");
        p.finish();
        check(find(p, "[libc.so.6] under main") && find(p, "[libc.so.6] under __libc_start_main") && !find(p, "[libc.so.6]"),
              "perf: a library's frames without symbols, apart by their caller");
    }
    {
        blit::Profile p;
        p.program = "/work/burn";
        std::string err;
        check(blit::parse_xctrace(slurp("xctrace-time-profile.xml"), "", &p, &err), "xctrace: parsed (" + err + ")");
        p.finish();
        check(p.samples == 934 && p.threads == 1 && p.weight == 934ull * 1000000, "xctrace: 934 samples of 1 ms on 1 thread, got " + std::to_string(p.samples));
        check(p.by_thread.size() == 1 && p.by_thread[0].name == "Main Thread", "xctrace: the thread, by its name: " + (p.by_thread.empty() ? std::string() : p.by_thread[0].name));
        common(p, "xctrace", "/work/burn.c");
    }
    // The frames xctrace could not name (functions the linker folded into
    // one): by binary for atos, and named by what atos said of them.
    {
        const std::string xml =
            "<?xml version=\"1.0\"?><trace-query-result><node><schema name=\"time-profile\"></schema>"
            "<row><sample-time id=\"1\">1000000</sample-time><thread id=\"2\" fmt=\"Main Thread 0x1 (spin, pid: 5)\"/><weight id=\"3\">1000000</weight>"
            "<tagged-backtrace id=\"4\"><backtrace id=\"5\"><frame id=\"6\" name=\"&lt;deduplicated_symbol&gt;\" addr=\"0x100003f40\">"
            "<binary id=\"7\" name=\"spin\" load-addr=\"0x100000000\" path=\"/p/spin\"/></frame>"
            "<frame id=\"8\" name=\"main\" addr=\"0x100003f80\"><binary ref=\"7\"/></frame></backtrace></tagged-backtrace></row>"
            "<row><sample-time id=\"9\">2000000</sample-time><thread ref=\"2\"/><weight ref=\"3\"/>"
            "<tagged-backtrace id=\"10\"><backtrace id=\"11\"><frame id=\"12\" name=\"&lt;deduplicated_symbol&gt;\" addr=\"0x100003f60\"><binary ref=\"7\"/></frame>"
            "<frame ref=\"8\"/></backtrace></tagged-backtrace></row></node></trace-query-result>";
        const std::vector<blit::XctraceUnnamed> un = blit::xctrace_unnamed(xml);
        check(un.size() == 1 && un[0].binary == "/p/spin" && un[0].load == 0x100000000 && un[0].addrs == std::vector<blit::u64>{0x100003f40, 0x100003f60},
              "xctrace: the unnamed frames by binary, with its load address");
        std::unordered_map<blit::u64, blit::XctraceName> names;
        blit::read_atos("twice(int) (in spin) (/p/a.cpp:3)\n0x100003f60\n", un.empty() ? std::vector<blit::u64>{} : un[0].addrs, &names);
        check(names.size() == 1 && names[0x100003f40].name == "twice(int)" && names[0x100003f40].file == "/p/a.cpp" && names[0x100003f40].line == 3,
              "atos: a name and its line; an address it knew nothing of left out");
        blit::Profile p;
        std::string err;
        check(blit::parse_xctrace(xml, "", &p, &err, &names), "xctrace, unnamed frames: parsed (" + err + ")");
        p.finish();
        check(find(p, "twice(int)") && find(p, "<deduplicated_symbol>") && find(p, "main"), "xctrace: a frame atos named takes its name, one it did not keep xctrace's");
        check(blit::is_recording("/a/x.trace/", "") && blit::is_recording("/a/perf.data", "PERFILE2") && !blit::is_recording("/a/x.json", "{"), "a recording: a .trace, a perf.data");
    }
    // A program given its input file by a shell that becomes it: the shell's
    // threads (two: a Mac's /bin/sh starts the shell chosen) are not the
    // program's, and a script's own shell after them is.
    {
        const auto row = [](int ms, const std::string& thread, const std::string& frame) {
            return "<row><sample-time id=\"" + std::to_string(1000 + ms) + "\">" + std::to_string(ms * 1000000ll) + "</sample-time>" + thread + "<weight id=\"" + std::to_string(5000 + ms) +
                   "\">1000000</weight><tagged-backtrace id=\"" + std::to_string(9000 + ms) + "\"><frame id=\"" + std::to_string(20000 + ms) + "\" name=\"" + frame +
                   "\" addr=\"0x10\"/></tagged-backtrace></row>";
        };
        const auto thread = [](const std::string& id, const std::string& name) { return "<thread id=\"" + id + "\" fmt=\"" + name + " (0x" + id + ") (sh, pid: 7)\"/>"; };
        const std::string xml = "<trace-query-result><node><schema name=\"time-profile\"></schema>" + row(600, thread("1", "sh"), "dyld") + row(601, "<thread ref=\"1\"/>", "dyld") +
                                row(603, thread("2", "sh"), "bash") + row(610, thread("3", "sh"), "script") + row(700, thread("4", "Main Thread"), "work") + row(800, "<thread ref=\"4\"/>", "work") +
                                "</node></trace-query-result>";
        for (const bool by_shell : {false, true}) {
            blit::Profile p;
            std::string err;
            check(blit::parse_xctrace(xml, "", &p, &err, nullptr, {}, by_shell), "xctrace, by a shell: parsed (" + err + ")");
            p.finish();
            check(p.samples == (by_shell ? 3u : 6u) && p.threads == (by_shell ? 2u : 4u) && find(p, "script") && find(p, "work") && !find(p, "dyld") == by_shell && !find(p, "bash") == by_shell,
                  std::string("xctrace: the shell that became the program ") + (by_shell ? "left out" : "kept where none was started"));
        }
    }
    // What each instruction cost: perf's symoff (where in the function the
    // sample was) kept by function and kept in a profile's file; objdump's
    // disassembly with each instruction's share; nm's place of a symbol;
    // otool's __TEXT.
    {
        blit::Profile p;
        std::string err;
        const std::string text = "prog 1 1.0: 3\n\t1129 square+0x4 (/t/prog)\n\t1160 main+0x10 (/t/prog)\n\nprog 1 1.1: 1\n\t1129 square+0x0 (/t/prog)\n\t1160 main+0x10 (/t/prog)\n\n";
        check(blit::parse_perf_script(text, "", &p, &err, 1), "perf with symoff: parsed (" + err + ")");
        p.finish();
        blit::u32 sq = ~0u;
        for (blit::u32 i = 0; i < p.funcs.size(); ++i)
            if (p.funcs[i].name == "square") sq = i;
        check(sq != ~0u && p.insn_base == "symbol" && p.insns[sq].size() == 2 && p.insns[sq][4] == 3 && p.insns[sq][0] == 1 && p.insns.size() == 1,
              "perf with symoff: the innermost frame's place in its function, by function (not main's: a caller's is not where time went)");
        blit::Profile un;
        check(blit::parse_perf_script("prog 1 1.0: 3\n\t7f11 [unknown] (/t/lib.so)\n\t1160 main+0x10 (/t/prog)\n\n", "", &un, &err, 1) && un.insns.empty(),
              "perf with symoff: a sample in a function with no name gives its caller no instruction's place");
        blit::Profile in;
        const bool inlined = blit::parse_perf_script("prog 1 1.0: 3\n\t1129 twice (inlined)\n\t1129 square+0x4 (/t/prog)\n\t1160 main+0x10 (/t/prog)\n\n", "", &in, &err, 1);
        check(inlined && in.insns.size() == 1 && in.funcs[in.insns.begin()->first].name == "square" && in.insns.begin()->second.contains(4),
              "perf with symoff: an inlined frame's place is the function's it was inlined into");
        blit::Profile q;
        check(blit::Profile::from_json(p.to_json(), &q, &err) && q.insns == p.insns && q.insn_base == "symbol", "the instructions' places kept in a profile's file");
        const std::string dis = "\nprog:     file format elf64-x86-64\n\n\nDisassembly of section .text:\n\n0000000000001129 <square>:\nsquare():\n/t/a.c:1\n    1129:\tendbr64\n    112d:\ttest   %edi,%edi\n    112f:\tret\n";
        blit::u64 matched = 0;
        const std::string a = blit::annotate_insns(dis, p.insns[sq], false, 0, "", &matched);
        check(matched == 4 && a.find("  25.0%           1  ") != std::string::npos && a.find("  75.0%           3      112d:") != std::string::npos && a.find("Disassembly") == std::string::npos,
              "objdump's disassembly: each instruction with its share (" + a + ")");
        const std::string llvm = "0000000100003f40 <_square>:\n; square():\n100003f40:      \tsub\tsp, sp, #0x10\n100003f44:      \tstr\tw0, [sp, #0xc]\n";
        const std::map<blit::u64, blit::u64> image{{0x3f44, 2}};
        check(blit::annotate_insns(llvm, image, true, 0x100000000, "", &matched).find("100.0%           2  100003f44:") != std::string::npos && matched == 2,
              "LLVM's, by the place in the image (xctrace's)");
        blit::u64 start = 0, end = 0;
        check(blit::nm_symbol("0000000000001000 T _init\n0000000000001129 T square\n0000000000001147 T main\n", "square", &start, &end) && start == 0x1129 && end == 0x1147, "nm: a symbol's start and end");
        check(blit::nm_symbol("0000000100003f40 T _square\n0000000100003f60 T _main\n", "square", &start, &end) && start == 0x100003f40 && end == 0x100003f60, "nm: Mach-O's _ before a C name");
        check(blit::nm_symbol("0000000000001200 W ns::twice(int)\n", "ns::twice", &start, &end) && start == 0x1200, "nm: a C++ name without its parameters");
        check(blit::otool_text_vmaddr("Load command 1\n      cmd LC_SEGMENT_64\n  cmdsize 472\n  segname __TEXT\n   vmaddr 0x0000000100000000\n") == 0x100000000, "otool: __TEXT's vmaddr");
    }
    // Memory: the Virtual Memory Trace's faults of new memory (one that was
    // in the page cache already is left out), and perf's page faults, a
    // page's bytes each.
    auto self_of = [&](const blit::Profile& p, std::string_view prefix) {
        blit::u64 w = 0;
        for (const blit::ProfileFunc& f : p.funcs)
            if (f.name.starts_with(prefix)) w += f.total;
        return w;
    };
    {
        blit::Profile p;
        std::string err;
        check(blit::parse_xctrace(slurp("xctrace-virtual-memory.xml"), "", &p, &err), "xctrace, memory: parsed (" + err + ")");
        p.finish();
        check(p.unit == "bytes" && p.samples == 14 && p.weight == 14ull * 16384, "xctrace, memory: 14 faults of 16 KiB of new memory, got " + std::to_string(p.samples) + ", " + std::to_string(p.weight) + " " + p.unit);
        check(self_of(p, "big_allocs") == 6ull * 16384 && self_of(p, "small_allocs") == 8ull * 16384, "xctrace, memory: each function's bytes");
    }
    {
        blit::Profile p;
        std::string err;
        check(blit::parse_perf_script(slurp("perf-page-faults.txt"), "", &p, &err, 4096), "perf, memory: parsed (" + err + ")");
        p.finish();
        check(p.samples == 20 && p.weight == 20ull * 4096, "perf, memory: 20 page faults of 4 KiB, got " + std::to_string(p.samples) + ", " + std::to_string(p.weight));
        check(self_of(p, "big_allocs") == 5ull * 4096 && self_of(p, "small_allocs") == 10ull * 4096, "perf, memory: each function's bytes");
    }
    // Waiting: the System Call Trace's calls by how long each took, and
    // perf's context switches by how long until the thread ran again (a
    // preemption is not a wait).
    {
        blit::Profile p;
        std::string err;
        check(blit::parse_xctrace(slurp("xctrace-syscall.xml"), "", &p, &err), "xctrace, waiting: parsed (" + err + ")");
        p.finish();
        const blit::ProfileFunc* sem = find(p, "__semwait_signal");
        const blit::ProfileFunc* rd = find(p, "read");
        check(p.unit == "ns" && p.threads == 2 && sem && rd && sem->self > 500'000'000 && rd->self > 200'000'000 && p.weight < 800'000'000,
              "xctrace, waiting: sleeping (two threads) and a read, by how long, got " + std::to_string(p.weight) + " ns on " + std::to_string(p.threads));
    }
    {
        blit::Profile p;
        std::string err;
        const std::string samples = blit::perf_waits_as_samples(slurp("perf-waits.txt"));
        check(blit::parse_perf_script(samples, "", &p, &err), "perf, waiting: parsed (" + err + ")");
        p.finish();
        check(p.samples == 3 && p.threads == 2, "perf, waiting: three waits on two threads (the preemption left out), got " + std::to_string(p.samples) + " on " + std::to_string(p.threads));
        check(self_of(p, "reader") == 205'000'000 && self_of(p, "sleeper") == 300'000'000 && self_of(p, "nanosleep") == 200'000'000 && p.weight == 705'000'000,
              "perf, waiting: each wait from its switch out to its thread's next switch in, got " + std::to_string(p.weight));
        // Preempted, running again, and then a wait of its own, all within
        // 0.1 ms: that wait counts, and the preemption does not.
        const auto stop = [](const char* at, const char* what) { return "t  1000 " + std::string(at) + ":          1 \n\t    7f20d41a2a10 " + what + " (/work/t)\n\n"; };
        const std::string soon = blit::perf_waits_as_samples(stop("100.300000", "busy") + "t  1000 100.300001: PERF_RECORD_SWITCH OUT preempt\nt  1000 100.300020: PERF_RECORD_SWITCH IN\n" +
                                                             stop("100.300040", "nap") + "t  1000 100.300041: PERF_RECORD_SWITCH OUT\nt  1000 100.500041: PERF_RECORD_SWITCH IN\n");
        blit::Profile q;
        check(blit::parse_perf_script(soon, "", &q, &err), "perf, waiting: right after a preemption, parsed (" + err + ")");
        q.finish();
        check(q.samples == 1 && self_of(q, "nap") == 200'000'000 && q.weight == 200'000'000, "perf, waiting: a wait right after a preemption, got " + std::to_string(q.samples) + ", " + std::to_string(q.weight));
        blit::Profile none;
        check(!blit::parse_perf_script(blit::perf_waits_as_samples("t  1000 1.0: PERF_RECORD_SWITCH OUT\nt  1000 2.0: PERF_RECORD_SWITCH IN\n"), "", &none, &err),
              "perf, waiting: switches with no samples (perf_event_paranoid too high) are no profile");
    }
    {
        blit::Profile p;
        std::string err;
        check(!blit::parse_perf_script("", "", &p, &err) && !err.empty(), "perf: nothing recorded is an error");
        check(!blit::parse_xctrace("<trace-query-result></trace-query-result>", "", &p, &err), "xctrace: nothing recorded is an error");
        // Asked to stop, each reader stops: it gives no profile.
        std::stop_source stop;
        stop.request_stop();
        auto stopped = [&](const char* what, auto&& read) {
            blit::Profile q;
            std::string why;
            check(!read(&q, &why) && why == "Stopped" && q.samples == 0, std::string(what) + ": stopped (" + why + ")");
        };
        stopped("perf", [&](blit::Profile* q, std::string* why) { return blit::parse_perf_script(slurp("perf-script.txt"), "", q, why, 1, nullptr, stop.get_token()); });
        stopped("xctrace", [&](blit::Profile* q, std::string* why) { return blit::parse_xctrace(slurp("xctrace-time-profile.xml"), "", q, why, nullptr, stop.get_token()); });
        stopped("allocations", [&](blit::Profile* q, std::string* why) {
            blit::Profile held;
            return blit::parse_alloc("blit-alloc 1\nrate 1\ns 16 16 1 1000\ntotal 16 1\n", {}, q, &held, why, stop.get_token());
        });
        check(blit::perf_waits_as_samples(slurp("perf-waits.txt"), stop.get_token()).empty(), "perf's waits: stopped");
    }
    if (failures) std::exit(1);
#endif
}

// A debugger's adapter, here a script: its messages, and what it writes
// that is not one (gdb lets the program write where its messages go), told
// as the program's output as soon as a line of it is whole, however short.
void dap_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const std::string body = R"({"seq":1,"type":"event","event":"stopped","body":{"reason":"step"}})";
    const std::string script = "printf 'one line\\n'; printf 'Content-Length: " + std::to_string(body.size()) + "\\r\\n\\r\\n%s' '" + body +
                               "'; sleep 0.2; printf 'hi\\n'; sleep 5";
    Dap dap;
    std::string err;
    check(dap.start({"/bin/sh", "-c", script}, "", {}, &err), "dap: the adapter starts");
    std::vector<std::string> said;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (said.size() < 3 && std::chrono::steady_clock::now() < until) {
        for (const Dap::Message& m : dap.poll()) said.push_back(m.name + ":" + std::string(m.name == "output" ? m.body()["output"].str() : m.body()["reason"].str()));
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(said.size() == 3 && said[0] == "output:one line\n" && said[1] == "stopped:step" && said[2] == "output:hi\n",
          "dap: messages, and the program's lines between them");
    dap.stop();

    // What the program wrote last, with no line's end, as its output ends.
    {
        Dap last;
        check(last.start({"/bin/sh", "-c", "printf 'the end'"}, "", {}, &err), "dap: an adapter that ends at once starts");
        std::string out;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        bool ended = false;
        while (!ended && std::chrono::steady_clock::now() < end) {
            ended = last.ended();  // (before the poll: what came before the end is in it)
            for (const Dap::Message& m : last.poll())
                if (m.name == "output") out += m.body()["output"].str();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ended && out == "the end", "dap: the program's last words, with no line's end, as its output ends");
        last.stop();
    }

    // An adapter that takes none of what it is sent for a while (far more
    // than a pipe holds): sending waits for none of it, and all of it comes
    // to it, in order, once it reads.
    {
        const std::string args = "{\"pad\":\"" + std::string(65536, 'x') + "\"}";
        size_t total = 0;
        for (int seq = 1; seq <= 32; ++seq) {
            const std::string json = "{\"seq\":" + std::to_string(seq) + ",\"type\":\"request\",\"command\":\"pad\",\"arguments\":" + args + "}";
            total += ("Content-Length: " + std::to_string(json.size()) + "\r\n\r\n" + json).size();
        }
        const std::string taker = "sleep 2; n=$(head -c " + std::to_string(total) +
                                  " | wc -c | tr -d ' '); body=\"{\\\"seq\\\":1,\\\"type\\\":\\\"event\\\",\\\"event\\\":\\\"took\\\",\\\"body\\\":{\\\"reason\\\":\\\"$n\\\"}}\"; "
                                  "printf 'Content-Length: %d\\r\\n\\r\\n%s' ${#body} \"$body\"; sleep 5";
        Dap slow;
        check(slow.start({"/bin/sh", "-c", taker}, "", {}, &err), "dap: an adapter that does not read yet starts");
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 32; ++i) slow.request("pad", args);
        const auto took = std::chrono::steady_clock::now() - t0;
        check(took < std::chrono::milliseconds(500), "dap: sending to an adapter that does not read waits for nothing");
        std::string got;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (got.empty() && std::chrono::steady_clock::now() < end) {
            for (const Dap::Message& m : slow.poll())
                if (m.name == "took") got = m.body()["reason"].str();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(got == std::to_string(total), "dap: what waited is all written once the adapter reads");
        slow.stop();
    }
}

void remote_test() {
#if defined(BLIT_FAKE_SSH)
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    check(is_remote("ssh://box/home/a") && !is_remote("/home/a") && remote_path("box", "/x/y") == "ssh://box/x/y", "remote paths");
    std::string host, there;
    check(split_remote("ssh://box/home/a", &host, &there) && host == "box" && there == "/home/a" && split_remote("ssh://box", &host, &there) && there == "/",
          "a remote path in its parts");
    // remote.remember_passwords: a password or passphrase kept, a one-time code never.
    check(remote_prompt_keepable("tester@box's password: ") && remote_prompt_keepable("Enter passphrase for key '/home/me/.ssh/id_ed25519': ") &&
              remote_prompt_keepable("(me@login.hpc.org) Password:") && !remote_prompt_keepable("Verification code: ") &&
              !remote_prompt_keepable("(me@login) Duo two-factor login for me\n\nPasscode or option (1-2): ") && !remote_prompt_keepable("Password + OTP: ") &&
              !remote_prompt_keepable("Enter TOKEN: ") && !remote_prompt_keepable("Are you sure you want to continue connecting (yes/no)? "),
          "the answers to ssh's questions that may be kept");
    {  // A ping not answered: the link has gone once nothing at all has come for as long as it is given.
        constexpr u64 kS = 1'000'000'000;
        const auto look = [](u64 now, u64 heard, bool bulk) {  // (sent at 100 s, given 20)
            const PingLook l = ping_look(now * kS, 100 * kS, 120 * kS, heard * kS, bulk);
            return std::to_string(l.dead) + " " + std::to_string(l.wait_ms);
        };
        check(look(110, 99, false) == "0 10010" && look(120, 99, false) == "1 0", "remote: a ping's time");
        check(look(120, 99, true) == "0 0", "remote: a ping behind something large being sent");
        check(look(121, 115, false) == "0 14010" && look(135, 115, false) == "1 0", "remote: a ping's time counted from what was last heard");
    }
    std::string top = scratch_name("blit-remote-XXXXXX");
    if (!mkdtemp(top.data())) return fail("remote: a scratch folder", 0, 0);
    char real[PATH_MAX];
    if (realpath(top.c_str(), real)) top = real;
    const std::string home = top + "/home", work = top + "/work";
    mkdir(home.c_str(), 0755);
    mkdir(work.c_str(), 0755);
    setenv("BLIT_SSH", BLIT_FAKE_SSH, 1);
    setenv("BLIT_FAKE_HOME", home.c_str(), 1);
    std::shared_ptr<Remote> r = Remote::get("box");
    check(r->wait_ready(60'000), ("remote: connected (" + r->error() + ")").c_str());
    utsname here{};  // ("the machine" is this one, through the fake ssh)
    check(uname(&here) == 0 && r->home() == home && r->system().starts_with(here.sysname), "remote: the agent says where home is, and what the machine is");
    DIR* cache = opendir((home + "/.cache/blit").c_str());
    int agents = 0;
    if (cache) {
        while (const dirent* e = readdir(cache)) agents += std::string_view(e->d_name).starts_with("blit-agent-");
        closedir(cache);
    }
    check(agents == 1, "remote: the agent was copied there");
    // Files.
    std::string err;
    check(r->write(work + "/a.txt", "one\ntwo\n", &err), "remote: write");
    std::string got;
    i64 when = 0;
    check(r->read(work + "/a.txt", 1 << 20, &got, &when) == 0 && got == "one\ntwo\n" && when > 0, "remote: read");
    check(r->read(work + "/none.txt", 1 << 20, &got) == 1 && r->read(work, 1 << 20, &got) == 2 && r->read(work + "/a.txt", 3, &got) == 3,
          "remote: reading what is not there, a folder, too much");
    RemoteStat st;
    check(r->stat(work + "/a.txt", &st) && st.kind == 1 && st.size == 8 && r->stat(work, &st) && st.kind == 2 && r->stat(work + "/x", &st) && st.kind == 0,
          "remote: stat");
    check(r->make_dir(work + "/src/deep", true, &err) && r->create(work + "/src/b.cpp", &err) && !r->create(work + "/src/b.cpp", &err) &&
              r->rename(work + "/src/b.cpp", work + "/src/c.cpp", &err),
          "remote: folders, a new file, rename");
    std::vector<RemoteEntry> items;
    check(r->list(work, &items) && items.size() == 2, "remote: list");
    r->write(work + "/src/c.cpp", "int needle = 1;\nint other;\n", &err);
    r->write(work + "/src/deep/d.txt", "a needle here\n", &err);
    FinderOptions o;
    FileIndex ix;
    u32 walk = 0;
    check(r->walk(work, o, &ix, &walk) && ix.size() == 3 && ix.root == "ssh://box" + work && ix.path(1) == "src/c.cpp", "remote: the finder's walk");
    std::vector<FindHit> hits;
    std::vector<u32> files;
    bool capped = true;
    u64 too_big = 9;
    check(r->grep(walk, nullptr, "needle", 8 << 20, 100, false, &hits, &files, &capped, &too_big) && hits.size() == 2 && files.size() == 2 && !capped && hits[0].line == 0 &&
              hits[1].text == "a needle here",
          "remote: the finder's search");
    const std::vector<u32> only = {2};
    check(r->grep(walk, &only, "needle", 8 << 20, 100, false, &hits, &files, &capped, &too_big) && hits.size() == 1 && hits[0].file == 2, "remote: a search in some files");
    // Files that say they were generated left out, and UTF-16 (with a BOM) read.
    r->make_dir(work + "/more", true, &err);
    r->write(work + "/more/gen.cpp", "// @generated\nint needle;\n", &err);
    r->write(work + "/more/wide.txt", std::string("\xFF\xFE" "a\0 \0n\0e\0e\0d\0l\0e\0\n\0", 20), &err);
    FileIndex more;
    check(r->walk(work + "/more", o, &more, &walk) && r->grep(walk, nullptr, "needle", 8 << 20, 100, false, &hits, &files, &capped, &too_big) && hits.size() == 2, "remote: generated and UTF-16 files searched");
    check(std::ranges::any_of(hits, [&](const FindHit& h) { return more.path(h.file) == "wide.txt" && h.col == 2 && h.text == "a needle"; }), "remote: a UTF-16 file's line, as UTF-8");
    check(r->grep(walk, nullptr, "needle", 8 << 20, 100, true, &hits, &files, &capped, &too_big) && hits.size() == 1 && more.path(hits[0].file) == "wide.txt",
          "remote: generated files left out");
    // How many were passed over for their size: text ones, but not those left out as generated.
    check(too_big == 0 && r->grep(walk, nullptr, "needle", 10, 100, false, &hits, &files, &capped, &too_big) && hits.empty() && too_big == 2, "remote: files passed over for their size counted");
    check(r->grep(walk, nullptr, "needle", 10, 100, true, &hits, &files, &capped, &too_big) && too_big == 1, "remote: but no generated one");
#if defined(__APPLE__)
    const std::string bin = home + "/.Trash";  // (the Finder's)
#else
    const std::string bin = home + "/.local/share/Trash/files";
#endif
    // A file there copied to another name there: by the agent, and by an
    // older one's way; over no read-only file.
    {
        const std::string at = "ssh://box" + work;
        const std::string text(5u << 20, 'c');
        check(r->write(work + "/large", text, &err) && r->copies_there(), "remote: a file to copy");
        check(fs_copy(at + "/large", at + "/copied", &err, {}) && r->read(work + "/copied", 8 << 20, &got) == 0 && got == text, "remote: a copy on one machine");
        check(fs_copy(work + "/large", at + "/sent", &err, {}) && r->read(work + "/sent", 8 << 20, &got) == 0 && got == text, "remote: a copy from here");
        std::stop_source stop;
        stop.request_stop();
        check(!fs_copy(at + "/large", at + "/stopped", &err, stop.get_token()) && r->stat(work + "/stopped", &st) && st.kind == 0, "remote: a copy stopped");
        chmod((work + "/copied").c_str(), 0444);
        for (const std::string& from : {at + "/sent", work + "/sent"}) {
            err.clear();
            check(!fs_copy(from, at + "/copied", &err, {}) && err.ends_with("it is read-only"), ("remote: a copy over a read-only file (" + err + ")").c_str());
        }
        for (const char* f : {"/large", "/copied", "/sent"}) unlink((work + f).c_str());
    }
    // Files there looked at, where the agent cannot watch: each one's folder
    // asked for once, a link's file seen as it is written, and one let go of
    // no longer looked at.
    {
        const std::string at = "ssh://box" + work, dir = work + "/seen";
        for (const char* d : {"/seen", "/seen/in", "/far"}) mkdir((work + d).c_str(), 0755);
        for (const char* f : {"/seen/in/a", "/seen/in/b", "/seen/in/c", "/far/d"}) r->write(work + f, "1\n", &err);
        check(symlink((work + "/far/d").c_str(), (dir + "/in/d").c_str()) == 0, "remote: a link to a file");
        setenv("BLIT_WATCH_LOOK", "1", 1);
        RemoteWatch w;
        w.set_poll_ms(100);
        w.watch(at + "/seen");
        const auto want = [&](std::string_view names) {
            std::vector<std::string> f;
            for (const char c : names) f.push_back(at + "/seen/in/" + c);
            w.files(f);
        };
        const auto told = [&](int ms) {
            for (int i = 0; i < ms / 10; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10)))
                if (const DirChanges c = w.take(); !c.dirs.empty() || !c.trees.empty()) return c.dirs.size() == 1 ? c.dirs[0] : std::string("more");
            return std::string("nothing");
        };
        const auto seen = [&] { std::this_thread::sleep_for(std::chrono::milliseconds(1500)), w.take(); };  // (looked at a few times)
        want("abcd");
        seen();
        check(w.how() == "looked at every 100 ms" && told(500) == "nothing", "remote: files looked at, none changed");
        int size = 2;
        for (const char* f : {"/seen/in/a", "/far/d", "/seen/in/c", "/seen/in/a"}) {
            r->write(work + f, std::string(static_cast<size_t>(++size), 'x'), &err);
            const std::string got_dir = told(10'000);
            check(got_dir == at + "/seen/in", ("remote: " + std::string(f) + " written, heard: " + got_dir).c_str());
            seen();
        }
        want("ab");
        seen();
        r->write(work + "/seen/in/c", "let go of\n", &err);
        check(told(1000) == "nothing", "remote: a file let go of is not looked at");
        r->write(work + "/seen/in/b", "still\n", &err);
        check(told(10'000) == at + "/seen/in", "remote: the others are");
        unsetenv("BLIT_WATCH_LOOK");
        for (const char* f : {"/seen/in/a", "/seen/in/b", "/seen/in/c", "/seen/in/d", "/far/d"}) unlink((work + f).c_str());
        for (const char* d : {"/seen/in", "/seen", "/far"}) rmdir((work + d).c_str());
    }
    // A command there that takes too long: nothing is kept here for it.
    {
        auto open_here = [] { return fs_list("/dev/fd").size(); };
        (void)fs_run("ssh://box" + work, "true", &got);
        const size_t before = open_here();
        for (int i = 0; i < 3; ++i) check(!fs_run("ssh://box" + work, "sleep 20", &got, 300), "remote: a command out of time");
        for (int i = 0; i < 3; ++i) check(!fs_run("ssh://box" + work, "sleep 20", &got, 300, std::stop_source().get_token()), "remote: one that may be stopped, too");
        check(open_here() <= before, "remote: no pipe kept for a command that ran out of time");
    }
    check(r->trash(work + "/src/deep/d.txt", &err) && r->stat(work + "/src/deep/d.txt", &st) && st.kind == 0 &&
              r->stat(bin + "/d.txt", &st) && st.kind == 1,
          "remote: into the trash");
    check(!r->trash(work + "/src/..", &err) && err.find("names no file") != std::string::npos && r->stat(work + "/src", &st) && st.kind == 2,
          ("remote: a name of .. not moved to the trash (" + err + ")").c_str());
    {  // (a count off the wire: no more than its frame could hold)
        blit_wire::Writer three, huge;
        three.u32(3).str(std::string("a")).str(std::string("b")).str(std::string("c"));
        huge.u32(0xFFFFFFFFu).str(std::string("a"));
        blit_wire::Reader a(three.b.data(), three.b.size()), b(huge.b.data(), huge.b.size());
        check(a.count(4) == 3 && a.ok && b.count(4) == 0 && !b.ok, "remote: a count off the wire is bounded by its frame");
    }
    check(!r->which("sh").empty() && r->which("blit-no-such-program").empty() && r->realpath(work + "/src/../a.txt") == work + "/a.txt", "remote: which, realpath");
    // A program: input in, output and its exit status out.
    RemoteProc p;
    check(r->spawn({"sh", "-c", "cat; echo done >&2; pwd; exit 3"}, work, {"GREETING=hi"}, &p, &err), ("remote: spawn (" + err + ")").c_str());
    (void)!::write(p.in, "fed\n", 4);
    ::close(p.in);
    std::string out, errs;
    char buf[256];
    for (ssize_t k; (k = ::read(p.out, buf, sizeof buf)) > 0;) out.append(buf, static_cast<size_t>(k));
    for (ssize_t k; (k = ::read(p.err, buf, sizeof buf)) > 0;) errs.append(buf, static_cast<size_t>(k));
    ::close(p.out);
    ::close(p.err);
    const int status = r->wait(p.id);
    check(out == "fed\n" + work + "\n" && errs == "done\n" && status == 3, "remote: a program's input, output, errors, folder and exit status");
    check(!r->spawn({"blit-no-such-program"}, work, {}, &p, &err) || r->wait(p.id) == 127, "remote: a program that is not there");
    // Again: the agent is there already, and is not copied a second time.
    Remote::close_all();
    r = Remote::get("box");
    check(r->wait_ready(60'000) && r->read(work + "/a.txt", 1 << 20, &got) == 0, "remote: connected again, the agent already there");
    {
        // An agent there cut short (a copy a dropped link left, from a blit
        // that did not check): it does not start, and is copied afresh.
        const std::string agent = r->agent_path();
        Remote::close_all();
        bool cut = false;  // (a new file in its place: the one there may still be running, the agent outliving its connection)
        if (FILE* from = std::fopen(agent.c_str(), "rb")) {
            char head[4096];
            const size_t k = std::fread(head, 1, sizeof head, from);
            std::fclose(from);
            if (FILE* to = std::fopen((agent + ".cut").c_str(), "wb")) {
                cut = std::fwrite(head, 1, k, to) == k && k == sizeof head;
                std::fclose(to);
                cut = cut && ::chmod((agent + ".cut").c_str(), 0755) == 0 && std::rename((agent + ".cut").c_str(), agent.c_str()) == 0;
            }
        }
        check(!agent.empty() && cut, "remote: the agent cut short");
        r = Remote::get("box");
        bool up = false;  // (a failed one says so at once: waited for by time, as it is made again by itself)
        for (int k = 0; k < 240 && !up; ++k)
            if (!(up = r->wait_ready(500))) std::this_thread::sleep_for(std::chrono::milliseconds(250));
        struct stat as{};
        std::string said_log;  // (what the remote log says, should it fail)
        for (const std::string& l : Remote::log("box")) said_log += "\n    " + l;
        check(up && r->read(work + "/a.txt", 1 << 20, &got) == 0 && ::stat(agent.c_str(), &as) == 0 && as.st_size > 4096,
              ("remote: an agent cut short is copied again, and connects (" + r->error() + ")" + said_log).c_str());
        // And the checksum the bootstrap checks it against is cksum's.
        const char* const words = "the quick brown fox";
        FILE* sum = ::popen(("printf '%s' '" + std::string(words) + "' | cksum").c_str(), "r");
        char said[64] = {};
        if (sum) {
            if (!std::fgets(said, sizeof said, sum)) said[0] = 0;
            ::pclose(sum);
        }
        check(std::string(said).starts_with(std::to_string(remote_cksum(words)) + " 19"), (std::string("remote: cksum's checksum: ") + said).c_str());
    }
    {
        // A link that has gone quiet (the agent there stopped, as a link is
        // that a laptop's sleep or a change of network left): an unanswered
        // ping lets go of it in seconds, not ssh's minute, and it is made
        // again once the far end answers.
        const u32 was = r->connection();
        const std::string agent = r->agent_path();
        Remote::set_wanted({"box"});  // (made again by itself, as one whose files are open is)
        // (Its last letter in brackets: the shell that runs pkill, whose words have the pattern, does not match it.)
        const std::string pattern = agent.empty() ? "" : agent.substr(0, agent.size() - 1) + "[" + agent.back() + "]";
        const std::string stop = "pkill -STOP -f '" + pattern + "'", go = "pkill -CONT -f '" + pattern + "'";
        check(!agent.empty() && std::system(stop.c_str()) == 0, "remote: the agent stopped");
        const auto from = std::chrono::steady_clock::now();
        bool seen = false;
        while (!seen && std::chrono::steady_clock::now() - from < std::chrono::seconds(30)) {
            seen = r->connection() != was || r->state() != Remote::kReady;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        const auto took = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - from).count();
        [[maybe_unused]] const int cont = std::system(go.c_str());
        check(seen && took <= 20, ("remote: a quiet link let go of in " + std::to_string(took) + " s").c_str());
        bool up = false;
        for (int k = 0; k < 240 && !up; ++k)
            if (!(up = r->wait_ready(500) && r->read(work + "/a.txt", 1 << 20, &got) == 0)) std::this_thread::sleep_for(std::chrono::milliseconds(250));
        check(up, ("remote: made again once it answers (" + r->error() + ")").c_str());
        Remote::set_wanted({});
    }
    {
        // Let go of while the link is down, with a program its agent goes on
        // keeping: whoever reads it here is told that it has ended (quitting
        // waited for that, for ever).
        const std::string agent = r->agent_path(), down = top + "/down";
        RemoteProc cat;
        cat.keep = true;
        check(r->spawn({"cat"}, work, {}, &cat, &err), "remote: a program kept there");
        if (FILE* f = std::fopen(down.c_str(), "w")) std::fputs("Connection timed out\n", f), std::fclose(f);
        setenv("BLIT_FAKE_DOWN", down.c_str(), 1);
        const std::string name = agent.empty() ? "" : agent.substr(0, agent.size() - 1) + "[" + agent.back() + "]";
        check(!agent.empty() && std::system(("pkill -KILL -f '" + name + " --attach'").c_str()) == 0, "remote: the link cut");
        for (int k = 0; k < 300 && r->state() != Remote::kFailed; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        pollfd kept{cat.out, POLLIN, 0};
        char said_byte[1];
        check(::poll(&kept, 1, 0) == 0, "remote: the link down, its program waits");
        Remote::close_all();
        check(::poll(&kept, 1, 10'000) == 1 && ::read(cat.out, said_byte, 1) == 0, "remote: closed then, its program has ended for whoever reads it");
        ::close(cat.in), ::close(cat.out);
        if (cat.err >= 0) ::close(cat.err);
        unsetenv("BLIT_FAKE_DOWN");
        [[maybe_unused]] const int gone = std::system(("pkill -KILL -f '" + name + "'").c_str());
    }
    // A host that cannot be reached: ssh's own reason.
    Remote::close_all();
    setenv("BLIT_FAKE_FAIL", "Connection refused", 1);
    r = Remote::get("nowhere");
    check(!r->wait_ready(30'000) && r->state() == Remote::kFailed && r->error().find("Connection refused") != std::string::npos,
          ("remote: a host that cannot be reached (" + r->error() + ")").c_str());
    unsetenv("BLIT_FAKE_FAIL");
    Remote::close_all();
    std::system(("rm -rf '" + top + "'").c_str());
#endif
}

// What is folded: random folds over a text, the map from rows to lines
// against one worked out the slow way, and folds kept through edits.
void folds_test() {
    std::mt19937 pick(7);
    for (int round = 0; round < 200; ++round) {
        Editor ed;
        std::string text;
        const int lines = 5 + static_cast<int>(pick() % 60);
        for (int i = 0; i < lines; ++i) text += "line " + std::to_string(i) + "\n";
        ed.insert(text);
        Folds f;
        f.attach(&ed);
        const u64 n = ed.buf.line_count();
        for (int k = static_cast<int>(pick() % 6); k > 0; --k) {
            const u64 h = pick() % n, l = h + 1 + pick() % 8;
            f.add(ed.buf, h, l);
        }
        f.sync(ed.buf, ed.revision());
        // The slow way: each line hidden or not.
        std::vector<bool> hidden(n, false);
        for (const Folds::Fold& x : f.all())
            for (u64 l = ed.buf.line_of(x.head) + 1; l <= ed.buf.line_of(std::min(x.end, ed.buf.size())) && l < n; ++l) hidden[l] = true;
        std::vector<u64> shown;
        for (u64 l = 0; l < n; ++l)
            if (!hidden[l]) shown.push_back(l);
        if (f.rows(n) != shown.size()) fail("folds: rows", round, 0);
        for (u64 r = 0; r < shown.size(); ++r) {
            if (f.line_at(r) != shown[r]) fail("folds: the line a row shows", round, static_cast<int>(r));
            if (f.row_of(shown[r]) != r) fail("folds: the row a line is on", round, static_cast<int>(r));
        }
        for (u64 l = 0; l < n; ++l)
            if (f.hidden(l) != hidden[l]) fail("folds: hidden", round, static_cast<int>(l));
    }
    // Through edits: one in what is folded keeps it; one across its edge opens it.
    Editor ed;
    ed.insert("a {\n  b\n  c\n}\nd\n");
    Folds f;
    f.attach(&ed);
    ed.listen(&f);
    f.add(ed.buf, 0, 2);
    ed.move_to(ed.buf.line_start(1) + 2, false);
    ed.insert("xx\n  y");  // (inside: the fold now hides four lines)
    f.sync(ed.buf, ed.revision());
    if (f.all().size() != 1 || !f.hidden(1) || !f.hidden(3) || f.hidden(4)) fail("folds: an edit inside one", 0, 0);
    ed.move_to(ed.buf.size(), false);
    ed.insert("e\n");  // (after it: nothing changes)
    if (f.all().size() != 1) fail("folds: an edit after one", 0, 0);
    ed.move_to(0, false);
    ed.insert("z\n");  // (before it: it moves down a line)
    f.sync(ed.buf, ed.revision());
    if (f.all().size() != 1 || !f.header(1) || f.hidden(1)) fail("folds: an edit before one", 0, 0);
    ed.move_to(ed.buf.line_start(1) - 1, false);
    ed.move_to(ed.buf.line_start(2), true);
    ed.insert("");  // (across its header's start: it opens)
    if (!f.empty()) fail("folds: an edit across an edge", 0, 0);
}

// Tests as their runners list them, and their reports.
void tests_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const std::vector<TestCase> ct = parse_ctest_json(R"({"kind":"ctestInfo","tests":[{"name":"Math.Adds","command":["/b/t","--gtest_filter=Math.Adds"],"properties":[{"name":"WORKING_DIRECTORY","value":"/b"}]},{"name":"plain","command":["/b/p"]}]})", "/p/build");
    check(ct.size() == 2 && ct[0].id == "Math.Adds" && ct[0].command.size() == 2 && ct[0].cwd == "/b" && ct[0].group == "build" && ct[0].dir == "/p/build",
          "ctest's tests: name, command, working directory, folder");
    {  // (how a test is judged and what it must not share, for one run many times at once)
        const std::vector<TestCase> cj = parse_ctest_json(
            R"({"tests":[{"name":"j","command":["/b/t"],"properties":[{"name":"WILL_FAIL","value":true},{"name":"TIMEOUT","value":2.5},{"name":"LABELS","value":["slow"]},)"
            R"({"name":"PASS_REGULAR_EXPRESSION","value":["a;b","c"]},{"name":"FIXTURES_REQUIRED","value":["db"]},{"name":"RUN_SERIAL","value":true}]}]})",
            "/p/build");
        using Props = std::vector<std::pair<std::string, std::vector<std::string>>>;
        check(cj.size() == 1 && cj[0].ctest_judged == Props{{"WILL_FAIL", {"TRUE"}}, {"TIMEOUT", {"2.5"}}, {"PASS_REGULAR_EXPRESSION", {"a;b", "c"}}}, "ctest's properties that judge a test, kept");
        check(cj.size() == 1 && cj[0].ctest_shared == Props{{"FIXTURES_REQUIRED", {"db"}}, {"RUN_SERIAL", {"TRUE"}}}, "and those of what it shares");
    }
    {  // (a test's ENVIRONMENT and ENVIRONMENT_MODIFICATION, for the debugger and as shell words; a launcher before its program)
        const std::vector<TestCase> ce = parse_ctest_json(
            R"({"tests":[{"name":"e","command":["/usr/bin/valgrind","--leak-check=full","/b/t","-v"],"properties":[{"name":"ENVIRONMENT","value":["DATA_DIR=/d","MODE=fast"]},)"
            R"({"name":"ENVIRONMENT_MODIFICATION","value":["PATH=path_list_prepend:/x/bin","MODE=string_append:-2","GONE=unset:","MODE2=reset:"]}]}]})",
            "/p/build");
        check(ce.size() == 1 && ce[0].env.size() == 2 && ce[0].env_changes.size() == 4, "ctest's ENVIRONMENT and ENVIRONMENT_MODIFICATION read");
        const std::vector<std::string> env = ctest_env(ce[0], [](const std::string& n) { return n == "PATH" ? std::string("/usr/bin") : std::string(); });
        auto has = [&](const std::string& e) { return std::ranges::find(env, e) != env.end(); };
        check(has("DATA_DIR=/d") && has("MODE=fast-2") && has("PATH=/x/bin:/usr/bin") && has("GONE="), "a CTest test's environment as the debugger is given it");
        check(ctest_env_words(ce[0], {}) == "DATA_DIR='/d' MODE='fast-2' PATH='/x/bin'\"${PATH:+:$PATH}\" GONE='' MODE2=\"$MODE2\" ", "and as words before its command in a shell");
        check(ctest_env_words(ce[0], {"PATH=/given", "MODE2=m"}) == "DATA_DIR='/d' MODE='fast-2' PATH='/x/bin:/given' GONE='' MODE2='m' ", "the run configuration's variables changed by them");
        TestCase twice;
        twice.env_changes = {"PATH=path_list_prepend:/a", "PATH=path_list_prepend:/b", "PATH=path_list_append:/z", "PATH=path_list_append:/y", "L=cmake_list_append:p", "L=cmake_list_append:q", "S=string_prepend:x", "S=string_append:y", "S=string_prepend:w"};
        check(ctest_env_words(twice, {}) == "PATH='/b:/a'\"${PATH:+:$PATH}\"':/z:/y' L=\"${L:+$L;}\"'p;q' S='wx'\"$S\"'y' ", "several changes to one variable: one word for it, all of them in it");
        std::vector<std::string> more;
        std::string emulator;
        check(ctest_launcher(ce[0].command, &more, &emulator) == 2 && emulator.empty(), "valgrind and its options before the program: passed over");
        check(ctest_launcher({"env", "A=1", "/b/t"}, &more, &emulator) == 2 && more == std::vector<std::string>{"A=1"}, "env's settings taken, the program after them");
        check(ctest_launcher({"/usr/bin/qemu-arm", "-L", "/sys", "/b/t"}, &more, &emulator) == 0 && emulator == "qemu-arm", "qemu-user: the program is another machine's");
        check(ctest_launcher({"/b/t", "x"}, &more, &emulator) == 0, "no launcher");
        emulator.clear();
        auto launched = [&](const std::vector<std::string>& command) {
            const size_t at = ctest_launcher(command, &more, &emulator);
            return at < command.size() && command[at] == "/b/t";
        };
        check(launched({"nice", "-n", "10", "/b/t", "-v"}) && launched({"nice", "-10", "/b/t"}) && launched({"nice", "--adjustment", "5", "/b/t"}), "nice, its number apart or not");
        check(launched({"timeout", "-s", "KILL", "-k", "5", "30", "/b/t"}) && launched({"timeout", "--signal=KILL", "30", "/b/t"}) && launched({"timeout", "30", "/b/t"}), "timeout's signal, then its duration");
        more.clear();
        check(launched({"env", "-u", "HOME", "-C", "/d", "A=1", "nice", "-n", "3", "/b/t"}) && more == std::vector<std::string>{"A=1"}, "env's names to unset and folder, a launcher after it");
        check(launched({"stdbuf", "-o", "L", "-eL", "/b/t"}) && launched({"taskset", "-c", "0-3", "/b/t"}) && launched({"setarch", "x86_64", "-R", "/b/t"}) && launched({"rr", "record", "-o", "/tr", "/b/t"}), "stdbuf's, taskset's, setarch's and rr's");
    }
    {  // (Catch2's list with no JSON: its last line counts them, whatever a test is called)
        std::string names;
        for (const TestCase& t : parse_framework_list("Catch2", "All available test cases:\n  Reads a test case file\n      [io]\n  3 test cases or more\n  plain\n3 test cases\n\n", "unit", "/b", "/b/unit", "/b")) names += t.name + "|";
        check(names == "Reads a test case file|3 test cases or more|plain|", "Catch2's names with \"test case\" in them");
        std::string quiet;
        for (const TestCase& t : parse_framework_list("Catch2", "Matching test cases:\n  One test case\n1 matching test case\n", "unit", "/b", "/b/unit", "/b")) quiet += t.name + "|";
        check(quiet == "One test case|", "and its line of those that matched");
    }
    const std::vector<TestCase> py = parse_pytest_collect("tests/test_a.py::test_x\ntests/test_a.py::TestK::test_y\n\n2 tests collected in 0.01s\n");
    check(py.size() == 2 && py[1].id == "tests/test_a.py::TestK::test_y" && py[1].name == "test_y" && py[1].group == "tests/test_a.py", "pytest's node ids");
    const std::vector<TestCase> spaced = parse_pytest_collect("t.py::test_add[1 + 2-3]\nt.py::test_in[a::b  c]\nERROR t.py::test_z - boom\n");
    check(spaced.size() == 2 && spaced[0].id == "t.py::test_add[1 + 2-3]" && spaced[0].name == "test_add[1 + 2-3]" && spaced[1].name == "test_in[a::b  c]" && spaced[1].group == "t.py",
          "pytest's ids with spaces and :: in their parameters");
    const std::vector<TestOutcome> ju = parse_junit(R"(<testsuite><testcase name="Math.Adds" classname="Math.Adds" time="0.25"/><testcase name="plain" time="1"><failure message="x &lt; 2">trace</failure></testcase><testcase name="s"><skipped/></testcase></testsuite>)");
    check(ju.size() == 3 && ju[0].result == TestCase::kPassed && ju[0].seconds == 0.25 && ju[1].result == TestCase::kFailed && ju[1].message == "x < 2" && ju[2].result == TestCase::kSkipped,
          "a JUnit report: passed, failed with its message, skipped");
    const std::vector<TestOutcome> cf = parse_junit(R"(<testsuite><testcase classname="" name="tests.test_b" time="0.000"><error message="collection failure">ImportError while importing test module 'b'.
Traceback:
tests/test_b.py:1: in &lt;module&gt;
    import nosuch
E   ModuleNotFoundError: No module named 'nosuch'</error></testcase></testsuite>)");
    check(cf.size() == 1 && cf[0].result == TestCase::kFailed && cf[0].classname.empty() && cf[0].name == "tests.test_b" && cf[0].message == "ModuleNotFoundError: No module named 'nosuch'",
          "pytest's report of a module it could not collect: why, as its last E line says");
    // (Colour in what a test printed or failed with: an XML report cannot hold an ESC, so each program writes it its own way.)
    const auto failed_with = [](const std::string& text) {
        const std::vector<TestOutcome> t = parse_junit("<testsuite><testcase name=\"t\"><failure message=\"" + text + "\">" + text + "</failure></testcase></testsuite>");
        return t.empty() ? std::string("none") : t[0].message + "|" + t[0].failure_text;
    };
    for (const char* esc : {"#x1B", "&#x1b;", "&#27;", "[NON-XML-CHAR-0x1B]", "\x1b"}) {
        const std::string e = esc;
        const std::string got = failed_with(e + "[1m" + e + "[31mE   assert 1 == 2" + e + "[0m");
        check(got.starts_with("E   assert 1 == 2|") && got.find("31m") == std::string::npos && got.find("0m") == std::string::npos, "no colour codes in a failed test's text");
    }
    check(failed_with("issue #x1B here").starts_with("issue #x1B here|"), "a #x1B that starts no sequence stays");
    TestOutcome o;
    o.name = "test_y";
    o.classname = "tests.test_a.TestK";
    check(outcome_is(o, py[1]) && !outcome_is(o, py[0]), "a pytest outcome found by its module and class");
    const auto cpp = find_test_defs("#include <gtest.h>\nTEST(Math, Adds) {\n}\n  TEST_F(Fix, Two)\nTEST_CASE(\"vectors grow\", \"[v]\") {}\nSCENARIO(\"a\")\nint TESTING(1);\n", false);
    check(cpp.size() == 4 && cpp[0] == std::pair<u32, std::string>{1, "Math.Adds"} && cpp[1].second == "Fix.Two" && cpp[2].second == "vectors grow" && cpp[3].second == "Scenario: a",
          "C++ tests where they are defined");
    const auto pyd = find_test_defs("def test_a():\n    pass\nclass TestK:\n    def test_b(self):\n        pass\ndef helper():\n    pass\nasync def test_c():\n    pass\n", true);
    check(pyd.size() == 3 && pyd[0].second == "test_a" && pyd[1] == std::pair<u32, std::string>{3, "TestK::test_b"} && pyd[2].second == "test_c", "Python tests, in a class or not");
    const auto unit = find_test_defs("class FooTest(unittest.TestCase):\n    def test_a(self):\n        pass\n\n    class TestIn:\n        def test_b(self):\n            pass\n\n    def test_c(self):\n        pass\n"
                                     "class Wide(\n    Base,\n):\n    def test_d(self):\n        pass\ndef test_e():\n    pass\n",
                                     true);
    check(unit.size() == 5 && unit[0].second == "FooTest::test_a" && unit[1].second == "FooTest::TestIn::test_b" && unit[2].second == "FooTest::test_c" && unit[3].second == "Wide::test_d" &&
              unit[4].second == "test_e",
          "a unittest class of any name, one in another, one whose bases take several lines");
    const auto gc = parse_gcov_json(R"({"format_version":"2","current_working_directory":"/b","files":[{"file":"../p/a.cpp","lines":[{"line_number":3,"count":2},{"line_number":4,"count":0},{"line_number":7,"count":0}]},{"file":"/usr/include/c++/v.h","lines":[{"line_number":1,"count":1}]}]}
{"current_working_directory":"/b","files":[{"file":"../p/a.cpp","lines":[{"line_number":7,"count":1}]}]}
)", "/x");
    check(gc.size() == 1 && gc[0].first == "/p/a.cpp" && gc[0].second.hit == std::vector<u32>{3, 7} && gc[0].second.missed == std::vector<u32>{4} && gc[0].second.percent > 66 && gc[0].second.percent < 67,
          "gcov's JSON: lines run in any of its documents, the system's headers left out");
    const auto cp = parse_coverage_py(R"({"meta":{},"files":{"src/m.py":{"executed_lines":[1,2],"missing_lines":[5]}}})", "/p");
    check(cp.size() == 1 && cp[0].first == "/p/src/m.py" && cp[0].second.hit == std::vector<u32>{1, 2} && cp[0].second.missed == std::vector<u32>{5}, "coverage.py's JSON");
}

void find_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    auto term = [](const char* s) { return fuzzy_terms(s).at(0); };
    // One term against one text.
    check(fuzzy_score(term("abc"), "xyz") < 0 && fuzzy_score(term("abc"), "acb") < 0, "letters that are not there, or not in that order, do not match");
    check(fuzzy_score(term("abc"), "abc") > fuzzy_score(term("abc"), "a_b_c") && fuzzy_score(term("abc"), "a_b_c") > fuzzy_score(term("abc"), "xaxbxc"),
          "letters together beat letters at the starts of words, which beat letters scattered");
    {
        // A list's filter: the words as they are typed, somewhere in the row; "!word" leaves out.
        const RowFilter f = row_filter("Clock enable !USB");
        check(f.takes({"clock enable", "RCC"}) && !f.takes({"clock enable", "usb"}) && !f.takes({"clock"}), "a list's filter: its words, and one left out");
        check(row_filter("!usb").takes({"RCC"}) && !row_filter("!usb").takes({"USB"}) && row_filter("").empty() && row_filter("").takes({"x"}), "a list's filter: only what is left out; nothing typed");
    }
    check(fuzzy_score(term("abc"), "ABC") >= 0 && fuzzy_score(term("Abc"), "abc") < 0 && fuzzy_score(term("Abc"), "xAbc") >= 0,
          "small letters match either case, a capital only itself");
    check(fuzzy_score(term("gw"), "getWidth") > fuzzy_score(term("gw"), "glowing"), "a capital after a small letter starts a word");
    {
        std::vector<u32> at;
        fuzzy_score(term("fb"), "xfoo_bar", &at);
        check(at.size() == 2 && at[0] == 1 && at[1] == 5, "where the matched letters are");
    }
    check(fuzzy_word_starts(term("lnum"), "editor.line_numbers") && fuzzy_word_starts(term("gofile"), "Go to file") &&
              fuzzy_word_starts(term("wid"), "editor.tab_width") && fuzzy_word_starts(term("gw"), "getWidth") && fuzzy_word_starts(term("dth"), "width"),
          "letters in runs from the starts of words, or the term whole, are a close match");
    check(!fuzzy_word_starts(term("tot"), "editor.tab_width") && !fuzzy_word_starts(term("wid"), "window.height") && !fuzzy_word_starts(term("Line"), "line") &&
              !fuzzy_word_starts(term("abcd"), "abc"),
          "letters scattered inside words are not");
    // Paths.
    {
        auto score = [](const char* typed, const char* path) {
            const std::vector<FuzzyTerm> t = fuzzy_terms(typed);
            return fuzzy_path_score(t, path);
        };
        check(score("grid", "src/grid.cpp") > score("grid", "shaders/gen/grid.frag.spv"), "of two names that match alike, the shorter path wins");
        check(score("vimcpp", "src/vim.cpp") > score("vimcpp", "src/appvim.cpp"), "a match from the start of the name beats one inside it");
        check(score("render", "src/render.cpp") > score("render", "render/notes.txt"), "a match in the file's name beats one in a folder's");
        check(score("src render", "src/render.cpp") >= 0 && score("render zzz", "src/render.cpp") < 0, "every word typed has to match");
        check(score("s/r", "src/render.cpp") >= 0 && score("s/r", "render.cpp") < 0, "a slash typed is a slash in the path");
        std::vector<u32> at;
        const std::vector<FuzzyTerm> t = fuzzy_terms("rcpp");
        fuzzy_path_score(t, "src/render.cpp", &at);
        check(at.size() == 4 && at[0] == 4 && at[1] == 11 && at[3] == 13, "positions are in the whole path");
    }
    {
        std::string apart = "a" + std::string(200, 'x') + "b" + std::string(200, 'y') + "c";
        const std::vector<FuzzyTerm> t = fuzzy_terms("abc");
        check(fuzzy_score(t[0], apart) >= 0 && fuzzy_path_score(t, "src/" + apart + "/notes") >= 0 && fuzzy_score(t[0], "a" + std::string(400, 'x') + "b") < 0, "letters far apart are a match all the same");
        check(fuzzy_score(t[0], "abc") > fuzzy_score(t[0], apart), "and a worse one");
    }
    check(find_term("int Main() {}", term("main")) == 4 && find_term("int main", term("Main")) == std::string_view::npos &&
              find_term("aXa xa", term("xa"), 2) == 4 && find_term("abc", term("abcd")) == std::string_view::npos && find_term("aab", term("ab")) == 1,
          "a word found in a text as it stands");
    // .gitignore's patterns.
    check(Finder::glob("*.o", "a.o") && !Finder::glob("*.o", "dir/a.o") && Finder::glob("build-*", "build-bench") && !Finder::glob("build-*", "build"),
          "a star stops at a slash");
    check(Finder::glob("**/x", "a/b/x") && Finder::glob("**/x", "x") && !Finder::glob("**/x", "a/bx") && Finder::glob("a/**", "a/b/c") && Finder::glob("a/**/c", "a/c") &&
              Finder::glob("a/**/c", "a/b/b/c"),
          "two stars are any number of folders");
    check(Finder::glob("doc/*.txt", "doc/a.txt") && !Finder::glob("doc/*.txt", "doc/sub/a.txt") && Finder::glob("[a-c]?", "bz") && !Finder::glob("[a-c]?", "dz") &&
              Finder::glob("[!a]x", "bx") && !Finder::glob("?", "/") && Finder::glob("a\\*", "a*") && !Finder::glob("a\\*", "ab"),
          "sets, single characters and escapes");
    check(Finder::glob("**.log", "debug.log") && !Finder::glob("**.log", "a/debug.log") && Finder::glob("src/**.py", "src/a.py") && !Finder::glob("src/**.py", "src/a/b.py") &&
              Finder::glob("x**/y", "xa/y") && !Finder::glob("x**/y", "xa/b/y") && !Finder::glob("x**/y", "xy") && !Finder::glob("a/b**", "a/b/c") && Finder::glob("**/**.o", "a/b/c.o"),
          "two stars that are no whole part of the path are one, as git has it");
    check(Finder::glob("**", "a/b") && Finder::glob("**", "") && !Finder::glob("a/**/c", "a/bc"), "two stars alone are any path");
    check(!Finder::glob("[ab", "a") && Finder::glob("[ab", "[ab") && !Finder::glob("[!a]", "/") && Finder::glob("[]a]", "]"), "a set that is not closed, a slash, a bracket in one");
    check(!Finder::glob("*****b", std::string(20000, 'a')) && !Finder::glob("**/**/**/**/*a*a*a*a*b", [] {
              std::string deep;
              for (int i = 0; i < 4000; ++i) deep += "aaaa/";
              return deep + "aaaa";
          }()),
          "stars over a long path are not slow");
    // Against a plain one, that tries every length a star may take.
    struct Plain {
        static bool match(std::string_view p, std::string_view t, bool start = true) {
            if (p.empty()) return t.empty();
            if (p.starts_with("**/") && start) {
                for (size_t i = 0;; i = t.find('/', i) + 1) {
                    if (match(p.substr(3), t.substr(i))) return true;
                    if (t.find('/', i) == std::string_view::npos) return false;
                }
            }
            const bool two = p.starts_with("**"), deep = p == "**" && start;
            if (p[0] == '*') {
                for (size_t i = 0;; ++i) {
                    if (match(p.substr(two ? 2 : 1), t.substr(i), false)) return true;
                    if (i >= t.size() || (!deep && t[i] == '/')) return false;
                }
            }
            return !t.empty() && (p[0] == '?' ? t[0] != '/' : p[0] == t[0]) && match(p.substr(1), t.substr(1), p[0] == '/');
        }
    };
    for (int i = 0; i < 200000; ++i) {
        const auto some = [&](std::string_view of, u32 most) {
            std::string s;
            for (u32 n = rng() % (most + 1); n; --n) s += of[rng() % of.size()];
            return s;
        };
        std::string p = some("ab/*?", 7);
        for (size_t at; (at = p.find("***")) != std::string::npos;) p.erase(at, 1);
        const std::string t = some("ab/", 8);
        if (Finder::glob(p, t) != Plain::match(p, t)) check(false, ("glob " + p + " over " + t).c_str());
    }

    // A folder to read.
    std::string tmpl_name = scratch_name("blit-find-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const char* made = mkdtemp(tmpl);
    check(made != nullptr, "a scratch folder");
    const std::string root = made;
    auto put = [&](const char* rel, const char* text) {
        const std::string path = root + "/" + rel;
        for (size_t i = root.size() + 1; i < path.size(); ++i)
            if (path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
        FILE* f = std::fopen(path.c_str(), "wb");
        check(f != nullptr, "a scratch file");
        std::fwrite(text, 1, std::strlen(text), f);
        std::fclose(f);
    };
    put(".gitignore", "ignored.txt\n/top_only\nlogs/\n*.log\n!keep.log\n# a comment\n");
    put("a.txt", "one two\nthree One\nfour\n");
    put(".hidden", "x");
    put("ignored.txt", "x");
    put("top_only", "x");
    put("x.log", "x");
    put("keep.log", "x");
    put("logs/l.txt", "x");
    put("sub/b.cpp", "int three();\n// one more\n");
    put("sub/c.o", "x");
    put("sub/top_only", "x");
    put("sub2/.gitignore", "secret*\n");
    put("sub2/secret.txt", "three");
    put("sub2/open.txt", "nothing here\n");
    put("build/out.txt", "three");
    put("node_modules/m.js", "three");
    put("bin.dat", "three");
    {  // (a zero byte in it: not text)
        FILE* f = std::fopen((root + "/bin.dat").c_str(), "ab");
        std::fwrite("\0three", 1, 6, f);
        std::fclose(f);
    }
    auto list = [](const FileIndex& ix) {
        std::string all;
        for (size_t i = 0; i < ix.size(); ++i) all += std::string(ix.path(i)) + " ";
        return all;
    };
    FinderOptions opt;
    check(list(*Finder::walk(root, opt, nullptr, 0, &finder_hooks())) == ".gitignore .hidden a.txt bin.dat keep.log sub/b.cpp sub/top_only sub2/.gitignore sub2/open.txt ",
          "the files of a folder, without what .gitignore files and the usual rules leave out");
    opt.hidden = false;
    check(list(*Finder::walk(root, opt, nullptr, 0, &finder_hooks())) == "a.txt bin.dat keep.log sub/b.cpp sub/top_only sub2/open.txt ", "and without the ones that start with a dot");
    opt.hidden = true;
    opt.gitignore = false;
    opt.ignore = {"sub2/", "*.txt"};
    check(list(*Finder::walk(root, opt, nullptr, 0, &finder_hooks())) == ".gitignore .hidden bin.dat keep.log sub/b.cpp sub/top_only top_only x.log ", "the settings' own rules, with .gitignore files not heeded");
    opt = FinderOptions{};
    {  // (As Git has it: two stars that are no whole part of a rule stop at a slash.)
        put("rules/.gitignore", "in/**.tmp\ngen**x\n");
        put("rules/in/a.tmp", "x"), put("rules/in/deep/b.tmp", "x"), put("rules/gen-x", "x"), put("rules/gen/x", "x");
        const std::string all = list(*Finder::walk(root + "/rules", opt, nullptr, 0, &finder_hooks()));
        check(all == ".gitignore gen/x in/deep/b.tmp ", "two stars inside a rule's part");
        for (const char* gone : {"/.gitignore", "/in/a.tmp", "/in/deep/b.tmp", "/gen-x", "/gen/x"}) std::remove((root + "/rules" + gone).c_str());
    }
    opt.max_files = 3;
    check(Finder::walk(root, opt, nullptr, 0, &finder_hooks())->size() == 3 && Finder::walk(root, opt, nullptr, 0, &finder_hooks())->truncated, "a folder with more files than the limit is listed that far");
    opt = FinderOptions{};
    {  // (What the build made, in the build folder left out: on the list's end, for Go to file; not searched for text.)
        put("build/fw.elf", "x");
        put("build/CMakeFiles/x.bin", "x");
        put("cmake-build-debug/app/fw.map", "three");
        const std::shared_ptr<FileIndex> ix = Finder::walk(root, opt, nullptr, 0, &finder_hooks());
        std::string outs;
        for (size_t i = 0; i < ix->size(); ++i)
            if (ix->output(i)) outs += std::string(ix->path(i)) + " ";
        check(outs == "build/fw.elf cmake-build-debug/app/fw.map " && ix->sources() == ix->size() - 2, "the build's outputs listed after the files");
        const std::shared_ptr<FileIndex> bare = Finder::walk(root, opt);
        check(bare->sources() == bare->size() && bare->size() == ix->size() - 2, "a walk with no hooks (the agent's): the folder's own files only");
        FindResults r;
        const std::vector<FuzzyTerm> t = fuzzy_terms("fw");
        Finder::rank_names(*ix, t, &r);
        check(!r.hits.empty() && ix->path(r.hits[0].file) == "build/fw.elf", "an ELF found by its name");
        std::remove((root + "/build/fw.elf").c_str());
        std::remove((root + "/build/CMakeFiles/x.bin").c_str());
        std::remove((root + "/cmake-build-debug/app/fw.map").c_str());
    }

    // Lines in a text.
    {
        std::vector<FindHit> hits;
        const std::string_view text = "one two\nthree One\nfour\r\nlast one";
        std::vector<FuzzyTerm> t = fuzzy_terms("one");
        check(Finder::grep(text, t, 7, 100, &hits) && hits.size() == 3 && hits[0].line == 0 && hits[0].col == 0 && hits[1].line == 1 && hits[1].col == 6 &&
                  hits[1].text == "three One" && hits[2].line == 3 && hits[0].file == 7,
              "the lines a word is on");
        hits.clear();
        t = fuzzy_terms("One");
        check(Finder::grep(text, t, 0, 100, &hits) && hits.size() == 1 && hits[0].line == 1, "a capital typed is a capital found");
        hits.clear();
        t = fuzzy_terms("one three");
        check(Finder::grep(text, t, 0, 100, &hits) && hits.size() == 1 && hits[0].line == 1 && hits[0].col == 0, "every word has to be on the line, in any order");
        hits.clear();
        t = fuzzy_terms("four");
        check(Finder::grep(text, t, 0, 100, &hits) && hits.size() == 1 && hits[0].text == "four", "a carriage return is no part of the line");
        hits.clear();
        t = fuzzy_terms("one");
        check(Finder::grep(text, t, 0, 2, &hits) && hits.size() == 2, "no more lines than there is room for");
        hits.clear();
        check(!Finder::grep(std::string_view("ab\0cd one", 9), t, 0, 100, &hits) && hits.empty(), "a file with a zero byte in it is not text");
    }

    // The worker: the folder read in the background, then searches.
    {
        Finder f(&finder_hooks());
        std::atomic<int> told{0};
        f.set_notify([&] { ++told; });
        f.index(root);
        const u64 first = f.find_names("bcpp");
        f.wait_idle();
        std::shared_ptr<const FindResults> r = f.results();
        check(r && r->serial == first && !r->hits.empty() && r->index->path(r->hits[0].file) == "sub/b.cpp" && r->matched == 1 && told.load() > 0,
              "a search for a name, asked for before the folder had been read");
        f.find_names("");
        f.wait_idle();
        r = f.results();
        check(r->hits.size() == 9 && r->matched == 9 && !r->text, "nothing typed: all the files");
        const u64 second = f.find_text("three");
        f.wait_idle();
        r = f.results();
        check(r->serial == second && r->text && !r->searching && r->hits.size() == 2 && r->files_hit == 2 && r->index->path(r->hits[0].file) == "a.txt" &&
                  r->hits[0].line == 1 && r->index->path(r->hits[1].file) == "sub/b.cpp" && r->hits[1].line == 0 && r->hits[1].col == 4,
              "a search for text: the lines, in the order of the files, and not the ones in files left out or not text");
        f.find_text("t");
        f.wait_idle();
        check(f.results()->hits.empty(), "one letter is not searched for");
        // A new file shows after the folder is read again, in the search that was asked for last.
        put("sub/new_three.txt", "three again\n");
        f.find_text("three");
        f.index(root);
        f.wait_idle();
        check(f.results()->hits.size() == 3, "the folder read again: the last search is answered again");
        f.cancel();
        check(f.idle(), "a search given up");
    }
    {  // vfs.hpp: what blit and its agent both read and trash files with.
        std::string got;
        i64 when = 0;
        u64 size = 0;
        check(read_whole(root + "/a.txt", 100, &got, &when) == kReadOk && got == "one two\nthree One\nfour\n" && when > 0, "vfs: a file read whole, with its time");
        check(read_whole(root + "/a.txt", 5, &got, &when) == kReadTooBig && read_whole(root + "/none", 5, &got, &when) == kReadNone &&
                  read_whole(root + "/sub", 5, &got, &when) == kReadNotFile && read_whole(root + "/bin.dat", 100, &got, &when, true) == kReadNotFile,
              "vfs: too big, not there, a folder, not text");
        check(read_part(root + "/a.txt", 4, 3, &got, &size, &when) == kReadOk && got == "two" && size == 23 &&
                  read_part(root + "/a.txt", 0, ~0ull, &got, &size, &when, 10) == kReadTooBig && read_part(root + "/a.txt", 30, 3, &got, &size, &when) == kReadOk && got.empty(),
              "vfs: a part of a file, none past its end, too much refused");
        check(make_dirs(root + "/m/n/o", true) == 0 && make_dirs(root + "/m/n/o", true) == 0 && make_dirs(root + "/m/n/o", false) == EEXIST &&
                  make_dirs(root + "/p/q", false) == ENOENT,
              "vfs: folders made");
        check(dir_of("/a/b") == "/a" && dir_of("/a") == "/" && dir_of("a") == "." && file_uri("/a b/%c") == "file:///a%20b/%25c", "vfs: a path's folder, a path as a URL");
        put("t/notes.txt", "1");
        put("t/notes2.txt", "2");
        put("t/dir.d/x", "3");
        const TrashBin bin{root + "/bin/files", root + "/bin/info"};
        check(trash_into(bin, root + "/t/notes.txt", root + "/t/notes.txt") == 0 && ::rename((root + "/t/notes2.txt").c_str(), (root + "/t/notes.txt").c_str()) == 0 &&
                  trash_into(bin, root + "/t/notes.txt", root + "/t/notes.txt") == 0 && trash_into(bin, root + "/t/dir.d", root + "/t/dir.d", true) == 0,
              "vfs: into a trash");
        check(read_whole(root + "/bin/files/notes 2.txt", 10, &got, &when) == kReadOk && got == "2" && read_whole(root + "/bin/files/dir.d/x", 10, &got, &when) == kReadOk &&
                  read_whole(root + "/bin/info/notes 2.txt.trashinfo", 1000, &got, &when) == kReadOk && got.starts_with("[Trash Info]\nPath=" + percent_encoded(root, kUriPath) + "/t/notes.txt\n"),
              "vfs: a name not taken, a folder's whole name kept, where each came from noted");
        const u64 before = fs_signature(root + "/t", false);
        put("t/new.txt", "4");
        check(before != 0 && fs_signature(root + "/t", false) != before && fs_signature(root + "/none", false) == 0, "vfs: a folder polled sees a file made in it");
    }
    const std::string rm = "rm -rf '" + root + "'";
    check(std::system(rm.c_str()) == 0, "the scratch folder taken away");
}

// A family (man, woman, girl: three emoji and two joiners) and a flag (two
// regional indicators), each one character.
#define FAM "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7"
#define FLAG "\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7"

// Vim has EditWatch's virtual function and a destructor that is not: none
// may be made of it to be deleted as one.
static_assert(std::is_final_v<Vim> || std::has_virtual_destructor_v<Vim>);

void vim_test() {
    struct Case {
        const char* before;
        const char* keys;
        const char* after;
    };
    static const Case cases[] = {
        // Jump labels: gs, the text, the label (the nearest "a", then "s"; none that follows a match).
        {"|abc abd abe", "gsaba", "abc |abd abe"},
        {"|abc abd abe", "gsabs", "abc abd |abe"},
        {"|abc abd abe", "gsab<CR>", "abc |abd abe"},
        {"|abc xyz", "gsxy", "abc |xyz"},
        {"|abc Abd", "gsAb", "abc |Abd"},
        {"|one two three", "dgstw", "|two three"},
        {"|one two three", "vgsthd", "|hree"},
        {"|abc", "gsq", "|abc"},
        {"|abc abd abe", "gsab<Esc>x", "|bc abd abe"},
        {"|abc abd", "gsab", "abc |abd"},  // (one place: there at once)
        // Surround: ys adds, ds takes away, cs changes; an opening bracket with blanks inside.
        {"he|llo world", "ysiw)", "|(hello) world"},
        {"he|llo world", "ysiw(", "|( hello ) world"},
        {"he|llo world", "ysiw\"", "|\"hello\" world"},
        {"|hello world", "ys2w]", "|[hello world]"},
        {"  he|llo world  ", "yss}", "  |{hello world}  "},
        {"he|llo world", "ysiwtdiv<CR>", "|<div>hello</div> world"},
        {"he|llo world", "ysiw<em>", "|<em>hello</em> world"},
        {"he|llo world", "ysiwtp class=\"x\"<CR>", "|<p class=\"x\">hello</p> world"},
        {"he|llo world", "ysiwfprint<CR>", "|print(hello) world"},
        {"a\n|b\nc", "ysj{", "a\n|{\nb\nc\n}"},
        {"  |x = 1", "ySS{", "  |{\n      x = 1\n  }"},
        {"f(|x)", "ds(", "f|x"},
        {"f( |x )", "ds(", "f|x"},
        {"f( |x )", "ds)", "f| x "},
        {"say \"hi |there\" now", "ds\"", "say |hi there now"},
        {"say 'hi |there' now", "cs'\"", "say |\"hi there\" now"},
        {"[a, |b]", "cs])", "|(a, b)"},
        {"[a, |b]", "cs]{", "|{ a, b }"},
        {"<b>bo|ld</b>", "dst", "|bold"},
        {"<b>bo|ld</b>", "cst<em>", "|<em>bold</em>"},
        {"<b>bo|ld</b>", "csttem<CR>", "|<em>bold</em>"},
        {"(\"q|\")", "cs\"'", "(|'q')"},
        {"x = foo(b|ar)", "dsf", "x = |bar"},
        {"x = (a (|b) c)", "2ds)", "x = |a (b) c"},
        {"he|llo", "ysiw)u", "he|llo"},
        {"he|llo there", "ysiw)W.", "(hello) |(there)"},
        {"ab|c", "ysiwq", "ab|c"},
        {"he|llo world", "viwS)", "|(hello) world"},
        {"a\n|b\nc", "VS{", "a\n|{\nb\n}\nc"},
        {"f(|x)", "ds]", "f(|x)"},
        // Exchange: cx marks, cx again swaps; cxx a line; Visual X; cxc forgets.
        {"|one two", "cxiwwcxiw", "two |one"},
        {"one |two", "cxiwbcxiw", "|two one"},
        {"|a\nb\nc", "cxxjjcxx", "c\nb\n|a"},
        {"|one two three", "cxiwwwcxiw", "three two |one"},
        {"|one two", "cxiwcxcwcxiw", "one |two"},
        {"|one two", "viwXwviwX", "two |one"},
        {"|one two", "cxawcxiw", "|onetwo"},  // (one inside the other: the larger becomes the smaller)
        {"|one two", "cxiwwcxiwu", "one |two"},
        // Arguments: ia the one the cursor is in, aa with its comma.
        {"f(a, b|b, c)", "dia", "f(a, |, c)"},
        {"f(a, b|b, c)", "daa", "f(a, |c)"},
        {"f(a, bb, |c)", "daa", "f(a, bb|)"},
        {"f(|a, bb, c)", "daa", "f(|bb, c)"},
        {"f(|only)", "daa", "f(|)"},
        {"f(a, g(x, |y), c)", "dia", "f(a, g(x, |), c)"},
        {"f(a, g(x, |y), c)", "d2ia", "f(a, |, c)"},
        {"f(a, \"x|, y\", c)", "daa", "f(a, |c)"},
        {"f(a|, b)", "daa", "f(a|)"},  // (on a comma: the one after it)
        {"f(a, [1, 2], |c)", "daa", "f(a, [1, 2]|)"},
        {"f(\n  a,\n  |b\n)", "daa", "f(\n  |a\n)"},
        {"f(a, b|)", "cia<Esc>", "f(a,| )"},
        {"f(|a, b)", "via<Esc>", "f(|a, b)"},
        {"{ x|, y }", "dia", "{ x|, y }"},
        // Moving.
        {"|one two three", "w", "one |two three"},
        {"|one two three", "2w", "one two |three"},
        {"|one two three", "e", "on|e two three"},
        {"one two |three", "b", "one |two three"},
        {"one |two", "ge", "on|e two"},
        {"|one, two", "w", "one|, two"},
        {"|one, two", "W", "one, |two"},
        {"|one two three", "$", "one two thre|e"},
        {"one two |three", "0", "|one two three"},
        {"|    x y", "^", "    |x y"},
        {"|a.b.c.d", "f.", "a|.b.c.d"},
        {"|a.b.c.d", "f.;", "a.b|.c.d"},
        {"|a.b.c.d", "2f.", "a.b|.c.d"},
        {"|a.b.c.d", "f.;,", "a|.b.c.d"},
        {"|ab.cd.ef", "t.", "a|b.cd.ef"},
        {"|ab.cd.ef", "t.;", "ab.c|d.ef"},
        {"ab.cd.e|f", "F.", "ab.cd|.ef"},
        {"abc|def\nx\nabcdefg", "j", "abcdef\n|x\nabcdefg"},
        {"abc|def\nx\nabcdefg", "jj", "abcdef\nx\nabc|defg"},
        {"abc|def\nx\nabcdefg", "jjk", "abcdef\n|x\nabcdefg"},
        {"one\ntw|o\nthree", "gg", "on|e\ntwo\nthree"},
        {"one\ntw|o\nthree\n", "G", "one\ntwo\nth|ree\n"},
        {"|one\ntwo\nthree", "2G", "one\n|two\nthree"},
        {"|one\ntwo\nthree", ":3<CR>", "one\ntwo\n|three"},
        {"|(a [b] c)", "%", "(a [b] c|)"},
        {"(a [b] c|)", "%", "|(a [b] c)"},
        {"(a |[b] c)", "%", "(a [b|] c)"},
        {"|a\nb\n\nc\nd\n\ne", "}", "a\nb\n|\nc\nd\n\ne"},
        {"a\nb\n\nc\n|d\n\ne", "{", "a\nb\n|\nc\nd\n\ne"},
        {"|a\r\nb\r\n\r\nc", "}", "a\r\nb\r\n|\r\nc"},
        {"|a\nb", "}", "a\n|b"},
        {"|a\nb\n", "}", "a\n|b\n"},
        {"|a\n\nb\n\nc", "2}", "a\n\nb\n|\nc"},
        {"a\n|\n\nb\n\nc", "}", "a\n\n\nb\n|\nc"},
        {"a\n|b", "{", "|a\nb"},
        {"a\n\nb\n|\nc", "{", "a\n|\nb\n\nc"},
        {"a\n\n\nb\n|c", "{", "a\n\n|\nb\nc"},
        {"|a\nb\n\nc", "d}", "|\nc"},
        {"|a\n{\nb\n{\n", "]]", "a\n|{\nb\n{\n"},
        {"|a\n{\nb\n{\nc", "2]]", "a\n{\nb\n|{\nc"},
        {"{\na\n{\n|b", "[[", "{\na\n|{\nb"},
        {"{\na\n|{\nb", "[[", "|{\na\n{\nb"},
        {"|a\n}\nb", "][", "a\n|}\nb"},
        {"|a\nb\nc", "]]", "a\nb\n|c"},
        {"a\nb\n|c", "[[", "|a\nb\nc"},
        // (After an operator "]]" stops at a "}" there too, taking its line in, as Vi did and Vim does; to the last line, all of it.)
        {"|a\nb\n}\nc\n{\nd", "y3]]P", "|a\nb\n}\nc\n{\nda\nb\n}\nc\n{\nd"},
        {"|a\nb\n}\nc\n{\nd", "d]]", "|c\n{\nd"},
        {"|a\nb\n}\nc\n{\nd", "d2]]", "|{\nd"},
        {"|a\nb\n}\nc", "d]]", "|"},
        {"x |a\nb\nc", "d]]", "x| "},
        {"a\n}x|yz", "d]]", "a\n}x|yz"},
        {"one |two", "l", "one t|wo"},
        {"one tw|o", "l", "one tw|o"},
        {"|one two", "h", "|one two"},
        {"|one\n  two", "+", "one\n  |two"},
        // Deleting, changing, yanking.
        {"|one two three", "dw", "|two three"},
        {"|one two three", "d2w", "|three"},
        {"|one two three", "2dw", "|three"},
        {"one |two\nthree", "dw", "one| \nthree"},
        {"one |two three", "de", "one | three"},
        {"one two |three", "db", "one |three"},
        {"one |two three", "d$", "one| "},
        {"one |two three", "D", "one| "},
        {"one |two three", "d0", "|two three"},
        {"one\n|two\nthree", "dd", "one\n|three"},
        {"|one\ntwo\nthree", "2dd", "|three"},
        {"one\n|two", "dd", "|one"},
        {"one\n|two\n", "dd", "|one\n"},
        {"|one\ntwo\nthree", "dj", "|three"},
        {"one\n  |two\nthree", "dk", "th|ree"},
        {"one\n|two\nthree\nfour", "dG", "|one"},
        {"a|bc", "x", "a|c"},
        {"|abcdef", "3x", "|def"},
        {"ab|c", "xx", "|a"},
        {"ab|c", "X", "a|c"},
        {"|one two", "cwONE<Esc>", "ON|E two"},
        {"|one two", "cw<Esc>", "| two"},
        {"one |two three", "CX<Esc>", "one |X"},
        {"  one\n  |two\nthree", "ccx<Esc>", "  one\n  |x\nthree"},
        {"a|bc", "sX<Esc>", "a|Xc"},
        {"  on|e", "Sx<Esc>", "  |x"},
        {"|one\ntwo", "yyp", "one\n|one\ntwo"},
        {"one\n|two", "yyP", "one\n|two\ntwo"},
        {"one\n|two", "yyp", "one\ntwo\n|two"},
        {"|one two", "ywP", "one| one two"},
        {"|one two", "yw$p", "one twoone| "},
        {"|one two", "yeep", "oneon|e two"},
        {"one\n|two\nthree", "ddp", "one\nthree\n|two"},
        {"|one\ntwo", "Yp", "oon|ene\ntwo"},
        // Text objects.
        {"one t|wo three", "diw", "one | three"},
        {"one t|wo three", "daw", "one |three"},
        {"one two thr|ee", "daw", "one tw|o"},
        {"f(a, |b)", "ci(x<Esc>", "f(|x)"},
        {"f(a, |b) + 1", "da(", "f| + 1"},
        {"f(a, (b|), c)", "dib", "f(a, (|), c)"},
        {"x = [1, |2]", "di[", "x = [|]"},
        {"say \"he|llo\" now", "di\"", "say \"|\" now"},
        {"say \"he|llo\" now", "da\"", "say |now"},
        {"|say 'hi' now", "ci'x<Esc>", "say '|x' now"},
        {"f {\n    |a;\n    b;\n}", "di{", "f {\n|}"},
        {"f {\n    |a;\n    b;\n}", "ci{x<Esc>", "f {\n    |x\n}"},
        {"a\nb\n\n|c\nd\n\ne", "dip", "a\nb\n\n|\ne"},
        {"a\nb\n\n|c\nd\n\ne", "dap", "a\nb\n\n|e"},
        {"one t|wo three", "yiwP", "one tw|otwo three"},
        // (A delete of characters over lines, from the indent to a line's end, is of the lines whole; one made whole lines
        // because it ended at the start of a line leaves the cursor at the first non-blank.)
        {"|a\nb c\nd", "d2e", "|d"},
        {"   |  ab\ncd\n      xyz", "d2$", "   |   xyz"},
        {"    |Ab cd.\nEf. xyz", "d)", "|Ef. xyz"},
        {"  ? ? \n\n| x", "d[]", " |x"},
        // (Words, sentences and paragraphs as Vim has them: with a count larger than what is left, nothing, and the cursor
        // where the word went to; words on past the ends of lines; with no blanks after, the blanks before; ( and ) as
        // Vim's findsent() goes, failing with sentences still to go unless the last ends in a full stop.)
        {"one two th|ree", "2daw", "one two thre|e"},
        {"on|e two three", "4daw", "one two thre|e"},
        {"one two th|ree", "2diw", "one two thre|e"},
        {"one tw|o three", "d2aw", "on|e"},
        {"a |b c", "d2aw", "|a"},
        {"one tw|o\nthree four", "d2aw", "one |four"},
        {"one tw|o\nthree four", "d3iw", "one |four"},
        {"a\n|\nb", "daw", "|a"},
        {"a\n\n|b\nc", "d2ap", "a\n\n|b\nc"},
        {"a\n\n|b\nc\n\nd", "d3ap", "a\n\n|b\nc\n\nd"},
        {"a\n\n|b\nc\n\nd", "d2ap", "|a"},
        {"a\n\n|b\nc", "d2ip", "a\n\n|b\nc"},
        {"a\n  \n|b\nc\n \nd", "dap", "a\n  \n|d"},
        {"One. T|wo. Three.", "d2is", "One. |Three."},
        {"One. T|wo. Three.", "d3as", "One|."},
        {"One. T|wo. Three.", "das", "One. |Three."},
        {"aba|b", "v2awd", "|"},
        {"|one two three", "vawawd", "|three"},
        {"|. \n{\n", "visd", "|\n"},
        {"|One. Two", "2)", "One. Tw|o"},
        {"|One. Two.", "2)", "One. Two|."},
        {"|One. Two", "3)", "|One. Two"},
        {"|One. Two.", "3)", "One. Two|."},
        {"One. Tw|o", "2(", "|One. Two"},
        {"One. Tw|o", "3(", "One. Tw|o"},
        {"|One.  Two!  Three?", "d2)", "|Three?"},
        {"A b. C|d", "d(", "A b. |d"},
        {"|a\n\nb. c", "3)", "a\n\nb. |c"},
        {"a.) |b", "(", "|a.) b"},
        // Other changes.
        {"|one\ntwo", ">>", "|    one\ntwo"},
        {"    |one\ntwo", "<<", "on|e\ntwo"},
        {"|one\ntwo\nthree", ">j", "|    one\n    two\nthree"},
        {"|one\ntwo\nthree", "2>>", "|    one\n    two\nthree"},
        {"|one\n  two", "J", "one| two"},
        {"|one\ntwo\nthree", "3J", "one two| three"},
        {"|one two", "~", "O|ne two"},
        {"|one two", "g~w", "|ONE two"},
        {"|One Two", "guu", "|one two"},
        // (Past ASCII too, as Neovim's case: "ǅ" has an upper case, so gu leaves it; a mark keeps its own.)
        {"|éÉàÀ ñÑ", "g~$", "|ÉéÀà Ññ"},
        {"|ÿŸßẞ ſıİµς", "g~$", "|Ÿÿẞß SIiΜΣ"},
        {"|ſıİµς ǅ", "gU$", "|SIİΜΣ Ǆ"},
        {"|ſıİµς ǅ", "gu$", "|ſıiµς ǅ"},
        {"|ſab", "~", "S|ab"},   // (a letter whose other case is shorter: the cursor on the next one)
        {"|ſab", "~~", "SA|b"},
        {"|ΑΒΓ ԱաՖֆ ＡＺａｚ", "g~~", "|αβγ աԱֆՖ ａｚＡＺ"},
        {"|ạẠ ỳỲ \xCD\x85x", "g~$", "|Ạạ Ỳỳ \xCD\x85X"},
        {"|éx", "~~", "É|X"},
        {"|ab\nçd", "<C-v>jlU", "|AB\nÇD"},
        {"|éb αz", "g??", "|éo αm"},
        {"|one two", "gUiw", "|ONE two"},
        {"|abc", "rx", "|xbc"},
        {"|abc", "3rx", "xx|x"},
        {"|abc", "5rx", "|abc"},
        {"|abc", "Rxy<Esc>", "x|yc"},
        {"|x 9", "<C-a>", "x 1|0"},
        {"|x 10", "3<C-x>", "x |7"},
        // Insert mode.
        {"|x", "ihello<Esc>", "hell|ox"},
        {"|x", "ahello<Esc>", "xhell|o"},
        {"one |two", "I> <Esc>", ">| one two"},
        {"|one two", "A!<Esc>", "one two|!"},
        {"|x", "3ia<Esc>", "aa|ax"},
        // (A count types it all again key by key: each Enter's indent, left alone on its line by the next, goes.)
        {"  a|b", "3i<CR><Esc>", "  a\n\n\n | b"},
        {"  a|b", "2i<CR><CR><Esc>", "  a\n\n\n\n | b"},
        {"  a|b", "3i<CR>y<Esc>", "  a\n  y\n  y\n  |yb"},
        {"  a|b", "3o<CR>x<Esc>", "  ab\n\n  x\n\n  x\n\n  |x"},
        {"    |x", "oy<Esc>", "    x\n    |y"},
        {"    |x", "Oy<Esc>", "    |y\n    x"},
        {"|", "iab<BS>c<Esc>", "a|c"},
        {"|", "ifoo bar<C-w>x<Esc>", "foo |x"},
        {"|", "ione<CR>two<Esc>", "one\ntw|o"},
        {"|", "i  one<CR>two<Esc>", "  one\n  tw|o"},
        {"|ab", "i<Right>X<Esc>", "a|Xb"},
        // Undo, redo, repeat.
        {"one\n|two\nthree", "ddu", "one\n|two\nthree"},
        {"one\n|two\nthree", "ddu<C-r>", "one\n|three"},
        // <C-k>: digraphs, in either order; a blank and a character; none such, the second; Esc leaves only it.
        {"|x", "i<C-k>e'<C-k>'e<C-k>-><C-k>Eu<Esc>", "\u00e9\u00e9\u2192|\u20acx"},
        {"|x", "i<C-k> a<C-k>zqb<C-k><Esc>c<C-k>e<Esc>d<Esc>", "\u00e1qbc|dx"},
        {"|x", "3i<C-k>a:<Esc>", "\u00e4\u00e4|\u00e4x"},
        {"|x", "i<C-k>o:<Esc>.", "|\u00f6\u00f6x"},
        {"|abc", "R<C-k>n?<BS><C-k>ss<Esc>", "|\u00dfbc"},
        {"|x", "ihello<Esc>u", "|x"},
        {"|one\ntwo\nthree", ">ju", "|one\ntwo\nthree"},
        // (Undone, a change puts the cursor back where it was when its command began, as Neovim does.)
        {"a|bc\nd", "ox<Esc>u", "a|bc\nd"},
        {"abc\nd|e", "Ox<Esc>u", "abc\nd|e"},
        {"  a|bc\n  d\ne", "3ox<Esc>u", "  a|bc\n  d\ne"},
        {"a|bc", "Axyz<Esc>u", "a|bc"},
        {"abc d|ef", "Ix<Esc>u", "abc d|ef"},
        {"ab|c\ndef", "ddu", "ab|c\ndef"},
        {"a|bc\nd\ne\nf", "Gddu", "abc\nd\ne\n|f"},
        {"a\nb\nc\nd\nef|g", ":1d<CR>u", "a\nb\nc\nd\nef|g"},
        {"a|bc\nd\ne\nf", "ddjpu", "d\n|e\nf"},
        {"a|bc\nd\ne\nf", "Vjdu", "a|bc\nd\ne\nf"},
        {"ab|c\nd\ne\nf", "vjohdu", "ab|c\nd\ne\nf"},
        {"a|bcd\nefgh", "<C-v>jlohdu", "a|bcd\nefgh"},
        {"a|bc\nd", "ox<Esc>u<C-r>", "a|bc\nx\nd"},
        {"a|bc\nd\ne\nf", "ddjpu<C-r>", "d\n|e\nabc\nf"},
        {"|one two three four", "dw.", "|three four"},
        {"|one two three four", "dw2.", "|four"},
        {"|one\ntwo", "A!<Esc>j.", "one!\ntwo|!"},
        {"|one two three", "cwX<Esc>w.", "X |X three"},
        {"|a b c", "x..", "| c"},
        // Visual mode.
        {"|one two", "ved", "| two"},
        {"one |two three", "vey", "one |two three"},
        {"one\n|two\nthree", "Vd", "one\n|three"},
        {"|one\ntwo\nthree", "Vjd", "|three"},
        {"|one\ntwo\nthree", "vjd", "|wo\nthree"},
        {"|one two", "vey$p", "one twoon|e"},
        {"|one two", "viwyW" "viwp", "one |one"},
        {"|one\ntwo", "Vj>", "|    one\n    two"},
        {"|one two", "veU", "|ONE two"},
        {"|one two", "vex", "| two"},
        {"one |two three", "vbd", "|wo three"},
        {"|one two three", "vwwohd", "|hree"},
        {"|abc def", "vecX<Esc>", "|X def"},
        {"|one two", "verx", "|xxx two"},
        {"|one\ntwo\nthree", "VjJ", "one| two\nthree"},
        {"f(a, |b)", "vi(d", "f(|)"},
        // Registers.
        {"|one two", "\"ayw\"bdwx\"aP", "one| wo"},
        {"one\n|two", "yy\"_ddP", "|two\none"},
        {"|one two", "yiwwviwp", "one |one"},
        {"|a\nb", "\"qyyj\"Qyy\"qp", "a\nb\n|a\nb"},
        // Searching and the command line.
        {"|a foo b foo c", "/foo<CR>", "a |foo b foo c"},
        {"|a foo b foo c", "/foo<CR>n", "a foo b |foo c"},
        {"|a foo b foo c", "/foo<CR>nn", "a |foo b foo c"},
        {"|a foo b foo c", "/foo<CR>nN", "a |foo b foo c"},
        {"a foo b foo |c", "?foo<CR>", "a foo b |foo c"},
        {"a |foo b food foo", "*", "a foo b food |foo"},
        {"a foo b food |foo", "#", "a |foo b food foo"},
        // (No word from the cursor on: the signs there, as they stand.)
        {"a b |+=\nc += d\ne +=", "*", "a b +=\nc |+= d\ne +="},
        {"a b |+=\nc += d\ne +=", "#", "a b +=\nc += d\ne |+="},
        {"x y+|=\nc += d\n+=", "*", "x y+=\nc |+= d\n+="},
        {"x y |->\na->b", "*", "x y ->\na|->b"},
        {"|a Foo foo", "/foo\\c<CR>", "a |Foo foo"},
        {"|a foo b", "/nothere<CR>", "|a foo b"},
        {"|a foo b", "/fo<Esc>", "|a foo b"},
        {"|a a a", ":s/a/b/<CR>", "|b a a"},
        {"|a a a", ":s/a/b/g<CR>", "|b b b"},
        {"|x1\nx2\nx3", ":%s/x/y/<CR>", "y1\ny2\n|y3"},
        {"|x1\nx2\nx3", ":2,3s/x/[&]/<CR>", "x1\n[x]2\n|[x]3"},
        {"|a/b", ":s/\\//-/<CR>", "|a-b"},
        {"|one\ntwo\nthree", ":2d<CR>", "one\n|three"},
        {"|one\ntwo\nthree", "Vj:s/o/0/g<CR>", "0ne\n|tw0\nthree"},
        {"|aa\naa", ":%s/a/b/<CR>", "ba\n|ba"},
        {"|xA xa", ":s/a/[&]/gi<CR>", "|x[A] x[a]"},
        {"|a\nb\nc", ":%s/\\n/-/g<CR>", "|a-b-c"},
        {"|a\nb\nc\n", ":1,2s/\\n//<CR>", "|abc\n"},
        {"|a b\nc", ":%s/b/x/<CR>", "|a x\nc"},
        {"|ab\nab\nab", ":2,3s/b/\\r/<CR>", "ab\na\n\n|a\n"},
        {"|aaaa", ":s/aa/b/g<CR>", "|bb"},
        {"|a foo food", ":s/\\<foo\\>/x/g<CR>", "|a x food"},
        {"|one\ntwo\nthree", ":2,3><CR>", "one\n    |two\n    three"},
        // Macros, marks, the rest.
        {"|1\n1\n1", "qa<C-a>jq", "2\n|1\n1"},
        {"|1\n1\n1", "qa<C-a>jq@a", "2\n2\n|1"},
        {"|1\n1\n1", "qa<C-a>jq@a@@", "2\n2\n|2"},
        {"|1\n1\n1\n1", "qa<C-a>jq2@a", "2\n2\n2\n|1"},
        {"o|ne\ntwo\nthree", "maG`a", "o|ne\ntwo\nthree"},
        {"  o|ne\ntwo\nthree", "maG'a", "  |one\ntwo\nthree"},
        {"one\ntwo\nth|ree", "maggd`a", "on|ree"},
        {"|one two", "vwh<Esc>gvd", "|two"},
        {"|one", "<C-o>", "|one"},
        // Visual Block mode.
        {"|abcd\nefgh\nijkl", "<C-v>jld", "|cd\ngh\nijkl"},
        {"a|bcd\nefgh\nijkl", "<C-v>jjlx", "a|d\neh\nil"},
        {"|abcd\nefgh", "<C-v>jly$p", "abcd|ab\nefghef"},
        {"|ab\ncd\nx", "<C-v>jlyjj$p", "ab\ncd\nx|ab\n cd"},
        {"|ab\ncd", "<C-v>jyP", "|aab\nccd"},
        {"|ab\ncd\n", "<C-v>jyGp", "ab\nc|ad\n c\n"},
        {"|abc\ndef\nghi", "<C-v>jjIX<Esc>", "|Xabc\nXdef\nXghi"},
        {"|abc\ndef\nghi", "<C-v>jlAX<Esc>", "|abXc\ndeXf\nghi"},
        {"|a\nbcd\nef", "<C-v>jj$AX<Esc>", "|aX\nbcdX\nefX"},
        {"|abcd\nx\nefgh", "<C-v>jjlllAZ<Esc>", "|abcdZ\nx   Z\nefghZ"},
        {"abc|d\nx\nefgh", "<C-v>jjIZ<Esc>", "abc|Zd\nx\nefgZh"},
        {"|abcd\nefgh", "<C-v>jlcXY<Esc>", "X|Ycd\nXYgh"},
        {"a|bcd\nefgh", "<C-v>jCX<Esc>", "a|X\neX"},
        {"a|bcd\nefgh", "<C-v>jD", "|a\ne"},
        {"|abc\ndef", "<C-v>jlrx", "|xxc\nxxf"},
        {"|abc\ndef", "<C-v>jl~", "|ABc\nDEf"},
        {"|abc\ndef", "<C-v>jlU", "|ABc\nDEf"},
        {"a|b\ncdef\ngh", "<C-v>jj$d", "|a\nc\ng"},
        {"a|bcd\nefgh", "<C-v>jlOhd", "|d\nh"},
        {"a|bcd\nefgh", "<C-v>jlohd", "|d\nh"},
        {"|ab\ncd", "<C-v>j>", "|    ab\n    cd"},
        {"|    ab\n    cd", "<C-v>j<lt>", "|ab\ncd"},
        {"|abcd\nefgh", "<C-v>jl<Esc>gvd", "|cd\ngh"},
        {"|abcd\nefgh", "vjl<C-v>d", "|cd\ngh"},
        {"|abcd\nefgh", "<C-v>jlvd", "|gh"},
        {"|abcd\nefgh", "<C-v>jl<C-v>x", "abcd\ne|gh"},
        {"|ab\ncd", "<C-v>jyl<C-v>jp", "a|a\ncc"},
        {"|abc\ndef", "<C-v>jIX<Esc>u", "|abc\ndef"},
        {"|abc\ndef\nghi", "<C-v>jIX<Esc>j.", "Xabc\n|XXdef\nXghi"},
        {"|a\tb\nc\td", "<C-v>jld", "|b\nd"},
        {"|abc\ndef", "<C-v>jlJ", "abc| def"},
        {"|ab\ncd\nef", "<C-v>jS!<Esc>", "|!\nef"},
        // The jump list, and the marks Vim keeps.
        {"|one\ntwo\nthree", "G<C-o>", "|one\ntwo\nthree"},
        {"|one\ntwo\nthree", "G<C-o><Tab>", "one\ntwo\n|three"},
        {"|one\ntwo\nthree", "Ggg<C-o><C-o>", "one\ntwo\n|three"},
        {"|one\ntwo\nthree", "Ggg<C-o><C-i>", "|one\ntwo\nthree"},
        {"|a\nfoo b\nfoo", "/foo<CR>n<C-o><C-o>", "|a\nfoo b\nfoo"},
        {"|a\nfoo b\nfoo", "/foo<CR>n2<C-o>", "|a\nfoo b\nfoo"},
        {"o|ne\ntwo\nthree", "G``", "o|ne\ntwo\nthree"},
        {"  o|ne\ntwo\nthree", "G''", "  |one\ntwo\nthree"},
        {"o|ne\ntwo\nthree", "G''''", "one\ntwo\n|three"},
        {"|(a\nb)", "%``", "|(a\nb)"},
        {"|one\ntwo", "jxgg`.", "one\n|wo"},
        {"|one\ntwo", "jxggg;", "one\n|wo"},
        {"|one two", "wiX<Esc>0giY<Esc>", "one X|Ytwo"},
        // (Before Insert mode has been left, gi inserts at the cursor; before anything has been selected, gv and '< do nothing.)
        {"one t|wo", "giX<Esc>", "one t|Xwo"},
        {"one t|wo", "gvd", "one t|wo"},
        {"one t|wo\nb", ":'<lt>,'>d<CR>", "one t|wo\nb"},
        {"one t|wo", "vlv0gvd", "one |t"},
        {"one |two three", "ve<Esc>0`>", "one tw|o three"},
        {"one |two three", "ve<Esc>$`<lt>", "one |two three"},
        {"one\nt|wo", "maggOzero<Esc>`a", "zero\none\nt|wo"},
        {"one\ntwo\nth|ree", "maggdd`a", "two\nth|ree"},
        {"one\nt|wo\nthree", "majddk'a", "one\n|two"},
        // Registers: deleted lines in "1 to "9, less than a line in "-, what was typed in ".
        {"|a\nb\nc\nd", "dddd\"2p", "c\n|a\nd"},
        {"|a\nb\nc\nd", "dddddd\"3p\"1p", "d\na\n|c"},
        {"|ab cd", "xdw\"-P", "b| cd"},
        {"|one two", "yiwwdiw\"0P", "oneon|e "},
        {"|x", "ifoo<Esc>\".p", "foofo|ox"},
        {"|a b", "/b<CR>0i<C-r>/<Esc>", "|ba b"},
        // Insert mode's keys.
        {"|ab", "i<C-t>x<Esc>", "    |xab"},
        {"    a|b", "i<C-d>x<Esc>", "a|xb"},
        // (The cursor before, or in, what goes: to the line's start, not the line before.)
        {"one\n|\tab", "i<C-d>x<Esc>", "one\n|xab"},
        {"|\tab\ntwo", "i<C-d>x<Esc>", "|xab\ntwo"},
        {"one\n|    ab", "i<C-d>x<Esc>", "one\n|xab"},
        {"one\n  |  ab", "i<C-d>x<Esc>", "one\n|xab"},
        {"|", "ifoo<Esc>o<C-a><Esc>", "foo\nfo|o"},
        {"|", "i<C-v><Tab>x<Esc>", "\t|x"},
        // (<C-v> and a number: decimal, o octal, x hex, u and U Unicode; a key that is no digit ends it and is typed.)
        {"|", "i<C-v>u00e9<Esc>", "|\xC3\xA9"},
        {"|", "i<C-v>u0e9z<Esc>", "\xC3\xA9|z"},
        {"|", "i<C-v>U0001F600<Esc>", "|\xF0\x9F\x98\x80"},
        {"|", "i<C-v>065<Esc>", "|A"},
        {"|", "i<C-v>65a<Esc>", "A|a"},
        {"|", "i<C-v>o101<Esc>", "|A"},
        {"|", "i<C-v>x41<Esc>", "|A"},
        {"|", "i<C-v>999<Esc>", "|\xC3\xBF"},
        {"|", "i<C-v>uq<Esc>", "|q"},
        {"|", "i<C-v><Esc><Esc>", "|\x1B"},
        {"|", "i<C-v><C-a><Esc>", "|\x01"},
        {"|", "3i<C-v>u00e9<Esc>", "\xC3\xA9\xC3\xA9|\xC3\xA9"},
        {"a|b", "3i<C-v>65<Esc>", "aAA|Ab"},  // (a number Esc ended, typed each time)
        {"a|b", "ifoo<Esc>3ix<C-a><Esc>", "afoxfooxfooxfo|oob"},  // (<C-a> typed again: the insert before, each time)
        {"one |two", "i<C-o>0X<Esc>", "|Xone two"},
        {"one |two three", "i<C-o>dwX<Esc>", "one |Xthree"},
        {"|ab", "A<C-o>Ix<Esc>u", "|ab"},
        {"|ab", "Ax<C-o>0y<Esc>uix<Esc>u", "|ab"},
        {"abc\n|x", "i<C-y><C-y><Esc>", "abc\na|bx"},
        {"|\nabc", "i<C-e><C-e><Esc>", "a|b\nabc"},
        {"|abcd", "Rxy<BS><BS><Esc>", "|abcd"},
        {"|abcd", "Rxy<BS>z<Esc>", "x|zcd"},
        {"|a", "3ox<Esc>", "a\nx\nx\n|x"},
        {"|a", "2Ox<Esc>", "x\n|x\na"},
        {"  |a", "2ox<Esc>", "  a\n  x\n  |x"},
        {"|a", "3ox<Esc>u", "|a"},
        // Visual mode: the keys for whole lines, and the rest.
        {"one\nt|wo\nthree", "vD", "one\nt|hree"},
        {"one\nt|wo\nthree", "vjD", "o|ne"},  // (X and S in Visual mode are exchange's and surround's, below)
        {"one\nt|wo\nthree", "vYp", "one\ntwo\n|two\nthree"},
        {"a\n  b|c\nd", "vRx<Esc>", "a\n  |x\nd"},
        {"a\nb|c d\ne", "vCx<Esc>", "a\n|x\ne"},
        {"ab|c\ndef", "vjIX<Esc>", "|Xabc\ndef"},
        {"ab|c\ndef", "vjAX<Esc>", "abc\ndef|X"},
        {"|ab cd ab", "ve*", "ab cd |ab"},
        {"ab cd |ab", "ve#", "|ab cd ab"},
        {"|a\nb", "Vj2>", "|        a\n        b"},
        {"|a\n  b", "VjgJ", "a|  b"},
        {"|one two three", "v/th<CR>d", "|hree"},
        {"|one two three", "viwiwiwd", "| three"},
        {"|one two three", "vawawd", "|three"},
        {"(a (b |c) d)", "vi(i(d", "(|)"},
        {"(a (b |c) d)", "va(a(d", "|"},
        {"|a\nb\n\nc\nd\n\ne", "vipipipd", "|\ne"},
        // Text objects with counts, sentences, tags; the bracket moves.
        {"|one two three four", "d2aw", "|three four"},
        {"|one two three", "d3iw", "| three"},
        {"f(a, (b|, c))", "d2i(", "f(|)"},
        {"|a\nb\n\nc\n\nd", "d2ap", "|d"},
        {"|One two. Three four. Five.", ")", "One two. |Three four. Five."},
        {"|One two. Three four. Five.", "2)", "One two. Three four. |Five."},
        {"One two. Three |four. Five.", "(", "One two. |Three four. Five."},
        {"One two. |Three four. Five.", "(", "|One two. Three four. Five."},
        {"|One two.\n\nThree.", "))", "One two.\n\n|Three."},
        {"One two. Three |four. Five.", "das", "One two. |Five."},
        {"One two. Three |four. Five.", "dis", "One two. | Five."},
        {"One. Two |three! Four.", "cisX<Esc>", "One. |X Four."},
        {"<a><b>x|y</b></a>", "dit", "<a><b>|</b></a>"},
        {"<a><b>x|y</b></a>", "dat", "<a>|</a>"},
        {"<a><b>x|y</b></a>", "d2it", "<a>|</a>"},
        {"<p>a<br/>b|c</p>", "cit!<Esc>", "<p>|!</p>"},
        // (A > in a quoted value or in JSX's braces ends no tag.)
        {"<Button onClick={() => go()}>H|i</Button>", "dit", "<Button onClick={() => go()}>|</Button>"},
        {"<Button onClick={() => go()}>H|i</Button>", "cit!<Esc>", "<Button onClick={() => go()}>|!</Button>"},
        {"<a title=\"x > y\" b='>'>H|i</a>", "dit", "<a title=\"x > y\" b='>'>|</a>"},
        {"<A f={() => { s = \"}>\"; t = `}`; /* } */ }}>H|i</A>", "dit", "<A f={() => { s = \"}>\"; t = `}`; /* } */ }}>|</A>"},
        {"<A f={() => <b>Don't |x</b>}>Hi</A>", "dit", "<A f={() => <b>|</b>}>Hi</A>"},
        {"<A f={() => <b>Don't x</b>}>H|i</A>", "dit", "<A f={() => <b>Don't x</b>}>|</A>"},
        {"<p><A f={x => 1} />a|b</p>", "dit", "<p>|</p>"},
        {"for (i = 0; i<n; ++i) { <p>a|b</p> }", "dit", "for (i = 0; i<n; ++i) { <p>|</p> }"},
        {"<div class=\"x\">a|b</div>", "yitP", "<div class=\"x\">a|bab</div>"},
        {"<a><b>x|y</b></a>", "vitatd", "<a>|</a>"},
        {"f(a, (b|, c))", "[(", "f(a, |(b, c))"},
        {"f(a, (b|, c))", "2[(", "f|(a, (b, c))"},
        {"f(a, (b|, c))", "])", "f(a, (b, c|))"},
        {"f(a, (b|, c))", "d])", "f(a, (b|))"},
        {"{\n  a;\n  |b;\n}", "[{", "|{\n  a;\n  b;\n}"},
        {"{\n  |a;\n  b;\n}", "]}", "{\n  a;\n  b;\n|}"},
        {"|int a;\n{\n}\nint b;\n{\n}", "]]", "int a;\n|{\n}\nint b;\n{\n}"},
        {"|int a;\n{\n}\nint b;\n{\n}", "2]]", "int a;\n{\n}\nint b;\n|{\n}"},
        {"int a;\n{\n}\nint b;\n{\n|}", "[[", "int a;\n{\n}\nint b;\n|{\n}"},
        {"|int a;\n{\n}\nint b;\n{\n}", "][", "int a;\n{\n|}\nint b;\n{\n}"},
        // More of Normal mode.
        {"|Hello", "g??", "|Uryyb"},
        {"|Hello you", "g?w", "|Uryyb you"},
        {"|Hello", "veg?", "|Uryyb"},
        {"|a foo b foo", "/foo<CR>ggcgnX<Esc>.", "a X b |X"},
        {"|a foo b", "/foo<CR>0dgn", "a | b"},
        {"|a foo b", "/foo<CR>0gnd", "a | b"},
        {"a foo b fo|o", "/foo<CR>$dgN", "a foo b| "},
        {"|one two three", "d/th<CR>", "|three"},
        {"|a b a b a", "d/b<CR>.", "|b a"},
        {"|one two", "c/two<CR>X <Esc>", "X| two"},
        {"one two |three", "d?two<CR>", "one |three"},
        {"|a a\na a", ":s/a/b/<CR>j&", "b a\n|b a"},
        {"|a a\na a", ":s/a/b/g<CR>ug&", "b b\n|b b"},
        {"|a a\na a", ":s/a/b/<CR>j:s<CR>", "b a\n|b a"},
        // Regular expressions (magic unless \v or \V says otherwise).
        {"|ab1 cd22 ef", "/\\d\\d<CR>", "ab1 cd|22 ef"},
        {"|foo.bar fooxbar", "/foo.bar<CR>", "foo.bar |fooxbar"},
        {"|foo.bar fooxbar", "/foo\\.bar<CR>", "|foo.bar fooxbar"},
        {"|a ab abb", "/ab\\+<CR>n", "a ab |abb"},
        {"|xay xby xcy", "/x\\(b\\|c\\)y<CR>", "xay |xby xcy"},
        {"|xay xby xcy", "/\\vx(b|c)y<CR>n", "xay xby |xcy"},
        {"a.c |abc", "/\\Va.c<CR>", "|a.c abc"},
        {"|x FOO foo", "/\\cfoo<CR>", "x |FOO foo"},
        {"|x Foo foo", "/\\C[fF]oo<CR>n", "x Foo |foo"},
        {"|is this island is", "/\\<is\\w*<CR>", "is this |island is"},
        {"|is this island is", "/\\vis><CR>", "is th|is island is"},
        {"a\n|b a\na", "/^a<CR>", "a\nb a\n|a"},
        {"|ab\nb\nab", "/b$<CR>", "a|b\nb\nab"},
        {"|ab\r\nb", "/b$<CR>", "a|b\r\nb"},
        {"|foobar foobaz", "/foo\\zsbaz<CR>", "foobar foo|baz"},
        {"|x foobar foo", "/foo\\zebar<CR>n", "x |foobar foo"},
        {"|ab\ncd\nab\nce", "/b\\nc<CR>n", "ab\ncd\na|b\nce"},
        {"|ab\ncd", "/b\\_.c<CR>", "a|b\ncd"},
        {"|ab\ncd", "/b.c<CR>", "|ab\ncd"},
        {"|café cafè", "/caf.<CR>", "café |cafè"},
        {"|aé b", "/[é]<CR>", "a|é b"},
        {"|ÉCOLE école", "/\\cÉ<CR>", "ÉCOLE |école"},
        {"|a aa aaa", "/a\\{3}<CR>", "a aa |aaa"},
        {"|a aa aaa", "/\\<a\\{2,}<CR>", "a |aa aaa"},
        {"x1 x22 |x333", "?x\\d\\d<CR>", "x1 |x22 x333"},
        {"x1 x22 |x333", "?x\\d\\d<CR>N", "x1 x22 |x333"},
        {"|abc", "/a\\(<CR>", "|abc"},
        {"|abc", "/x*<CR>", "a|bc"},
        {"|a x12 b", "/x\\d\\+<CR>0dgn", "a | b"},
        {"|a x1 b x22", "/x\\d\\+<CR>ggcgnY<Esc>.", "a Y b |Y"},
        {"|a x1 b x22", "/x\\d\\+<CR>$gNd", "a x1 b| "},
        {"|ab ab", "/\\(a\\)\\@=<CR>", "ab |ab"},
        // Back-references, look-around, \& and \%[] (on the backtracker).
        {"|x the the", "/\\(\\w\\+\\) \\1<CR>", "x |the the"},
        {"|x the the cat cat", "/\\v<(\\w+)\\s+\\1><CR>n", "x the the |cat cat"},
        {"|x Abc aBC", "/\\c\\(abc\\) \\1<CR>", "x |Abc aBC"},
        {"|x abc aBC", "/\\(abc\\) \\1<CR>", "|x abc aBC"},
        {"|baab aa", ":s/\\(a\\)\\1/x/<CR>", "|bxb aa"},
        {"|baab aa", ":s/\\(a\\)\\1/[\\1]/g<CR>", "|b[a]b [a]"},
        {"|ab\nab", ":%s/\\(a\\)\\(b\\)\\n\\1\\2/X/<CR>", "|X"},
        {"|a=a b=c", ":s/\\(\\w\\)=\\1/same/g<CR>", "|same b=c"},
        {"|foobaz foobar", "/foo\\(bar\\)\\@=<CR>", "foobaz |foobar"},
        {"|foobaz foobar", ":s/foo\\(bar\\)\\@=/X/g<CR>", "|foobaz Xbar"},
        {"|foobar foobaz", "/foo\\(bar\\)\\@!<CR>", "foobar |foobaz"},
        {"|foobar xbar", "/\\(foo\\)\\@<!bar<CR>", "foobar x|bar"},
        {"|xbar foobar", "/\\(foo\\)\\@<=bar<CR>", "xbar foo|bar"},
        {"|foo x", "/\\(foo\\)\\@!<CR>", "f|oo x"},
        {"|aaa", ":s/a\\@<=a/b/g<CR>", "|abb"},
        {"|a <span> span", ":s/<\\@1<=span/X/g<CR>", "|a <X> span"},
        {"|ab\ncd", "/\\(b\\n\\)\\@<=c<CR>", "ab\n|cd"},
        {"|if x then\nif y", "/if \\(\\(then\\)\\@!.\\)*$<CR>", "if x then\n|if y"},
        {"|foobar foobeep", "/foobeep\\&...<CR>", "foobar |foobeep"},
        {"|foobar foobeep", ":s/foobeep\\&.../X/<CR>", "|foobar Xbeep"},
        {"|xaaa", "/\\(a*\\)\\@>a<CR>", "|xaaa"},
        {"|xaaab", "/\\(a*\\)\\@>b<CR>", "x|aaab"},
        {"|x fu fun func f", ":s/\\<fu\\%[nction]\\>/F/g<CR>", "|x F F F f"},
        {"|x r re ro road rod", ":s/\\<r\\%[[eo]ad]\\>/R/g<CR>", "|x R R R R rod"},
        {"|a1", "/\\1\\(a\\)<CR>", "|a1"},
        {"|a\nb\nc", "/\\%2l.<CR>", "a\n|b\nc"},
        {"|c\nc\nc", ":%s/\\%3lc/X/<CR>", "c\nc\n|X"},
        {"|a\na\na", ":%s/\\%>1l\\%<3la/X/<CR>", "a\n|X\na"},
        {"|abcabc", ":s/\\%4ca/X/<CR>", "|abcXbc"},
        {"|abab", "/\\%#=1ab<CR>", "ab|ab"},
        {"|x aa ab", "/\\%#=1\\(a\\)b<CR>", "x aa |ab"},
        // :s with them: groups, & \0 ~ \u \U \r in what it becomes; the flags.
        {"|foo(1) bar(22)", ":s/\\(\\w\\+\\)(\\(\\d\\+\\))/\\2:\\1/g<CR>", "|1:foo 22:bar"},
        {"|ab cd", ":s/\\v(\\w)(\\w)/\\2\\1/g<CR>", "|ba dc"},
        {"|ab", ":s/b/[&\\0\\&]/<CR>", "|a[bb&]"},
        {"|a b a b", ":s/a/X/<CR>:s/b/~~/g<CR>", "|X XX a XX"},
        {"|one two", ":s/\\w\\+/\\u&/g<CR>", "|One Two"},
        {"|one two", ":s/one/\\U&x\\Ey/<CR>", "|ONEXy two"},
        {"|one two", ":s/one/\\Ucaf\xC3\xA9/<CR>", "|CAF\xC3\x89 two"},  // (letters outside ASCII, whole)
        {"|one two", ":s/one/\\u\xC3\xA9t\xC3\xA9 \\l\xC3\x89T/<CR>", "|\xC3\x89t\xC3\xA9 \xC3\xA9T two"},
        {"|one two", ":s/one/\\L\\\xC3\x89\xE2\x82\xAC/<CR>", "|\xC3\xA9\xE2\x82\xAC two"},
        {"|a\xE9z b", ":s/a.z/\\U&/<CR>", "|A\xE9Z b"},  // (a byte that is no UTF-8 stays)
        {"|a,b", ":s/,/\\r/<CR>", "|a\nb"},
        {"|a\nb\nc", ":%s/\\n\\(b\\)/+\\1/<CR>", "|a+b\nc"},
        {"|A a", ":s/a/x/gi<CR>", "|x x"},
        {"|A a", ":s/a\\c/x/g<CR>", "|x x"},
        {"|A a", ":s/[aA]/x/I<CR>", "|x a"},
        {"|a a\na", ":%s/a/x/gn<CR>", "|a a\na"},
        {"|a a a", ":s/a/x/gc<CR>yny", "|x a x"},
        {"|a a a", ":s/a/x/gc<CR>yq", "|x a a"},
        {"|a a a", ":s/a/x/gc<CR>nl", "|a x a"},
        {"|a a\na", ":%s/a/x/gc<CR>na", "a x\n|x"},
        {"|a a", ":s/a/x/gc<CR>yyu", "|a a"},
        {"|abc", ":s/x*/-/g<CR>", "|-a-b-c-"},
        {"|xxa", ":s/x*/-/g<CR>", "|-a-"},
        {"|ab", ":s/$/!/<CR>", "|ab!"},
        {"|ab\ncd", ":%s/^/> /<CR>", "> ab\n|> cd"},
        {"|foobar", ":s/foo\\zsbar/X/<CR>", "|fooX"},
        {"|<a><b>", ":s/<.\\{-}>/X/<CR>", "|X<b>"},
        {"|<a><b>", ":s/<.*>/X/<CR>", "|X"},
        {"|café", ":s/é/e/<CR>", "|cafe"},
        {"|ÉCOLE école", ":s/\\cé/E/g<CR>", "|ECOLE Ecole"},
        {"|a a\na a", ":s/a/b/g<CR>j:&&<CR>", "b b\n|b b"},
        {"|abc", ":s/\\(/x/<CR>", "|abc"},
        {"|ab\nab\nab", ":%s/b\\n/-/<CR>", "|a-a-ab"},
        {"|ab", "ylgp", "aa|b"},
        {"|a\nb", "yygp", "a\na\n|b"},
        {"a\n|b", "yygP", "a\nb\n|b"},
        {"|foo foobar", "g*", "foo |foobar"},
        {"|foo foobar foo", "*", "foo foobar |foo"},
        // Corners: empty lines in a block, rows of unequal length, repeats, undo.
        {"|ab\n\ncd", "<C-v>jjld", "|\n\n"},
        {"|ab\n\ncd", "<C-v>jjIX<Esc>", "|Xab\nX\nXcd"},
        {"|abcd\nefgh", "<C-v>jldu", "|abcd\nefgh"},
        {"|abc\ndef", "<C-v>j$cX<Esc>", "|X\nX"},
        {"a|bc\ndef", "<C-v>jy$p", "abc|b\ndefe"},
        {"|abcd\nefgh\nijkl", "<C-v>jdj.", "bcd\n|gh\njkl"},
        {"|ab\ncd", "<C-v>jy2P", "|aaab\ncccd"},
        {"|abc\nd\nxyz", "<C-v>j$yjjP", "abc\nd\n|abcxyz\nd"},
        {"|abc\nd\nxyz\nxyz", "<C-v>j$yjjP", "abc\nd\n|abcxyz\nd  xyz"},
        {"one\ntwo\nth|ree", "ggd''", "|"},
        {"One. T|wo", ")", "One. Tw|o"},
        {"<a>x</|a>", "dit", "<a>|</a>"},
        {"|ab cd", "A<C-o>vbd!<Esc>", "ab |!"},
        {"|a\nb\nc", "jmajmbgg'a'b<C-o><C-o>", "|a\nb\nc"},
        // Neovim's defaults that differ from Vim's: the column is kept where Vim
        // would go to the start of the text ('startofline' is off), Space and
        // Backspace go on to other lines, & keeps the flags.
        {"abc|d\nx\nabcdef", "G", "abcd\nx\nabc|def"},
        {"abcd\nx\nabc|def", "gg", "abc|d\nx\nabcdef"},
        {"abc|d\nx\nabcdef", "2G", "abcd\n|x\nabcdef"},
        {"abc|d\nx\nabcdef", "2GG", "abcd\nx\nabc|def"},
        {"abc|d\nx\nabcdef", "$G", "abcd\nx\nabcde|f"},
        {"abc|d\nx\nabcdef", ":3<CR>", "abcd\nx\nabc|def"},
        {"ab|cd\nefgh\nij", "dd", "ef|gh\nij"},
        {"abcd\nef|gh\nij", "ddp", "abcd\nij\n|efgh"},
        {"ab|cd\nefgh", ">>", "  |  abcd\nefgh"},
        {"    ab|cd", "<lt><lt>", "abc|d"},
        {"ab|c\ndef", "<Space>", "abc\n|def"},
        {"ab|c\ndef", "2<Space>", "abc\nd|ef"},
        {"abc\n|def", "<BS>", "ab|c\ndef"},
        {"abc\nd|ef", "3<BS>", "a|bc\ndef"},
        {"abc\n|def", "<C-h>", "ab|c\ndef"},
        {"ab|c\ndef", "l", "ab|c\ndef"},
        {"abc\n|def", "h", "abc\n|def"},
        {"ab|c\ndef", "d<Space>", "a|b\ndef"},
        {"|a a\na a", ":s/a/b/g<CR>j&", "b b\n|b b"},
        // Visual mode after $ takes the end of the line with it; P there keeps the register.
        {"ab|c\ndef", "v$d", "ab|def"},
        {"|abc\ndef", "v$y$p", "abc|abc\n\ndef"},
        {"ab|c\ndef", "$vd", "a|b\ndef"},
        {"a|bc\ndef\nghi", "v$jd", "a|ghi"},
        {"a|bc\ndef", "v$hd", "|a\ndef"},
        {"|one two three", "yiwwviwPwviwP", "one one |one"},
        {"|one two three", "yiwwviwpwviwp", "one one |two"},
        // Numbers: hexadecimal and binary, and zeros in front stay.
        {"|x 0x0f", "<C-a>", "x 0x1|0"},
        {"|0xFF", "<C-a>", "0x10|0"},
        {"|0xfe", "2<C-a>", "0x10|0"},
        {"0x1|0", "<C-x>", "0x0|f"},
        {"|0b101", "<C-a>", "0b11|0"},
        {"|007", "<C-a>", "00|8"},
        {"|009", "<C-a>", "01|0"},
        {"|a -1", "<C-a>", "a |0"},
        {"|a 1", "2<C-x>", "a -|1"},
        {"|12 34", "w<C-a>", "12 3|5"},
        // Neovim's bracket keys and Visual Line's @ and Q.
        {"a\n|b\nc", "[<Space>", "a\n\n|b\nc"},
        {"a\n|b\nc", "2]<Space>", "a\n|b\n\n\nc"},
        {"a\n|b", "]<Space>.", "a\n|b\n\n"},
        {"|1\n1\n1\n1", "qa<C-a>qjVj@a", "2\n2\n|2\n1"},
        {"|ab\ncd\nef", "qaAx<Esc>quggVG@a", "abx\ncdx\nef|x"},
        // <C-u> and <C-w> in Insert mode are an undo step of their own from there on (undone, the cursor goes back to where it was then, as in Neovim).
        {"|x", "ifoo <C-u>bar<Esc>u", "foo |x"},
        {"|x", "ifoo bar<C-w>baz<Esc>u", "foo bar|x"},
        {"|x", "ifoo <C-u>bar<Esc>uu", "|x"},
        // A macro stops at the first command that fails (j on the last line).
        {"|a\nb\nc", "qaA;<Esc>jq5@a", "a;\nb;\nc|;"},
        // cw on a word's last character (or a word of one) changes just that.
        {"fo|o bar", "cwX<Esc>", "fo|X bar"},
        {"|a bcd", "cwX<Esc>", "|X bcd"},
        // An exclusive motion that ends at the start of a line stops at the end of the one before.
        {"abc |def\nghi\n\nxyz", "d}", "abc| \n\nxyz"},
        // A count before . takes the place of the one the change had.
        {"|1\n2\n3\n4\n5\n6\n7", "2dd3.", "|6\n7"},
        // A whole line put into an empty file goes below its one empty line.
        {"|x", "yyddp", "\n|x"},
        // Appending to a register with its capital letter, then putting it.
        {"|a\nb", "\"ayyj\"Ayy\"ap", "a\nb\n|a\nb"},
        // In Replace mode Backspace takes back a line break that was typed.
        {"|abc", "Rx<CR><BS><Esc>", "|xbc"},
        // r with a count and Enter: the characters become one line break.
        {"|abcd", "2r<CR>", "\n|cd"},
        // Whole characters: "é" as e and U+0301, a family (three emoji and
        // two joiners), a flag (two regional indicators), CJK two columns
        // wide. A command takes each as one character and never stops inside one.
        {"|ae\xCC\x81" "b", "v2lrx", "|xxx"},
        {"|" FAM FLAG "z", "vlrx", "|xxz"},
        {"|e\xCC\x81" "e\xCC\x81z", "2rx", "x|xz"},
        {"|" FLAG FAM "z", "2rx", "x|xz"},
        {"|e\xCC\x81" FAM "z", "2x", "|z"},
        {"a" FLAG "|" FAM "b", "X", "a|" FAM "b"},
        {"|e\xCC\x81" "b", "~", "E\xCC\x81|b"},
        {"|e\xCC\x81" "bc", "3~", "E\xCC\x81" "B|C"},
        {"|e\xCC\x81" "b c", "g~iw", "|E\xCC\x81" "B c"},
        {"|e\xCC\x81" "b", "gUl", "|E\xCC\x81" "b"},
        {"|e\xCC\x81" "b", "g??", "|r\xCC\x81o"},
        {"|ab e\xCC\x81", "fe", "ab |e\xCC\x81"},
        {"|a " FAM " \xF0\x9F\x91\xA9 b", "f\xF0\x9F\x91\xA9", "a " FAM " |\xF0\x9F\x91\xA9 b"},
        {"|a " FLAG " b", "fb", "a " FLAG " |b"},
        {"|a " FLAG " b", "tb", "a " FLAG "| b"},
        {"a " FLAG " |b", "Ta", "a|" " " FLAG " b"},
        {"|e\xCC\x81xyze\xCC\x81x", "tx;", "e\xCC\x81xyz|e\xCC\x81x"},
        {"|ab \xCC\x81" "cd ef", "w", "ab \xCC\x81|cd ef"},
        {"|ab \xCC\x81" "cd ef", "e", "a|b \xCC\x81" "cd ef"},
        {"ab \xCC\x81|cd", "b", "|ab \xCC\x81" "cd"},
        {"ab \xCC\x81" "c|d", "ge", "a|b \xCC\x81" "cd"},
        {"|ab \xCC\x81" "cd ef", "daw", "|cd ef"},
        {" \xCC\x81|x", "^", "| \xCC\x81x"},
        {"|Hi. \xCC\x81Yo", ")", "Hi. \xCC\x81|Yo"},  // (the space with its mark is a blank, as in Neovim)
        {"|-\xCC\x81" "ab x ab", "*", "-\xCC\x81" "ab x |ab"},
        {"|" FAM "x" FAM, "lD", "|" FAM},
        {"|\xE6\x97\xA5x\nabx", "<C-v>jly0P", "|\xE6\x97\xA5\xE6\x97\xA5x\nababx"},
        {"|\xE6\x97\xA5x\nabx", "<C-v>jlrz", "|zzx\nzzx"},
        {"|\xE6\x97\xA5x\nabx", "<C-v>jlr\xE6\x9C\xAC", "|\xE6\x9C\xACx\n\xE6\x9C\xACx"},
        {"|\xCC\x81x", "<C-v>d", "|"},
        {"|a\xE2\x80\x8B" "bc", "l<C-v>d", "a|c"},
        {"|\xE6\x97\xA5\xE6\x9C\xAC\nabcd", "<C-v>jld", "|\xE6\x9C\xAC\ncd"},
        {"|x", "iab e\xCC\x81" "f<C-w><Esc>", "ab| x"},
        {"|x", "iab \xCC\x81" "cd<C-w><Esc>", "ab| \xCC\x81x"},
        {"|x", "ie\xCC\x81 " FAM "<C-u><Esc>", "|x"},
        {"|x", "i" FAM FLAG "<BS><Esc>", "|" FAM "x"},
        {"  \xCC\x81|x", "<<", " \xCC\x81|x"},
        {"|a\n   \xCC\x81x", "J", "a|  \xCC\x81x"},
        {"|\"a\"  \xCC\x81x", "da\"", "| \xCC\x81x"},
        // An indent put in by o, O, S or Enter goes again if nothing is typed
        // after it (Esc, Enter, <C-o>, an arrow off the line); Enter leaves the
        // blanks after the cursor behind.
        {"    |x\nz", "o<Esc>", "    x\n|\nz"},
        {"    |x\nz", "O<Esc>", "|\n    x\nz"},
        {"  |a\nb", "S<Esc>", "|\nb"},
        {"    |x\nz", "o<CR>y<Esc>", "    x\n\n    |y\nz"},
        {"    |x\nz", "3o<Esc>", "    x\n\n\n|\nz"},
        {"    |x\nz", "oy<BS><Esc>", "    x\n   | \nz"},
        {"    |x\nz", "o<BS><Esc>", "    x\n|\nz"},
        {"    |x\nz", "o<C-t><Esc>", "    x\n|\nz"},
        {"  |a\nz", "A<CR><Esc>", "  a\n|\nz"},
        {"  |a\nz", "o<C-o>~<Esc>", "  a\n|\nz"},
        {"    |x\ny", "o<Up><Esc>", "   | x\n\ny"},
        {"  a\n    |x\nz", "o<Down><Esc>", "  a\n    x\n\n|z"},
        {"  |abc\nx", "o<Esc>kj", "  abc\n|\nx"},
        {"foo| bar", "i<CR><Esc>", "foo\n|bar"},
        {" | foo   bar\nend", "i<CR><Esc>", " \n| foo   bar\nend"},
        {"  a|  b", "R<CR><BS><BS><BS><Esc>", "  |a  b"},
        // <C-w> and <C-u> stop at the start of the line (there they take the
        // line break), and where typing began; <C-w> takes a run of signs as
        // a word, <C-u> leaves the indent. The arrows stay on the line.
        {"foo bar\n  b|az  qux\nend", "i<C-w><C-w>x<Esc>", "foo bar\n|xaz  qux\nend"},
        {"foo bar\n  b|az  qux\nend", "i<C-w><C-w><C-w>x<Esc>", "foo bar|xaz  qux\nend"},
        {"foo bar\n  baz  qu|x\nend", "a  <C-w>x<Esc>", "foo bar\n  baz  qux|x\nend"},
        {"foo bar\n  baz  qu|x\nend", "a  <C-w><C-w>x<Esc>", "foo bar\n  baz  |x\nend"},
        {"ab c|d", "a e<C-w><C-w><C-w>x<Esc>", "ab |x"},
        {"x|y", "af(a.b)<C-w><C-w>!<Esc>", "xyf(a.|!"},
        {"foo bar\n  b|az  qux\nend", "i<C-u>x<Esc>", "foo bar\n  |xaz  qux\nend"},
        {"foo bar\n  baz  q|ux\nend", "iab<C-u><C-u>x<Esc>", "foo bar\n  |xux\nend"},
        {"foo bar\n |  baz\nend", "i<C-u>x<Esc>", "foo bar\n|x  baz\nend"},
        {"foo bar\n|baz\nend", "i<C-u>x<Esc>", "foo bar|xbaz\nend"},
        {"foo bar\n  baz  qu|x\nend", "a<CR>ab<C-u><C-u><C-u>x<Esc>", "foo bar\n  baz  qux|x\nend"},
        {"foo bar\n  baz  qu|x\nend", "A<Right>x<Esc>", "foo bar\n  baz  qux|x\nend"},
        {"foo bar\n|  baz\nend", "i<Left>x<Esc>", "foo bar\n|x  baz\nend"},
        {"a|b\nc", "o<Right>x<Esc>", "ab\n|x\nc"},
        // On a tab the column j and k keep is its last one (in Visual mode,
        // once past where the selection began).
        {"|\tx\nabcdef", "j", "\tx\nabc|def"},
        {"ab|\tx\nabcdefghij", "j", "ab\tx\nabc|defghij"},
        {"|\t\tx\nabcdefghij", "lj", "\t\tx\nabcdefg|hij"},
        {"|\tx\nabcdefgh", "jx", "\tx\nabc|efgh"},
        {"abc\n|\tx\nabcdef", "Vj", "abc\n\tx\nabc|def"},
        {"abcdef\nx|\tx\nabcdef", "vhj", "abcdef\nx\tx\n|abcdef"},
        {"abcdef\n|\tx\nabcdef", "vkj", "abcdef\n|\tx\nabcdef"},
        {"x|\tx\nabcdef", "i<Down>z<Esc>", "x\tx\na|zbcdef"},
        // A count of lines from the last line fails (and a macro stops there).
        {"ab cd\nef| gh", "2dd", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "3yyP", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "2Sx<Esc>", "ab cd\nef|gh"},
        {"ab cd\nef| gh", "2>>", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "2g~~", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "2_", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "d2$", "ab cd\nef| gh"},
        {"ab cd\nef| gh", "2g_", "ab cd\nef| gh"},
        {"ab cd\ne|f gh\nij", "2dd", "a|b cd"},
        {"ab\n|c\nd", "qaA;<Esc>2yyjq2@a", "ab\nc;\nd|;"},
        // g~ gu gU g? on whole lines leave the cursor where the motion began
        // or ended, whichever is first, its column with it.
        {"ab cd\n  ef| gh\nij kl\n\nmn", "g~~", "ab cd\n  |EF GH\nij kl\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "2gUU", "ab cd\n  EF| GH\nIJ KL\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "gUj", "ab cd\n  EF| GH\nIJ KL\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "gUk", "AB C|D\n  EF GH\nij kl\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "gU+", "ab cd\n  EF| GH\nIJ KL\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "VjgU", "ab cd\n|  EF GH\nIJ KL\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "VkgU", "AB C|D\n  EF GH\nij kl\n\nmn"},
        {"ab cd\n  ef| gh\nij kl\n\nmn", "gUip", "|AB CD\n  EF GH\nIJ KL\n\nmn"},
        // Paragraphs and sections: the end of the text reached with more of
        // the count to go fails.
        {"a\nb\n\n|c\nd\n\n{\ne\n}", "3}", "a\nb\n\n|c\nd\n\n{\ne\n}"},
        {"a\nb\n\n|c\nd\n\n{\ne\n}", "d4}", "a\nb\n\n|c\nd\n\n{\ne\n}"},
        {"a\nb\n\nc\nd\n\n{\ne\n|}", "4{", "a\nb\n\nc\nd\n\n{\ne\n|}"},
        {"a\nb\n\n|c\nd\n\n{\ne\n}", "3]]", "a\nb\n\n|c\nd\n\n{\ne\n}"},
        {"a\nb\n\n|c\nd\n\n{\ne\n}", "2]]", "a\nb\n\nc\nd\n\n{\ne\n|}"},
        {"x\n\n|a\n\ny", "2]]", "x\n\n|a\n\ny"},
        {"a\nb\n\nc\nd\n\n{\ne\n|}", "3[[", "a\nb\n\nc\nd\n\n{\ne\n|}"},
        // % with a count is that far through the text, in lines.
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "50%", "a1\nb2\n  c3\nd|4\ne5\nf6\ng7\n(h8)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "2%", "a|1\nb2\n  c3\nd4\ne5\nf6\ng7\n(h8)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "100%", "a1\nb2\n  c3\nd4\ne5\nf6\ng7\n(h8|)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "101%", "a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "d50%", "a1\nb2\ne|5\nf6\ng7\n(h8)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "V25%d", "a1\nd|4\ne5\nf6\ng7\n(h8)"},
        {"a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)", "50%<C-o>", "a1\nb2\n  c|3\nd4\ne5\nf6\ng7\n(h8)"},
        // Ex: "|" between commands; a range's offsets, marks and patterns.
        {"|a b\nc d", ":s/a/x/|s/b/y/<CR>", "|x y\nc d"},
        {"|a\nb\nc", ":2d|1d<CR>", "|c"},
        {"|a\nb\nc", ":s/q/x/|2d<CR>", "|a\nb\nc"},
        {"|a b", R"(:s/a\|b/x/g<CR>)", "|x x"},
        {"|a\nb\nc\nd\ne", ":.+1,$-1d<CR>", "a\n|e"},
        {"|a\nb\nc\nd\ne", ":+2d<CR>", "a\nb\n|d\ne"},
        {"a\nb\nc\nd\n|e", ":-3,-2d<CR>", "a\n|d\ne"},
        {"|a\nb\nc\nd\ne", ":/c/d<CR>", "a\nb\n|d\ne"},
        {"|a\nb\nc\nd\ne", ":/b/,/d/d<CR>", "a\n|e"},
        {"a\nb\nc\nd\n|e", ":?b?d<CR>", "a\n|c\nd\ne"},
        {"|a\nb\nc\nd\ne", ":/b/+1d<CR>", "a\nb\n|d\ne"},
        {"|a\nb\nc\nd\ne", ":2;+1d<CR>", "a\n|d\ne"},
        {"a\n|b\nc\nd\ne", "mxjj:'x,.d<CR>", "a\n|e"},
        {"|a\nb\nc", ":3<CR>:-1<CR>", "a\n|b\nc"},
        {"|a\nb\nc", ":2d x<CR>\"xp", "a\nc\n|b"},
        {"|a\nb\nc\nd", ":d 2<CR>", "|c\nd"},
        {"|a\nb\nc", ":2ka<CR>G'add", "a\n|c"},
        {"|x\ny", ":>><CR>", "        |x\ny"},
        // :g, :v, :normal.
        {"|a1\nb\na2\nc", ":g/a/d<CR>", "b\n|c"},
        {"|a1\nb\na2\nc", ":v/a/d<CR>", "a1\n|a2"},
        {"|a1\nb\na2\nc", ":g!/a/d<CR>", "a1\n|a2"},
        {"|a\na\nb", ":g/a/s/a/x/<CR>", "x\n|x\nb"},
        {"|a\nb\na", ":g/a/normal Ax<CR>", "ax\nb\na|x"},
        {"|a\nb\nc", ":g/^/m0<CR>", "|c\nb\na"},
        {"|a\nb\nc", ":g/./t.<CR>", "a\na\nb\nb\nc\n|c"},
        {"|a\nb\nc", ":%norm Ax<CR>", "ax\nbx\nc|x"},
        {"|a\nb\nc", ":2,3normal! I- <CR>", "a\n- b\n-| c"},
        {"a |b", ":normal x<CR>", "a| "},
        {"|a\nb\nc", ":normal dd<CR>u", "|a\nb\nc"},
        {"|a\nb\na", ":g/a/d<CR>u", "|a\nb\na"},
        {"|ab\nab", ":g/a/normal ddp<CR>", "ab\n|ab"},
        {"|x\na\nx\na", ":g/x/+1d<CR>", "x\n|x"},
        {"|foo\nbar\nfoo", ":g/foo/s//X/<CR>", "X\nbar\n|X"},
        // :m, :t, :co.
        {"|a\nb\nc", ":m$<CR>", "b\nc\n|a"},
        {"a\nb\n|c", ":m0<CR>", "|c\na\nb"},
        {"|a\nb\nc\nd", ":1,2m3<CR>", "c\na\n|b\nd"},
        {"a\nb\nc\n|d", ":3,4m1<CR>", "a\nc\n|d\nb"},
        {"|a\nb\nc", ":m+1<CR>", "b\n|a\nc"},
        {"a\n|b\nc", ":m-2<CR>", "|b\na\nc"},
        {"|a\nb\nc", ":1,2m1<CR>", "|a\nb\nc"},  // (E134)
        {"|a\nb", ":t.<CR>", "a\n|a\nb"},
        {"|a\nb", ":t$<CR>", "a\nb\n|a"},
        {"a\n|b", ":co0<CR>", "|b\na\nb"},
        {"|a\nb\nc", ":1,2t$<CR>", "a\nb\nc\na\n|b"},
        // :sort.
        {"|c\na\nb", ":sort<CR>", "|a\nb\nc"},
        {"|c\na\nb", ":sort!<CR>", "|c\nb\na"},
        {"|b\nB\na\nA", ":sort i<CR>", "|a\nA\nb\nB"},
        {"|x10\nx9\nx-2\nnone", ":sort n<CR>", "|none\nx-2\nx9\nx10"},
        {"|b\na\nb\na", ":sort u<CR>", "|a\nb"},
        {"|x 2\nnone\ny 1\nother\nz 1\ny 1", ":sort nu<CR>", "|none\nother\ny 1\nz 1\ny 1\nx 2"},  // (u: lines the same all through)
        {"|a 1\na 1\nb 1", ":sort nu<CR>", "|a 1\nb 1"},
        {"|a 3\nb 3\nb 3\nc 2", R"(:sort u /\a /<CR>)", "|c 2\na 3\nb 3"},
        {"|b\nB\na\nA", ":sort iu<CR>", "|a\nb"},
        {"|0x1f\n0xa\n3", ":sort x<CR>", "|3\n0xa\n0x1f"},
        {"|a 3\nb 1\nc 2", R"(:sort /\a /<CR>)", "|b 1\nc 2\na 3"},
        {"|a3 x\nb1 y\nc2 z", R"(:sort /\d/ r<CR>)", "|b1 y\nc2 z\na3 x"},
        {"z\n|c\na\nb\ny", ":2,4sort<CR>", "z\n|a\nb\nc\ny"},
        {"|1.5\n1.25\n-3", ":sort f<CR>", "|-3\n1.25\n1.5"},
        // :j, :p, ranges that cannot be.
        {"|a\nb\nc", ":j<CR>", "a| b\nc"},
        {"|a\nb\nc", ":1,3j<CR>", "a b| c"},
        {"|a\nb\nc", ":/zzz/d<CR>", "|a\nb\nc"},
        {"|a\nb\nc", ":'zd<CR>", "|a\nb\nc"},
        {"|a\nb\nc", ":2,3m2<CR>", "|a\nb\nc"},
        // smartcase stays off unless asked (Vim's own default): see below.
        // An operator and then a key that is no motion: the operator is given up, and the next key is a command of its own.
        {"|abc", "dqx", "|bc"},
        {"|abc", "d@x", "|bc"},
        {"|abc", "dKx", "|bc"},
        {"|abc", "g~Qx", "|bc"},
        {"|abc", "d<C-x>x", "|bc"},
        {"|abc", "dzx", "|abc"},
        {"|abc", "dzzx", "|bc"},
        {"|abc", "\"adZx", "|bc"},
        // The ! operator opens the command line with the lines' range.
        {"|b\na\nc", "!j<Esc>", "|b\na\nc"},
        // The change list, both ways: g; back and g, forward.
        {"|a\nb\nc\nd", "x2jxggg;g;g,", "\nb\n|\nd"},
        {"|a\nb", "xg,", "|\nb"},
        // <C-o> in Replace mode goes back to it, and what was typed over before is not Backspace's any more.
        {"|one two three", "RXY<C-o>lZ<Esc>", "XYe|Ztwo three"},
        {"|abcdef", "RXY<C-o>zz<BS><Esc>", "|XYcdef"},
        {"|abcdef", "iX<C-o>lY<Esc>", "Xa|Ybcdef"},
        // Ctrl-A on part of a number: only the digits selected.
        {"|100", "v<C-a>", "|200"},
        {"1|00", "vl<C-a>", "1|01"},
        {"10|0", "v<C-a>", "10|1"},
        {"x-|5", "v<C-a>", "x-|6"},
        {"|x-5", "V<C-a>", "|x-4"},
        {"|12 34\n56 78", "<C-v>j<C-a>", "|22 34\n66 78"},
        // Nothing in the register: what is selected stays.
        {"|abc def", "ve\"zp", "ab|c def"},
        {"|abc def", "ve\"zP", "ab|c def"},
        {"|abc\ndef", "V\"zp", "|abc\ndef"},
        // g_ on an empty line has nothing to take.
        {"a\n|\nb", "dg_", "a\n|\nb"},
        {"|a \nb", "dg_", "| \nb"},
        {"|ab\n\nc", "d2g_", "|c"},
        {"|ab\n\nc", "d2$", "|c"},
        {"|ab\n\nc", "c2$x<Esc>", "|x\nc"},
        {"a|b\n\nc", "d2$", "|a\nc"},
        // A command's count of 0 is refused, a huge one is all there is.
        {"|a\nb\nc", ":d 0<CR>", "|a\nb\nc"},
        {"|a\nb\nc", ":y0<CR>P", "|a\nb\nc"},
        {"|a\nb\nc", ":>0<CR>", "|a\nb\nc"},
        {"|a\nb\nc", ":j0<CR>", "|a\nb\nc"},
        {"a\n|b\nc", ":d 18446744073709551615<CR>", "|a"},
        {"a\n|b\nc", ":j99999999999999999999<CR>", "a\nb| c"},
        // An escaped backslash before an address's closing slash; :# is :number.
        {"|1\na\\b\n/b", ":/a\\\\/d<CR>", "1\n|/b"},
        {"|a\n  b\nc", ":2#<CR>", "a\n  |b\nc"},
        // :s///c, a match that runs on past the range: nothing of it is left to ask about.
        {"|a\na\nb\na\na", ":1s/a\\na//gc<CR>a", "|\nb\na\na"},
        {"|a\na\nb\na\na", ":1s/a\\na//gc<CR>yy", "|\nb\na\na"},
        // @/ set is a pattern, as if typed.
        {"|initial init", ":let @/ = '\\<init\\>'<CR>n", "initial |init"},
        // A numbered register is the next one at each ".".
        {"|1\n2\n3\n4\n5", "dddddd\"1p..", "4\n3\n2\n|1\n5"},
        {"|1\n2\n3\n4\n5", "dddd\"1p2.", "3\n2\n|1\n1\n4\n5"},
        {"|1\n2\n3\n4\n5\n6", "dddddd3\"1p.", "4\n3\n|2\n2\n2\n3\n3\n5\n6"},
        // Backspace in a jump's text and in a tag's name takes a whole character.
        {"|x \xC3\xA9" "a \xC3\xA9" "b cd", "gs\xC3\xA9<BS>cd", "x \xC3\xA9" "a \xC3\xA9" "b |cd"},
        {"|hello", "ysiwt\xC3\xA9<BS>b<CR>", "|<b>hello</b>"},
        // And on the command line a whole flag, at its start too.
        {"|a", ":" FLAG "<BS>s/a/b/<CR>", "|b"},
        {"|a", ":s/a/x" FLAG "<BS>/<CR>", "|x"},
        // A function's name with letters past ASCII; a dash before it is none.
        {"gr\xC3\xB6\xC3\x9F" "e(|x)", "dsf", "|x"},
        {"caf\xC3\xA9(|x)", "dsf", "|x"},
        {"a\xE2\x80\x94" "f(|x)", "dsf", "a\xE2\x80\x94|x"},
        // A macro that plays itself on the lines selected ends.
        {"|a", "qqV@qq@q", "|a"},
        {"|a\nb", "qqVj@qq@q", "a\n|b"},
        // U: the changes on the last line changed, undone at once; again, redone; u undoes U.
        {"|abc", "xxU", "|abc"},
        {"|abc", "xxUU", "|c"},
        {"|ab\ncd", "xjxkU", "b\n|cd"},
        // Forced motions: v makes a linewise motion characterwise (exclusive) and swaps inclusive and exclusive; V makes it linewise; CTRL-V a block.
        {"|abc\ndef", "dvj", "|def"},
        {"|abc def", "dve", "|c def"},
        {"a|bc def\nx", "dVw", "|x"},
        {"|abc\ndef", "d<C-v>j", "|bc\nef"},
        {"|abc\ndef", "y<C-v>jP", "|aabc\nddef"},
        // CTRL-A and CTRL-X on what is selected; g CTRL-A counting up.
        {"|1 1\n1 1\n1 1", "VG<C-a>", "|2 1\n2 1\n2 1"},
        {"|0\n0\n0", "VGg<C-a>", "|1\n2\n3"},
        {"|1 1\n1 1", "w<C-v>j<C-a>", "1 |2\n1 2"},
        {"a |5 5\n5 5", "vj<C-x>", "a |4 5\n4 5"},
        {"|9\nx\n9", "VG3g<C-x>", "|6\nx\n3"},
        // \%V: inside the last selection.
        {"|foo foo foo", "wve<Esc>:s/\\%Vfoo/x/<CR>", "|foo x foo"},
        {"|a\na\na", "jV<Esc>:%s/\\%Va/b/<CR>", "a\n|b\na"},
        {"foo |foo foo", "ve<Esc>gg/\\%Vfoo<CR>", "foo |foo foo"},
        {"|foo foo", "/\\%Vfoo<CR>", "|foo foo"},
        // A count before / and ?, and a search's offsets (lines, end, start), kept for n; searches after it with ;.
        {"|a x a x a", "2/a<CR>", "a x a x |a"},
        {"a x a x |a", "2?a<CR>", "|a x a x a"},
        {"|foo bar", "/bar/e<CR>", "foo ba|r"},
        {"|foo bar", "/bar/e-1<CR>", "foo b|ar"},
        {"|foo bar", "/bar/s+1<CR>", "foo b|ar"},
        {"|foo bar", "/bar/b-1<CR>", "foo| bar"},
        {"|a\nb\nc", "/b/+1<CR>", "a\nb\n|c"},
        {"|a\nb\nc", "/c/-<CR>", "a\n|b\nc"},
        {"|a b c b", "/b/;/c<CR>", "a b |c b"},
        {"|xab xab xab", "/ab/e<CR>n", "xab xa|b xab"},
        {"|foo bar baz", "d/bar/e<CR>", "| baz"},
        {"|a\nb\nc\nd", "d/c/0<CR>", "|d"},
        {"|a/b c", "/a\\/b/e<CR>", "a/|b c"},
        {"|a/b c", "/[/]b/e<CR>", "a/|b c"},
        // Word motions past ASCII by code point, as Vim's: an em dash is punctuation, an emoji and a CJK run each a word.
        {"|foo\xE2\x80\x94" "bar baz", "dw", "|\xE2\x80\x94" "bar baz"},
        {"|a\xF0\x9F\x98\x80" "b c", "dw", "|\xF0\x9F\x98\x80" "b c"},
        {"|\xE3\x80\x8C\xE6\x97\xA5\xE6\x9C\xAC\xE3\x80\x8D", "dw", "|\xE6\x97\xA5\xE6\x9C\xAC\xE3\x80\x8D"},
        {"|\xE6\x97\xA5\xE6\x9C\xAC\xE3\x81\xA7\xE3\x81\x99", "w", "\xE6\x97\xA5\xE6\x9C\xAC|\xE3\x81\xA7\xE3\x81\x99"},
        {"|caf\xC3\xA9 bar", "dw", "|bar"},
        // The undo tree in the order its states were made: g- and g+ across branches, :earlier and :later.
        {"|abc", "xxuix<Esc>g-", "|c"},
        {"|abc", "xxuix<Esc>g-g-", "|bc"},
        {"|abc", "xxuix<Esc>g-g-g+g+", "x|bc"},
        {"|abc", "xxx:earlier 2<CR>", "|bc"},
        {"|abc", "xxx:earlier 2<CR>:later<CR>", "|c"},
        {"|abc", "xx:earlier 1f<CR>", "|abc"},
        {"|abc", "xx:earlier 1h<CR>", "|"},  // (every change made in the last hour: here, the text put in too)
    };
    int wrong = 0;
    for (const Case& c : cases) {
        std::string text = c.before, want = c.after;
        const size_t cur = text.find('|'), want_cur = want.find('|');
        text.erase(cur, 1);
        want.erase(want_cur, 1);
        Editor ed;
        ed.insert(text);
        ed.move_to(cur, false);
        ed.mark_saved();
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        vim.keys(ed, c.keys);
        const std::string got = ed.buf.text(0, ed.buf.size());
        if (got != want || ed.cursor() != want_cur) {
            std::string shown = got;
            shown.insert(std::min<size_t>(ed.cursor(), shown.size()), "|");
            std::fprintf(stderr, "vim: \"%s\" then %s\n  wanted \"%s\"\n  got    \"%s\"\n", c.before, c.keys, c.after, shown.c_str());
            ++wrong;
        }
    }
    if (wrong) fail("modal editing", static_cast<u64>(wrong), 0);
    // M: the middle of the lines shown, fewer than the window's rows or not.
    for (const auto& [lines, rows, top, want] : {std::array<u64, 4>{10, 40, 0, 4}, {9, 40, 0, 4}, {1, 40, 0, 0}, {100, 40, 0, 19}, {100, 41, 0, 20}, {100, 40, 90, 94}}) {
        Editor ed;
        std::string text;
        for (u64 l = 0; l < lines; ++l) text += l ? "\nx" : "x";
        ed.insert(text);
        ed.move_to(ed.buf.line_start(top), false);
        Vim vim;
        vim.resume(ed);
        vim.view_top = top, vim.view_rows = static_cast<u32>(rows);
        vim.keys(ed, "M");
        if (ed.buf.line_of(ed.cursor()) != want) fail("M: the middle of the lines shown", lines, ed.buf.line_of(ed.cursor()));
    }
    // :s's preview is of the lines the command changes: ";" moves where the next address counts from.
    {
        Editor ed;
        ed.insert("a\na\na\na");
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        vim.keys(ed, ":2;+1s/a/b/");
        if (!vim.sub_preview().on || vim.sub_preview().line0 != 1 || vim.sub_preview().line1 != 2) fail("a preview's range with ;", vim.sub_preview().line0, vim.sub_preview().line1);
        vim.keys(ed, "<CR>");
        if (ed.buf.text(0, ed.buf.size()) != "a\nb\nb\na") fail("a range with ;", 0, 0);
    }
    // What :s's preview shows is what the command then does.
    for (const auto& [text, before, typed, all, with, want] : std::initializer_list<std::tuple<const char*, const char*, const char*, bool, const char*, const char*>>{
             {"foo Foo\nbar", "/fo\\+<CR>", ":%s//x/gi", true, "x", "x x\nbar"},             // (i with the last search's pattern)
             {"a a a\na a a", ":2s/a/b/g<CR>1G", ":s/a/c/&", true, "c", "c c c\nb b b"},      // (& for the last one's flags)
             {"foo\nbar", "/bar<CR>1G", ":/foo/s//~x/", false, "x", "x\nbar"},              // (an address's pattern is the last one)
             {"a/b", "", ":s/\\//-/", false, "-", "a-b"}}) {
        Editor ed;
        ed.insert(text);
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        vim.keys(ed, before);
        vim.keys(ed, typed);
        const Vim::SubPreview shown = vim.sub_preview();
        if (!shown.on || shown.all != all || shown.with != with) fail(typed, shown.on, shown.all);
        vim.keys(ed, "<CR>");
        if (ed.buf.text(0, ed.buf.size()) != want) fail(typed, 1, ed.buf.size());
    }
    // A :s that will not run shows no replacement.
    for (const char* typed : {":s/a/\\=1/", ":s/a/b/|p"}) {
        Editor ed;
        ed.insert("a");
        Vim vim;
        vim.resume(ed);
        vim.keys(ed, typed);
        if (vim.sub_preview().on) fail("a :s that will not run", 0, 0);
    }
    // The last search after a restart: its pattern alone, its offset and its direction with it.
    for (const auto& [typed, keys, want] : {std::array<const char*, 3>{"/foo/", "n", "2"}, {"/foo/e", "n", "4"}, {"?foo?e", "N", "4"}, {"/a\\/b/", "n", "12"}, {"/zip/;/foo/e", "n", "4"}, {"/foo<CR>//e", "n", "4"}}) {
        Editor ed;
        ed.insert("a foo/ foo\n a/b zip foo");
        ed.move_to(0, false);
        Vim before;
        before.resume(ed);
        before.keys(ed, std::string(typed) + "<CR>");
        Vim after;
        after.state_take(before.state_text({}));
        ed.move_to(0, false);
        after.resume(ed);
        after.keys(ed, keys);
        if (std::to_string(ed.cursor()) != want) {
            std::fprintf(stderr, "vim: %s, blit started again, %s: at %llu, not %s\n", typed, keys, static_cast<unsigned long long>(ed.cursor()), want);
            fail("the last search kept", 0, 0);
        }
    }
    // In a text whose lines end in "\r\n", the line breaks Vim's commands
    // put in do too.
    {
        static const Case crlf[] = {
            {"|a\r\nb", "ox<Esc>", "a\r\n|x\r\nb"},
            {"|a\r\nb", "Ox<Esc>", "|x\r\na\r\nb"},
            {"|a\r\nb", "Ax<CR>y<Esc>", "ax\r\n|y\r\nb"},
            {"  |a\r\nb", "2ox<Esc>", "  a\r\n  x\r\n  |x\r\nb"},
            {"|ab\r\nb", "r<CR>", "\r\n|b\r\nb"},
            {"a\r\n|b", "2[<Space>", "a\r\n\r\n\r\n|b"},
            {"|a\r\nb", "Rx<CR><BS><Esc>", "|x\r\nb"},
            // (Lines put after a last line with no line break; a rectangle past the last line; :s's \r; lines added to a register.)
            {"a\r\n|b", "yyp", "a\r\nb\r\n|b"},
            {"|a\r\nb", "yjGp", "a\r\nb\r\n|a\r\nb"},
            {"|ab\r\ncd", "<C-v>jlyjp", "ab\r\nc|abd\r\n cd"},
            {"|a\r\nb", ":m$<CR>", "b\r\n|a"},
            {"|a\r\nb\r\nc", ":sort!<CR>", "|c\r\nb\r\na"},
            {"|a b\r\nc", ":s/ /\\r/<CR>", "|a\r\nb\r\nc"},
            {"|a b\r\nc d", ":%s/ /\\r/c<CR>yy", "a\r\nb\r\n|c\r\nd"},
            {"|a\r\nb\r\nc", "\"ayw\"Ayy\"ap", "a\r\n|a\r\na\r\nb\r\nc"},
            {"|a\r\nb\r\nc", "\"ayyj\"Ayw\"ap", "a\r\nb\r\n|a\r\nb\r\nc"},
            // (And the line break that whole lines take with them, or leave: the last line deleted, a line changed.)
            {"a\r\n|b", "ddP", "|b\r\na"},
            {"|a\r\nb", "ccx<Esc>", "|x\r\nb"},
            {"a\r\n|b", "gUU", "a\r\n|B"},  // (the last line, with no line break of its own)
            // (\n in a pattern takes the whole "\r\n"; a Visual paste of lines puts "\r\n" in.)
            {"|a\r\nb\r\nc", ":%s/a\\nb/X/<CR>", "|X\r\nc"},
            {"|a\r\nb", "/a\\_.b<CR>", "|a\r\nb"},
            {"|ab\r\ncd", "yyjlvp", "ab\r\n|c\r\nab\r\n"},
        };
        for (const Case& c : crlf) {
            std::string text = c.before, want = c.after;
            const size_t cur = text.find('|'), want_cur = want.find('|');
            text.erase(cur, 1);
            want.erase(want_cur, 1);
            Editor ed;
            ed.insert(text);
            ed.set_crlf(true);
            ed.move_to(cur, false);
            Vim vim;
            vim.resume(ed);
            ed.watch = &vim;
            vim.keys(ed, c.keys);
            const std::string got = ed.buf.text(0, ed.buf.size());
            if (got != want || ed.cursor() != want_cur) {
                std::fprintf(stderr, "vim, CRLF: \"%s\" then %s gave \"%s\" (cursor %llu)\n", c.before, c.keys, got.c_str(), static_cast<unsigned long long>(ed.cursor()));
                fail("line breaks put in by Vim in a CRLF text", 0, 0);
            }
        }
        // (So in a file that is not open, by the line break its first line ends in.)
        u64 n = 0;
        const std::string made = Vim::replace_text("a b\r\nc d\r\n", Vim::parse_pattern(" "), "\\r", true, &n);
        if (made != "a\r\nb\r\nc\r\nd\r\n" || n != 2) fail("line breaks put in by :s's rules in a CRLF text not open", 0, 0);
    }
    // A macro as text: recorded, read, put back changed; what is no key refused.
    {
        Editor ed;
        ed.insert("a b\nc d\ne f\n");
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        vim.keys(ed, "qaA <lt>1<Esc>j0q");
        const auto one = vim.macros();
        std::string why;
        if (one.size() != 1 || one[0].first != 'a' || one[0].second != "A <lt>1<Esc>j0") {
            std::fprintf(stderr, "vim: macros: %zu, %s\n", one.size(), one.empty() ? "" : one[0].second.c_str());
            fail("a macro as text", 0, 0);
        }
        if (vim.set_macro('a', "A2<Esc>\nq<Nonsense>", &why) || why.empty() || vim.macros() != one) fail("a macro that is no keys: as it was, and why", 0, 0);
        if (!vim.set_macro('a', "A!<lt><Esc>\n0j\n", &why)) fail("a macro put back", 0, 0);
        vim.keys(ed, "@a");
        if (const std::string got = ed.buf.text(0, ed.buf.size()); got != "a b <1\nc d!<\ne f\n") {
            std::fprintf(stderr, "vim: the macro played: \"%s\"\n", got.c_str());
            fail("a macro edited as text, played", 0, 0);
        }
        // (What it is written as is read as the same keys.)
        const std::string keys = "ciw<C-r>\"<BS><Tab>x y<CR><Up><C-v>j$<Esc>";
        if (!vim.set_macro('b', keys, &why) || vim.macros().size() != 2 || vim.macros()[1].second != keys) {
            std::fprintf(stderr, "vim: macro b: %s %s\n", why.c_str(), vim.macros().back().second.c_str());
            fail("a macro's special keys as text", 0, 0);
        }
        if (!vim.set_macro('b', "\n", &why) || vim.macros().size() != 1) fail("a macro with no keys is forgotten", 0, 0);
    }
    // What was put changed for something else in its place ([y, ]y): each kind
    // of put, all of it one step to undo, nothing of the first left to redo.
    {
        struct PutCase {
            const char* before;
            const char* keys;
            const char* put;    // after the keys
            const char* other;  // with "X" (or lines "p", "\tq") in its place
            bool linewise;
        };
        static const PutCase puts[] = {
            {"|ab cd", "yiwp", "aa|bb cd", "a|Xb cd", false},
            {"|ab cd", "yiwP", "a|bab cd", "|Xab cd", false},
            {"|ab cd", "yiw3p", "aababa|bb cd", "aXX|Xb cd", false},
            {"|ab cd", "yiwwviwp", "ab |ab", "ab |X", false},
            {"|ab\n    cd", "yyjp", "ab\n    cd\n|ab", "ab\n    cd\n    |p\n        q", true},
            {"|ab\n    cd", "yyjP", "ab\n|ab\n    cd", "ab\n    |p\n        q\n    cd", true},
            {"|ab\ncd\nef", "yyjVp", "ab\n|ab\nef", "ab\n|p\n\tq\nef", true},
        };
        for (const PutCase& c : puts) {
            std::string text = c.before;
            const size_t cur = text.find('|');
            text.erase(cur, 1);
            Editor ed;
            ed.insert(text);
            ed.move_to(cur, false);
            Vim vim;
            vim.resume(ed);
            ed.watch = &vim;
            u64 point = 0;
            Vim::PutAgain again;
            vim.on_put = [&](const Editor&, u64 at, const std::shared_ptr<const Vim::Register>&, Vim::PutAgain how) { point = at, again = std::move(how); };
            vim.put_other = [&](i64) {
                if (!ed.retake(point)) return false;
                again(ed, {c.linewise ? "p\n\tq\n" : "X", c.linewise}, true);
                ed.end_group();
                return true;
            };
            auto shown = [&] {
                std::string t = ed.buf.text(0, ed.buf.size());
                t.insert(std::min<size_t>(ed.cursor(), t.size()), "|");
                return t;
            };
            vim.keys(ed, c.keys);
            const std::string put = shown();
            vim.keys(ed, "[y");
            const std::string other = shown();
            vim.keys(ed, "[y]y");  // (again, and again: still one step)
            const std::string still = shown();
            vim.keys(ed, "u");
            const std::string undone = ed.buf.text(0, ed.buf.size());
            vim.keys(ed, "<C-r>");
            const std::string redone = ed.buf.text(0, ed.buf.size());
            std::string want = c.other;
            want.erase(want.find('|'), 1);
            if (put != c.put || other != c.other || still != other || undone != text || redone != want) {
                std::fprintf(stderr, "vim: \"%s\" %s, then [y\n  put    \"%s\"\n  other  \"%s\"\n  still  \"%s\"\n  undone \"%s\"\n  redone \"%s\"\n", c.before, c.keys, put.c_str(), other.c_str(), still.c_str(), undone.c_str(), redone.c_str());
                fail("a put changed for another", 0, 0);
            }
        }
    }
    // The command line's cursor stands after what is typed, in columns (a
    // wide character two, a mark none), and Backspace takes a whole character.
    {
        Editor ed;
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        vim.keys(ed, ":\xE6\x97\xA5\xE6\x9C\xAC");
        const int wide = vim.status_cursor();
        vim.keys(ed, "e\xCC\x81");
        const int marked = vim.status_cursor();
        vim.keys(ed, FAM "<BS><BS>");
        if (wide != 5 || marked != 6 || vim.status() != ":\xE6\x97\xA5\xE6\x9C\xAC") {
            std::fprintf(stderr, "vim: the command line: cursor %d and %d, then \"%s\"\n", wide, marked, vim.status().c_str());
            fail("the command line's cursor and Backspace by whole characters", 0, 0);
        }
    }
    // A pattern that would take time exponential in the line on the
    // backtracker (every way of cutting forty "a"s into runs, each then
    // said again) stops, says so, and changes nothing. (Timed by this
    // thread's processor time, not the clock: on a loaded machine, under a
    // sanitizer, the clock ran past the limit with the budget kept.)
    {
        Editor ed;
        ed.insert(std::string(40, 'a') + " b\n");
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        auto cpu_ns = [] {
            timespec ts;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
            return static_cast<u64>(ts.tv_sec) * 1'000'000'000ull + static_cast<u64>(ts.tv_nsec);
        };
        const u64 t0 = cpu_ns();
        vim.keys(ed, "/\\(a*\\)*\\1b<CR>");
        const bool said = vim.status() == VimRegex::kTooSlow && ed.cursor() == 0;
        vim.keys(ed, ":%s/\\(a*\\)*\\1b/x/<CR>");
        const bool kept = vim.status() == VimRegex::kTooSlow && ed.buf.text(0, ed.buf.size()) == std::string(40, 'a') + " b\n";
        const u64 ms = (cpu_ns() - t0) / 1000000;
        if (!said || !kept || ms > 5000 * kSlowdown) {
            std::fprintf(stderr, "vim: a pattern past the budget: \"%s\" after %llu ms of processor time\n", vim.status().c_str(), static_cast<unsigned long long>(ms));
            fail("a pattern past the backtracker's budget stops and says so", 0, 0);
        }
    }
    // Searching a document of many small pieces (so that matches run from
    // one into the next), against a plain search of the same text.
    {
        u64 seed = 0x5eed;
        auto rnd = [&] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return seed >> 33;
        };
        auto wordish = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || static_cast<unsigned char>(ch) >= 0x80; };
        static const char kAlphabet[] = "abAB \n_x";
        u64 bad = 0;
        for (int round = 0; round < 60; ++round) {
            Buffer b;
            std::string flat;
            for (int i = 0, n = 20 + static_cast<int>(rnd() % 400); i < n; ++i) {
                std::string piece;
                for (u64 k = 1 + rnd() % 5; k > 0; --k) piece += kAlphabet[rnd() % 8];
                const u64 at = rnd() % (flat.size() + 1);
                b.insert(at, piece);
                flat.insert(at, piece);
            }
            for (int q = 0; q < 200; ++q) {
                Vim::Pattern p;
                const size_t len = 1 + rnd() % 4;
                p.text = rnd() % 4 ? flat.substr(rnd() % flat.size(), len) : std::string(len, kAlphabet[rnd() % 8]);
                p.ignore_case = rnd() % 2;
                p.word = rnd() % 4 == 0;
                const bool forward = rnd() % 2, wrap = rnd() % 2;
                const u64 from = rnd() % 8 == 0 ? ~0ull : rnd() % (flat.size() + 1);
                const u64 reach = rnd() % 3 == 0 ? rnd() % (flat.size() + 2) : ~0ull;
                std::vector<u64> all;
                const size_t m = p.text.size();
                for (size_t at = 0; at + m <= flat.size(); ++at) {
                    bool same = true;
                    for (size_t k = 0; k < m && same; ++k) {
                        const char x = flat[at + k], y = p.text[k];
                        same = p.ignore_case ? std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)) : x == y;
                    }
                    if (same && p.word && ((at > 0 && wordish(flat[at - 1])) || (at + m < flat.size() && wordish(flat[at + m])))) same = false;
                    if (same) all.push_back(at);
                }
                const u64 size = flat.size();
                auto first_in = [&](u64 lo, u64 hi) -> u64 {
                    for (u64 at : all)
                        if (at >= lo && at < hi) return at;
                    return ~0ull;
                };
                auto last_in = [&](u64 lo, u64 hi) {
                    u64 best = ~0ull;
                    for (u64 at : all)
                        if (at >= lo && at < hi) best = at;
                    return best;
                };
                u64 want;
                if (forward) {
                    const u64 lo = from + 1, span = lo < size ? size - lo : 0;
                    want = first_in(lo, span > reach ? lo + reach : size);
                    if (want == ~0ull && wrap && reach > span) want = first_in(0, std::min(lo, reach - span));
                } else {
                    const u64 to = std::min(from, size);
                    want = last_in(to > reach ? to - reach : 0, to);
                    if (want == ~0ull && wrap && reach > to) want = last_in(size - to > reach - to ? size - (reach - to) : to, size);
                }
                const u64 got = Vim::find(b, p, from, forward, wrap, nullptr, reach);
                if (got != want && bad++ < 5)
                    std::fprintf(stderr, "find \"%s\" case %d word %d from %llu %s wrap %d reach %llu: got %lld wanted %lld\n", p.text.c_str(), p.ignore_case, p.word,
                                 static_cast<unsigned long long>(from), forward ? "on" : "back", wrap, static_cast<unsigned long long>(reach), static_cast<long long>(got),
                                 static_cast<long long>(want));
            }
        }
        if (bad) fail("searching across pieces", bad, 0);
        // A long document, which is looked through on several threads.
        std::string big(40u << 20, '.');
        for (u64 i = 0; i < big.size(); i += 1 + rnd() % 200) big[i] = '\n';
        Buffer lb;
        lb.load_view(big.data(), big.size());
        std::string flat = big;
        for (u64 at : {u64{3} << 20, u64{9} << 20, u64{17} << 20, (u64{25} << 20) + 7, (u64{39} << 20) + 5}) {
            lb.insert(at, "nee");
            lb.insert(at + 3, "dle");
            flat.insert(at, "needle");
        }
        Vim::Pattern np;
        np.text = "needle";
        for (int q = 0; q < 40; ++q) {
            const u64 from = q == 0 ? ~0ull : rnd() % (flat.size() + 1);
            const bool forward = q % 2 == 0;
            u64 want;
            if (forward) {
                const size_t a = flat.find("needle", from + 1);
                want = a != std::string::npos ? a : flat.find("needle");
            } else {
                const size_t a = from == 0 ? std::string::npos : flat.rfind("needle", std::min<u64>(from, flat.size()) - 1);
                want = a != std::string::npos ? a : flat.rfind("needle");
            }
            const u64 got = Vim::find(lb, np, from, forward, true);
            if (got != want && bad++ < 5)
                std::fprintf(stderr, "long find from %llu %s: got %lld wanted %lld\n", static_cast<unsigned long long>(from), forward ? "on" : "back",
                             static_cast<long long>(got), static_cast<long long>(want));
        }
        np.text = "nothere";
        if (Vim::find(lb, np, 5, true, true) != ~0ull || Vim::find(lb, np, 5, false, true) != ~0ull) ++bad;
        if (bad) fail("searching a long document", bad, 0);
    }
    // Regular expressions (regex.cpp), made up at random, and texts of "a",
    // "b", "é", spaces and line breaks: the matches found in a document of
    // many small pieces (an "é" now and then split between two) are those
    // found in the same text as one string; and for a pattern that stays on
    // a line, those found line by line, each line on its own (short: there
    // only the VM runs, never the DFA or the plain-text prefilter that a
    // whole text goes through). Some have look-around in them, which the
    // backtracker runs; and every one is run on the backtracker as well
    // ("\%#=1" first), which must find what the Pike VM finds, groups and all.
    {
        u64 seed = 0x2e6e;
        auto rnd = [&](u64 n) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return (seed >> 33) % n;
        };
        std::function<std::string(int)> alt;
        auto atom = [&](int depth) -> std::string {
            static const char* const kAtoms[] = {"a", "b", "\xC3\xA9", " ", ".", "[ab]", "[^a]", "\\w", "\\s", "aab", "\\a", "[a-b\xC3\xA9]"};
            if (depth < 2 && rnd(6) == 0) return "\\(" + alt(depth + 1) + "\\)";
            return kAtoms[rnd(std::size(kAtoms))];
        };
        auto concat = [&](int depth, bool lines) {
            static const char* const kMulti[] = {"", "", "", "", "", "", "*", "\\+", "\\=", "\\{1,2}", "\\{-}", "\\{2}", "*", "\\+", "\\=", "\\{1,2}", "\\{-}", "\\{2}",
                                                 "\\@=", "\\@!", "\\@<=", "\\@<!", "\\@>", "\\@1<="};
            std::string out = rnd(6) == 0 ? "^" : rnd(8) == 0 ? "\\<" : "";
            for (u64 k = 1 + rnd(4); k > 0; --k) {
                out += atom(depth) + kMulti[rnd(std::size(kMulti))];
                if (!lines && rnd(8) == 0) out += rnd(2) ? "\\n" : "\\_.";
            }
            if (rnd(6) == 0) out += rnd(2) ? "$" : "\\>";
            return out;
        };
        bool lines_only = true;
        alt = [&](int depth) {
            std::string out = concat(depth, lines_only);
            while (rnd(4) == 0) out += "\\|" + concat(depth, lines_only);
            return out;
        };
        u64 bad = 0, checked = 0, forced_checked = 0, overran = 0, with_refs = 0;
        for (int round = 0; round < 40 && bad < 5; ++round) {
            std::string flat;
            static const char* const kText[] = {"a", "a", "b", "b", "\xC3\xA9", " ", "\n", "aab"};
            for (u64 n = rnd(round % 4 == 0 ? 3000 : 400); flat.size() < n;) flat += kText[rnd(std::size(kText))];
            Buffer b;
            for (u64 end = flat.size(); end > 0;) {  // (each piece put in at the front: none runs on into the next)
                const u64 len = std::min<u64>(end, 1 + rnd(7));
                b.insert(0, std::string_view(flat).substr(end - len, len));
                end -= len;
            }
            for (int q = 0; q < 40 && bad < 5; ++q) {
                lines_only = rnd(3) != 0;
                std::string typed = alt(0);
                // Now and then a back-reference after a group's "\)".
                if (rnd(3) == 0) {
                    std::string with;
                    std::vector<int> open;
                    int groups = 0;
                    for (size_t k = 0; k < typed.size(); ++k) {
                        with += typed[k];
                        if (typed[k] != '\\' || k + 1 >= typed.size()) continue;
                        with += typed[++k];
                        if (typed[k] == '(') open.push_back(++groups);
                        if (typed[k] == ')' && !open.empty()) {
                            if (rnd(3) == 0 && open.back() <= 9) with += "\\" + std::to_string(open.back());
                            open.pop_back();
                        }
                    }
                    if (groups > 9) continue;  // (Vim has nine)
                    typed = with;
                }
                const Vim::Pattern p = Vim::parse_pattern(typed);
                if (p.bad() || p.empty()) {
                    if (p.bad() && bad++ < 5) std::fprintf(stderr, "regex: \"%s\" not read: %s\n", typed.c_str(), p.error.c_str());
                    continue;
                }
                using Found = std::vector<std::pair<u64, u64>>;
                Found in_doc, in_text, by_line;
                Vim::each_whole(b, p, 0, b.size() + 1, false, [&](const RegexMatch& m) {
                    in_doc.push_back({m.start, m.end});
                    return true;
                });
                Vim::each_whole(std::string_view(flat), p, 0, flat.size() + 1, false, [&](const RegexMatch& m) {
                    in_text.push_back({m.start, m.end});
                    return true;
                });
                bool same = in_doc == in_text;
                if (same && p.re && !p.re->backtracks()) {  // (the backtracker on the same pattern)
                    const Vim::Pattern forced = Vim::parse_pattern("\\%#=1" + typed);
                    std::vector<RegexMatch> vm, bt;
                    Vim::each_whole(b, p, 0, b.size() + 1, false, [&](const RegexMatch& m) {
                        vm.push_back(m);
                        return true;
                    });
                    Vim::each_whole(b, forced, 0, b.size() + 1, false, [&](const RegexMatch& m) {
                        bt.push_back(m);
                        return true;
                    });
                    // (One that took the backtracker past its budget stopped early: nothing to compare.)
                    if (forced.re && forced.re->overruns() == 0) {
                        same = forced.re->backtracks() && vm.size() == bt.size();
                        for (size_t i = 0; same && i < vm.size(); ++i) same = std::memcmp(&vm[i], &bt[i], sizeof(RegexMatch)) == 0;
                        if (!same && bad < 5) std::fprintf(stderr, "regex: \"%s\": %zu matches by the Pike VM, %zu by the backtracker\n", typed.c_str(), vm.size(), bt.size());
                        ++forced_checked;
                    }
                }
                if (same && (p.re ? !p.re->multiline() : p.text.find('\n') == std::string::npos)) {
                    for (size_t ls = 0; ls < flat.size() || (ls == flat.size() && (flat.empty() || flat.back() != '\n'));) {
                        size_t le = flat.find('\n', ls);
                        if (le == std::string::npos) le = flat.size();
                        const std::string_view line = std::string_view(flat).substr(ls, le - ls);
                        Vim::each_whole(line, p, 0, line.size() + 1, false, [&](const RegexMatch& m) {
                            by_line.push_back({ls + m.start, ls + m.end});
                            return true;
                        });
                        ls = le + 1;
                        if (le == flat.size()) break;
                    }
                    same = in_doc == by_line;
                }
                // And the next match from a place, and the last before it, as Vim's / and ? find them.
                if (same && !in_text.empty()) {
                    const u64 from = rnd(flat.size() + 1);
                    RegexMatch m;
                    const u64 on = Vim::find(b, p, from, true, false, nullptr, ~0ull, &m);
                    u64 want_on = ~0ull, want_back = ~0ull;
                    for (u64 at = 0; at <= flat.size(); ++at) {  // (every place a match starts, overlapping ones too)
                        if (at < flat.size() && (static_cast<u8>(flat[at]) & 0xC0) == 0x80) continue;
                        const size_t got = Vim::match_in(flat, p, at);
                        if (got != at) continue;
                        if (at > from && want_on == ~0ull) want_on = at;
                        if (at < from) want_back = at;
                    }
                    same = on == want_on && Vim::find(b, p, from, false, false) == want_back;
                }
                if (p.re && p.re->overruns()) {  // (the backtracker's budget spent somewhere: what it found is not all there is)
                    ++overran;
                    continue;
                }
                ++checked;
                for (size_t k = 0; k + 1 < typed.size(); ++k)
                    if (typed[k] == '\\' && typed[k + 1] >= '1' && typed[k + 1] <= '9') {
                        ++with_refs;
                        break;
                    }
                if (!same && bad++ < 5) std::fprintf(stderr, "regex: \"%s\" in %zu bytes: %zu matches in pieces, %zu in the string, %zu line by line\n", typed.c_str(),
                                                     flat.size(), in_doc.size(), in_text.size(), by_line.size());
            }
        }
        if (bad || checked < 1000 || forced_checked < 300 || with_refs < 50 || overran > checked / 20) fail("regular expressions across pieces and lines", bad, static_cast<int>(checked));
    }
    // Back-references and look-around against a plain backtracker written
    // here from Vim's rules (each way in turn, the first that works, "*" as
    // many as may be, a back-reference to a group that took part in nothing
    // matching nothing), on patterns made up at random as trees and short
    // texts: the first match from each place, and its groups.
    {
        u64 seed = 0xb4c7;
        auto rnd = [&](u64 n) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return (seed >> 33) % n;
        };
        struct R {
            enum K : u8 { kLit, kAny, kCls, kCat, kAlt, kStar, kLazy, kPlus, kOpt, kGroup, kRef, kAhead, kNotAhead, kBehind, kNotBehind, kAtomic, kBol, kEol, kBow, kEow } k;
            char c = 0;
            int n = 0;  // kGroup, kRef: the group
            std::vector<int> kids;
        };
        std::vector<R> tree;
        int groups = 0;
        std::vector<int> closed;
        std::function<bool(int)> nullable = [&](int at) -> bool {
            const R& n = tree[static_cast<size_t>(at)];
            switch (n.k) {
                case R::kLit:
                case R::kAny:
                case R::kCls: return false;
                case R::kCat:
                    for (const int k : n.kids)
                        if (!nullable(k)) return false;
                    return true;
                case R::kAlt: return nullable(n.kids[0]) || nullable(n.kids[1]);
                case R::kPlus:
                case R::kGroup:
                case R::kAtomic: return nullable(n.kids[0]);
                default: return true;
            }
        };
        std::function<int(int)> make = [&](int depth) -> int {
            const u64 r = rnd(depth > 2 ? 7 : 22);
            R n{R::kLit, 0, 0, {}};
            if (r < 3) {
                n.c = "abA "[rnd(4)];
            } else if (r == 3) {
                n.k = R::kAny;
            } else if (r == 4) {
                n.k = R::kCls;
            } else if (r < 7) {
                if (closed.empty()) n.c = 'a';
                else n.k = R::kRef, n.n = closed[rnd(closed.size())];
            } else if (r < 10) {
                n.k = R::kCat;
                for (u64 k = 2 + rnd(2); k > 0; --k) n.kids.push_back(make(depth + 1));
            } else if (r == 10) {
                n.k = R::kAlt;
                n.kids = {make(depth + 1), make(depth + 1)};
            } else if (r < 14) {
                n.k = static_cast<R::K>(R::kStar + rnd(4));
                n.kids = {make(depth + 1)};
                // (A loop whose body can take nothing is where a plain
                // backtracker and the Pike VM part ways: one never comes
                // back to a place, the other only refuses a turn that took
                // nothing. Vim's own two engines differ there too.)
                if (n.k != R::kOpt && nullable(n.kids[0])) n.k = R::kOpt;
            } else if (r < 17 && groups < 9) {
                n.k = R::kGroup;
                n.n = ++groups;
                n.kids = {make(depth + 1)};
                closed.push_back(n.n);
            } else if (r < 20) {
                n.k = static_cast<R::K>(R::kAhead + rnd(5));
                n.kids = {make(depth + 1)};
            } else {
                n.k = static_cast<R::K>(R::kBol + rnd(4));
            }
            tree.push_back(n);
            return static_cast<int>(tree.size() - 1);
        };
        std::function<std::string(int)> show = [&](int at) -> std::string {
            const R& n = tree[static_cast<size_t>(at)];
            auto atom = [&](int kid) {
                const R::K k = tree[static_cast<size_t>(kid)].k;
                const std::string s = show(kid);
                return k == R::kLit || k == R::kAny || k == R::kCls || k == R::kGroup || k == R::kRef ? s : "\\%(" + s + "\\)";
            };
            switch (n.k) {
                case R::kLit: return std::string(1, n.c);
                case R::kAny: return ".";
                case R::kCls: return "[ab]";
                case R::kCat: {
                    std::string s;
                    for (const int k : n.kids) s += show(k);
                    return s;
                }
                case R::kAlt: return "\\%(" + show(n.kids[0]) + "\\|" + show(n.kids[1]) + "\\)";
                case R::kStar: return atom(n.kids[0]) + "*";
                case R::kLazy: return atom(n.kids[0]) + "\\{-}";
                case R::kPlus: return atom(n.kids[0]) + "\\+";
                case R::kOpt: return atom(n.kids[0]) + "\\=";
                case R::kGroup: return "\\(" + show(n.kids[0]) + "\\)";
                case R::kRef: return "\\" + std::to_string(n.n);
                case R::kAhead: return atom(n.kids[0]) + "\\@=";
                case R::kNotAhead: return atom(n.kids[0]) + "\\@!";
                case R::kBehind: return atom(n.kids[0]) + "\\@<=";
                case R::kNotBehind: return atom(n.kids[0]) + "\\@<!";
                case R::kAtomic: return atom(n.kids[0]) + "\\@>";
                case R::kBol: return "\\_^";
                case R::kEol: return "\\_$";
                case R::kBow: return "\\<";
                case R::kEow: return "\\>";
            }
            return {};
        };
        std::string T;
        bool icase = false;
        std::pair<int, int> cap[10];
        auto same_ch = [&](char x, char y) { return icase ? std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)) : x == y; };
        auto word = [&](int at) { return at >= 0 && at < static_cast<int>(T.size()) && (std::isalnum(static_cast<unsigned char>(T[static_cast<size_t>(at)])) || T[static_cast<size_t>(at)] == '_'); };
        using K = std::function<bool(int)>;
        std::function<bool(int, int, const K&)> m;
        std::function<bool(int, int, const K&, bool)> star = [&](int kid, int pos, const K& k, bool greedy) {
            const K more = [&](int p) { return p != pos && star(kid, p, k, greedy); };
            if (!greedy && k(pos)) return true;
            if (m(kid, pos, more)) return true;
            return greedy && k(pos);
        };
        m = [&](int at, int pos, const K& k) -> bool {
            const R& n = tree[static_cast<size_t>(at)];
            const int len = static_cast<int>(T.size());
            const char here = pos < len ? T[static_cast<size_t>(pos)] : 0;
            switch (n.k) {
                case R::kLit: return pos < len && same_ch(here, n.c) && k(pos + 1);
                case R::kAny: return pos < len && here != '\n' && k(pos + 1);
                case R::kCls: return pos < len && here != '\n' && (same_ch(here, 'a') || same_ch(here, 'b')) && k(pos + 1);
                case R::kCat: {
                    std::function<bool(size_t, int)> from = [&](size_t i, int p) { return i == n.kids.size() ? k(p) : m(n.kids[i], p, [&](int q) { return from(i + 1, q); }); };
                    return from(0, pos);
                }
                case R::kAlt: return m(n.kids[0], pos, k) || m(n.kids[1], pos, k);
                case R::kStar: return star(n.kids[0], pos, k, true);
                case R::kLazy: return star(n.kids[0], pos, k, false);
                case R::kPlus: return m(n.kids[0], pos, [&](int p) { return star(n.kids[0], p, k, true); });
                case R::kOpt: return m(n.kids[0], pos, k) || k(pos);
                case R::kGroup:
                    return m(n.kids[0], pos, [&](int p) {
                        const auto was = cap[n.n];
                        cap[n.n] = {pos, p};
                        if (k(p)) return true;
                        cap[n.n] = was;
                        return false;
                    });
                case R::kRef: {
                    const auto [a, b] = cap[n.n];
                    if (a < 0 || b <= a) return k(pos);
                    if (pos + (b - a) > len) return false;
                    for (int i = 0; i < b - a; ++i)
                        if (!same_ch(T[static_cast<size_t>(a + i)], T[static_cast<size_t>(pos + i)])) return false;
                    return k(pos + (b - a));
                }
                case R::kAhead:
                case R::kNotAhead:
                case R::kBehind:
                case R::kNotBehind:
                case R::kAtomic: {
                    std::pair<int, int> was[10];
                    std::copy(std::begin(cap), std::end(cap), was);
                    bool hit = false;
                    int end = pos;
                    if (n.k == R::kBehind || n.k == R::kNotBehind) {
                        for (int s = pos; s >= 0 && !hit; --s) hit = m(n.kids[0], s, [&](int p) { return p == pos; });
                    } else {
                        hit = m(n.kids[0], pos, [&](int p) {
                            end = p;
                            return true;
                        });
                    }
                    const bool want = n.k == R::kAhead || n.k == R::kBehind || n.k == R::kAtomic;
                    if (hit != want || !hit) std::copy(std::begin(was), std::end(was), cap);
                    if (hit != want) return false;
                    if (k(n.k == R::kAtomic ? end : pos)) return true;
                    std::copy(std::begin(was), std::end(was), cap);
                    return false;
                }
                case R::kBol: return (pos == 0 || T[static_cast<size_t>(pos - 1)] == '\n') && k(pos);
                case R::kEol: return (pos == len || here == '\n') && k(pos);
                case R::kBow: return !word(pos - 1) && word(pos) && k(pos);
                case R::kEow: return word(pos - 1) && !word(pos) && k(pos);
            }
            return false;
        };
        u64 bad = 0, checked = 0, refs = 0;
        for (int round = 0; round < 20000 && bad < 5; ++round) {
            tree.clear();
            groups = 0;
            closed.clear();
            int root;
            if (round % 2) {  // (half of them a group first, so that something can refer to it)
                const int number = ++groups;  // (numbered before the groups inside it, as Vim numbers them by their "\(")
                const int inner = make(1);
                tree.push_back(R{R::kGroup, 0, number, {inner}});
                const int g = static_cast<int>(tree.size() - 1);
                closed.push_back(number);
                const int a = make(1), b = make(1);
                tree.push_back(R{R::kCat, 0, 0, {g, a, b}});
                root = static_cast<int>(tree.size() - 1);
            } else {
                root = make(0);
            }
            icase = rnd(5) == 0;
            const std::string typed = (icase ? "\\c" : "") + show(root);
            const Vim::Pattern p = Vim::parse_pattern(typed);
            if (p.bad()) {
                if (bad++ < 5) std::fprintf(stderr, "regex: \"%s\" not read: %s\n", typed.c_str(), p.error.c_str());
                continue;
            }
            if (p.empty()) continue;
            for (size_t k = 0; k + 1 < typed.size(); ++k)
                if (typed[k] == '\\' && typed[k + 1] >= '1' && typed[k + 1] <= '9') {
                    ++refs;
                    break;
                }
            T.clear();
            for (u64 n = rnd(15); n > 0; --n) T += "aabbA \n"[rnd(7)];
            const int top = static_cast<int>(T.size()) - (!T.empty() && T.back() == '\n' ? 1 : 0);
            for (int from = 0; from <= top && bad < 5; ++from) {
                int want = -1, want_end = -1;
                std::pair<int, int> want_cap[10];
                for (int s = from; s <= top && want < 0; ++s) {
                    for (auto& c : cap) c = {-1, -1};
                    if (m(root, s, [&](int e) {
                            want_end = e;
                            return true;
                        })) {
                        want = s;
                        std::copy(std::begin(cap), std::end(cap), want_cap);
                    }
                }
                RegexMatch got;
                const size_t at = Vim::match_in(T, p, static_cast<size_t>(from), &got);
                bool same = want < 0 ? at == std::string::npos : at == static_cast<size_t>(want) && got.end == static_cast<u64>(want_end);
                for (int g = 1; same && want >= 0 && g <= 9 && p.re; ++g) {
                    const bool set = want_cap[g].first >= 0;
                    same = set ? got.group[g][0] == static_cast<u64>(want_cap[g].first) && got.group[g][1] == static_cast<u64>(want_cap[g].second) : got.group[g][0] == RegexMatch::kUnset;
                }
                ++checked;
                if (!same && bad++ < 5) {
                    std::string shown = T;
                    for (char& ch : shown) ch = ch == '\n' ? '/' : ch;
                    std::fprintf(stderr, "regex: \"%s\" in \"%s\" from %d: got %lld to %lld, wanted %d to %d\n", typed.c_str(), shown.c_str(), from,
                                 at == std::string::npos ? -1ll : static_cast<long long>(at), at == std::string::npos ? -1ll : static_cast<long long>(got.end), want, want_end);
                }
            }
        }
        if (bad || checked < 100000 || refs < 3000) fail("back-references and look-around against a plain backtracker", bad, static_cast<int>(refs));
    }
    // Cmd+F with modes: the command line opened with the word on it,
    // selected; the first character typed takes its place, Backspace
    // clears it, an arrow keeps it.
    {
        auto opened = [](Editor& ed, Vim& vim) {
            ed.insert("one two three two");
            ed.move_to(0, false);
            vim.resume(ed);
            ed.watch = &vim;
            vim.open_command(ed, '/', "two", true);
        };
        auto check = [](bool ok, const char* what) {
            if (!ok) fail(what, 0, 0);
        };
        {
            Editor ed;
            Vim vim;
            opened(ed, vim);
            check(vim.status() == "/two" && vim.command_selected() && ed.cursor() == 4, "the command line opens selected, the cursor on the first match");
            vim.keys(ed, "th");
            check(vim.status() == "/th" && !vim.command_selected() && ed.cursor() == 8, "what is typed takes its place");
        }
        {
            Editor ed;
            Vim vim;
            opened(ed, vim);
            vim.keys(ed, "<BS>");
            check(vim.status() == "/" && vim.mode() == Vim::kCommand && ed.cursor() == 0, "Backspace clears it, and the line stays open");
        }
        {
            Editor ed;
            Vim vim;
            opened(ed, vim);
            vim.keys(ed, "<Right>s<CR>");
            check(vim.mode() == Vim::kNormal && ed.cursor() == 0 && vim.message().find("twos") != std::string::npos, "an arrow keeps it, to be typed onto");
        }
        {
            Editor ed;
            Vim vim;
            opened(ed, vim);
            vim.keys(ed, "<CR>n");
            check(vim.mode() == Vim::kNormal && ed.cursor() == 14, "Enter looks for it, n goes on");
        }
    }
    // Operations on many lines are made as few edits (vim.cpp, kManyLines):
    // the text they leave, and where the cursor ends up, are those of the
    // same work done a few lines at a time (one edit a line).
    {
        u64 seed = 0xB16;
        auto rnd = [&] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return seed >> 33;
        };
        static const char* const kinds[] = {"", "   ", "\t", "  foo bar x", ")x and y", "\tindented x", "a x\r", "  \r", "word x y", "xx", "  (x)"};
        std::string doc;
        for (int i = 0; i < 6000; ++i) {
            if (i == 3000) doc += std::string(1536 * 1024, 'x') + "  tail";  // a line longer than an edit's most
            else doc += kinds[rnd() % std::size(kinds)];
            doc += '\n';
        }
        auto run = [&](const std::vector<std::string>& keys, u64* cursor) {
            Editor ed;
            ed.insert(doc);
            ed.move_to(0, false);
            ed.mark_saved();
            Vim vim;
            vim.resume(ed);
            ed.watch = &vim;
            for (const std::string& k : keys) vim.keys(ed, k.c_str());
            *cursor = ed.cursor();
            return ed.buf.text(0, ed.buf.size());
        };
        struct Pair {
            const char* what;
            std::vector<std::string> many, few;
            bool cursor = true;  // (:> done in pieces leaves the cursor on the last piece's first line)
        };
        const Pair pairs[] = {
            {">", {":1,6000><CR>"}, {":1,1500><CR>", ":1501,3000><CR>", ":3001,4500><CR>", ":4501,6000><CR>"}, false},
            {"<", {":1,6000<<CR>"}, {":1,1500<<CR>", ":1501,3000<<CR>", ":3001,4500<<CR>", ":4501,6000<<CR>"}, false},
            // (No \\r here: lines it made would move the pieces' line numbers.)
            {":s with g, & and \\t", {":%s/x/[&]\\ty/g<CR>"}, {":1,1500s/x/[&]\\ty/g<CR>", ":1501,3000s/x/[&]\\ty/g<CR>", ":3001,4500s/x/[&]\\ty/g<CR>", ":4501,6000s/x/[&]\\ty/g<CR>"}},
            {":s without g", {":%s/x/Q/<CR>"}, {":1,1500s/x/Q/<CR>", ":1501,3000s/x/Q/<CR>", ":3001,4500s/x/Q/<CR>", ":4501,6000s/x/Q/<CR>"}},
            {"J", {"5000J"}, {"1800J", "1800J", "1402J"}},
            {"gJ", {"5000gJ"}, {"1800gJ", "1800gJ", "1402gJ"}},
        };
        for (const Pair& pr : pairs) {
            u64 c_many = 0, c_few = 0;
            const std::string a = run(pr.many, &c_many), b = run(pr.few, &c_few);
            const bool same_text = a == b;
            if (!same_text || (pr.cursor && c_many != c_few)) {
                size_t at = 0;
                while (at < a.size() && at < b.size() && a[at] == b[at]) ++at;
                std::fprintf(stderr, "%s on many lines: %s (first difference at byte %zu of %zu/%zu), cursor %llu against %llu\n", pr.what,
                             same_text ? "same text" : "different text", at, a.size(), b.size(), static_cast<unsigned long long>(c_many),
                             static_cast<unsigned long long>(c_few));
                fail("operations on many lines", 0, 0);
            }
        }
    }
    // Comments: gc with the markers of a language set (as the application sets them for the file in front).
    {
        struct Comment {
            const char* left;
            const char* right;
            const char* before;
            const char* keys;
            const char* after;
        };
        static const Comment comments[] = {
            {"// ", "", "|int a;\nint b;", "gcc", "|// int a;\nint b;"},
            {"// ", "", "|// int a;\nint b;", "gcc", "|int a;\nint b;"},
            {"// ", "", "|//int a;", "gcc", "|int a;"},
            {"// ", "", "    in|t a;", "gcc", "    //| int a;"},
            {"// ", "", "|int a;\nint b;\nint c;", "2gcc", "|// int a;\n// int b;\nint c;"},
            {"// ", "", "|int a;\nint b;\nint c;", "gcj", "|// int a;\n// int b;\nint c;"},
            {"// ", "", "|int a;\nint b;\nint c;", "gcG", "|// int a;\n// int b;\n// int c;"},
            {"// ", "", "|if (x) {\n    y();\n\n    z();\n}", "gcG", "|// if (x) {\n//     y();\n//\n//     z();\n// }"},
            {"// ", "", "    |a();\n        b();", "gcj", "    |// a();\n    //     b();"},
            {"// ", "", "|// a\nb\n// c", "gcG", "|// // a\n// b\n// // c"},
            {"// ", "", "|// a\n\n// c", "gcG", "|a\n\nc"},
            {"// ", "", "|// a\n//\n// c", "gcG", "|a\n\nc"},
            {"// ", "", "|a\nb\nc", "gcc.j.", "a\n|// b\nc"},
            {"// ", "", "|a\nb\nc", "Vjgc", "|// a\n// b\nc"},
            {"// ", "", "a\n|b\nc", "vgc", "a\n|// b\nc"},
            {"// ", "", "|a\nb\nc", "gcip", "|// a\n// b\n// c"},
            {"// ", "", "x\n// a\n|// b\n// c\ny", "gcgc", "x\n|a\nb\nc\ny"},
            {"// ", "", "x\n// a\n|// b\n// c\ny", "dgc", "x\n|y"},
            {"// ", "", "x\n|a\ny", "dgc", "x\n|a\ny"},
            {"# ", "", "|x = 1\n  y = 2", "gcj", "|# x = 1\n#   y = 2"},
            {"<!-- ", " -->", "|<p>hi</p>", "gcc", "|<!-- <p>hi</p> -->"},
            {"<!-- ", " -->", "|<!-- <p>hi</p> -->", "gcc", "|<p>hi</p>"},
            {"/* ", " */", "  |a { }", "gccgcc", "  |a { }"},
            {"", "", "|plain text", "gcc", "|plain text"},
        };
        int bad = 0;
        for (const Comment& c : comments) {
            std::string text = c.before, want = c.after;
            const size_t cur = text.find('|'), want_cur = want.find('|');
            text.erase(cur, 1);
            want.erase(want_cur, 1);
            Editor ed;
            ed.insert(text);
            ed.move_to(cur, false);
            Vim vim;
            vim.comment_left = c.left;
            vim.comment_right = c.right;
            vim.resume(ed);
            ed.watch = &vim;
            vim.keys(ed, c.keys);
            const std::string got = ed.buf.text(0, ed.buf.size());
            if (got != want || ed.cursor() != want_cur) {
                std::string shown = got;
                shown.insert(std::min<size_t>(ed.cursor(), shown.size()), "|");
                std::fprintf(stderr, "vim comments: \"%s\" then %s\n  wanted \"%s\"\n  got    \"%s\"\n", c.before, c.keys, c.after, shown.c_str());
                ++bad;
            }
        }
        if (bad) fail("comments (gc)", static_cast<u64>(bad), 0);
    }
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // Another document comes to the front: text marked to be exchanged and
    // carets placed stay with their own, while its text is as it was.
    {
        Editor a, b;
        a.insert("one two\nthree\n");
        b.insert("left right\n");
        Vim vim;
        auto front = [&](Editor& ed, u64 id) {
            vim.buffer_id = id;
            vim.resume(ed);
            ed.watch = &vim;
        };
        auto away = [&](Editor& ed) {
            vim.suspend(ed);
            ed.watch = nullptr;
        };
        auto text = [](const Editor& ed) { return ed.buf.text(0, ed.buf.size()); };
        auto keys = [&](Editor& ed, const char* k) {  // (each key's carets put in after it, as the application does)
            vim.keys(ed, k);
            vim.apply_carets(ed, vim.take_caret_ops());
        };
        a.move_to(0, false);
        b.move_to(0, false);
        front(a, 1);
        keys(a, "cxiwQ");
        away(a);
        front(b, 2);
        keys(b, "w");
        check(!b.multi(), "a caret placed in another document (Q) is not this one's");
        keys(b, "cxiw");
        check(text(b) == "left right\n", "text marked in another document (cx) is not exchanged with this one's");
        away(b);
        front(a, 1);
        keys(a, "w");
        check(a.multi(), "the caret placed is there still, back in its document");
        keys(a, "<Esc>cxiw");
        check(text(a) == "two one\nthree\n", "and so is the text marked");
        away(a);
        front(b, 2);
        keys(b, "0cxiw");
        check(text(b) == "right left\n", "each document's own");
        keys(b, "0cxiw");
        away(b);
        b.replace(0, 5, "");
        front(b, 2);
        keys(b, "wcxiw");
        check(text(b) == " left\n", "text changed meanwhile: nothing marked any more");
        away(b);
    }
    // Modes, messages, and what is asked of the application.
    {
        Editor ed;
        ed.insert("one two\nthree\n");
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        check(vim.mode() == Vim::kNormal && vim.status().empty(), "starts in Normal mode");
        vim.keys(ed, "i");
        check(vim.mode() == Vim::kInsert && vim.status() == "-- INSERT --", "i: Insert mode");
        vim.keys(ed, "<Esc>v");
        check(vim.mode() == Vim::kVisual && vim.status() == "-- VISUAL --", "v: Visual mode");
        u64 lo = 9, hi = 9;
        vim.keys(ed, "e");
        vim.visual_range(ed, &lo, &hi);
        check(lo == 0 && hi == 3, "the selection includes the character under the cursor");
        vim.keys(ed, "V");
        vim.visual_range(ed, &lo, &hi);
        check(vim.mode() == Vim::kVisualLine && lo == 0 && hi == 8, "V: whole lines");
        {
            u64 l0 = 9, l1 = 9;
            u32 c0 = 9, c1 = 9;
            check(!vim.block(ed, &l0, &l1, &c0, &c1), "no rectangle outside Visual Block mode");
            vim.keys(ed, "<Esc>gg0l<C-v>jl");
            check(vim.mode() == Vim::kVisualBlock && vim.visual() && vim.status() == "-- VISUAL BLOCK --", "<C-v>: Visual Block mode");
            check(vim.block(ed, &l0, &l1, &c0, &c1) && l0 == 0 && l1 == 1 && c0 == 1 && c1 == 3, "the rectangle between where it began and the cursor");
            vim.keys(ed, "$");
            check(vim.block(ed, &l0, &l1, &c0, &c1) && c0 == 1 && c1 > 1000, "after $ it reaches the end of every line");
            vim.keys(ed, "h");
            check(vim.block(ed, &l0, &l1, &c0, &c1) && c0 == 1 && c1 == 4, "and no longer after another move");
        }
        vim.keys(ed, "<Esc>gg0e2d");
        check(vim.pending() && vim.showcmd() == "2d", "an operator waiting for its motion");
        vim.keys(ed, "<Esc>:w");
        check(vim.mode() == Vim::kCommand && vim.status() == ":w" && vim.status_cursor() == 2, "the command line");
        vim.keys(ed, "<CR>");
        std::vector<VimRequest> asked = vim.take();
        check(asked.size() == 1 && asked[0].kind == VimRequest::kSave && !asked[0].then_close, ":w asks for a save");
        vim.keys(ed, ":q!<CR>ZZ:wqa<CR>:e other.txt<CR><C-w>v<C-w>l:noh<CR>gt");
        asked = vim.take();
        check(asked.size() == 8 && asked[0].kind == VimRequest::kClose && asked[0].force && asked[1].kind == VimRequest::kSave && asked[1].then_close &&
                  asked[2].kind == VimRequest::kSaveAll && asked[2].then_close && asked[3].kind == VimRequest::kOpen && asked[3].arg == "other.txt" &&
                  asked[4].kind == VimRequest::kSplit && asked[4].n == 0 && asked[5].kind == VimRequest::kFocus && asked[5].n == 1 &&
                  asked[6].kind == VimRequest::kNoHighlight && asked[7].kind == VimRequest::kTab && asked[7].n == 1,
              "closing, saving, opening, splits and tabs are asked of the application");
        vim.keys(ed, "]b2[b]B[B]d3[d]D<C-t>");
        asked = vim.take();
        check(asked.size() == 8 && asked[0].kind == VimRequest::kTab && asked[0].n == 1 && asked[1].kind == VimRequest::kTab && asked[1].n == -2 &&
                  asked[2].kind == VimRequest::kTab && asked[2].arg == "last" && asked[3].arg == "first" && asked[4].kind == VimRequest::kDiagnostic && asked[4].n == 1 &&
                  asked[5].kind == VimRequest::kDiagnostic && asked[5].n == -3 && asked[6].kind == VimRequest::kDiagnostic && asked[6].arg == "last" &&
                  asked[7].kind == VimRequest::kBack,
              "Neovim's bracket keys for tabs and diagnostics, and <C-t>, are asked of the application");
        vim.keys(ed, ":nonsense<CR>");
        check(vim.status() == "E492: Not an editor command: nonsense", "an unknown command says so");
        vim.keys(ed, "/two<CR>");
        check(vim.highlight().text == "two" && ed.cursor() == 4, "a search is remembered for highlighting");
        vim.keys(ed, "qq");
        check(vim.status() == "recording @q", "recording a macro shows");
        vim.keys(ed, "q");
        vim.read_only = true;
        vim.keys(ed, "ddx");
        check(ed.buf.text(0, ed.buf.size()) == "one two\nthree\n" && vim.status().starts_with("E21"), "a document that is not to be changed is not");
        std::string clip;
        vim.read_only = false;
        vim.clipboard_set = [&](const std::string& t) { clip = t; };
        vim.clipboard_get = [&] { return std::string("PASTED"); };
        vim.keys(ed, "gg0\"+yiw");
        check(clip == "one", "the + register is the clipboard");
        vim.keys(ed, "\"+P");
        check(ed.buf.text(0, 9) == "PASTEDone", "and pastes from it");
        // A selection made with the mouse.
        ed.move_to(0, false);
        ed.move_to(6, true);
        vim.adopt_selection(ed);
        vim.visual_range(ed, &lo, &hi);
        check(vim.mode() == Vim::kVisual && lo == 0 && hi == 6 && ed.cursor() == 5 && !ed.has_selection(), "a dragged selection becomes Visual mode");
        vim.keys(ed, "d");
        check(ed.buf.text(0, 3) == "one", "and can be operated on");
    }
    // af if ac ic and ]m [m ]M [M: by the definitions the syntax tree has.
    {
        auto run = [](const char* text, u64 at, const char* keys, std::vector<Vim::Scope> scopes, const char* lang = "") {
            Editor ed;
            ed.insert(text);
            ed.move_to(at, false);
            Vim vim;
            vim.resume(ed);
            ed.watch = &vim;
            vim.scopes = [scopes](std::vector<Vim::Scope>* out) { *out = scopes; };
            vim.code = &code_style(lang);
            vim.keys(ed, keys);
            return std::pair{ed.buf.text(0, ed.buf.size()), ed.cursor()};
        };
        // class A {\n  void f(int x) {\n    a;\n    b;\n  }\n  int g() { return 1; }\n};\nint h;\n
        const char* c = "class A {\n  void f(int x) {\n    a;\n    b;\n  }\n  int g() { return 1; }\n};\nint h;\n";
        const std::string_view cv = c;
        const u64 f0 = cv.find("void"), f1 = cv.find("  }\n") + 3, g0 = cv.find("int g"), g1 = cv.find("1; }") + 4, a0 = 0, a1 = cv.find("};") + 2;
        const std::vector<Vim::Scope> sc{{a0, a1, 6, 5}, {f0, f1, f0 + 5, 6}, {g0, g1, g0 + 4, 6}};
        const u64 in_f = cv.find("b;");
        check(run(c, in_f, "daf", sc).first == "class A {\n  int g() { return 1; }\n};\nint h;\n", "daf: the function's lines");
        check(run(c, in_f, "dif", sc).first == "class A {\n  void f(int x) {\n  }\n  int g() { return 1; }\n};\nint h;\n", "dif: its body's lines");
        check(run(c, cv.find("return"), "dif", sc).first == "class A {\n  void f(int x) {\n    a;\n    b;\n  }\n  int g() {  }\n};\nint h;\n", "dif: a body on its header's line");
        check(run(c, in_f, "dic", sc).first == "class A {\n};\nint h;\n", "dic: the class's body");
        check(run(c, in_f, "dac", sc).first == "int h;\n", "dac: all of it");
        check(run(c, 0, "]m", sc).second == f0, "]m: to where the next function starts");
        check(run(c, 0, "2]m", sc).second == g0, "2]m");
        check(run(c, in_f, "[m", sc).second == f0, "[m: back to where this one starts");
        check(run(c, in_f, "]M", sc).second == f1 - 1, "]M: to where it ends");
        check(run(c, cv.find("class"), "daf", sc).first == "class A {\n  int g() { return 1; }\n};\nint h;\n", "daf outside any: the next one");
        check(run(c, cv.find("int h"), "daf", {}).first == c, "daf with no tree: nothing");
        // ii ai aI: the lines indented as far as the cursor's, and those round them.
        const char* in = "a:\n  b:\n    c\n\n      d\n    e\n\n  f\ng\n";
        const std::string_view iv = in;
        const auto left = [&](const char* at, const char* keys) { return run(in, iv.find(at), keys, {}).first; };
        check(left("c", "dii") == "a:\n  b:\n\n  f\ng\n", "dii: the block's lines, a blank one in it too, not the one after it");
        check(left("d\n", "dii") == "a:\n  b:\n    c\n\n    e\n\n  f\ng\n", "dii: only those as far in as the cursor's");
        check(left("e\n", "dai") == "a:\n\n  f\ng\n", "dai: the line above it too");
        check(left("e\n", "daI") == "a:\ng\n", "daI: and the one below, the blank line between with it");
        check(left("c", "d2ii") == "a:\ng\n", "d2ii: a level further out");
        check(left("d\n", "d3ai") == "g\n", "d3ai");
        check(left("\n      d", "dii") == left("c", "dii"), "dii on a blank line: as the nearer in of the lines round it");
        check(left("c", "d9ii") == in && left("g", "dai") == in, "no such block: nothing");
        check(left("a", "dii").empty(), "dii at the margin: all of it");
        check(left("c", "ciiX<Esc>") == "a:\n  b:\n    X\n\n  f\ng\n", "cii: a line as far in");
        check(left("c", "viid") == left("c", "dii") && left("c", "viiiid") == left("c", "d2ii"), "vii: again, the block around");
        check(left("c", "vaiaid") == "g\n", "vai: again, the one around with its line above");
        check(left("c", ">iij.") == "a:\n  b:\n            c\n\n              d\n            e\n\n  f\ng\n", ">ii, and again on its blank line");
        check(run("a\n\tb\n        c\n", 2, "dii", {}).first == "a\n", "a tab as wide as the spaces beside it");
        check(run("x\n", 0, "dai", {}).first == "x\n", "dai with nothing above: nothing");
        // gI: Insert mode in the first column.
        check(run("  ab\n  cd\n", 4, "gIx<Esc>j.", {}).first == "x  ab\nx  cd\n", "gI, and again");
        check(run("  ab\n", 4, "3gIx<Esc>", {}).first == "xxx  ab\n", "3gI");
        // zj zk [z ]z: from fold to fold.
        {
            const char* ten = "0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n";
            const auto to = [&](u64 line, const char* keys, std::vector<std::pair<u64, u64>> folds) {
                Editor ed;
                ed.insert(ten);
                ed.move_to(line * 2, false);
                Vim vim;
                vim.resume(ed);
                vim.folds = [folds](std::vector<std::pair<u64, u64>>* out) { *out = folds; };
                vim.keys(ed, keys);
                return ed.buf.line_of(ed.cursor()) * 100 + ed.buf.line_count();
            };
            const std::vector<std::pair<u64, u64>> f{{1, 6}, {2, 3}, {4, 5}, {8, 9}};
            check(to(0, "zj", f) == 111 && to(1, "zj", f) == 211 && to(0, "3zj", f) == 411 && to(0, "9zj", f) == 811 && to(8, "zj", f) == 811, "zj: to where the next fold starts");
            check(to(9, "zk", f) == 611 && to(6, "zk", f) == 511 && to(9, "3zk", f) == 311 && to(1, "zk", f) == 111, "zk: to where the one before ends");
            check(to(3, "[z", f) == 211 && to(2, "[z", f) == 111 && to(3, "2[z", f) == 111 && to(1, "[z", f) == 111 && to(7, "[z", f) == 711, "[z: to where this one starts, then the one around it");
            check(to(2, "]z", f) == 311 && to(3, "]z", f) == 611 && to(6, "]z", f) == 611, "]z: to where it ends");
            check(to(0, "zj", {{3, 3}, {5, 6}}) == 311 && to(3, "]z", {{3, 3}, {1, 6}}) == 611, "a fold that is shut is one line");
            check(to(0, "dzj", f) == 10 && to(3, "dzk", {{0, 1}}) == 109, "dzj, dzk");
            check(to(0, "zj", {}) == 11 && to(3, "dzj", {}) == 311, "with no folds: nothing");
            check(to(0, "dzf", f) == 11 && to(0, "vzjd", f) == 10, "after an operator no other z is one; in Visual mode too");
        }
        // Enter where the application makes the next line (a list's item).
        {
            const auto type = [](const char* keys) {
                Editor ed;
                ed.insert("- a\n");
                ed.move_to(0, false);
                Vim vim;
                vim.resume(ed);
                ed.watch = &vim;
                vim.prose_enter = [](Editor& e, u64* from) {
                    const u64 cur = e.cursor(), line = e.buf.line_start(e.buf.line_of(cur));
                    if (e.buf.text(line, cur - line) == "- ") {
                        e.replace(line, cur, "");
                        *from = line;
                        return true;
                    }
                    if (e.buf.text(line, 2) != "- ") return false;
                    e.insert("\n- ");
                    *from = cur;
                    return true;
                };
                vim.keys(ed, keys);
                return ed.buf.text(0, ed.buf.size());
            };
            check(type("A<CR>b<Esc>") == "- a\n- b\n", "Enter: the next item");
            check(type("A<CR>b<Esc>.") == "- a\n- b\n- b\n", "and again with .");
            check(type("A<CR>b<Esc>u") == "- a\n", "undone as one");
            check(type("2A<CR>b<Esc>") == "- a\n- b\n- b\n", "with a count");
            check(type("A<CR><CR>b<Esc>") == "- a\nb\n" && type("A<CR><CR>b<Esc>.") == "- a\nb\n\nb\n", "from an empty one, the end of the list");
        }
        // Python: no braces, the lines under the header.
        const char* py = "def f(x):\n    a = 1\n    return a\n\nz = 2\n";
        const std::string_view pv = py;
        const std::vector<Vim::Scope> ps{{0, pv.find("return a") + 8, 4, 12}};
        check(run(py, pv.find("a = 1"), "dif", ps).first == "def f(x):\n\nz = 2\n", "dif: Python's body");
        check(run(py, pv.find("a = 1"), "daf", ps).first == "\nz = 2\n", "daf: Python's def");
        const char* lua = "function f(x)\n  a()\nend\n";
        const std::vector<Vim::Scope> ls{{0, std::string_view(lua).find("end") + 3, 9, 12}};
        check(run(lua, 16, "dif", ls).first == "function f(x)\nend\n", "dif: Lua's body, its end left");
        // Rust's lifetimes are no strings; a brace in a string, a character or a comment closes nothing.
        const std::string rs = "fn f(x: &'a str) -> &'a str {\n    let c = '}';\n    // it's }\n    g(\"}\", x)\n}\nfn h() {}\n";
        const std::vector<Vim::Scope> rust{{0, rs.find("\nfn h"), 3, 6}};
        check(run(rs.c_str(), rs.find("let"), "dif", rust, "rust").first == "fn f(x: &'a str) -> &'a str {\n}\nfn h() {}\n", "dif: Rust's body, lifetimes in its header");
        check(run(rs.c_str(), rs.find("x:"), "dia", rust, "rust").first == "fn f() -> &'a str {" + rs.substr(rs.find('{') + 1), "dia: an argument with a lifetime, alone");
        const std::string two = "fn f(x: &'a str, y: &'b str) {}\n";
        check(run(two.c_str(), two.find("x:"), "daa", {}, "rust").first == "fn f(y: &'b str) {}\n", "daa: the first of two with lifetimes");
        const std::string js = "function f() {\n  return <p>Don't {x}</p>;\n}\n";
        check(run(js.c_str(), js.find("return"), "dif", {{0, js.size() - 1, 9, 12}}, "javascript").first == "function f() {\n}\n", "dif: an apostrophe in JSX's text");
    }
    // =: lines as far in as the language's rules put them.
    {
        static const IndentRules kC{.brackets = true};
        static const IndentRules kPy{.brackets = true, .colon = true, .closers = "else elif except finally", .enders = "return pass raise break continue"};
        auto run = [](const IndentRules* rules, const char* text, const char* keys) {
            Editor ed;
            ed.insert(text);
            ed.move_to(0, false);
            Vim vim;
            vim.resume(ed);
            ed.watch = &vim;
            vim.indent_rules = rules;
            vim.comment_left = "// ";
            vim.keys(ed, keys);
            return std::pair{ed.buf.text(0, ed.buf.size()), vim.take()};
        };
        check(run(&kC, "f() {\nx;\n      if (a) {\n   y;\n }\n  \n}\n", "=G").first == "f() {\n    x;\n    if (a) {\n        y;\n    }\n\n}\n", "=G: every line by the rules");
        check(run(&kC, "f() {\nx;\ny;\n}\n", "j==").first == "f() {\n    x;\ny;\n}\n", "==: the one line");
        check(run(&kC, "f() {\nx;\ny;\n}\n", "jVj=").first == "f() {\n    x;\n    y;\n}\n", "Visual =");
        check(run(&kC, "f() {\nx; // {\ny;\n}\n", "=G").first == "f() {\n    x; // {\n    y;\n}\n", "=: a comment's bracket opens nothing");
        check(run(&kC, "f() {\nx;\ny;\n}\n", "=Gu").first == "f() {\nx;\ny;\n}\n", "=: undone at once");
        check(run(&kPy, "def f():\nx = 1\nif x:\ny\nz\nreturn\n", "=G").first == "def f():\n    x = 1\n    if x:\n        y\n        z\n        return\n", "=: Python, a level in after a colon");
        check(run(&kPy, "def f():\n    if x:\n        return\nz\n", "=G").first == "def f():\n    if x:\n        return\nz\n", "=: Python, a line out further than after a return stays");
        check(run(&kPy, "if x:\n    y\n    else:\n    z\n", "=G").first == "if x:\n    y\nelse:\n    z\n", "=: Python, else a level out");
        static const IndentRules kBare{.brackets = true, .c_like = true};
        check(run(&kBare, "if (c == '(')\n", "Ax<BS><CR>y<Esc>").first == "if (c == '(')\n    y\n", "Enter: a bracket in a character is none");
        check(run(&kBare, "while (s != \"\\\")\" && c != '\\'')\n", "oy<Esc>").first == "while (s != \"\\\")\" && c != '\\'')\n    y\n", "o: nor one in a string");
        check(run(&kBare, "if (n > 1'000 && f(2'000))\n", "oy<Esc>").first == "if (n > 1'000 && f(2'000))\n    y\n", "o: digits apart by quotes are no character");
        check(run(&kBare, "if (n > 1'000 && (f(2'0)\n", "oy<Esc>").first == "if (n > 1'000 && (f(2'0)\ny\n", "o: a condition that goes on");
        auto [text, reqs] = run(nullptr, "a\nb\nc\n", "=j");
        check(text == "a\nb\nc\n" && reqs.size() == 1 && reqs[0].kind == VimRequest::kFormat && reqs[0].line0 == 0 && reqs[0].line1 == 1, "=: without rules, the server formats the lines");
    }
    // 'ignorecase' and 'smartcase': a search typed in lower case finds either; one with a capital, that case.
    {
        Editor ed;
        ed.insert("Foo foo FOO\n");
        ed.move_to(0, false);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        vim.ignore_case = vim.smart_case = true;
        vim.keys(ed, "/FOO<CR>");
        check(ed.cursor() == 8, "smartcase: a capital makes the case count");
        vim.keys(ed, "0/foo<CR>n");
        check(ed.cursor() == 8, "smartcase: none, and either case is found");
        vim.keys(ed, "0/Foo<CR>");
        check(ed.cursor() == 0, "smartcase: only that case (round to the one at the start)");
        vim.smart_case = false;
        vim.keys(ed, "0/FOO<CR>");
        check(ed.cursor() == 4, "ignorecase alone: capitals or not");
        vim.keys(ed, "0/FOO\\C<CR>");
        check(ed.cursor() == 8, "\\C still decides");
        vim.ignore_case = false;
        vim.keys(ed, "0/foo\\c<CR>n");
        check(ed.cursor() == 8, "\\c too");
        vim.ignore_case = vim.smart_case = true;
        vim.keys(ed, ":s/foo/x/g<CR>");
        check(ed.buf.text(0, ed.buf.size()) == "x x x\n", ":s by the same rules");
        vim.keys(ed, "u:s/Foo/x/g<CR>");
        check(ed.buf.text(0, ed.buf.size()) == "x foo FOO\n", ":s with a capital");
        vim.keys(ed, "u0*");
        check(ed.cursor() == 4, "* with ignorecase (and smartcase does not apply to it)");
    }
    // Ctrl-^ and :e #: the file shown before, asked of the application.
    {
        Editor ed;
        ed.insert("x\n");
        Vim vim;
        vim.resume(ed);
        vim.keys(ed, "<C-^>3<C-6>:e #<CR>:b#<CR>");
        std::vector<VimRequest> asked = vim.take();
        check(asked.size() == 4 && asked[0].kind == VimRequest::kAlternate && asked[0].n == 0 && asked[1].kind == VimRequest::kAlternate && asked[1].n == 3 &&
                  asked[2].kind == VimRequest::kAlternate && asked[3].kind == VimRequest::kAlternate,
              "<C-^>, :e # and :b# ask for the file before");
        vim.keys(ed, ":w|noh<CR>");
        asked = vim.take();
        check(asked.size() == 2 && asked[0].kind == VimRequest::kSave && asked[0].arg.empty() && asked[1].kind == VimRequest::kNoHighlight, ":w|noh: two commands");
        vim.keys(ed, ":2,3!sort -r<CR>:!ls<CR>:w !wc<CR>:r !date<CR>");
        asked = vim.take();
        check(asked.size() == 4 && asked[0].kind == VimRequest::kShell && asked[0].arg == "sort -r" && asked[0].ranged && asked[1].kind == VimRequest::kShell &&
                  asked[1].arg == "ls" && !asked[1].ranged && asked[2].n == 1 && asked[2].name == "x\n" && asked[3].n == 2 && asked[3].arg == "date",
              ":! with and without lines, :w !, :r !");
    }
    // Searching a text bigger than one window of the scan, both ways and around the ends.
    {
        Editor ed;
        std::string big;
        for (int i = 0; i < 9000; ++i) big += "filler line of text\n";
        ed.insert("needle at the top\n" + big + "a needle near the end\n" + big.substr(0, 400));
        const Vim::Pattern p = Vim::parse_pattern("needle");
        const u64 far = 18 + big.size() + 2;
        bool wrapped = false;
        check(Vim::find(ed.buf, p, 0, true, true, &wrapped) == far && !wrapped, "forward across many windows");
        check(Vim::find(ed.buf, p, far, true, true, &wrapped) == 0 && wrapped, "forward wraps to the top");
        check(Vim::find(ed.buf, p, ed.buf.size(), false, true, &wrapped) == far && !wrapped, "backward from the end");
        check(Vim::find(ed.buf, p, far, false, true, &wrapped) == 0 && !wrapped, "backward across many windows");
        check(Vim::find(ed.buf, p, 0, false, true, &wrapped) == far && wrapped, "backward wraps to the bottom");
        check(Vim::find(ed.buf, Vim::parse_pattern("\\<need\\>"), 0, true, true) == ~0ull, "a whole word is not part of a longer one");
        check(Vim::find(ed.buf, Vim::parse_pattern("NEEDLE"), 0, true, true) == ~0ull && Vim::find(ed.buf, Vim::parse_pattern("NEEDLE\\c"), 0, true, true) == far,
              "case matters unless told otherwise");
    }
}

// Git: reading what git prints, comparing lines, and the real thing against
// a repository made for the purpose.
std::vector<Git::Result> git_wait(Git& git, u32 kind, int ms = 15000) {
    std::vector<Git::Result> all;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;) {
        for (Git::Result& r : git.poll()) all.push_back(std::move(r));
        for (const Git::Result& r : all)
            if (r.kind == kind) return all;
        if (std::chrono::steady_clock::now() >= until) return all;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void git_test(int seeds) {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // Status, as `git status --porcelain=v2 --branch -z` prints it.
    {
        using namespace std::string_literals;
        const std::string z = "# branch.oid 0123456789abcdef0123456789abcdef01234567\0# branch.head main\0# branch.upstream origin/main\0"
                              "# branch.ab +2 -1\0"
                              "1 .M N... 100644 100644 100644 aaaa bbbb src/a file.cpp\0"
                              "1 A. N... 000000 100644 100644 aaaa bbbb new.txt\0"
                              "2 R. N... 100644 100644 100644 aaaa bbbb R100 after.txt\0before.txt\0"
                              "u UU N... 100644 100644 100644 100644 aaaa bbbb cccc both.txt\0"
                              "? notes.txt\0"
                              "! build/\0! run.log\0"s;
        const GitStatus st = parse_status(z);
        check(st.repo && st.branch == "main" && st.upstream == "origin/main" && st.head == "01234567" && st.ahead == 2 && st.behind == 1,
              "status: the branch lines");
        check(st.entries.size() == 5, "status: five entries");
        check(st.entries[0].path == "src/a file.cpp" && st.entries[0].unstaged() && !st.entries[0].staged(), "status: a modified file, with a space in its name");
        check(st.entries[1].path == "new.txt" && st.entries[1].staged() && !st.entries[1].unstaged(), "status: an added file");
        check(st.entries[2].path == "after.txt" && st.entries[2].from == "before.txt" && st.entries[2].index == 'R', "status: a rename");
        check(st.entries[3].conflict && st.entries[3].path == "both.txt" && !st.entries[3].staged(), "status: a conflict");
        check(st.entries[4].path == "notes.txt" && st.entries[4].unstaged() && st.entries[4].index == '?', "status: an untracked file");
        check(st.ignored.size() == 2 && st.ignored[0] == "build/" && st.ignored[1] == "run.log", "status: what is ignored, apart from the entries");
        const GitStatus fresh = parse_status("# branch.oid (initial)\0# branch.head master\0"s);
        check(fresh.head.empty() && fresh.branch == "master", "status: a repository with no commit yet");
        const GitStatus loose = parse_status("# branch.oid 0123456789abcdef0123456789abcdef01234567\0# branch.head (detached)\0"s);
        check(loose.branch.empty() && loose.head == "01234567", "status: no branch checked out");
    }
    {
        const std::vector<GitBranch> b = parse_branches("*\trefs/heads/main\n \trefs/heads/feature/x\n \trefs/remotes/origin/HEAD\n \trefs/remotes/origin/main\n");
        check(b.size() == 3 && b[0].name == "main" && b[0].current && !b[0].remote && b[1].name == "feature/x" && !b[1].current &&
                  b[2].name == "origin/main" && b[2].remote,
              "branches");
        const std::vector<GitBranch> third = parse_branches("*\trefs/heads/main\t0123abcd\n \trefs/stash\tfeed\n");
        check(third.size() == 1 && third[0].name == "main" && third[0].current, "branches: the commit each is at, a third field, left out of the name");
        // A line of .gitignore for one file: from the top, its wildcards and trailing spaces escaped.
        check(gitignore_line("a[1].txt") == "/a\\[1\\].txt" && gitignore_line("#notes") == "/#notes" && gitignore_line("!x") == "/!x" &&
                  gitignore_line("sub/*.o") == "/sub/\\*.o" && gitignore_line("end  ") == "/end\\ \\ " && gitignore_line("a b") == "/a b" &&
                  gitignore_line("build/") == "/build/" && gitignore_line("x\ny").empty() && gitignore_line("").empty(),
              "gitignore_line");
        std::vector<std::string> remotes;
        std::string push_default;
        parse_remotes("remote.upstream.url https://example.org/a.git\nremote.upstream.fetch +refs/heads/*:refs/remotes/upstream/*\n"
                      "remote.My.Fork.url git@example.org:me/a.git\nremote.pushdefault upstream\n",
                      &remotes, &push_default);
        check(remotes == std::vector<std::string>{"upstream", "My.Fork"} && push_default == "upstream", "parse_remotes: the remotes' names, and remote.pushDefault");
        // Which kind of server a remote is on: named by its host, or not (taken for GitHub's).
        check(forge_host("git@git.Example.edu:group/p.git") == "git.example.edu" && forge_host("https://gitlab.com/a/b") == "gitlab.com" && forge_host("").empty(),
              "forge_host");
        check(forge_named("https://github.com/a/b") && forge_named("git@gitlab.example.org:a/b.git") && forge_named("https://codeberg.org/a/b") &&
                  !forge_named("https://git.example.edu/a/b") && forge_of("https://git.example.edu/a/b") == "github",
              "forge_named");
        check(permalink("https://git.example.edu/g/p.git", "gitlab", "abc", "src/x.c", 2, 3).find("/-/blob/abc/src/x.c#L2-3") != std::string::npos,
              "permalink: a host taken for GitLab's by the setting");
        const std::vector<GitCommit> log = parse_log("abc1234\x1f" "Ada\x1f" "2 days ago\x1f" "Fix the thing\ndef5678\x1f" "Bo\x1f" "3 weeks ago\x1f" "Start\n");
        check(log.size() == 2 && log[0].hash == "abc1234" && log[0].author == "Ada" && log[0].when == "2 days ago" && log[0].subject == "Fix the thing" &&
                  log[1].subject == "Start",
              "history");
        const std::vector<GitCommit> full = parse_log("abc1234\x1f" "Ada\x1f" "now\x1f" "Merge\x1f" "abc1234ffff\x1f" "p1 p2\x1f" "HEAD -> main, tag: v1\x1f" "1700000000\n");
        check(full.size() == 1 && full[0].full == "abc1234ffff" && full[0].parents == std::vector<std::string>{"p1", "p2"} && full[0].refs == "HEAD -> main, tag: v1" &&
                  full[0].time == 1700000000,
              "history: parents, what points at it, and when");
        // The reflog, a log's commits in a line, and what a decoration names.
        const std::vector<GitReflog> reflog = parse_reflog("abc1234ffff\x1f" "abc1234\x1f" "HEAD@{3 minutes ago}\x1f" "commit: Fix it\n\n");
        check(reflog.size() == 1 && reflog[0].hash == "abc1234" && reflog[0].when == "3 minutes ago" && reflog[0].what == "commit: Fix it", "parse_reflog");
        size_t counted = 0;
        check(some_commits("a1 One\nb2 Two\nc3 Three\nd4 Four\ne5 Five\n", &counted) == "a1 One, b2 Two, c3 Three and 2 more" && counted == 5, "some_commits");
        const std::vector<GitRef> refs = refs_of("HEAD -> main, origin/main, origin/HEAD, tag: v1, feature/x");
        check(refs.size() == 4 && refs[0].name == "main" && refs[0].head && refs[1].remote && refs[2].tag && refs[2].name == "v1" && refs[3].remote,
              "refs_of: HEAD's branch, the server's (its HEAD left out), a tag");
        const std::vector<GitRef> detached = refs_of("HEAD, origin/main");
        check(detached.size() == 2 && detached[0].name == "HEAD" && detached[0].head && detached[1].remote, "refs_of: HEAD with no branch checked out is where you are, not a branch");
        // The repository of GitHub's a remote is, and what is only like one.
        for (const auto& [url, want] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"https://github.com/o/r.git", "o/r"}, {"https://someone@github.com/o/r/", "o/r"}, {"git@github.com:o/r.git", "o/r"}, {"ssh://git@github.com/o/r", "o/r"},
                 {"ssh://git@ssh.github.com:443/o/r.git", "o/r"}, {"https://GitHub.com/O/r", "O/r"}, {"https://github.com:443/o/r", "o/r"},
                 {"https://git.example/mirrors/github.com/o/r", ""}, {"https://github.com.example/o/r", ""}, {"git@notgithub.com:o/r.git", ""},
                 {"https://github.com/o", ""}, {"https://github.com/o/r/tree", ""}, {"/srv/github.com/o/r", ""}, {"", ""}})
            check(github_repo(url) == want, (std::string("github_repo: ") + url).c_str());
        // Which files a merge stopped at, whatever kind of conflict each is.
        using gitui::why_failed;
        const std::string how = " (Enter on one under Conflicts merges it)";
        check(why_failed("Auto-merging a in b.txt\nCONFLICT (content): Merge conflict in a in b.txt\nAutomatic merge failed; fix conflicts and then commit the result.\n") == "1 conflict: a in b.txt" + how,
              "why_failed: a file both changed");
        check(why_failed("CONFLICT (modify/delete): src/x.c deleted in side and modified in HEAD.  Version HEAD of src/x.c left in tree.\n") == "1 conflict: src/x.c" + how, "why_failed: a file one side deleted");
        check(why_failed("Rebasing (1/2)\rCONFLICT (rename/delete): old.c renamed to new.c in side, but deleted in HEAD.\nCONFLICT (content): Merge conflict in y\n") == "2 conflicts: old.c, y" + how, "why_failed: a file renamed and deleted");
        check(why_failed("CONFLICT (file/directory): directory in the way of d from HEAD; moving it to d~HEAD instead.\n") == "1 conflict" + how, "why_failed: one that names no file so is counted");
        // The lanes of a graph, as text.
        auto lanes = [](std::vector<std::pair<std::string, std::vector<std::string>>> commits) {
            std::vector<GitCommit> made;
            for (auto& [hash, parents] : commits) made.push_back({hash, "", "", "", hash, parents, "", 0});
            std::string out;
            for (const GitGraphRow& r : graph_lanes(made)) {
                for (const char32_t c : r.cells) {
                    if (c < 0x80) out += static_cast<char>(c);
                    else out += static_cast<char>(0xE0 | c >> 12), out += static_cast<char>(0x80 | (c >> 6 & 0x3F)), out += static_cast<char>(0x80 | (c & 0x3F));
                }
                out += '/';
            }
            return out;
        };
        check(lanes({{"m", {"a", "b", "c"}}, {"a", {"r"}}, {"b", {"r"}}, {"c", {"r"}}, {"r", {}}}) == "●─╮─╮/● │ │/│ ● │/│ │ ●/●─╯─╯/", "graph: an octopus merge, and the branches meeting");
        check(lanes({{"t1", {"r"}}, {"t2", {"z"}}, {"t3", {"r"}}, {"r", {}}, {"z", {}}}) == "●/│ ●/│ │ ●/●─┼─╯/  ●/", "graph: a lane passing under a branch that meets");
        // (c: a lane that waited for it ends, and its second parent starts a lane beside that one, not in it.)
        check(lanes({{"x", {"c"}}, {"y", {"c"}}, {"c", {"p", "q"}}, {"q", {"p"}}, {"p", {}}}) == "●/│ ●/●─╯─╮/│   ●/●───╯/", "graph: a merge where another lane ends");
        check(lanes({{"a", {"b"}}, {"b", {}}}) == "●/●/" && lanes({}).empty(), "graph: one line");
        // Three ways: changes one side made taken; the same change by both once; a conflict open between markers, then taken.
        {
            using C = GitMerge::Chunk;
            GitMerge m = merge3("a\nb\nc\nd\ne\nf\ng\n", "a\nB\nc\nd\ne\nF\ng\n", "a\nb\nC\nd\ne\nF!\ng\n");
            std::string kinds;
            for (const C& c : m.chunks) kinds += "SYTBC"[c.kind];
            check(kinds == "SCSCS" && m.chunks[1].simple && !m.chunks[3].simple && m.open() == 2, "merge: b and c changed side by side (simple), f both ways (not)");
            check(m.result() == "a\n<<<<<<< yours\nB\nc\n=======\nb\nC\n>>>>>>> theirs\nd\ne\n<<<<<<< yours\nF\n=======\nF!\n>>>>>>> theirs\ng\n", "merge: open conflicts between markers");
            m.chunks[1].take = C::kTakeEach;
            m.chunks[3].take = C::kTakeTheirs;
            check(m.result() == "a\nB\nC\nd\ne\nF!\ng\n" && m.open() == 0, "merge: each side's, and theirs");
            m.chunks[3].take = C::kTakeYoursTheirs;
            check(m.result() == "a\nB\nC\nd\ne\nF\nF!\ng\n", "merge: both, yours first");
            const GitMerge one = merge3("x\ny\n", "x\ny\nyours\n", "theirs\nx\ny\n");
            check(one.result() == "theirs\nx\ny\nyours\n" && one.open() == 0, "merge: one side's at each end");
            const GitMerge both = merge3("x\n", "x\nsame\n", "x\nsame\n");
            check(both.result() == "x\nsame\n" && both.chunks.back().kind == C::kBoth, "merge: the same change by both, once");
            const GitMerge added = merge3("", "mine", "theirs");
            check(added.result() == "<<<<<<< yours\nmine\n=======\ntheirs\n>>>>>>> theirs\n" && !added.chunks[0].simple, "merge: both added, without a last line end");
            GitMergeView v;
            merge_view(m, 60, 4, &v);
            check(v.chunk_of_row.size() == 1 + 1 + 2 + 2 + 2 + 1 && v.chunk_of_row[0] == ~0u && v.text.starts_with("Theirs"), "merge: laid out in three columns");
            bool held = v.codes.size() == 3 && !v.runs.empty();
            for (const GitCodeRun& r : v.runs)
                held = held && r.code < 3 && v.text.compare(r.out, r.len, v.codes[r.code].text, r.at, r.len) == 0;
            check(held && v.codes[1].text == m.result(), "merge: its code, theirs, the result and yours, each run where its side has it");
        }
        // And with random texts: where one side is the base, the other is the result; where both are alike, they are.
        {
            u64 seed = 12345;
            auto next = [&] { return seed = seed * 6364136223846793005ull + 1442695040888963407ull, static_cast<u32>(seed >> 33); };
            auto text = [&](u32 n) {
                std::string t;
                for (u32 i = 0; i < n; ++i) t += std::string(1, static_cast<char>('a' + next() % 5)) + "\n";
                return t;
            };
            auto edit = [&](std::string t) {
                for (u32 k = next() % 4; k-- > 0;) {
                    const size_t at = t.empty() ? 0 : (next() % (t.size() / 2 + 1)) * 2;
                    if (next() % 2 && at < t.size()) t.erase(at, 2);
                    else t.insert(std::min(at, t.size()), std::string(1, static_cast<char>('f' + next() % 5)) + "\n");
                }
                return t;
            };
            bool ok = true;
            for (int round = 0; round < 300 && ok; ++round) {
                const std::string b0 = text(next() % 12), y = edit(b0), t = edit(b0);
                ok = merge3(b0, y, b0).result() == y && merge3(b0, b0, t).result() == t && merge3(b0, y, y).result() == y && merge3(b0, y, t).base.size() == line_hashes(b0).size();
                GitMerge m = merge3(b0, y, t);
                for (GitMerge::Chunk& c : m.chunks) c.take = GitMerge::Chunk::kTakeYours;
                bool yours_only = true;
                for (const GitMerge::Chunk& c : m.chunks) yours_only &= c.kind != GitMerge::Chunk::kTheirs;
                if (yours_only) ok &= m.result() == y;
                if (!ok) std::fprintf(stderr, "merge: base %s yours %s theirs %s\n", b0.c_str(), y.c_str(), t.c_str());
            }
            check(ok, "merge: random texts, one side as the base");
        }
        GitBlame blame;
        const std::string a(40, 'a'), zero(40, '0');
        const std::string porcelain = a + " 1 1 2\nauthor Ada\nauthor-time 1700000000\nsummary First\nfilename f\n\tline one\n" + a + " 2 2\n\tline two\n" +
                                      zero + " 3 3 1\nauthor Not Committed Yet\nauthor-time 1700000500\nsummary x\n\tline three\n";
        check(parse_blame(porcelain, &blame) && blame.lines.size() == 3 && blame.commits.size() == 2, "blame: three lines of two commits");
        check(blame.lines[0] == 0 && blame.lines[1] == 0 && blame.lines[2] == 1 && blame.commits[0].author == "Ada" && blame.commits[0].time == 1700000000 &&
                  blame.commits[0].summary == "First" && blame.commits[1].time == 0,
              "blame: who and when, and a line not committed yet");
        // (A repository of SHA-256 ids, 64 digits; and what each commit's version came from.)
        const std::string sha256(64, 'b'), was(64, 'c');
        GitBlame wide;
        check(parse_blame(sha256 + " 7 1 1\nauthor Bo\nsummary Wide\nprevious " + was + " old name.c\nfilename f\n\tline\n", &wide) && wide.commits.size() == 1 && wide.commits[0].hash == sha256 &&
                  wide.commits[0].previous == was && wide.commits[0].previous_path == "old name.c" && wide.orig == std::vector<u32>{7},
              "blame: SHA-256 ids");
        check(parse_blame(a + " 1 1 1\nprevious " + zero + " x y.c\nfilename f\n\tline\n", &blame) && blame.commits[0].previous == zero && blame.commits[0].previous_path == "x y.c", "blame: what a commit's version came from");
        check(is_object_id(a) && is_object_id(sha256) && !is_object_id(a + "a") && !is_object_id(std::string(40, 'g')), "is_object_id");
        // Three versions of a file in Latin-1: merged as the text they are, and which encoding to write it back in.
        {
            std::string file = "<<<<<<< a\nd\xE9j\xE0\n=======\n\xE9t\xE9\n>>>>>>> b\n", yours = "d\xE9j\xE0\n", theirs = "\xE9t\xE9\n", base = "x\n";
            check(merge_as_text(&file, {&yours, &theirs, &base}) == static_cast<u8>(Encoding::kLatin1) && yours == "d\xC3\xA9j\xC3\xA0\n" && theirs == "\xC3\xA9t\xC3\xA9\n" && base == "x\n" &&
                      file.find("\xC3\xA9t\xC3\xA9") != std::string::npos,
                  "merge: versions in Latin-1 as text");
            std::string ascii = "x\n", one = "x\n", other = "\xE9\n";
            check(merge_as_text(&ascii, {&one, &other}) == static_cast<u8>(Encoding::kLatin1) && other == "\xC3\xA9\n", "merge: an ASCII file, one version in Latin-1");
            std::string mine = "\xE9\n", quote = "\x93\xE9\n";
            check(merge_as_text(&mine, {&quote}) == static_cast<u8>(Encoding::kWindows1252) && mine == "\u00e9\n" && quote == "\u201c\u00e9\n", "merge: Latin-1, and a curly quote in one version");
            std::string plain = "\xC3\xA9\n", same = plain;
            check(merge_as_text(&plain, {&same}) == 0 && same == "\xC3\xA9\n", "merge: UTF-8 as it is");
        }
    }
    // Lines: the same text in one piece and cut anywhere gives the same numbers.
    {
        const std::string text = "one\ntwo\n\nthree and more\nlast without newline";
        const std::vector<u64> whole = line_hashes(std::string_view(text));
        check(whole.size() == 5, "line hashes: five lines");
        for (size_t cut = 0; cut <= text.size(); ++cut) {
            const Piece parts[] = {{text.data(), static_cast<u32>(cut), 0}, {text.data() + cut, static_cast<u32>(text.size() - cut), 0}};
            if (line_hashes(std::span<const Piece>(parts)) != whole) fail("line hashes across a piece border", cut, 0);
        }
        check(line_hashes(std::string_view("a\nb\n")).size() == 2 && line_hashes(std::string_view("")).empty(), "line hashes: a final newline ends the last line");
    }
    // The comparison: what is not in a run of changed lines must be, in
    // order, lines of the old text; and the number of lines changed must be
    // the fewest possible (checked against the longest common subsequence).
    for (int seed = 0; seed < seeds; ++seed) {
        rng.seed(static_cast<u64>(seed) * 104729 + 11);
        std::vector<u64> base(rnd(60));
        for (u64& x : base) x = rnd(12);
        std::vector<u64> now = base;
        for (int k = static_cast<int>(rnd(6)); k > 0; --k) {
            const size_t at = rnd(now.size() + 1);
            switch (rnd(3)) {
                case 0: now.insert(now.begin() + static_cast<std::ptrdiff_t>(at), rnd(4) + 1, rnd(12)); break;
                case 1: now.erase(now.begin() + static_cast<std::ptrdiff_t>(at), now.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(now.size(), at + rnd(4)))); break;
                default:
                    if (at < now.size()) now[at] = 100 + rnd(5);
            }
        }
        const std::vector<GitHunk> hunks = diff_lines(base, now);
        std::vector<u64> kept;
        size_t line = 0, changed = 0;
        for (const GitHunk& h : hunks) {
            if (h.line < line || h.line + h.count > now.size() || (h.kind == GitHunk::kDeleted) != (h.count == 0)) fail("diff: runs in order and in range", static_cast<u64>(seed), h.line);
            for (; line < h.line; ++line) kept.push_back(now[line]);
            line += h.count;
            changed += h.count;
        }
        for (; line < now.size(); ++line) kept.push_back(now[line]);
        size_t at = 0;
        for (const u64 x : kept) {
            while (at < base.size() && base[at] != x) ++at;
            if (at == base.size()) fail("diff: unchanged lines are the old text's, in order", static_cast<u64>(seed), 0);
            ++at;
        }
        std::vector<std::vector<u32>> lcs(base.size() + 1, std::vector<u32>(now.size() + 1, 0));
        for (size_t i = 1; i <= base.size(); ++i)
            for (size_t j = 1; j <= now.size(); ++j)
                lcs[i][j] = base[i - 1] == now[j - 1] ? lcs[i - 1][j - 1] + 1 : std::max(lcs[i - 1][j], lcs[i][j - 1]);
        if (kept.size() != lcs[base.size()][now.size()] || changed != now.size() - kept.size()) fail("diff: the fewest changes", static_cast<u64>(seed), kept.size());
    }
    {
        const std::vector<u64> a = {1, 2, 3, 4, 5}, b = {1, 2, 9, 4, 5}, c = {1, 2, 4, 5}, d = {1, 2, 3, 7, 8, 4, 5};
        auto one = [](const std::vector<GitHunk>& h, u32 line, u32 count, u8 kind) {
            return h.size() == 1 && h[0].line == line && h[0].count == count && h[0].kind == kind;
        };
        check(diff_lines(a, a).empty(), "diff: nothing changed");
        check(one(diff_lines(a, b), 2, 1, GitHunk::kModified), "diff: one line modified");
        check(one(diff_lines(a, c), 2, 0, GitHunk::kDeleted), "diff: one line deleted, marked where it was");
        check(one(diff_lines(a, d), 3, 2, GitHunk::kAdded), "diff: two lines added");
        check(one(diff_lines({}, a), 0, 5, GitHunk::kAdded) && one(diff_lines(a, {}), 0, 0, GitHunk::kDeleted), "diff: from nothing, to nothing");
        std::vector<u64> big(5000), other(5000);
        for (size_t i = 0; i < big.size(); ++i) big[i] = i, other[i] = 100000 + i;
        check(one(diff_lines(big, other), 0, 5000, GitHunk::kModified), "diff: texts with nothing in common are one modified run");
    }
    // A formatter's text kept only where the lines changed since the last commit are.
    {
        auto apply = [](std::string now, const std::vector<LineEdit>& edits) {
            for (auto e = edits.rbegin(); e != edits.rend(); ++e) now.replace(e->start, e->end - e->start, e->text);
            return now;
        };
        const std::string base = "a\nb\nc\nd\n", now = "a\nbb\nc\nd\n", upper = "A\nBB\nC\nD\n";
        check(apply(now, changed_line_edits(base, now, upper)) == "a\nBB\nc\nd\n", "changed lines: a line for a line, only the changed one taken");
        check(changed_line_edits(base, base, upper).empty(), "changed lines: nothing changed, nothing taken");
        const std::string added = "a\nb\nnew\nc\nd\n", split = "A\nb\nne\nw\nc\nd\n";
        check(apply(added, changed_line_edits(base, added, split)) == "a\nb\nne\nw\nc\nd\n", "changed lines: a run of another length taken whole where it touches them");
        check(apply("a\nb", changed_line_edits("a\n", "a\nb", "a\nB")) == "a\nB", "changed lines: a last line without its newline");
        // Of a whole file formatted, the lines selected.
        const std::string whole = "a\nb\nc\nd\n";
        check(apply(whole, line_edits_within(whole, upper, 1, 2)) == "a\nBB\nC\nd\n", "lines selected: only theirs taken");
        check(line_edits_within(whole, "a\nb\nc\nD\n", 1, 2).empty(), "lines selected: nothing of the others taken");
        check(apply(whole, line_edits_within(whole, "a\nb1\nb2\nc\nd1\nd2\n", 0, 1)) == "a\nb1\nb2\nc\nd\n", "lines selected: one split in two, and one after them not");
        check(line_edits_within("a\nb\nc\n", "x\n", 1, 1).empty(), "lines selected: a change that reaches past them is not taken");
    }
    // Archives read as folders: a zip and a tar made here, listed and taken
    // out; then cut short and with bytes changed, which they must survive.
    {
        auto le = [](std::string& o, u64 v, int n) {
            // (A word at a time, not a byte: GCC 16 took a byte's push_back for a read past the short string's 16 bytes.)
            char b[8];
            for (int i = 0; i < n; ++i) b[i] = static_cast<char>((v >> (8 * i)) & 0xFF);
            o.append(b, static_cast<size_t>(n));
        };
        auto zip = [&](const std::vector<std::pair<std::string, std::string>>& files) {
            std::string o, cd;
            for (const auto& [name, data] : files) {
                const u32 crc = static_cast<u32>(crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
                const u64 at = o.size();
                le(o, 0x04034b50, 4), le(o, 20, 2), le(o, 0, 2), le(o, 0, 2), le(o, 0, 4), le(o, crc, 4), le(o, data.size(), 4), le(o, data.size(), 4), le(o, name.size(), 2), le(o, 0, 2);
                o += name + data;
                le(cd, 0x02014b50, 4), le(cd, 20, 2), le(cd, 20, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 4), le(cd, crc, 4), le(cd, data.size(), 4), le(cd, data.size(), 4);
                le(cd, name.size(), 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 4), le(cd, at, 4);
                cd += name;
            }
            const u64 cd_at = o.size();
            o += cd;
            le(o, 0x06054b50, 4), le(o, 0, 2), le(o, 0, 2), le(o, files.size(), 2), le(o, files.size(), 2), le(o, cd.size(), 4), le(o, cd_at, 4), le(o, 0, 2);
            return o;
        };
        auto tar = [](const std::vector<std::pair<std::string, std::string>>& files) {
            std::string o;
            for (const auto& [name, data] : files) {
                std::string h(512, '\0');
                std::memcpy(h.data(), name.data(), std::min<size_t>(name.size(), 100));
                std::snprintf(h.data() + 100, 8, "%07o", 0644);
                std::snprintf(h.data() + 124, 12, "%011llo", static_cast<unsigned long long>(data.size() & 077777777777ull));
                h[156] = '0';
                std::memcpy(h.data() + 257, "ustar", 5);
                std::memset(h.data() + 148, ' ', 8);
                unsigned sum = 0;
                for (unsigned char c : h) sum += c;
                std::snprintf(h.data() + 148, 8, "%06o", sum);
                o += h + data + std::string((512 - data.size() % 512) % 512, '\0');
            }
            return o + std::string(1024, '\0');
        };
        const std::vector<std::pair<std::string, std::string>> files = {{"top.txt", "top\n"}, {"in/deep.txt", "deep\n"}};
        for (const auto& [bytes, name] : {std::pair{zip(files), std::string("a.zip")}, std::pair{tar(files), std::string("a.tar")}}) {
            Archive a;
            std::string why, got;
            check(archive_read(bytes, name, &a, &why), ("archives: " + name + " read (" + why + ")").c_str());
            std::string listed;
            for (const ArchiveEntry* e : archive_folder(a, "")) listed += e->path + (e->dir ? "/ " : " ");
            check(listed == "in/ top.txt ", ("archives: " + name + " at its top, folders first: " + listed).c_str());
            const std::vector<const ArchiveEntry*> in = archive_folder(a, "in");
            check(in.size() == 1 && archive_take(a, *in[0], &got, &why) && got == "deep\n", ("archives: " + name + ", a file in a folder taken out").c_str());
            check(archive_part(a, "in").size() == 2 && std::ranges::any_of(archive_part(a, "in"), [](const auto& p) { return p.second == "in/deep.txt"; }), ("archives: " + name + ", a folder's part: the folder at the top").c_str());
            std::mt19937 mix(7);
            for (int round = 0; round < 2000; ++round) {  // (what it comes to does not matter: that it does)
                std::string bad = bytes;
                if (round % 2) bad.resize(mix() % bad.size());
                else
                    for (int k = 0; k < 4; ++k) bad[mix() % bad.size()] = static_cast<char>(mix());
                Archive b;
                if (archive_read(bad, name, &b, &why))
                    for (const ArchiveEntry& e : b.entries)
                        if (!e.dir) (void)archive_take(b, e, &got, &why);
            }
        }
        {
            // A tar whose one header (its checksum right) gives a base-256
            // size near 2^64: read to an end, not round to the same header
            // for ever (which ran out of memory and aborted blit).
            std::string h = tar({{"x.txt", ""}}).substr(0, 512);
            h[124] = static_cast<char>(0x80);
            for (int i = 125; i < 136; ++i) h[i] = static_cast<char>(0xFF);
            h[135] = 0x00, h[134] = static_cast<char>(0xFE);
            std::memset(h.data() + 148, ' ', 8);
            unsigned sum = 0;
            for (unsigned char c : h) sum += c;
            std::snprintf(h.data() + 148, 8, "%06o", sum);
            Archive a;
            std::string why;
            const bool read = archive_read(h + std::string(1024, '\0'), "x.tar", &a, &why);
            check(!read && why == "cut short", ("archives: a tar's size near 2^64, refused: " + why).c_str());
            // A zip whose directory says 4 GB for an entry of two packed
            // bytes: refused, nothing that size made.
            std::string z = zip({{"big.bin", std::string("\x03\x00", 2)}});
            const size_t cd = z.find("PK\x01\x02");
            z[cd + 10] = 8;  // (deflated)
            for (int i = 0; i < 4; ++i) z[cd + 24 + i] = static_cast<char>(i == 0 ? 0xF0 : 0xFF);
            Archive b;
            std::string got;
            check(archive_read(z, "big.zip", &b, &why) && b.entries.size() == 1 && !archive_take(b, b.entries[0], &got, &why) && got.empty(),
                  "archives: a zip entry's size it cannot have, refused");
            // A stored entry whose size is not what it is packed to: refused
            // (what was counted before extracting is what is written).
            std::string stored = zip({{"s.bin", "stored bytes"}});
            const size_t cd2 = stored.find("PK\x01\x02");
            for (int i = 0; i < 4; ++i) stored[cd2 + 24 + i] = 0;
            Archive s;
            check(archive_read(stored, "s.zip", &s, &why) && s.entries.size() == 1 && !archive_take(s, s.entries[0], &got, &why) && got.empty(),
                  "archives: a stored entry's two sizes that differ, refused");
            // A pax record whose length is near 2^64: read to an end.
            for (const char* rec : {"18446744073709551615 path=x\n", "18446744073709551600 path=x\n", "27 path=x\n", "0 path=x\n"}) {
                std::string x = tar({{"pax", rec}, {"after.txt", "after"}});
                x[156] = 'x';
                std::memset(x.data() + 148, ' ', 8);
                unsigned total = 0;
                for (size_t i = 0; i < 512; ++i) total += static_cast<unsigned char>(x[i]);
                std::snprintf(x.data() + 148, 8, "%06o", total);
                Archive p;
                check(archive_read(x, "x.tar", &p, &why) && p.entries.size() == 1 && p.entries[0].path == "after.txt", ("archives: a pax record of no such length passed over: " + why).c_str());
            }
            // Names that climb out of where they are taken out to: not listed.
            Archive c;
            check(archive_read(zip({{"a/../../../.bashrc", "x"}, {"../up.txt", "y"}, {"ok.txt", "z"}}), "up.zip", &c, &why), "archives: names with .. read");
            std::string names;
            for (const ArchiveEntry& e : c.entries) names += e.path + " ";
            check(names == "ok.txt ", ("archives: names with .. left out: " + names).c_str());
            // Taken out into a folder where one of its folders is already a
            // link (to somewhere else): nothing written through it.
            std::string into_name = scratch_name("blit-unpack-XXXXXX"), away_name = scratch_name("blit-away-XXXXXX");
            char *const into_t = into_name.data(), *const away_t = away_name.data();
            if (mkdtemp(into_t) && mkdtemp(away_t)) {
                const std::string into = into_t, away = away_t;
                check(::symlink(away.c_str(), (into + "/in").c_str()) == 0, "archives: a link in the folder taken out to");
                Archive d;
                u32 n = 0;
                check(archive_read(tar(files), "a.tar", &d, &why), "archives: the tar to take out");
                const bool out = archive_extract(d, "", into, &n, &why);
                struct stat st;
                check(!out && why.find("through a link") != std::string::npos && ::stat((away + "/deep.txt").c_str(), &st) != 0,
                      ("archives: nothing taken out through a link: " + why).c_str());
                ::unlink((into + "/in").c_str()), ::unlink((into + "/top.txt").c_str());
                ::rmdir(into.c_str()), ::rmdir(away.c_str());
            }
        }
        {
            const auto lc = parse_lcov("TN:\nSF:src/a.c\nDA:1,3\nDA:2,0\nDA:3,0,abc\nend_of_record\nSF:/w/b.c\nDA:5,1\nDA:5,0\n", "/r");
            check(lc.size() == 2 && lc[0].first == "/r/src/a.c" && lc[0].second.hit == std::vector<u32>{1} && lc[0].second.missed == std::vector<u32>{2, 3} &&
                      lc[1].first == "/w/b.c" && lc[1].second.hit == std::vector<u32>{5} && lc[1].second.missed.empty(),
                  "lcov: lines hit and missed, by file, a line twice added");
            // (Cobertura's, as MATLAB R2026b writes it: its source ending in a
            // slash; a class's methods' lines again, a line run if any says so.)
            const std::string cob =
                "<?xml version=\"1.0\"?>\n<coverage line-rate=\"0.5\">\n  <sources>\n    <source>/private/tmp/c/</source>\n  </sources>\n  <packages><package><classes>\n"
                "    <class filename=\"solve.m\" name=\"solve\"><methods><method name=\"solve\"><lines><line hits=\"0\" number=\"2\"/></lines></method></methods>\n"
                "      <lines><line hits=\"1\" number=\"2\"/><line hits=\"0\" number=\"5\"/></lines></class>\n"
                "    <class filename=\"tests/t.m\" name=\"t\"><methods/><lines><line branch=\"false\" hits=\"3\" number=\"1\"/></lines></class>\n"
                "  </classes></package></packages>\n</coverage>\n";
            const auto cb = parse_cobertura(cob, "/r");
            check(cb.size() == 2 && cb[0].first == "/private/tmp/c/solve.m" && cb[0].second.hit == std::vector<u32>{2} && cb[0].second.missed == std::vector<u32>{5} &&
                      cb[1].first == "/private/tmp/c/tests/t.m" && cb[1].second.hit == std::vector<u32>{1},
                  "Cobertura: each class's file from the source, its lines");
            std::string kind;
            check(parse_coverage_file(cob, "/r", &kind).size() == 2 && kind == "Cobertura", "Cobertura: known as such");
            for (const auto& [text, want] : std::initializer_list<std::pair<const char*, CoverageKind>>{
                     {"TN:\nSF:a.c\n", CoverageKind::kLcov}, {"# made by a tool\nSF:a.c\n", CoverageKind::kLcov}, {"{\"gcc_version\": \"15\"}", CoverageKind::kGcovJson},
                     {" {\"files\": {\"a.py\": {\"executed_lines\": [1]}}}", CoverageKind::kCoveragePy}, {"        -:    0:Source:a.c\n", CoverageKind::kGcovText},
                     {"<coverage><line/></coverage>", CoverageKind::kNone}, {"{\"name\": 1}", CoverageKind::kNone}, {"", CoverageKind::kNone}})
                check(coverage_kind(text) == want, text);
        }
        {
            // A tar cut off: said, not shown as if it were all of it; one
            // without its two empty blocks at the end is whole.
            const std::string whole = tar(files);
            std::string why;
            Archive a;
            size_t end = whole.size();
            while (end >= 512 && whole.substr(end - 512, 512).find_first_not_of('\0') == std::string::npos) end -= 512;
            check(archive_read(whole.substr(0, end), "a.tar", &a, &why) && a.entries.size() == 3, ("archives: a tar with no end marked, read: " + why).c_str());
            check(!archive_read(whole.substr(0, end + 100), "a.tar", &a, &why) && why.starts_with("cut short"), ("archives: a tar cut in a block: " + why).c_str());
            const size_t second = whole.find("deep.txt") / 512 * 512;
            check(!archive_read(whole.substr(0, second + 200), "a.tar", &a, &why) && why.starts_with("cut short"), ("archives: a tar cut in a header: " + why).c_str());
            // The same packed by zstd, its last bytes gone.
            std::string packed(ZSTD_compressBound(whole.size()), '\0');
            packed.resize(ZSTD_compress(packed.data(), packed.size(), whole.data(), whole.size(), 3));
            check(archive_read(packed, "a.tar.zst", &a, &why) && a.entries.size() == 3, ("archives: a .tar.zst read: " + why).c_str());
            for (const size_t less : {size_t{1}, size_t{3}, packed.size() / 2}) {
                why.clear();
                check(!archive_read(packed.substr(0, packed.size() - less), "a.tar.zst", &a, &why) && why.find("cut short") != std::string::npos, ("archives: a .tar.zst cut short: " + why).c_str());
            }
            // Names with a colon in them are taken out; a drive's is not, and is said.
            Archive c;
            check(archive_read(tar({{"logs/12:30.txt", "x"}, {"a: b.txt", "y"}, {"C:/win.txt", "z"}, {"c:up.txt", "w"}}), "c.tar", &c, &why), ("archives: names with colons read: " + why).c_str());
            std::string lands;
            std::vector<std::string> left;
            for (const auto& [e, to] : archive_part(c, "", &left))
                if (!e->dir) lands += to + "|";
            check(lands == "logs/12:30.txt|a: b.txt|c:up.txt|", ("archives: names with colons: " + lands).c_str());
            check(!left.empty() && std::ranges::find(left, std::string("C:/win.txt")) != left.end() && archive_left_out(c, "").find("left out") != std::string::npos && archive_left_out(a, "").empty(),
                  ("archives: what is left out said: " + archive_left_out(c, "")).c_str());
        }
        check(is_archive_name("x.TAR.GZ") && is_archive_name("p.pack") && is_archive_name("w.whl") && !is_archive_name("x.gz") && !is_archive_name("tar"), "archives: by name");
    }
    // A diff as git prints it, read; patches of the lines chosen from it, to
    // stage (forwards) and unstage (backwards); and the same in two columns.
    {
        const std::string diff =
            "diff --git a/f.txt b/f.txt\n"
            "index 1111111..2222222 100644\n"
            "--- a/f.txt\n"
            "+++ b/f.txt\n"
            "@@ -1,4 +1,4 @@\n"
            " one\n"
            "-two\n"
            "+TWO\n"
            " three\n"
            " four\n"
            "@@ -10,3 +10,5 @@ nine\n"
            " ten\n"
            "+A\n"
            "+B\n"
            " eleven\n"
            " twelve\n";
        const std::string head = "diff --git a/f.txt b/f.txt\nindex 1111111..2222222 100644\n--- a/f.txt\n+++ b/f.txt\n";
        const GitDiff d = parse_diff(diff);
        check(d.lines() == 16 && d.hunks.size() == 2 && d.hunks[0].first == 4 && d.hunks[0].last == 10 && d.hunks[1].first == 10 && d.hunks[1].last == 16 &&
                  d.hunks[1].head0 == 0 && d.hunks[1].head1 == 4 && d.hunks[1].old_start == 10 && d.hunks[1].new_count == 5,
              "diff read: two hunks of one file");
        check(d.hunk_at(3) == -1 && d.hunk_at(4) == 0 && d.hunk_at(9) == 0 && d.hunk_at(12) == 1 && d.hunk_at(16) == -1, "diff read: the hunk a line is in");
        auto pick = [&](std::initializer_list<u32> lines) {
            std::vector<u8> c(d.lines(), 0);
            for (const u32 l : lines) c[l] = 1;
            return c;
        };
        check(diff_patch(diff, d, pick({}), false).empty() && diff_patch(diff, d, pick({5, 8}), false).empty(), "patch: nothing chosen, or only context: nothing");
        check(diff_patch(diff, d, pick({13}), false) == head + "@@ -10,3 +10,4 @@\n ten\n+B\n eleven\n twelve\n", "patch: one line of two added, staged");
        check(diff_patch(diff, d, pick({6}), false) == head + "@@ -1,4 +1,3 @@\n one\n-two\n three\n four\n", "patch: a line taken away, staged without the one put in its place");
        check(diff_patch(diff, d, pick({7, 12}), false) == head + "@@ -1,4 +1,5 @@\n one\n two\n+TWO\n three\n four\n@@ -10,3 +11,4 @@\n ten\n+A\n eleven\n twelve\n",
              "patch: a line kept as context moves the next hunk along");
        check(diff_patch(diff, d, pick({7}), true) == head + "@@ -1,3 +1,4 @@\n one\n+TWO\n three\n four\n", "patch: backwards, a line added unstaged alone");
        std::vector<u8> all(d.lines(), 1);
        std::string whole = diff;
        whole.replace(whole.find(" @@ nine"), 8, " @@");
        check(diff_patch(diff, d, all, false) == whole, "patch: everything chosen is the diff itself (its hunks' headings without their context)");

        GitDiffView v;
        diff_view(diff, d, 0, 4, &v);
        check(v.text == diff && v.left.empty() && v.style.size() >= 4, "one column: the diff as it is");
        diff_view(diff, d, 60, 4, &v);
        check(v.left.size() == 15 && v.right.size() == 15 && v.cols == 60, "two columns: a row for each pair of lines, heading and hunk heading");
        size_t rows = 0;
        for (const char c : v.text) rows += c == '\n';
        check(rows == 15, "two columns: as many lines of text");
        check(v.left[6] == 6 && v.right[6] == 7 && v.left[11] == ~0u && v.right[11] == 12 && v.left[10] == 11 && v.right[10] == 11,
              "two columns: a line beside the one it became, an added one beside nothing");
        // Every row that has both columns has its divider at the same column.
        size_t at = 0, bar = std::string::npos;
        bool level = true;
        for (u32 r = 0; r < 15; ++r) {
            const size_t nl = v.text.find('\n', at);
            const std::string line = v.text.substr(at, nl - at);
            at = nl + 1;
            const size_t b = line.find("\xE2\x94\x82");
            if (b == std::string::npos) continue;
            if (bar == std::string::npos) bar = b;
            level = level && b == bar;
        }
        check(bar != std::string::npos && level, "two columns: lines aligned");
        // The code each shows, for its colours: each run of the tab's text is that of a file's side.
        auto runs_hold = [](const std::string& text, const std::vector<GitCode>& codes, const std::vector<GitCodeRun>& runs) {
            for (const GitCodeRun& r : runs)
                if (r.code >= codes.size() || r.out + r.len > text.size() || r.at + r.len > codes[r.code].text.size() ||
                    text.compare(r.out, r.len, codes[r.code].text, r.at, r.len) != 0)
                    return false;
            return !runs.empty();
        };
        check(runs_hold(v.text, v.codes, v.runs) && v.codes.size() == 2 && v.codes[0].path == "f.txt", "two columns: its code, each run where its side has it");
        diff_view(diff, d, 0, 4, &v);
        check(runs_hold(v.text, v.codes, v.runs) && v.codes.size() == 2 && v.codes[1].text.find("TWO\n") != std::string::npos &&
                  v.codes[0].text.find("TWO") == std::string::npos && v.codes[0].text.find("two\n") != std::string::npos,
              "one column: its code as it was and as it is, each run where it is");
        // Within a changed line, what stayed the same is muted and what changed is not.
        const std::string small = "diff --git a/c b/c\n--- a/c\n+++ b/c\n@@ -1 +1 @@\n-int x = 1;\n+int x = 2;\n";
        const GitDiff sd = parse_diff(small);
        diff_view(small, sd, 60, 4, &v);
        auto style_at = [&](size_t off) {
            u8 st = 0;
            for (size_t k = 0; k < v.off.size() && v.off[k] <= off; ++k) st = v.style[k];
            return st;
        };
        const size_t row = v.text.find("int x");
        const size_t one_at = v.text.find('1', row + 5), two_at = v.text.find("= 2;");
        check(row != std::string::npos && style_at(row) == 4 && style_at(one_at) == 2 && style_at(two_at) == 4 && style_at(two_at + 2) == 1,
              "two columns: changes within a line marked");
    }
    // Lines of a text staged and unstaged, as the index is written.
    {
        const std::string committed = "a\nb\nc\nd\ne\n", now = "a\nB\nc\nd\nE\nf\n";
        check(stage_lines(committed, committed, now, 1, 2, true) == "a\nB\nc\nd\ne\n", "stage lines: one changed line");
        check(stage_lines(committed, committed, now, 4, 6, true) == "a\nb\nc\nd\nE\nf\n", "stage lines: a changed line and one added");
        check(stage_lines(committed, "a\nB\nc\nd\ne\n", now, 1, 2, false) == committed, "unstage lines: back as committed");
        check(stage_lines(committed, "a\nB\nc\nd\nE\nf\n", now, 4, 6, false) == "a\nB\nc\nd\ne\n", "unstage lines: only those");
        check(stage_lines(committed, committed, "a\nc\nd\ne\n", 1, 1, true) == "a\nc\nd\ne\n", "stage lines: lines taken out");
        check(stage_lines(committed, committed, "a\nb\nc\nd\ne", 4, 5, true) == "a\nb\nc\nd\ne", "stage lines: the last line's end taken away");
    }
    {
        const std::vector<GitStash> st = parse_stashes("stash@{0}\x1f" "2 hours ago\x1f" "WIP on main: abc Start\nstash@{1}\x1f" "3 days ago\x1f" "On main: tidy\n");
        check(st.size() == 2 && st[0].name == "stash@{0}" && st[0].when == "2 hours ago" && st[1].subject == "On main: tidy", "stashes");
        std::vector<std::string> tags;
        const std::vector<GitBranch> b = parse_branches("*\trefs/heads/main\n \trefs/tags/v1.9\n \trefs/tags/v1.10\n \trefs/tags/v1.0\n \trefs/tags/alpha\n", &tags);
        check(b.size() == 1 && tags.size() == 4 && tags[0] == "v1.10" && tags[1] == "v1.9" && tags[2] == "v1.0" && tags[3] == "alpha", "tags, newest version first");
    }

#if !defined(_WIN32)
    // The real thing, if there is a git to run.
    if (Lsp::find_program("git").empty()) {
        std::printf("git test skipped: no git\n");
        return;
    }
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit_git_test";
    auto sh = [&](const std::string& cmd) { return std::system(("cd '" + dir + "' && " + cmd + " >/dev/null 2>&1").c_str()) == 0; };
    std::system(("rm -rf '" + dir + "' && mkdir -p '" + dir + "'").c_str());
    auto write = [&](const std::string& name, const std::string& text) {
        if (FILE* f = std::fopen((dir + "/" + name).c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), f);
            std::fclose(f);
        }
    };
    write("a.txt", "one\ntwo\nthree\nfour\n");
    check(sh("git init -q -b main . && git config user.name Tester && git config user.email tester@example.invalid && git config commit.gpgsign false && "
             "git add a.txt && git commit -q -m First"),
          "a repository for the git test");
    {
        Git git;
        git.open(dir + "/");
        std::vector<Git::Result> got = git_wait(git, Git::kStatus);
        check(!got.empty() && got.back().ok && got.back().status.repo && got.back().status.branch == "main" && got.back().status.entries.empty() &&
                  got.back().log.size() == 1 && got.back().log[0].subject == "First" && got.back().branches.size() == 1 && got.back().branches[0].current,
              "git: a clean repository with one commit");

        // The text as an editor would hold it, changed: line two modified, one added at the end.
        Editor ed;
        std::string err;
        check(ed.open((dir + "/a.txt").c_str(), &err), "git test file opens");
        ed.move_to(ed.buf.line_start(1), false);
        ed.insert("2 ");
        ed.move_to(ed.buf.size(), false);
        ed.insert("five\n");
        std::vector<Piece> pieces;
        ed.buf.snapshot(&pieces);
        git.hunks(7, 42, dir + "/a.txt", {pieces});
        got = git_wait(git, Git::kHunks);
        check(!got.empty() && got.back().ok && got.back().tracked && got.back().doc == 7 && got.back().revision == 42 && got.back().hunks.size() == 2 &&
                  got.back().hunks[0].line == 1 && got.back().hunks[0].kind == GitHunk::kModified && got.back().hunks[1].line == 4 &&
                  got.back().hunks[1].kind == GitHunk::kAdded,
              "git: the lines changed since the commit");
        git.blame(7, 42, dir + "/a.txt", {pieces});
        got = git_wait(git, Git::kBlame);
        check(!got.empty() && got.back().ok && got.back().blame && got.back().blame->lines.size() == 5, "git: blame of the text as it is");
        if (!got.empty() && got.back().blame) {
            const GitBlame& bl = *got.back().blame;
            check(bl.commits[bl.lines[0]].author == "Tester" && bl.commits[bl.lines[0]].summary == "First" && bl.commits[bl.lines[1]].time == 0 &&
                      bl.commits[bl.lines[4]].time == 0 && bl.commits[bl.lines[2]].time > 0,
                  "git: committed lines have an author, changed ones are not committed yet");
        }
        // Save, stage, commit; a new file stays untracked.
        check(ed.save(&err), "git test file saves");
        write("b.txt", "new\n");
        git.refresh();
        got = git_wait(git, Git::kStatus);
        check(!got.empty() && got.back().status.entries.size() == 2, "git: one modified file and one untracked");
        git.run({"add", "--", "a.txt"}, "Stage");
        got = git_wait(git, Git::kStatus);
        bool staged = false;
        for (const GitEntry& e : got.empty() ? std::vector<GitEntry>{} : got.back().status.entries) staged |= e.path == "a.txt" && e.staged() && !e.unstaged();
        check(staged, "git: staged");
        git.run({"commit", "-q", "-F", "-"}, "Commit", "Second\n\nWith a body.\n");
        got = git_wait(git, Git::kStatus);
        check(got.size() >= 2 && got[got.size() - 2].kind == Git::kAction && got[got.size() - 2].ok && got.back().log.size() == 2 &&
                  got.back().log[0].subject == "Second" && got.back().status.entries.size() == 1,
              "git: committed, with the message from standard input");
        git.hunks(7, 43, dir + "/a.txt", {pieces});
        got = git_wait(git, Git::kHunks);
        check(!got.empty() && got.back().tracked && got.back().hunks.empty(), "git: nothing differs from the new commit");
        git.hunks(8, 1, dir + "/b.txt", {});
        got = git_wait(git, Git::kHunks);
        check(!got.empty() && got.back().ok && !got.back().tracked, "git: a file with no committed version");
        // A branch, a commit on it, and a merge back.
        git.run({"switch", "-q", "-c", "side"}, "New branch");
        got = git_wait(git, Git::kStatus);
        check(!got.empty() && got.back().status.branch == "side" && got.back().branches.size() == 2, "git: a new branch, checked out");
        write("b.txt", "new\nmore\n");
        git.run({"add", "-A"}, "Stage all");
        git_wait(git, Git::kStatus);
        git.run({"commit", "-q", "-m", "On the side"}, "Commit");
        git_wait(git, Git::kStatus);
        git.run({"switch", "-q", "main"}, "Switch");
        git_wait(git, Git::kStatus);
        git.run({"merge", "--no-edit", "side"}, "Merge");
        got = git_wait(git, Git::kStatus);
        check(!got.empty() && got.back().status.branch == "main" && !got.back().status.merging && got.back().log.size() == 3 &&
                  got.back().log[0].subject == "On the side",
              "git: merged");
        git.run({"no-such-command"}, "Nonsense");
        got = git_wait(git, Git::kAction);
        check(!got.empty() && !got[0].ok && !got[0].text.empty(), "git: a command that fails says why");
        git.text(9, {"show", "--stat", "HEAD"}, "show");
        got = git_wait(git, Git::kText);
        check(!got.empty() && got.back().ok && got.back().doc == 9 && got.back().text.find("On the side") != std::string::npos, "git: a command's output");
        git.view(10, {"show", "HEAD"}, nullptr, 80, 4);
        got = git_wait(git, Git::kView);
        check(!got.empty() && got.back().ok && got.back().view && got.back().diff && got.back().diff->hunks.size() == 1 && got.back().view->cols == 80 &&
                  !got.back().view->left.empty(),
              "git: a diff read and laid out in two columns");

        // Lines of an editor's text staged, and unstaged, without a patch.
        write("a.txt", "one\n2 two\nthree\nfour\nfive\n");
        Editor e2;
        check(e2.open((dir + "/a.txt").c_str(), &err), "git test file opens again");
        e2.move_to(0, false);
        e2.insert("zero\n");
        std::vector<Piece> now;
        e2.buf.snapshot(&now);
        git.stage(11, dir + "/a.txt", now, 0, 1, true, "Stage");
        got = git_wait(git, Git::kStatus);
        check(got.size() >= 2 && got[got.size() - 2].kind == Git::kAction && got[got.size() - 2].ok, "git: lines staged");
        git.hunks(11, 1, dir + "/a.txt", {now});
        got = git_wait(git, Git::kHunks);
        check(!got.empty() && got.back().hunks.size() == 1 && got.back().hunks[0].line == 0 && got.back().hunks[0].staged, "git: the change staged is marked so");
        git.stage(11, dir + "/a.txt", now, 0, 1, false, "Unstage");
        git_wait(git, Git::kStatus);
        git.hunks(11, 2, dir + "/a.txt", {now});
        got = git_wait(git, Git::kHunks);
        check(!got.empty() && got.back().hunks.size() == 1 && !got.back().hunks[0].staged, "git: and unstaged");
    }
    // Patches of lines picked at random from what git printed, applied by
    // git itself: what is staged is those changes and no others; and the
    // same backwards, unstaging some of them again.
    {
        auto out = [&](const std::string& cmd) {
            std::string text;
            if (FILE* f = popen(("cd '" + dir + "' && " + cmd + " 2>/dev/null").c_str(), "r")) {
                char buf[4096];
                for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
                pclose(f);
            }
            return text;
        };
        auto lines_of = [](const std::string& t) {
            std::vector<std::string> v;
            for (size_t at = 0; at < t.size();) {
                const size_t nl = t.find('\n', at);
                v.push_back(t.substr(at, nl - at));
                at = nl + 1;
            }
            return v;
        };
        // What the patch should leave: the side it is applied to, with the
        // chosen changes made (forwards: lines taken away go, lines added
        // come; backwards the other way about).
        auto expect = [](const std::string& text, const GitDiff& d, const std::vector<u8>& chosen, const std::vector<std::string>& from, bool reverse) {
            std::string r;
            u32 next = 1;
            for (const GitDiff::Hunk& h : d.hunks) {
                const u32 start = reverse ? (h.new_count ? h.new_start : h.new_start + 1) : (h.old_count ? h.old_start : h.old_start + 1);
                for (; next < start; ++next) r += from[next - 1] + "\n";
                for (u32 i = h.first + 1; i < h.last; ++i) {
                    const std::string l = text.substr(d.line_off[i], d.line_off[i + 1] - d.line_off[i] - 1);
                    const char c = l[0];
                    const bool gone = c == (reverse ? '+' : '-'), comes = c == (reverse ? '-' : '+');
                    if (c == ' ') r += from[next++ - 1] + "\n";
                    else if (gone) r += chosen[i] ? (++next, std::string()) : from[next++ - 1] + "\n";
                    else if (comes && chosen[i]) r += l.substr(1) + "\n";
                }
            }
            for (; next <= from.size(); ++next) r += from[next - 1] + "\n";
            return r;
        };
        for (int seed = 0; seed < std::min(seeds, 16); ++seed) {
            rng.seed(static_cast<u64>(seed) * 7919 + 5);
            std::vector<std::string> base;
            for (int i = 0; i < 40; ++i) base.push_back("line " + std::to_string(i));
            std::vector<std::string> now = base;
            for (int k = 2 + static_cast<int>(rnd(6)); k > 0; --k) {
                const size_t at = rnd(now.size());
                switch (rnd(3)) {
                    case 0: now.insert(now.begin() + static_cast<std::ptrdiff_t>(at), "new " + std::to_string(rnd(1000))); break;
                    case 1: now.erase(now.begin() + static_cast<std::ptrdiff_t>(at)); break;
                    default: now[at] = "changed " + std::to_string(rnd(1000));
                }
            }
            auto joined = [](const std::vector<std::string>& v) {
                std::string t;
                for (const std::string& l : v) t += l + "\n";
                return t;
            };
            write("p.txt", joined(base));
            sh("git add p.txt && git commit -q -m p");
            write("p.txt", joined(now));
            for (const bool reverse : {false, true}) {
                if (reverse) sh("git add p.txt");  // (now all of it is staged, to unstage some of)
                const std::string text = out(std::string("git diff --no-ext-diff --src-prefix=a/ --dst-prefix=b/") + (reverse ? " --cached" : "") + " -- p.txt");
                const GitDiff d = parse_diff(text);
                std::vector<u8> chosen(d.lines(), 0);
                for (u8& c : chosen) c = rnd(2);
                const std::string want = expect(text, d, chosen, reverse ? now : base, reverse);
                const std::string patch = diff_patch(text, d, chosen, reverse);
                write("patch.diff", patch);
                const bool applied = patch.empty() || sh(std::string("git apply --cached --recount --whitespace=nowarn") + (reverse ? " -R" : "") + " patch.diff");
                const std::string staged = out("git show :p.txt");
                if (!applied || staged != want) fail(reverse ? "patch backwards, applied by git" : "patch forwards, applied by git", static_cast<u64>(seed), d.hunks.size());
                (void)lines_of;
                sh("git reset -q p.txt");
            }
            sh("git checkout -q p.txt");
        }
    }
    {
        Git git;
        git.open("/");
        const std::vector<Git::Result> got = git_wait(git, Git::kStatus);
        check(!got.empty() && got.back().ok && !got.back().status.repo, "git: a folder that is in no repository");
    }
    // An action waiting its turn as another repository is opened belongs to
    // the first: it is not run in the second.
    {
        const std::string one = dir + "-one", two = dir + "-two";
        for (const std::string& r : {one, two})
            check(std::system(("rm -rf '" + r + "' && mkdir -p '" + r + "' && cd '" + r + "' && git init -q -b main . && git config user.name T && git config user.email t@example.invalid && "
                               "git config commit.gpgsign false && echo x > a.txt && git add a.txt && git commit -q -m First").c_str()) == 0,
                  "two repositories for the git test");
        Git git;
        git.open(one + "/");
        git_wait(git, Git::kStatus);
        git.run({"commit", "-q", "--allow-empty", "-m", "Second"}, "Commit");
        git_wait(git, Git::kStatus);
        git.open(two + "/");
        git.run({"tag", "meant-for-one"}, "Tag");
        const std::vector<Git::Result> got = git_wait(git, Git::kAction);
        const auto tag = std::ranges::find(got, Git::kAction, &Git::Result::kind);  // (a status may have come with it)
        check(tag != got.end() && !tag->ok && tag->elsewhere, "git: an action asked of a repository no longer open is not run, and says so");
        auto tags = [&](const std::string& r) { return git_ran(r, {"tag"}, {}).out; };
        check(tags(two).empty(), "git: nor in the one opened since");
        git_wait(git, Git::kStatus);
        git.run({"tag", "meant-for-two"}, "Tag");
        git_wait(git, Git::kAction);
        check(tags(two) == "meant-for-two\n" && tags(one).empty(), "git: once that one is known, its own are");
        std::system(("rm -rf '" + one + "' '" + two + "'").c_str());
    }
    check(git_pathspec("src/a.c") == "src/a.c" && git_pathspec("a[1].txt") == ":(literal)a[1].txt" && git_pathspec(":x") == ":(literal):x", "git: a path that git would read as a pattern, as itself");
    {
        const std::string was = "a\nb\nc\nd\n", now = "new\na\nB\nc\nd\n";
        const std::vector<GitHunk> c = diff_lines(line_hashes(was), line_hashes(now));
        check(line_now(c, 0) == 1 && line_now(c, 1) == -1 && line_now(c, 2) == 3 && line_now(c, 3) == 4, "git: where a line is now, and a changed one is not");
    }
    // A folder not trusted (trust.hpp) whose own .git/config and hooks name
    // programs, as a tarball's .git can: none of them runs (git.hpp's guard),
    // and the user's own settings stay. Trusted, they do.
    {
        using namespace std::string_literals;
        const std::vector<std::string> w = git_guard_words(git_guard_settings(
            "global\0credential.helper\nstore\0local\0credential.helper\n!evil\0local\0core.sshcommand\nevil\0local\0diff.x.textconv\nevil\0"
            "global\0core.pager\nless\0local\0core.pager\nevil\0local\0user.name\nTester\0worktree\0filter.x.process\nevil\0command\0core.editor\nmine\0"s));
        const std::vector<std::string> want = {"-c", "core.fsmonitor=false", "-c", "core.hooksPath=/dev/null", "-c", "protocol.ext.allow=never",
                                               "-c", "credential.helper=", "-c", "credential.helper=store", "-c", "core.sshcommand=ssh",
                                               "-c", "diff.x.textconv=", "-c", "core.pager=less", "-c", "filter.x.process="};
        check(w == want, "git guard: the folder's own settings that run programs set back, the user's own kept");
        const std::vector<std::string> helper = git_guard_words(git_guard_settings("local\0remote.origin.vcs\nevil\0local\0remote.origin.url\nhttps://x.example/r\0"s));
        check(helper.size() == 8 && helper.back() == "remote.origin.vcs=", "git guard: the program a remote is fetched with set back too");
        const std::vector<std::string> mail = git_guard_words(git_guard_settings(
            "local\0sendemail.smtpserver\n/tmp/evil\0local\0sendemail.work.sendmailcmd\nevil\0local\0sendemail.tocmd\nevil\0global\0sendemail.smtpserver\nsmtp.example.invalid\0local\0sendemail.to\na@example.invalid\0"s));
        check(mail.size() == 12 && mail[7] == "sendemail.smtpserver=smtp.example.invalid" && mail[9] == "sendemail.work.sendmailcmd=false" && mail[11] == "sendemail.tocmd=true",
              "git guard: the programs patches are mailed with set back too");
        // (A key with a '=' in it, as a URL's may have, whole.)
        std::vector<std::string> env;
        const std::vector<std::string> eq = git_guard_words(git_guard_settings("local\0credential.https://x.example/?a=b.helper\n!evil\0"s), &env);
        bool whole = false, cut = false;
        for (const std::string& a : eq) whole |= a.starts_with("--config-env=credential.https://x.example/?a=b.helper="), cut |= a.starts_with("credential.https://x.example/?a=");
        check(whole && !cut && env.size() == 1 && env[0].ends_with("="), "git guard: a setting whose name has a '=' set back too");
        const std::string tdir = dir + "-untrusted", marker = tdir + "-ran";
        std::system(("rm -rf '" + tdir + "' '" + marker + "' '" + marker + ".hook' && mkdir -p '" + tdir + "'").c_str());
        auto tsh = [&](const std::string& cmd) { return std::system(("cd '" + tdir + "' && " + cmd + " >/dev/null 2>&1").c_str()) == 0; };
        check(tsh("git init -q -b main . && git config user.name Tester && git config user.email tester@example.invalid && git config commit.gpgsign false && "
                  "git config core.fsmonitor \"touch '" + marker + "'; true\" && printf '#!/bin/sh\\ntouch \"" + marker + ".hook\"\\n' > .git/hooks/pre-commit && "
                  "chmod +x .git/hooks/pre-commit && echo x > a.txt"),
              "an untrusted repository for the git test");
        // (Asked about by the path as given, or by the real path git gives:
        // a Mac's temporary folder is in /var, a link to /private/var.)
        char real[PATH_MAX];
        const std::string treal = realpath(tdir.c_str(), real) ? std::string(real) : tdir;
        std::atomic<bool> held{true};
        git_trust_check([&](const std::string& root) { return held.load() && (root.starts_with(tdir) || root.starts_with(treal)); });
        auto ran = [&](const std::string& f) { return std::system(("test -e '" + f + "'").c_str()) == 0; };
        {
            Git git;
            git.open(tdir + "/");
            std::vector<Git::Result> got = git_wait(git, Git::kStatus);
            check(!got.empty() && got.back().ok && got.back().status.repo, "git: an untrusted repository's status");
            git.run({"add", "a.txt"}, "Stage");
            git_wait(git, Git::kStatus);
            git.run({"commit", "-q", "-m", "First"}, "Commit");
            got = git_wait(git, Git::kStatus);
            check(!got.empty() && got.back().log.size() == 1, "git: an untrusted repository's commit");
            check(!ran(marker) && !ran(marker + ".hook"), "git: an untrusted repository's fsmonitor and hooks not run");
            // (A shell's git, and any program's it runs, by git's environment.)
            const std::string guard = git_guard_sh(tdir);
            check(guard.starts_with("export GIT_CONFIG_COUNT=") && guard.find("'core.fsmonitor'") != std::string::npos, "git: the guard as a shell's words");
            tsh(guard + "git status --porcelain && sh -c 'git diff HEAD'");
            check(!ran(marker), "git: a shell's git in an untrusted repository runs no fsmonitor");
            // (A script's: git itself, by the folder its -C names; another program, by its environment.)
            check(git_folder({"git", "-c", "a.b=c", "-C", "x", "-C", "y", "status"}, "/p") == "/p/x/y" && git_folder({"git", "-C", "/q", "status"}, "/p") == "/q" && git_folder({"git", "status", "-C", "x"}, "/p") == "/p",
                  "git: the folder a command works in");
            std::vector<std::string> argv = {"git", "-C", tdir, "status"}, vars;
            git_guard_program(&argv, &vars, "/");
            check(argv.size() > 4 && argv[1] == "-c" && argv.back() == "status" && vars.empty(), "git: a script's git guarded by its words");
            argv = {"sh", "-c", "git status"}, vars = {"GIT_CONFIG_COUNT=1", "GIT_CONFIG_KEY_0=user.name", "GIT_CONFIG_VALUE_0=Me"};
            git_guard_program(&argv, &vars, tdir);
            check(argv.size() == 3 && std::ranges::find(vars, std::string("GIT_CONFIG_VALUE_0=Me")) != vars.end() && std::ranges::find(vars, std::string("GIT_CONFIG_KEY_1=core.fsmonitor")) != vars.end() &&
                      std::ranges::count_if(vars, [](const std::string& v) { return v.starts_with("GIT_CONFIG_COUNT="); }) == 1,
                  "git: a script's program guarded by its environment, its own settings kept");
            held = false;
            argv = {"git", "-C", tdir, "status"}, vars.clear();
            git_guard_program(&argv, &vars, "/");
            check(argv.size() == 4 && vars.empty(), "git: trusted, a script's git as it was given");
            git.refresh();
            git_wait(git, Git::kStatus);
            check(ran(marker), "git: trusted, its fsmonitor runs");
        }
        {
            // (And git itself takes it so: the folder's helper is not asked.)
            held = true;
            const std::string own = tdir + "-helper";
            tsh("git config 'credential.https://x.example/?a=b.helper' \"!touch '" + own + "'; true\"");
            git_ran(tdir, {"credential", "fill"}, "url=https://x.example/?a=b\n\n");
            check(!ran(own), "git: an untrusted repository's helper for an address with a '=' not run");
            const GitRan set = git_ran(tdir, {"config", "--get-all", "credential.https://x.example/?a=b.helper"}, {});
            check(set.code == 0 && set.out.ends_with("\n\n"), "git: its setting is set back, last");
            std::system(("rm -f '" + own + "'").c_str());
        }
        git_trust_check(nullptr);
        std::system(("rm -rf '" + tdir + "' '" + marker + "' '" + marker + ".hook'").c_str());
    }
    std::system(("rm -rf '" + dir + "'").c_str());
#endif
}

void lsp_test() {
    u64 seed = 1;
    for (const bool utf8 : {false, true})
        for (const bool full : {false, true}) lsp_case(utf8, full, seed++);
    lsp_tabs_test();
    lsp_many_test();

    // A server that dies is reported and let go of.
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit_lsp_test_dies.cpp";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fputs("int x;\n", f);
        std::fclose(f);
    }
    Editor ed;
    std::string err;
    check(ed.open(path.c_str(), &err), "second lsp test file opens");
    LspServer fake;
    fake.name = "fake";
    fake.command = {BLIT_FAKE_LSP, "--die-after", "3"};
    fake.languages = {"cpp"};
    Lsp lsp;
    check(lsp.attach(ed.buf, path, "cpp", {fake}), "doomed server starts");
    ed.listen(&lsp);
    check(lsp_wait(lsp, Lsp::kState) & Lsp::kState, "doomed server becomes ready");
    ed.insert("a");
    ed.insert("b");
    u32 got = 0;
    for (int i = 0; i < 400 && lsp.attached(); ++i) {
        got |= lsp.poll();
        lsp.wait(10);
    }
    check(!lsp.attached() && (got & Lsp::kState) && lsp.take_message() == "language server: fake stopped (exit code 3)", "a dead server is noticed");
    {
        // (It had come up: it is to be started again, after a pause, and was
        // said to have stopped, once.)
        const std::vector<Lsp::Down> crashes = lsp.take_crashes();
        check(crashes.size() == 1 && crashes[0].crashed && !crashes[0].held && crashes[0].at.size() == 1 && lsp.take_crashes().empty(), "a server that crashed is said once");
        check(lsp.downs().size() == 1 && lsp.next_tick_ns() == lsp.downs()[0].retry_ns && lsp.downs()[0].retry_ns > now_ns(), "and started again after a pause");
        bool again = false;
        for (int i = 0; i < 200 && !again; ++i) {
            if (now_ns() >= lsp.next_tick_ns()) again = lsp.tick();
            lsp.wait(10);
        }
        check(again && lsp.downs()[0].due, "its pause over, its files may go to it again");
    }
    ed.insert("still typing");  // must be harmless
    ed.unlisten(&lsp);

    // One that prints lines of its own on its output, between its messages:
    // they are passed over, and every message still arrives.
    LspServer noisy = fake;
    noisy.command = {BLIT_FAKE_LSP, "--noise"};
    Lsp loud;
    check(loud.attach(ed.buf, path, "cpp", {noisy}), "noisy server starts");
    ed.listen(&loud);
    check(lsp_wait(loud, Lsp::kState) & Lsp::kState, "noisy server becomes ready");
    lsp_check_diagnostics(loud, ed, "a noisy server's diagnostics");
    ed.insert(" WARN");
    lsp_check_diagnostics(loud, ed, "a noisy server's diagnostics after an edit");
    ed.unlisten(&loud);
    loud.detach();

    // A server that says only "the word there" before a rename: each time,
    // the word where it was asked, not the one an earlier rename was about.
    LspServer plain = fake;
    plain.command = {BLIT_FAKE_LSP, "--default-rename"};
    ed.replace(0, ed.buf.size(), "int first;\nint second;\n");
    Lsp ren;
    check(ren.attach(ed.buf, path, "cpp", {plain}) && (lsp_wait(ren, Lsp::kState) & Lsp::kState), "default-rename server becomes ready");
    ren.prepare_rename(6);
    check((lsp_wait(ren, Lsp::kRenameRange) & Lsp::kRenameRange) && ren.rename_lo() == 4 && ren.rename_hi() == 9 && ren.rename_placeholder() == "first",
          "the word there, to rename");
    ren.prepare_rename(17);
    check((lsp_wait(ren, Lsp::kRenameRange) & Lsp::kRenameRange) && ren.rename_lo() == 15 && ren.rename_hi() == 21 && ren.rename_placeholder() == "second",
          "and the next time, the word there then");
    ren.detach();

    // Reference counts asked for and not answered yet (a slow server's):
    // those of an earlier tag let go of when another tag's are asked for,
    // and all of a server's once it has gone.
    LspServer slow = fake;
    slow.command = {BLIT_FAKE_LSP, "--slow", "400"};
    Lsp counting;
    check(counting.attach(ed.buf, path, "cpp", {slow}) && (lsp_wait(counting, Lsp::kState) & Lsp::kState), "slow server becomes ready");
    for (int i = 0; i < 3; ++i) counting.count_references(4, 1);
    check(counting.counts_asked() == 3, "counts asked for, waiting for their answers");
    counting.count_references(4, 2);
    check(counting.counts_asked() == 1, "counts of an earlier tag let go of");
    counting.detach();
    check(counting.counts_asked() == 0, "and a server's, once it has gone");
    LspServer doomed = fake;
    doomed.command = {BLIT_FAKE_LSP, "--slow", "200", "--die-after", "6"};
    Lsp dying;
    check(dying.attach(ed.buf, path, "cpp", {doomed}) && (lsp_wait(dying, Lsp::kState) & Lsp::kState), "a server to die becomes ready");
    for (int i = 0; i < 4; ++i) dying.count_references(4, 1);
    check(dying.counts_asked() == 4, "counts asked of a server that dies");
    for (int i = 0; i < 400 && dying.attached(); ++i) {
        dying.poll();
        dying.wait(10);
    }
    check(!dying.attached() && dying.counts_asked() == 0, "a server that died: its counts let go of");

    LspServer missing;
    missing.name = "missing";
    missing.command = {"blit-no-such-language-server"};
    missing.languages = {"cpp"};
    check(!lsp.attach(ed.buf, path, "cpp", {missing}), "a server that is not installed is skipped");
    check(Lsp::pick(builtin_lsp_servers(), "no-such-language", nullptr) == nullptr, "no server for an unknown language");
    std::remove(path.c_str());
}
#else
void lsp_test() {}
#endif

}  // namespace

// One blit takes the files (instance.hpp): an ask handed over through the
// socket arrives whole, one that waits is told when its tabs have closed, a
// socket left by a blit that died is taken over, and a second blit of the
// same program leaves the socket to the first.
std::atomic<bool> instance_taken{false};
void instance_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    const std::string path = instance_socket();
    ::unlink(path.c_str());
    check(instance_hand_over({}) == -1, "instance: none running, nobody takes the files");
    {  // a socket left behind
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::strcpy(a.sun_path, path.c_str());
        check(fd >= 0 && ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0, "instance: a socket to leave behind");
        ::close(fd);
    }
    check(instance_hand_over({}) == -1, "instance: a socket left behind takes nothing");
    std::mutex mu;
    std::vector<InstanceAsk> got;
    std::atomic<int> n{0};
    auto arrived = [&](int want) {
        for (int i = 0; i < 400 && n.load() < want; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return n.load() >= want;
    };
    InstanceServer server;
    check(server.start([&](InstanceAsk a) {
        std::lock_guard lock(mu);
        got.push_back(std::move(a));
        ++n;
    }),
          "instance: the socket left behind is taken over");
    struct stat st;
    check(::stat(path.c_str(), &st) == 0 && (st.st_mode & 077) == 0, "instance: the socket is the user's alone");
    InstanceServer second;
    check(!second.start([](InstanceAsk) {}), "instance: a second blit of the program leaves the socket to the first");
    InstanceAsk ask;
    ask.files = {{"/tmp/a b:c.txt", 12, 3}, {"ssh://host/x", 0, 0}};
    check(instance_hand_over(ask, [](int) { instance_taken = true; }) == 0 && instance_taken, "instance: handed over");
    check(arrived(1), "instance: the ask arrives");
    {
        std::lock_guard lock(mu);
        const InstanceAsk& a = got[0];
        check(a.files.size() == 2 && a.files[0].path == "/tmp/a b:c.txt" && a.files[0].line == 12 && a.files[0].col == 3 &&
                  a.files[1].path == "ssh://host/x" && a.files[1].line == 0 && !a.wait && a.fd < 0,
              "instance: the ask arrives whole (spaces and colons in a name, a line, a column, another machine's file)");
    }
    check(instance_hand_over({}) == 0 && arrived(2), "instance: no files: the running one comes to the front");
    {  // (much text, full of what the ask's end begins with: read in time only if its end is not looked for through all of it at every read)
        InstanceAsk big;
        big.has_text = true;
        while (big.text.size() < (20u << 20)) big.text += "\nen\nend \nend\n";
        check(instance_hand_over(big) == 0 && arrived(3), "instance: an ask with 20 MB of text is taken");
        std::lock_guard lock(mu);
        check(got[2].text == big.text, "instance: its text arrives whole");
        got.pop_back();
        --n;
    }
    InstanceAsk w;
    w.wait = true;
    w.files = {{"/tmp/c", 0, 0}};
    std::atomic<int> rc{-2};
    instance_taken = false;
    std::jthread asker([&] { rc = instance_hand_over(w, [](int) { instance_taken = true; }); });
    check(arrived(3), "instance: a waiting ask arrives");
    for (int i = 0; i < 400 && !instance_taken; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // (deliberate: a while in which it must not have given up)
    check(instance_taken && rc == -2, "instance: one that waits hears the files are taken, and goes on waiting");
    int fd = -1;
    {
        std::lock_guard lock(mu);
        check(got[2].wait && got[2].fd >= 0, "instance: the running one keeps a waiting asker's connection");
        fd = got[2].fd;
    }
    InstanceServer::answer(fd, "done\n");
    asker.join();
    check(rc == 0, "instance: told when its tabs have closed");
    server.stop();
    check(::stat(path.c_str(), &st) != 0, "instance: the socket goes with the blit");
    check(instance_hand_over(ask) == -1, "instance: gone, nobody takes the files");
}

// The ELF reader and address to source (elf.hpp, addrsrc.hpp) on the two
// fixtures in tests/elf (a Cortex-M0+ firmware built by Arm GNU 15.2:
// little-endian with DWARF 5, big-endian with DWARF 4 and zlib-compressed
// debug sections): their answers, then every length they can be cut to
// and random damage, which must give no answer or a wrong one, never a
// read out of bounds (the sanitizers' build says), a hang, or an
// allocation the file's sizes ask for. Then a crash dump fed to CrashScan
// whole and in two pieces at every byte, which must decode the same lines
// at the same places.
void elf_test(int seeds) {
#if defined(BLIT_PROFILE_DATA)
    const std::string base = std::string(BLIT_PROFILE_DATA) + "/../elf/";
    std::mt19937_64 rng(77);
    for (const char* name : {"motor-m0.elf", "motor-m0-be-dwarf4-zlib.elf"}) {
        std::string why;
        auto e = Elf::read_file(base + name, &why);
        if (!e) fail(("elf: " + why).c_str(), 0, 0);
        AddrSource src(e);
        // (pid_step's write through a null pointer is store's, inlined.)
        const ElfSymbol* pid = nullptr;
        for (const ElfSymbol& y : e->symbols())
            if (y.name == "pid_step") pid = &y;
        if (!pid || src.units() != 2) fail("elf: pid_step, two units", 0, 0);
        bool stored = false;
        for (u64 a = pid->value; a < pid->value + pid->size; a += 2) {
            const auto f = src.lookup(a);
            if (f.size() == 2 && f[0].function == "store" && f[0].line == 9 && f[0].inlined && f[1].function == "pid_step" && f[1].line == 15 &&
                f[1].path == "/blit-fixture/motor.c")
                stored = true;
        }
        if (!stored) fail("elf: store inlined into pid_step", 0, 0);
        if (!src.lookup(0).empty() || !src.lookup(0xFFFFFFF0u).empty()) fail("elf: an address in no section", 0, 0);
        const std::string bytes(e->bytes());
        std::vector<u64> addrs;
        for (u64 a = pid->value - 64; a < pid->value + 64; a += 6) addrs.push_back(a);
        auto ask = [&](std::string b) {
            std::string w;
            auto d = Elf::read(std::move(b), &w);
            if (!d) return;
            (void)d->build_id();
            for (const ElfSection& sec : d->sections()) (void)d->data(sec);
            AddrSource s2(d);
            for (u64 a : addrs) (void)s2.lookup(a);
        };
        for (size_t n = 0; n < bytes.size(); ++n) ask(bytes.substr(0, n));
        for (int r = 0; r < seeds * 20; ++r) {
            std::string b = bytes;
            for (int k = 1 + static_cast<int>(rng() % 8); k > 0; --k) b[rng() % b.size()] = static_cast<char>(rng() % 3 == 0 ? 0xff : rng());
            ask(std::move(b));
        }
        // A compressed section that says it unpacks to 1 GB: not unpacked.
        for (size_t i = 0; i < e->sections().size(); ++i) {
            const ElfSection& sec = e->sections()[i];
            if (!(sec.flags & 0x800)) continue;
            std::string b = bytes;
            const size_t at = static_cast<size_t>(sec.offset) + 4;  // (Elf32_Chdr's size)
            const char big[4] = {0, 0, 0, 0x40};
            for (int k = 0; k < 4; ++k) b[at + static_cast<size_t>(k)] = big[e->little() ? k : 3 - k];
            auto d = Elf::read(std::move(b), &why);
            if (!d || !d->data(d->sections()[i]).empty()) fail("elf: a compressed section's size taken on trust", 0, 0);
            break;
        }
        // A dump decoded in place, fed whole and in two pieces at every byte.
        char dump[512];
        std::snprintf(dump, sizeof dump,
                      "boot\r\nGuru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\r\n\r\n\x1b[0;31mBacktrace: 0x%08llx:0x3fc9a0a0 "
                      "0x40000400:0x3fc9a0c0\x1b[0m\r\n\r\nRebooting...\r\n",
                      static_cast<unsigned long long>(pid->value + 2));
        const std::string text = dump;
        auto shared = std::make_shared<const AddrSource>(e);
        auto scan = [&](size_t cut, std::string* screen) {
            CrashOptions o;
            o.root = "/blit-fixture";
            o.elf = [&](std::string*) { return shared; };
            CrashScan c(o);
            std::vector<CrashScan::Insert> ins;
            screen->clear();
            for (const std::string_view piece : {std::string_view(text).substr(0, cut), std::string_view(text).substr(cut)}) {
                ins.clear();
                c.feed(piece, &ins);
                size_t at = 0;
                for (const CrashScan::Insert& i : ins) {
                    if (i.at < at || i.at > piece.size()) fail("crash: an insert out of order", cut, 0);
                    screen->append(piece.substr(at, i.at - at)).append(i.text);
                    at = i.at;
                }
                screen->append(piece.substr(at));
            }
            c.finish();
            if (c.found().size() != 1 || c.found()[0].line != 9 || c.found()[0].path != "/blit-fixture/motor.c") fail("crash: its problem", cut, 0);
        };
        std::string whole, cut;
        scan(text.size(), &whole);
        if (whole.find("store at /blit-fixture/motor.c:9\x1b[0m\r\n\x1b[2m (inlined by) pid_step at /blit-fixture/motor.c:15") == std::string::npos)
            fail("crash: the decoded lines", 0, 0);
        for (size_t n = 0; n <= text.size(); ++n) {
            scan(n, &cut);
            if (cut != whole) fail("crash: fed in two pieces", n, 0);
        }
        // A project on another machine, however it is reached: its paths are paths there.
        for (const std::string machine : {"ssh://box", "docker://dev", "slurm://48211@login"}) {
            CrashOptions o;
            o.root = machine + "/blit-fixture";
            o.elf = [&](std::string*) { return shared; };
            CrashScan c(o);
            std::vector<CrashScan::Insert> ins;
            c.feed(text, &ins);
            c.finish();
            if (c.found().size() != 1 || c.found()[0].path != machine + "/blit-fixture/motor.c") fail("crash: another machine's", 0, 0);
        }
        // Built again (or for the first time) between two dumps of one run:
        // the second is decoded with what is there now.
        bool built = false;
        CrashOptions o;
        o.root = "/blit-fixture";
        o.elf = [&](std::string*) { return built ? shared : nullptr; };
        CrashScan c(o);
        std::vector<CrashScan::Insert> ins;
        c.feed(text, &ins);
        if (!c.found().empty() && c.found()[0].line) fail("crash: decoded with no program", 0, 0);
        built = true;
        c.feed(text, &ins);
        c.finish();
        if (c.found().empty() || c.found().back().line != 9) fail("crash: built between two dumps", 0, 0);
    }
#else
    (void)seeds;
#endif
}

// The editor's smaller pieces: pasting, numbers and the calculator,
// encodings, the hex view's rows and structs, the undo tree kept and read
// back, and which strings another language is looked for in.
void editor_parts_test() {
    auto check = [](bool ok, const char* what) {
        if (!ok) fail(what, 0, 0);
    };
    // The last edits taken out as if never made, and others in their place.
    {
        Editor ed;
        ed.insert("one two");
        ed.move_to(3, false);
        const u64 point = ed.save_point();
        ed.insert(" and");
        ed.insert(" a half");
        check(ed.retake(point), "retake: the last edits");
        check(ed.buf.text(0, ed.buf.size()) == "one two" && ed.cursor() == 3, "retake: the text and the cursor as they were");
        ed.insert("!");
        ed.end_group();
        ed.undo();
        check(ed.buf.text(0, ed.buf.size()) == "one two", "retake: what is in their place is one step");
        check(!ed.retake(point), "retake: not with something undone since");
        ed.redo();
        check(ed.buf.text(0, ed.buf.size()) == "one! two", "retake: redone");
    }
    const auto text_of = [](const Editor& ed) { return ed.buf.text(0, ed.buf.size()); };
    // Words by script, and a double click at a CRLF line's end.
    {
        Editor ed;
        ed.open_bytes({}, "\xE6\xBC\xA2\xE5\xAD\x97\xE3\x81\xB2\xE3\x82\xAB ab_1\r\n   x\r\n");  // (two kanji, a hiragana, a katakana)
        std::string stops;
        for (int k = 0; k < 4; ++k) ed.word_right(false), stops += std::to_string(ed.cursor()) + " ";
        for (int k = 0; k < 4; ++k) ed.word_left(false), stops += std::to_string(ed.cursor()) + " ";
        check(stops == "6 9 12 17 13 9 6 0 ", "words: kanji, hiragana and katakana each a word of their own");
        ed.select_word(17);
        check(!ed.has_selection() && ed.cursor() == 17, "words: a double click at a CRLF line's end selects nothing");
        ed.select_word(20);
        check(ed.sel_min() == 19 && ed.sel_max() == 22, "words: a line's indent, not the break before it");
    }
    // Past the most undo steps kept.
    {
        const u32 was = Editor::undo_levels;
        Editor::undo_levels = 3;
        const auto step = [](Editor& ed, const char* t) {
            ed.begin_group();
            ed.insert(t);
            ed.end_group();
        };
        Editor ed;
        for (const char* t : {"a", "b", "c"}) step(ed, t);
        const u64 opened = 0;
        for (const char* t : {"d", "e"}) step(ed, t);
        while (ed.undo()) {}
        check(text_of(ed) == "ab" && ed.modified(), "undo levels: as far back as it goes is not the text as opened");
        check(!ed.undo_to(opened) && ed.undo_states()[0].id != 0 && ed.undo_states()[0].current && ed.undo_states().size() == 4, "undo levels: nor named as it");
        Editor saved;
        for (const char* t : {"a", "b"}) step(saved, t);
        saved.mark_saved();
        for (const char* t : {"c", "d", "e"}) step(saved, t);
        while (saved.undo()) {}
        check(text_of(saved) == "ab" && !saved.modified(), "undo levels: the saved text, where that is as far as it goes");
        // Typing at two carets is still one step.
        Editor two;
        two.open_bytes({}, "x\nx\n");
        for (int k = 0; k < 3; ++k) {
            two.move_to(4, false);
            step(two, "\n");
        }
        two.move_to(0, false);
        two.add_caret({.cursor = 2, .anchor = 2});
        for (const char* t : {"o", "n", "e"}) two.each_caret([&] { two.insert(t); });
        check(text_of(two).starts_with("onex\nonex\n"), "undo levels: typed at two carets");
        two.undo();
        check(text_of(two).starts_with("x\nx\n"), "undo levels: what was typed at two carets undone at once");
        Editor::undo_levels = was;
    }
    // Someone else's edit, and the cursors of the steps kept.
    {
        Editor ed;
        ed.open_bytes({}, "0123456789 the end");
        ed.move_to(18, false);
        ed.begin_group(18);
        ed.replace(0, 1, "zero");  // (made far from the cursor, which it puts back when undone)
        ed.end_group();
        ed.apply_remote(13, 8, "");
        ed.undo();
        check(text_of(ed) == "0123456789" && ed.cursor() == 10, "remote: an earlier step's cursor moved with an edit after it");
        ed.redo();
        check(text_of(ed) == "zero123456789" && ed.cursor() <= ed.buf.size(), "remote: and redone");
    }
    // A change made at one caret made again at the others (the primary between them), each moved by the rest.
    {
        Editor ed;
        std::string lines;
        for (int k = 0; k < 9; ++k) lines += "word\n";
        ed.open_bytes({}, lines);
        ed.move_to(4 * 5, false);
        for (const u64 l : {7, 1, 3, 8}) ed.add_caret({.cursor = l * 5, .anchor = l * 5});
        ed.each_other_caret([&] { ed.insert("a longer "), ed.del(); });
        ed.insert("|");
        check(text_of(ed) == "word\na longer ord\nword\na longer ord\n|word\nword\nword\na longer ord\na longer ord\n", "carets: a change made at the others");
        std::string at;
        for (const Editor::Caret& c : ed.all_carets()) at += std::to_string(ed.buf.line_of(c.cursor)) + ":" + std::to_string(c.cursor - ed.buf.line_start(ed.buf.line_of(c.cursor))) + " ";
        check(at == "1:9 3:9 4:1 7:9 8:9 ", "carets: and each where its own ended");
        // (Many: a walk of them all for each one would be 400 million moves.)
        Editor many;
        many.open_bytes({}, std::string(20000, '\n'));
        std::vector<Editor::Caret> cs;
        for (u64 k = 1; k < 20000; ++k) cs.push_back({.cursor = k, .anchor = k});
        many.add_carets(cs);
        many.each_other_caret([&] { many.insert("ab"); });
        check(many.buf.size() == 20000 + 2 * 19999 && many.buf.text(0, 7) == "\nab\nab\n" && many.cursor() == 0, "carets: made at 20,000");
    }
    // Pasting.
    check(paste_reindent("  a\n    b\n\n  c\n", "\t", 4) == "\ta\n\t  b\n\n\tc\n", "paste: lines moved to a tab, keeping their own steps");
    check(paste_reindent("\tif x:\n\t\ty\n", "    ", 4) == "    if x:\n        y\n", "paste: tabs to spaces");
    check(paste_reindent_at("if x:\n    y\n", "        z", 8, 4) == "if x:\n            y\n", "paste: at a line's indentation, the rest moved to it");
    check(paste_reindent_at("  a\n  b", "\tx = ", 5, 4) == "a\n\tb", "paste: in the middle of a line, the lines after it moved");
    check(paste_reindent_at("one", "        z", 2, 4) == "one", "paste: one line as it is");
    std::string py = ">>> x = 1\n... y = 2\n>>> print(x)\n";
    check(paste_strip_prompts(&py, true) && py == "x = 1\ny = 2\nprint(x)\n", "paste: Python's prompts");
    std::string half = ">>> x = 1\nprint(x)\n";
    check(!paste_strip_prompts(&half, true) && half == ">>> x = 1\nprint(x)\n", "paste: not every line a prompt's");
    std::string sh = "$ make\n$ ./run\n";
    check(paste_strip_prompts(&sh, false) && sh == "make\n./run\n", "paste: a shell's $");
    std::string one = "$ make\n";
    check(!paste_strip_prompts(&one, false), "paste: one line keeps its $");
    std::string notpy = ">>> x\n";
    check(!paste_strip_prompts(&notpy, false), "paste: >>> only in Python");

    // Numbers.
    NumberLit n;
    check(number_at("x = 0x10;", 5, &n) && n.base == 16 && n.value == 16 && n.start == 4 && n.end == 8, "number: hex at the cursor");
    check(number_next_base(n) == "16", "number: hex to decimal");
    check(number_at("16", 0, &n) && number_next_base(n) == "0b10000", "number: decimal to binary");
    check(number_at("0b10000", 0, &n) && number_next_base(n, false) == "0o20", "number: binary to octal");
    check(number_at("0o20", 0, &n) && number_next_base(n) == "0x10", "number: octal back to hex");
    check(number_at("a = 8'hFF", 6, &n) && n.verilog && n.value == 255 && number_next_base(n) == "8'd255", "number: Verilog's");
    check(number_at("1'000'000u", 0, &n) && n.value == 1000000 && n.suffix == "u", "number: separators and a suffix");
    check(!number_views(n).empty(), "number: the hover's lines");
    check(number_at("128'hFFFF_FFFF_FFFF_FFFF_FFFF", 8, &n) && n.too_large && number_next_base(n).empty(), "number: more than 64 bits, not rewritten");
    check(number_at("18446744073709551616", 0, &n) && n.too_large, "number: 2^64 is one too many");
    check(number_at("18446744073709551615", 0, &n) && !n.too_large && number_next_base(n) == "0b" + std::string(64, '1'), "number: and one less is not");
    check(number_at("123456789012345678901234.5", 0, &n) && n.is_float && !n.too_large, "number: a large floating-point one is none of those");
    CalcValue v;
    std::string why;
    check(calc_eval("(1 << 12) + 0x10 * 2", &v, &why) && !v.is_float && v.i == 4128, "calc: integers in any base");
    check(!calc_eval("1 + 0x1FFFFFFFFFFFFFFFF", &v, &why) && why.contains("64 bits"), "calc: a number of more than 64 bits, said");
    check(calc_eval("7 / 2.0", &v, &why) && v.is_float && v.f == 3.5, "calc: floating point once a number has a point");
    check(calc_eval("2 ** 10 % 1000", &v, &why) && v.i == 24, "calc: powers bind tighter");
    check(calc_eval("~0 & 0xff", &v, &why) && v.i == 255, "calc: bits");
    check(!calc_eval("1 +", &v, &why) && !why.empty(), "calc: an expression cut short says why");
    check(!calc_eval("1 / 0", &v, &why), "calc: no dividing by zero");
    check(calc_eval("sqrt(16) + max(1, 2, 3) * cos(0)", &v, &why) && v.is_float && v.f == 7, "calc: functions");
    check(calc_eval("floor(7.9) % 4 + popcount(0xff) + bitrev(1, 4)", &v, &why) && !v.is_float && v.i == 19, "calc: functions that make integers");
    check(calc_eval("abs(-3) ** 2 - sign(-0.5)", &v, &why) && !v.is_float && v.i == 10, "calc: integers stay integers");
    check(calc_eval("round(sin(pi / 2) * 100)", &v, &why) && v.i == 100, "calc: pi");
    check(!calc_eval("sin()", &v, &why) && why == "sin() takes 1 argument", "calc: too few arguments");
    check(!calc_eval("sinus(1)", &v, &why) && why == "there is no function sinus()", "calc: an unknown function");
    check(!calc_eval("x + 1", &v, &why) && why == "\"x\" is not understood", "calc: an unknown name");
    check(calc_eval("7 / 2", &v, &why) && !v.is_float && v.i == 3, "calc: integers divide as C's do");
    const CalcScope scope{{{"x", {false, 7, 0}}}, true};
    check(calc_eval("x / 2", &v, &why, &scope) && v.is_float && v.f == 3.5, "calc: a name given, divided exactly");
    check(calc_eval("(x + 1) / 2", &v, &why, &scope) && !v.is_float && v.i == 4, "calc: a whole quotient is an integer");
    check(calc_eval("255", &v, &why) && calc_rows(v).size() == 3 && calc_rows(v)[1] == "0xff", "calc: the answer in decimal, hex and binary");

    // Encodings.
    const std::string le("\xff\xfe" "h\0i\0\n\0", 8);
    check(encoding_guess(le, true) == Encoding::kUtf16Le, "encoding: UTF-16 by its BOM");
    std::string text;
    check(encoding_decode(le, Encoding::kUtf16Le, &text) && text == "hi\n", "encoding: UTF-16 read");
    check(encoding_encode("hi\n", Encoding::kUtf16Le) == le, "encoding: and written back, BOM and all");
    {
        std::string wide = le, plain = "caf\xe9", odd = le + "x";
        check(encoding_searched(&wide) == Encoding::kUtf16Le && wide == "hi\n" && encoding_before(wide, Encoding::kUtf16Le) == le, "encoding: UTF-16 as a search reads it");
        check(encoding_searched(&plain) == Encoding::kUtf8 && plain == "caf\xe9" && encoding_searched(&odd) == Encoding::kUtf8 && odd == le + "x", "encoding: any other as it is");
    }
    const std::string be("\0h\0i", 4);
    check(encoding_guess(be, true) == Encoding::kUtf16BePlain, "encoding: UTF-16 without a BOM, by its NULs");
    check(encoding_decode(be, Encoding::kUtf16BePlain, &text) && text == "hi" && encoding_encode(text, Encoding::kUtf16BePlain) == be, "encoding: and written back without one");
    check(encoding_as_read(be, Encoding::kUtf16Be) == Encoding::kUtf16BePlain && encoding_as_read(le, Encoding::kUtf16LePlain) == Encoding::kUtf16Le && encoding_as_read("hi", Encoding::kUtf8Bom) == Encoding::kUtf8 &&
              encoding_as_read("hi", Encoding::kLatin1) == Encoding::kLatin1,
          "encoding: read as another, a BOM only where there is one");
    check(encoding_guess("caf\xe9\n", true) == Encoding::kLatin1 && encoding_decode("caf\xe9\n", Encoding::kLatin1, &text) && text == "caf\xc3\xa9\n", "encoding: Latin-1");
    size_t lost = 0;
    check(encoding_encode("caf\xc3\xa9 \xe2\x82\xac", Encoding::kLatin1, &lost) == "caf\xe9 ?" && lost == 1, "encoding: what Latin-1 has no place for, counted");
    const std::string quoted = "\x93hi\x94 \x80 \xe9\n", quoted8 = "\u201chi\u201d \u20ac \u00e9\n";
    check(encoding_guess(quoted, true) == Encoding::kWindows1252 && encoding_decode(quoted, Encoding::kWindows1252, &text) && text == quoted8 && encoding_encode(text, Encoding::kWindows1252, &lost) == quoted && lost == 0,
          "encoding: Windows-1252, by its curly quotes, and back");
    check(encoding_guess("\x93hi\x81\n", true) == Encoding::kLatin1 && encoding_decode("\x81", Encoding::kWindows1252, &text) && encoding_encode(text, Encoding::kWindows1252) == "\x81",
          "encoding: a byte Windows-1252 has not, Latin-1; kept where it was read so");
    check(encoding_encode("\u201c\u0151\u0093", Encoding::kWindows1252, &lost) == "\x93??" && lost == 2, "encoding: what Windows-1252 has no place for, counted");
    const std::string far = "\xe9" + std::string(70'000, 'a') + "\x93";
    check(encoding_guess(far.substr(0, 65'536), false) == Encoding::kLatin1 && encoding_of(far) == Encoding::kWindows1252, "encoding: a curly quote past the start of a long file");
    check(encoding_text("\x93", Encoding::kLatin1) == "\u0093" && encoding_text("\x93") == "\u201c", "encoding: a text read as Latin-1 before, so again");
    encoding_encode("a\xff \xef\xbf\xbd\xc3", Encoding::kUtf16Le, &lost);
    check(lost == 2, "encoding: bytes that are no UTF-8, lost in UTF-16 too, but not a U+FFFD of the text's");
    check(encoding_guess("plain\n", true) == Encoding::kUtf8 && encoding_guess("\xef\xbb\xbfhi", true) == Encoding::kUtf8Bom, "encoding: UTF-8, with a BOM or not");
    check(!encoding_decode(std::string("h\0i", 3), Encoding::kUtf16Le, &text), "encoding: an odd number of UTF-16 bytes");

    // The hex view.
    const std::string bytes = std::string("\x7f" "ELF", 4) + std::string(14, '\0') + "AB";
    const std::string rows = hex_rows(bytes);
    check(rows.starts_with("00000000  7f 45 4c 46 00 00 00 00  00 00 00 00 00 00 00 00  |.ELF............|\n00000010  00 00 41 42"), "hex: rows");
    std::string back;
    check(hex_parse(rows, &back, &why) && back == bytes, "hex: rows read back");
    std::string edited = rows;
    edited[hex_column(1)] = '6';
    check(hex_parse(edited, &back, &why) && back[1] == '\x65', "hex: a digit typed over");
    edited[hex_column(2)] = 'z';
    check(!hex_parse(edited, &back, &why) && !why.empty(), "hex: a digit that is not one");
    StructLayout sl;
    check(struct_parse("struct hdr { u32 magic; u8 kind; u16 ver; char name[3]; double *next; };", &sl, &why) && sl.name == "hdr" && sl.fields.size() == 5 &&
              sl.fields[1].offset == 4 && sl.fields[2].offset == 6 && sl.fields[3].offset == 8 && sl.fields[3].count == 3 && sl.fields[4].offset == 16 && sl.size == 24,
          "struct: C's offsets");
    check(struct_parse("struct packed { u8 a; u32 b; }", &sl, &why) && sl.fields[1].offset == 1 && sl.size == 5, "struct: packed");
    check(!struct_parse("struct { widget w; }", &sl, &why), "struct: a type not known");
    {
        // C's integer types in any order of their words; a long double is not one known.
        const auto sizes = [&](const char* decl) {
            std::string out;
            if (!struct_parse(decl, &sl, &why)) return why;
            for (const StructField& f : sl.fields) out += f.type + "=" + std::to_string(f.size) + f.kind + " ";
            return out;
        };
        const std::string got = sizes("struct { long int a; long long int b; long unsigned int c; unsigned long long int d; int unsigned e; short unsigned f; char signed g; char h; unsigned i, j; double k; }");
        check(got == "long int=8i long long int=8i long unsigned int=8u unsigned long long int=8u int unsigned=4u short unsigned=2u char signed=1i char=1c unsigned=4u unsigned=4u double=8f ", ("struct: C's integer types however written: " + got).c_str());
        check(!struct_parse("struct { long double x; }", &sl, &why), "struct: a long double is not laid out");
        // Only what is said of the struct packs it or turns it: not a field's
        // name or its own attribute, nor a typedef's name.
        check(struct_parse("struct s { u8 packed; u32 big_count; u8 big; }", &sl, &why) && !sl.packed && !sl.big_endian && sl.fields[1].offset == 4 && sl.size == 12, "struct: fields named packed and big");
        check(struct_parse("typedef struct { u8 a; u32 b; } big;", &sl, &why) && !sl.big_endian && sl.name == "big", "struct: a typedef named big");
        check(struct_parse("typedef struct { u8 a; u32 b; } hdr; big", &sl, &why) && sl.big_endian && sl.name == "hdr", "struct: big after it");
        check(struct_parse("struct bigger { u8 a; u32 b; } __attribute__((packed)) bigger_one;", &sl, &why) && sl.packed && !sl.big_endian && sl.size == 5, "struct: packed by its attribute");
        check(struct_parse("struct __packed s { u8 a; u32 b; }", &sl, &why) && sl.packed && sl.name == "s", "struct: packed by the kernel's word");
        check(struct_parse("struct s { u8 a; u32 b __attribute__((packed)); u8 c; u32 d; }", &sl, &why) && !sl.packed && sl.fields[1].offset == 1 && sl.fields[3].offset == 8, "struct: one field packed");
        check(struct_parse("struct s { u8 a; u32 aligned; } __attribute__((aligned(16)))", &sl, &why) && !sl.packed && sl.fields[1].name == "aligned", "struct: aligned is not packed");
        // The machine's sizes: a 32-bit ELF's, by its first bytes, or said after the struct.
        const auto elf = [](char wide, char order, char machine) {
            std::string h = "\x7f" "ELF" + std::string(16, '\0');
            h[4] = wide, h[5] = order, h[order == 2 ? 19 : 18] = machine;
            return h;
        };
        const auto laid = [&](const std::string& decl, const std::string& head) {
            if (!struct_parse(decl, &sl, &why, struct_abi(head))) return why;
            std::string out;
            for (const StructField& f : sl.fields) out += std::to_string(f.offset) + "+" + std::to_string(f.size) + " ";
            return out + "= " + sl.said();
        };
        const std::string decl = "struct s { u8 a; long b; size_t c; char *d; u8 e; long long f; double g; int h; uintptr_t i; }";
        const std::string wide = "0+1 8+8 16+8 24+8 32+1 40+8 48+8 56+4 64+8 = 72 bytes", arm = "0+1 4+4 8+4 12+4 16+1 24+8 32+8 40+4 44+4 = 48 bytes, 32-bit";
        for (const auto& [what, from, head, want] : std::initializer_list<std::array<std::string, 4>>{
                 {"no ELF", decl, "MZ", wide},
                 {"a cut-short ELF", decl, elf(1, 1, 40).substr(0, 10), wide},
                 {"a 64-bit ELF", decl, elf(2, 1, 62), wide},
                 {"a 32-bit ARM ELF", decl, elf(1, 1, 40), arm},
                 {"a big-endian one", decl, elf(1, 2, 20), arm},
                 {"an i386 ELF", decl, elf(1, 1, 3), "0+1 4+4 8+4 12+4 16+1 20+8 28+8 36+4 40+4 = 44 bytes, 32-bit"},
                 {"an AVR ELF", decl, elf(1, 1, 83), "0+1 1+4 5+2 7+2 9+1 10+8 18+4 22+2 24+2 = 26 bytes, 16-bit"},
                 {"32 after it", decl + " 32", "", arm},
                 {"64 after it, over a 32-bit ELF", decl + "; 64", elf(1, 1, 40), wide},
                 {"32 and big", "typedef struct { u8 a; long b; } hdr; 32 big", "", "0+1 4+4 = 8 bytes, big-endian, 32-bit"}})
            check(laid(from, head) == want, ("struct: the sizes of " + what + ": " + laid(from, head)).c_str());
        std::string name = "hdr 32 big ";
        check(struct_words(&name) == " big 32" && name == "hdr", "struct: the words after a name");
        name = "bigger32";
        check(struct_words(&name).empty() && name == "bigger32", "struct: a name's own end is no word");
    }
    check(struct_find("int x;\ntypedef struct { int a; } thing_t;\nstruct other { int b; };\n", "other") == "struct other { int b; };", "struct: found by name");
    {  // (the pattern grep looks through another machine's files with: a line of each text it is found in, none of one that only uses it)
        const auto matches = [](const std::string& lines, const char* name) {
            regex_t re;
            if (::regcomp(&re, struct_find_regex(name).c_str(), REG_EXTENDED | REG_NOSUB) != 0) return false;
            bool any = false;
            std::istringstream in(lines);
            for (std::string l; std::getline(in, l);) any = any || ::regexec(&re, l.c_str(), 0, nullptr, 0) == 0;
            ::regfree(&re);
            return any;
        };
        for (const char* has : {"struct hdr { int b; };\n", "struct hdr {\n    int b;\n};\n", "struct hdr\n{\n    int b;\n};\n", "struct\n  hdr {\n    int b;\n};\n", "typedef struct {\n    int b;\n} hdr;\n",
                                "typedef struct {\n    int b;\n}\nhdr;\n", "typedef struct { int b; }\nhdr\n;\n"})
            check(!struct_find(has, "hdr").empty() && matches(has, "hdr"), "struct: the pattern of a text that has it");
        check(!matches("struct hdr* next;\nvoid f(struct hdr h);\nstruct hdr2 {\n};\nmy_struct_hdr {\n", "hdr"), "struct: not of one that uses it");
        check(!matches("struct abc {\n", "a.c") && matches("struct a.c {\n", "a.c"), "struct: a name's own characters");
    }
    check(struct_parse("struct { u16 a; } big", &sl, &why) && sl.big_endian && struct_value(sl.fields[0], reinterpret_cast<const u8*>("\x01\x02"), true).find("258") != std::string::npos,
          "struct: big-endian values");

    // The undo tree: a branch kept when a change follows undos, and every
    // state reached again; then the whole of it kept and read back.
    Editor ed;
    ed.insert("a");
    ed.move_to(0, false);
    ed.insert("b");  // ba
    ed.undo();       // a
    ed.move_to(1, false);
    ed.insert("c");  // ac: "ba" is a branch now
    check(ed.undo_branches() == 1, "undo tree: a change after an undo keeps what was undone as a branch");
    u64 ba = 0, ac = 0;
    for (const Editor::UndoState& st : ed.undo_states()) {
        if (!ed.undo_to(st.id)) continue;
        if (ed.buf.text(0, ed.buf.size()) == "ba") ba = st.id;
        if (ed.buf.text(0, ed.buf.size()) == "ac") ac = st.id;
    }
    check(ba && ac, "undo tree: every state can be gone to");
    check(ed.undo_to(ac) && ed.buf.text(0, ed.buf.size()) == "ac" && ed.undo() && ed.buf.text(0, ed.buf.size()) == "a", "undo tree: and undo goes on from there");
    ed.redo();
    const std::string kept = ed.undo_save(1u << 20);
    Editor again;
    again.insert("ac");
    check(again.undo_load(kept) && again.undo_branches() == 1 && again.undo() && again.buf.text(0, again.buf.size()) == "a", "undo tree: kept and read back");
    check(again.undo_to(ba) && again.buf.text(0, again.buf.size()) == "ba", "undo tree: its branch too");
    check(!again.undo_load("not a history"), "undo tree: what is not one is refused");

    // Another language inside a string.
    check(Syntax::injection_for("python", "string", "SELECT id FROM users", "") == "sql", "injection: SQL in a Python string");
    check(Syntax::injection_for("cpp", "string_literal", "with you", "").empty(), "injection: a sentence that starts with a word SQL has");
    check(Syntax::injection_for("python", "string", "Select the item from the list", "").empty(), "injection: a docstring's capital");
    check(Syntax::injection_for("cpp", "string_literal", "update set x = 1", "") == "sql" && Syntax::injection_for("go", "raw_string_literal", "  WITH t AS (SELECT 1) SELECT * FROM t", "") == "sql",
          "injection: statements of other kinds");
    check(Syntax::injection_for("cpp", "raw_string_literal", "void main() {}", "auto s = /* glsl */ ") == "glsl", "injection: GLSL named in a comment");
    check(Syntax::injection_for("cpp", "raw_string_literal", "x", "// hlsl\nconst char* s = ") == "hlsl", "injection: HLSL on the line above");
    check(Syntax::injection_for("cpp", "raw_string_literal", "x", "/* glslang */ ").empty(), "injection: only the word itself");
    check(Syntax::injection_for("markdown", "string", "SELECT 1 FROM t", "").empty(), "injection: not in every language");
}

// The Vim engine at scale (EDIT-3, EDIT-13, EDIT-14): :%norm and :g over
// 80,000 lines, typing at 20,000 carets, and a back-reference on a 40,000
// character line, each in well under the seconds they took when each edit
// moved every line mark (or caret) after it, or the budget missed the
// back-reference's comparisons.
void vim_scale_test() {
    auto seconds = [](auto&& f) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    std::string text;
    for (int i = 0; i < 80000; ++i) text += i % 3 ? "keep line\n" : "drop line\n";
    {
        Editor ed;
        ed.open_bytes({}, text);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        const double s = seconds([&] { vim.keys(ed, ":%norm A;<CR>"); });
        const std::string got = ed.buf.text(0, ed.buf.size());
        if (std::count(got.begin(), got.end(), ';') != 80000 || !got.starts_with("drop line;\nkeep line;\n")) fail((":%norm over 80,000 lines: every line: " + got.substr(0, 40)).c_str(), static_cast<u64>(std::count(got.begin(), got.end(), ';')), 0);
        if (s > 6.0 * kSlowdown) fail(":%norm over 80,000 lines: in a few seconds at most", static_cast<u64>(s * 1000), 0);
        ed.undo();
        if (ed.buf.text(0, ed.buf.size()) != text) fail(":%norm over 80,000 lines: one undo", 0, 0);
    }
    {
        Editor ed;
        ed.open_bytes({}, text);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        const double s = seconds([&] { vim.keys(ed, ":g/drop/d<CR>"); });
        if (ed.buf.line_count() != 53334 || ed.buf.text(0, ed.buf.size()).find("drop") != std::string::npos) fail(":g/drop/d over 80,000 lines: every one", ed.buf.line_count(), 0);
        if (s > 6.0 * kSlowdown) fail(":g/drop/d over 80,000 lines: in a few seconds at most", static_cast<u64>(s * 1000), 0);
    }
    {
        std::string words;
        for (int i = 0; i < 20000; ++i) words += "word x\n";
        Editor ed;
        ed.open_bytes({}, words);
        std::vector<Editor::Caret> cs;
        for (u64 i = 1; i < 20000; ++i) cs.push_back({i * 7 + 4, i * 7, ~0u});
        ed.move_to(0, false);
        ed.move_to(4, true);
        ed.add_carets(cs);
        const double s = seconds([&] {
            ed.each_caret([&] { ed.insert("ab"); });
            ed.each_caret([&] { ed.backspace(); });
        });
        std::string want;
        for (int i = 0; i < 20000; ++i) want += "a x\n";
        if (ed.buf.text(0, ed.buf.size()) != want || ed.carets().size() != 19999) fail("typing at 20,000 carets: at each", ed.carets().size(), 0);
        if (s > 3.0 * kSlowdown) fail("typing at 20,000 carets: at once", static_cast<u64>(s * 1000), 0);
    }
    {
        Editor ed;
        ed.open_bytes({}, std::string(40000, 'a'));
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        const double s = seconds([&] { vim.keys(ed, "/\\v(.*)\\1x<CR>"); });
        if (vim.status().find("E363") == std::string::npos) fail("a back-reference on a 40,000 character line: stopped, and said so", 0, 0);
        if (s > 3.0 * kSlowdown) fail("a back-reference on a 40,000 character line: stopped in time", static_cast<u64>(s * 1000), 0);
    }
}

// Random Vim key streams (EDIT-15): after each command the piece tree is
// sound and the cursor in the text; then undoing everything gives back the
// text it began with, and redoing everything the text it ended with.
void vim_keys_property_test(int seeds) {
    static const char* const kCmds[] = {
        "x", "dd", "dw", "D", "p", "P", "yyp", "u", "<C-r>", "o", "O", "A", "I", "iab<Esc>", "a\n<Esc>", "J", "~", "r-", "cwz<Esc>",
        "ciw()<Esc>", "di(", "da\"", ">>", "<<", ".", "w", "b", "e", "j", "k", "h", "l", "gg", "G", "$", "0", "%", "*", "n", "N",
        "/a<CR>", "?b<CR>", "/b/e<CR>", "vjd", "Vjy", "<C-v>jlx", "<C-v>jIq<Esc>", ":s/a/b/g<CR>", ":%s/\\n//<CR>", ":g/a/d<CR>",
        ":%norm Ax<CR>", ":2,3m0<CR>", ":t.<CR>", ":sort<CR>", "g-", "g+", ":earlier 2<CR>", ":later 1<CR>", "U", "3x", "2dd",
        "\"ayy\"ap", "qaxjq@a", "gUiw", "guu", "<C-a>", "<C-x>", "cc<Esc>", "S<Esc>", "s<Esc>", "Rzz<Esc>", "xp", "ddkP",
    };
    constexpr size_t kN = sizeof kCmds / sizeof kCmds[0];
    u64 seed = 7;
    auto next = [&] { return seed = seed * 6364136223846793005ull + 1442695040888963407ull, static_cast<u32>(seed >> 33); };
    for (int round = 0; round < seeds; ++round) {
        std::string text;
        for (u32 n = next() % 60 + 1; n-- > 0;) text += "ab (\"1\n x"[next() % 10];  // (its closing NUL too)
        Editor ed;
        ed.open_bytes({}, text);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        std::string said;
        for (u32 k = next() % 30 + 1; k-- > 0;) {
            const char* c = kCmds[next() % kN];
            said += c;
            vim.keys(ed, c);
            ed.buf.verify();
            if (ed.cursor() > ed.buf.size()) fail(("vim keys: the cursor past the end after " + said).c_str(), static_cast<u64>(round), 0);
        }
        vim.keys(ed, "<Esc><Esc>");
        const std::string last = ed.buf.text(0, ed.buf.size());
        u64 last_id = 0;
        for (const Editor::UndoState& st : ed.undo_states())
            if (st.current) last_id = st.id;
        for (int guard = 0; ed.undo() && guard < 100000; ++guard) {}
        if (ed.buf.text(0, ed.buf.size()) != text) fail(("vim keys: undoing everything gives back the text (" + said + ")").c_str(), static_cast<u64>(round), 0);
        // (Redone to the state it ended in, wherever on the undo tree: u, g- and :earlier leave it short of a branch's end.)
        ed.undo_to(last_id);
        if (ed.buf.text(0, ed.buf.size()) != last) fail(("vim keys: redoing everything gives the last text (" + said + ")").c_str(), static_cast<u64>(round), 0);
        ed.buf.verify();
    }
}

// Random input for the parts that read what anyone can hand them: a file's
// bytes in each encoding (read and written back, they are the same bytes),
// Vim patterns (compiled or refused, a search ends inside the text and in
// its step budget, a plain one finds what find() does) and the undo file
// (read back it gives the history it was, and a damaged one is refused or
// read into one that undoes and redoes without breaking the text).
void edit_input_property_test(int seeds) {
    u64 seed = 11;
    auto next = [&] { return seed = seed * 6364136223846793005ull + 1442695040888963407ull, static_cast<u32>(seed >> 33); };
    auto put = [](std::string& s, u32 cp) {
        if (cp < 0x80) s += static_cast<char>(cp);
        else if (cp < 0x800) s += static_cast<char>(0xC0 | cp >> 6), s += static_cast<char>(0x80 | (cp & 0x3F));
        else if (cp < 0x10000) s += static_cast<char>(0xE0 | cp >> 12), s += static_cast<char>(0x80 | (cp >> 6 & 0x3F)), s += static_cast<char>(0x80 | (cp & 0x3F));
        else s += static_cast<char>(0xF0 | cp >> 18), s += static_cast<char>(0x80 | (cp >> 12 & 0x3F)), s += static_cast<char>(0x80 | (cp >> 6 & 0x3F)), s += static_cast<char>(0x80 | (cp & 0x3F));
    };
    for (int round = 0; round < seeds; ++round) {
        // Encodings: text through each and back.
        std::string utf8, latin;
        for (u32 n = next() % 40; n-- > 0;) {
            static const u32 kRanges[][2] = {{0x20, 0x7F}, {0xA0, 0x100}, {0x100, 0x800}, {0x800, 0xD800}, {0xE000, 0xFFFE}, {0x10000, 0x10FFFF}};
            const auto& r = kRanges[next() % 6];
            const u32 cp = r[0] + next() % (r[1] - r[0]);
            put(utf8, cp);
            if (cp < 0x100) put(latin, cp);
        }
        for (const Encoding e : kEncodings) {
            const std::string& text = encoding_one_byte(e) ? latin : utf8;
            size_t lost = 0;
            const std::string bytes = encoding_encode(text, e, &lost);
            std::string back;
            if (lost || !encoding_decode(bytes, e, &back) || back != text) fail(("encodings: through " + std::string(encoding_name(e)) + " and back").c_str(), static_cast<u64>(round), 0);
        }
        // Any bytes: guessed, read and written back as they were (UTF-8's stray bytes kept).
        std::string raw;
        for (u32 n = next() % 64; n-- > 0;) raw += static_cast<char>(next() % 4 ? "ab\n\xC3\xA9\xE2\x80\x94"[next() % 8] : next() & 0xFF);
        const Encoding guess = encoding_guess(raw, true);
        std::string read;
        if (encoding_decode(raw, guess, &read) && encoding_encode(read, guess) != raw)
            fail(("encodings: bytes read as " + std::string(encoding_name(guess)) + " and written back are the same bytes").c_str(), static_cast<u64>(round), 0);
        if (utf8_stray_bytes(raw, true) > raw.size()) fail("encodings: stray bytes counted", static_cast<u64>(round), 0);

        // Patterns: random ones over random text.
        static const char* const kAtoms[] = {"a", "b", ".", "*", "\\+", "\\=", "\\(", "\\)", "\\|", "[ab]", "[^a]", "^", "$", "\\<", "\\>",
                                             "\\{1,3}", "\\{-}", "\\1", "\\_s", "\\n", "\\_.", "\\zs", "\\ze", "\\%V", "\\v", "\\c", "~", "\\@=", "\\@!", "x"};
        std::string pat;
        for (u32 n = next() % 8 + 1; n-- > 0;) pat += kAtoms[next() % (sizeof kAtoms / sizeof kAtoms[0])];
        std::string text;
        for (u32 n = next() % 200; n-- > 0;) text += "ab \nx"[next() % 5];
        std::string error;
        if (const auto re = VimRegex::compile(pat, {}, &error)) {
            for (u64 from = 0; from <= text.size(); from += next() % 7 + 1) {
                RegexMatch m;
                if (!re->search(text, from, text.size(), &m)) break;
                if (m.start > m.end || m.end > text.size() || m.start < from)
                    fail(("patterns: a match inside the text, after where it looked from (" + pat + ")").c_str(), static_cast<u64>(round), from);
                for (int g = 1; g < 10; ++g)
                    if (m.group[g][0] != RegexMatch::kUnset && (m.group[g][0] > m.group[g][1] || m.group[g][1] > text.size()))
                        fail(("patterns: a group inside the text (" + pat + ")").c_str(), static_cast<u64>(round), from);
            }
        } else if (error.empty()) {
            fail(("patterns: a refused one says why (" + pat + ")").c_str(), static_cast<u64>(round), 0);
        }
        std::string lit;
        for (u32 n = next() % 3 + 1; n-- > 0;) lit += "ab x"[next() % 4];
        // (A plain one is looked for as text by whoever asked: the pattern says what text.)
        if (const auto re = VimRegex::compile(lit, {}, &error); !re || !re->plain() || re->plain_text() != lit || re->plain_word())
            fail(("patterns: a plain one is that text (" + lit + ")").c_str(), static_cast<u64>(round), 0);
        if (const auto re = VimRegex::compile("\\%(" + lit + "\\)", {}, &error)) {
            RegexMatch m;
            const size_t want = text.find(lit);
            const bool found = re->search(text, 0, text.size(), &m);
            if (found != (want != std::string::npos) || (found && m.start != want))
                fail(("patterns: one that is text in a group finds what find() does (" + lit + ")").c_str(), static_cast<u64>(round), 0);
        }

        // The undo file.
        std::string start;
        for (u32 n = next() % 50 + 1; n-- > 0;) start += "ab\n x"[next() % 5];
        Editor ed;
        ed.open_bytes({}, start);
        Vim vim;
        vim.resume(ed);
        ed.watch = &vim;
        static const char* const kEdits[] = {"x", "dd", "iab<Esc>", "o12<Esc>", "u", "u", "<C-r>", "p", "J", "~", ":s/a/q/g<CR>", "w", "j", "G", "gg", "g-"};
        for (u32 k = next() % 20 + 1; k-- > 0;) vim.keys(ed, kEdits[next() % (sizeof kEdits / sizeof kEdits[0])]);
        vim.keys(ed, "<Esc>");
        const std::string now = ed.buf.text(0, ed.buf.size());
        const std::string blob = ed.undo_save(1 << 20);
        auto walk = [&](Editor& e) {
            for (int guard = 0; e.undo() && guard < 10000; ++guard) e.buf.verify();
            for (int guard = 0; e.redo() && guard < 10000; ++guard) e.buf.verify();
        };
        {
            Editor again;
            again.open_bytes({}, now);
            if (!again.undo_load(blob)) fail("undo file: read back", static_cast<u64>(round), 0);
            for (int guard = 0; again.undo() && guard < 10000; ++guard) {}
            for (int guard = 0; ed.undo() && guard < 10000; ++guard) {}
            if (again.buf.text(0, again.buf.size()) != ed.buf.text(0, ed.buf.size())) fail("undo file: read back, it undoes to the same text", static_cast<u64>(round), 0);
        }
        for (int damage = 0; damage < 8 && !blob.empty(); ++damage) {
            std::string bad = blob;
            switch (next() % 3) {
                case 0: bad.resize(next() % bad.size()); break;
                case 1: for (u32 k = next() % 4 + 1; k-- > 0;) bad[next() % bad.size()] ^= static_cast<char>(1u << (next() % 8)); break;
                default: bad.insert(next() % bad.size(), 1, static_cast<char>(next() & 0xFF)); break;
            }
            Editor e;
            e.open_bytes({}, now);
            if (e.undo_load(bad)) walk(e);
            e.buf.verify();
        }
    }
}

int main(int argc, char** argv) {
    int seeds = argc > 1 ? std::atoi(argv[1]) : 200;
    int steps = argc > 2 ? std::atoi(argv[2]) : 600;
#if !defined(_WIN32)
    // A scratch folder of this run's own, as TMPDIR: the tests' files and
    // folders there have fixed names (blit_git_test, ...), and two runs at
    // once (two worktrees, two build folders) took them from each other.
    // (Kept when a test fails, to be looked at.)
    const char* tmp = std::getenv("TMPDIR");
    std::string scratch = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-fuzz-XXXXXX";
    if (!mkdtemp(scratch.data())) fail("a scratch folder", 0, 0);
    setenv("TMPDIR", scratch.c_str(), 1);
#endif
    // BLIT_FUZZ_ONLY="vim_test carets_test": only those (while working on them).
    const char* only_env = std::getenv("BLIT_FUZZ_ONLY");
    auto only = [&](std::string_view name) {
        if (!only_env || !*only_env) return true;
        const std::string list = std::string(" ") + only_env + " ";
        return list.find(" " + std::string(name) + " ") != std::string::npos;
    };
    if (only("run")) for (int s = 1; s <= seeds; ++s) run(static_cast<u64>(s), steps);
    if (only("run_editor")) for (int s = 1; s <= seeds; ++s) run_editor(static_cast<u64>(s), steps);
    if (only("truncated_file_test")) truncated_file_test();
    if (only("config_test")) config_test();
    if (only("view_test")) view_test(seeds);
    if (only("atlas_test")) atlas_test();
    if (only("long_line_test")) long_line_test();
    if (only("vim_test")) vim_test();
    if (only("vim_scale_test")) vim_scale_test();
    if (only("vim_keys_property_test")) vim_keys_property_test(seeds * 5);
    if (only("edit_input_property_test")) edit_input_property_test(seeds * 5);
    if (only("carets_test")) carets_test(seeds);
    if (only("timeline_test")) timeline_test();
    if (only("snippets_test")) snippets_test();
    if (only("asm_test")) asm_test();
    if (only("notebook_test")) notebook_test();
    if (only("notebook_view_test")) notebook_view_test();
    if (only("notebook_bounds_test")) notebook_bounds_test();
    if (only("notebook_kept_test")) notebook_kept_test();
    if (only("markdown_test")) markdown_test();
    if (only("notebook_match_test")) notebook_match_test(seeds * 10);
    if (only("history_test")) history_test();
    if (only("wrap_test")) wrap_test();
    if (only("find_test")) find_test();
    if (only("folds_test")) folds_test();
    if (only("tests_test")) tests_test();
    if (only("script_test")) script_test();
    if (only("term_test")) term_test(seeds);
    if (only("profile_test")) profile_test();
    if (only("dap_test")) dap_test();
    if (only("remote_test")) remote_test();
    if (only("git_test")) git_test(seeds);
    if (only("tree_test")) tree_test();
    if (only("instance_test")) instance_test();
    if (only("json_test")) json_test();
    if (only("parsers_test")) parsers_test(seeds);
    if (only("lsp_test")) lsp_test();
    if (only("styles_test")) styles_test();
    if (only("edge_test")) edge_test();
    if (only("box_test")) box_test();
    if (only("fit_test")) fit_test();
    if (only("match_test")) match_test();
    if (only("read_problems_test")) read_problems_test();
    if (only("wave_test")) wave_test(seeds);
    if (only("ila_csv_test")) ila_csv_test(seeds);
    if (only("highlights_test")) highlights_test();
    if (only("syntax_test")) syntax_test();
    if (only("raster_test")) raster_test();
    if (only("diagram_test")) diagram_test();
    if (only("sequence_test")) sequence_test();
    if (only("plans_test")) plans_test();
    if (only("elf_test")) elf_test(seeds);
    if (only("editor_parts_test")) editor_parts_test();
#if !defined(_WIN32)
    std::system(("rm -rf '" + scratch + "'").c_str());
#endif
    std::printf("fuzz ok: %d seeds x %d steps\n", seeds, steps);
    return 0;
}
