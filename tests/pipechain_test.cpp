// A shell pipeline found at a place in a text, what only reads and what may
// write (pipechain.hpp), and its steps run by their script, with what is
// kept after an edit and the page (pipepage.hpp). It runs harmless commands
// in $TMPDIR.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "pipechain.hpp"
#include "pipepage.hpp"
#include "process.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// The steps of the pipeline at the ^ in the text, [one][two], the cd before them, what is wrong.
static std::string at(std::string text) {
    const size_t here = text.find('^');
    text.erase(here, 1);
    const PipeChain c = pipe_chain_at(text, here);
    std::string out = c.before;
    for (const PipeStep& s : c.steps) out += "[" + s.text + "]" + (s.errors_too ? "&" : "");
    return out + (c.wrong.empty() ? "" : " ! " + c.wrong);
}

static void reads(const char* step) { check(std::string("only reads: ") + step, pipe_step_writes(step), ""); }
static void waits(const char* step, const char* why = nullptr) {
    const std::string got = pipe_step_writes(step);
    if (got.empty()) check(std::string("waits: ") + step, "only reads", "waits");
    else if (why) check(std::string("why it waits: ") + step, got, why);
}

static PipeResult run(const PipePlace& p, const PipeChain& c, size_t step, const std::string& in, const std::string& out, const std::vector<std::string>& gone = {}) {
    PipeResult r;
    ProcessSpec spec;
    spec.argv = pipe_run_argv(p, c, step, in, out, gone);
    spec.err = Stdio::kPipe;
    std::string said, err;
    process_run(std::move(spec), &said, 20000, {}, {}, &err);
    pipe_read_run(said, err, &r);
    return r;
}
static std::string told(const PipeResult& r) {
    return std::to_string(r.status) + " " + std::to_string(r.bytes) + " " + std::to_string(r.lines) + (r.cut ? " cut" : "") + " <" + r.shown.substr(0, 60) + "> <" + r.errors.substr(0, 60) + ">" + r.failed;
}

static void found() {
    check("one line", at("cat a.txt | gr^ep x | sort\n"), "[cat a.txt][grep x][sort]");
    check("quoted |", at("^grep 'a|b' x | awk \"{print \\\"|\\\"}\""), "[grep 'a|b' x][awk \"{print \\\"|\\\"}\"]");
    check("the line's own", at("ls | wc\ncat b^ | sort\nps\n"), "[cat b][sort]");
    check("continued with \\", at("cat a \\\n  | sort \\\n  | uni^q"), "[cat a][sort][uniq]");
    check("continued after |", at("cat a |\n  # sorted\n  sort |^ uniq"), "[cat a][sort][uniq]");
    check("a | just typed", at("cat a | sort | ^"), "[cat a][sort]");
    check("|&", at("make |& gr^ep x"), "[make]&[grep x]");
    check("errors elsewhere", at("make 2>&1 >/dev/null | ^grep x"), "[make 2>&1 >/dev/null][grep x]");
    check("&> is no &", at("a &> f | ^b"), "[a &> f][b]");
    check("after cd &&", at("cd src && ls^ | wc"), "cd src && [ls][wc]");
    check("after two cd;", at("cd a; cd 'b c' && ls^ | wc"), "cd a && cd 'b c' && [ls][wc]");
    check("the cd of a line above", at("cd src\nls^ | wc"), "[ls][wc]");
    check("no cd with a command in it", at("cd $(x) && ls^ | wc"), "[ls][wc]");
    check("the second of a list", at("true || ls^ | wc"), "[ls][wc]");
    check("the first of a list", at("l^s | wc && echo"), "[ls][wc]");
    check("a substitution is inside", at("echo $(ls | w^c) | cat"), "[echo $(ls | wc)][cat]");
    check("<( )", at("diff <(sort a) <(sort b) | h^ead"), "[diff <(sort a) <(sort b)][head]");
    check("a loop as a step", at("while read x; do echo $x | rev; d^one < f | sort"), "[while read x; do echo $x | rev; done < f][sort]");
    check("inside a loop", at("for f in *; do cat $f | w^c; done"), "[cat $f][wc]");
    check("for ((;;))", at("for ((i=0;i<3;i++)); do ls | w^c; done"), "[ls][wc]");
    check("inside an if", at("if cat a | gr^ep -q x; then ls; fi"), "[cat a][grep -q x]");
    check("after a then", at("if a; then ls ^| wc; else b; fi"), "[ls][wc]");
    check("inside a function", at("f() {\n  ls | w^c\n}\nf\n"), "[ls][wc]");
    check("inside a case", at("case $1 in\n  a|b) ls | w^c ;;\n  *) echo ;;\nesac\n"), "[ls][wc]");
    check("after a case", at("case $1 in\n  a|b) ls ;;\n  *) echo\nesac\nps | w^c"), "[ps][wc]");
    check("a group", at("{ ls; ps; } | w^c"), "[{ ls; ps; }][wc]");
    check("a subshell", at("(ls; ps) | w^c"), "[(ls; ps)][wc]");
    check("[[ ]]", at("[[ a || b ]] && ls | w^c"), "[ls][wc]");
    check("a comment", at("ls | wc # and | then^"), "[ls][wc]");
    check("the line before a here document", at("cat <<E | wc\na | b\nE\nls | ^sort"), "[ls][sort]");
    check("a here document", at("cat <<E | w^c\na\nE\n"), "[cat <<E][wc] ! A here document (<<) is not run here: put its text in a file");
    check("a quote being typed", at("cat a | grep 'x^"), "[cat a][grep 'x] ! A quote or a bracket is not closed");
    check("nothing between", at("cat a | | wc^"), "[cat a][wc] ! There is no command before a |");
    check("a group not closed", at("cat a | (sort; ^"), "[cat a][(sort; ] ! A group, a loop or an if is not closed");
    check("no pipeline", at("ls\n\n^\n"), "");
    check("an array", at("a=(1 2 | 3)\nls^ | wc"), "[ls][wc]");
    const std::string text = "cat a | sort -u | wc";
    const PipeChain c = pipe_chain_at(text, 3);
    std::string steps;
    for (size_t i = 0; i <= text.size(); ++i) steps += std::to_string(c.step_at(i));
    check("the step at each place", steps, "000000011111111112222");
    check("shells", pipe_shell("#!/bin/bash -e\n") + " " + pipe_shell("#!/usr/bin/env zsh\n") + " " + pipe_shell("#!/usr/bin/python3\n") + pipe_shell("ls\n"), "bash zsh ");
}

static void writing() {
    for (const char* s : {"cat a.txt", "grep -rn 'x|y' src", "sort -t, -k2 -rn", "uniq -c", "uniq -f 1 a", "head -20", "/usr/bin/wc -l", "tr -d '\\r' <a.txt", "ls -la 2>/dev/null",
                          "awk '{print $1}'", "awk -F: '$3 > 100 {print $1, ($2 > 3)}' /etc/passwd", "awk -v n=3 '/a|b/ || $1 ~ /x>y/ {s += $2 / 2} END {print s}'", "awk '{ if ($1 > 2) print \"a > b | c\" }'",
                          "sed 's/a/b/g'", "sed -n '/start/,/end/p'", "sed -E -e 's|(x)|\\1w|' -e '3,$d'", "sed '1!G;h;$!d'", "sed -ne '5{p;q}'", "sed 's/[^,]*,//2'", "find . -name '*.c' -size +10k",
                          "git log --oneline -5", "git --no-pager diff HEAD~1", "git grep -n foo", "xargs grep -l foo", "xargs -0 -n 1 basename", "xargs", "jq -r '.[] | .name'", "arm-none-eabi-nm -S a.elf",
                          "llvm-objdump -d a.o", "LC_ALL=C sort", "echo $(date +%s) \"$HOME\" $((1 + 2))", "diff <(sort a) <(sort b)", "cat \"$file\"", "sort \"$file\"", "grep x *", "cat <<< word", "rg -n 'a' src", "date +%F", "env"})
        reads(s);
    waits("cat a > b.txt", "it writes to b.txt");
    waits("cat a >> $f", "it writes to a file");
    waits("ls &> log", "it writes to log");
    waits("cat <> x");
    waits("tee out.txt", "tee is not known to only read");
    waits("sort -o out in", "sort -o writes a file or runs a program");
    waits("sort --outp=x in");
    waits("sort --compress-program=x");
    waits("sort $(echo -o) x");
    waits("sort {-o,x}");
    waits("sort *");
    waits("sort ${x:--o} y");
    waits("sort $'-o' y");
    waits("uniq a b", "uniq writes to its last file, b");
    waits("xxd -r a b");
    waits("hostname box", "hostname box sets it");
    waits("date 0101");
    waits("rm -rf x");
    waits("./run");
    waits("$cmd x", "the command is not known until it runs");
    waits("$(echo rm) x");
    waits("echo $(rm x)");
    waits("echo \"`rm x`\"");
    waits("echo ${x:-$(rm x)}");
    waits("echo $(( $(rm x) ))");
    waits("cat <(rm x)");
    waits("cat a > >(rm x)");
    waits("PATH=/tmp ls", "it sets PATH for what it runs");
    waits("while read x; do rm $x; done");
    waits("(rm x)");
    waits("time rm x");
    waits("cat /dev/ttyACM0", "it reads a device, /dev/ttyACM0");
    waits("cat < /dev/tcp/h/1");
    waits("awk '{print > \"f\"}'", "its awk program writes a file, with print >");
    waits("awk '{print $1 | \"sh\"}'");
    waits("awk 'BEGIN {system(\"rm x\")}'");
    waits("awk 'BEGIN {\"rm x\" | getline}'");
    waits("awk -f prog.awk");
    waits("awk -i inplace '{print}'");
    waits("awk \"$prog\"");
    waits("awk '{x = 4 / 2; print x > \"/f\"}'");
    waits("awk '/[/]/ {print > \"f\"}'");
    waits("sed -i 's/a/b/' f", "sed -i changes its files");
    waits("sed -ni.bak p f");
    waits("sed 's/a/b/w out'", "its sed script writes a file, with s///w");
    waits("sed 's/a/rm x/e'");
    waits("sed -n 'w out'");
    waits("sed '1e rm x'");
    waits("sed 's/a/b/;w out'");
    waits("sed -f script");
    waits("find . -delete", "find -delete deletes files");
    waits("find . -exec rm {} +", "find -exec runs a command");
    waits("fd -x rm");
    waits("rg --pre cat x");
    waits("git checkout .", "git checkout is not known to only read");
    waits("git -c core.pager=x log");
    waits("git log --output=x");
    waits("git grep -Oless x");
    waits("xargs rm");
    waits("xargs sort", "xargs runs sort, which may write with what it is given");
    waits("xargs sh -c 'x'");
    waits("curl http://x");
    check("a command the settings name", pipe_step_writes("kubectl get pods", {{"kubectl"}, true}), "");
    check("it still may not write a file", pipe_step_writes("kubectl get pods > x", {{"kubectl"}, true}), "it writes to x");
    check("git in a folder not trusted", pipe_step_writes("git log", {{}, false}), "this folder is not trusted, and its git settings may name programs");
}

static void running() {
    const char* tmp = std::getenv("TMPDIR");
    PipePlace p{std::string(tmp && *tmp ? tmp : "/tmp") + "/pipechain-test-" + std::to_string(::getpid()), "one", ""};
    for (const char* shell : {"", "sh"}) {
        p.shell = shell;
        PipeChain c = pipe_chain_at("printf 'b\\na\\nb\\n' | sort | uniq -c | grep z | cat nothing-there |& wc -l", 0);
        PipeResult r = run(p, c, 0, "", "1");
        check("the first step", told(r), "0 6 3 <b\na\nb\n> <>");
        check("where its output is", r.path, p.base + "/one/1.out");
        r = run(p, c, 1, "1", "2");
        check("the next, on what it gave", told(r), "0 6 3 <a\nb\nb\n> <>");
        r = run(p, c, 3, "2", "3");
        check("nothing matched", told(r), "1 0 0 <> <>");
        r = run(p, c, 4, "3", "4");
        check("|&: its errors are its output", std::to_string(r.status) + " " + std::to_string(r.lines) + " <" + r.errors + ">", "1 1 <>");
        r = run(p, c, 5, "4", "5", {"1"});
        check("they go on", std::to_string(std::atoi(r.shown.c_str())), "1");
        check("a file no longer wanted", std::to_string(::access((p.base + "/one/1.out").c_str(), F_OK)) + std::to_string(::access((p.base + "/one/2.out").c_str(), F_OK)), "-10");
    }
    PipeChain c = pipe_chain_at("cat nothing-there | printf 'no end'", 0);
    PipeResult r = run(p, c, 0, "", "6");
    check("errors apart", std::to_string(r.status) + (r.errors.contains("nothing-there") ? " said" : " not said") + std::to_string(r.bytes), "1 said0");
    check("no newline at its end", told(run(p, c, 1, "6", "7")), "0 6 1 <no end> <>");
    c = pipe_chain_at("cd / && pwd | cat", 9);
    check("after its cd", told(run(p, c, 0, "", "8")), "0 2 1 </\n> <>");
    c = pipe_chain_at("yes | head -1", 0);
    r = run(p, c, 0, "", "9");
    check("one with no end is ended", std::to_string(r.cut) + " " + std::to_string(r.bytes == kPipeKept) + " " + std::to_string(r.status) + " " + std::to_string(r.shown.size() == kPipeShown), "1 1 0 1");
    std::string said, err;
    ProcessSpec look;
    look.argv = pipe_look_argv(p, "8");
    process_run(std::move(look), &said);
    PipeResult again;
    pipe_read_run(said, "", &again);
    check("looked at again", told(again), "0 2 1 </\n> <>");
    ProcessSpec soon;  // (stopped as it began: no file of its yet)
    soon.argv = pipe_look_argv(p, "10");
    std::string wrong;
    said.clear(), process_run(std::move(soon), &said, 0, {}, {}, &wrong);
    PipeResult nothing;
    pipe_read_run(said, wrong, &nothing);
    check("one that had not begun", told(nothing) + nothing.failed + wrong, "-1 0 0 <> <>");
    PipeResult none;
    pipe_read_run("", "sh: no such folder\nx", &none);
    check("no answer", none.failed, "sh: no such folder");
    ProcessSpec clear;
    clear.argv = pipe_clear_argv(p);
    process_run(std::move(clear), &said);
    check("its folder removed", std::to_string(::access((p.base + "/one").c_str(), F_OK)), "-1");
    ::rmdir(p.base.c_str());
}

// Each result's state: d due, w waits, r runs, D done with its file.
static std::string states(const std::vector<PipeResult>& all) {
    std::string out;
    for (const PipeResult& r : all) out += r.state == PipeResult::kDone ? "D" + r.file : std::string(1, "dwr"[r.state]);
    return out;
}

static void keeping() {
    std::vector<PipeResult> all;
    std::vector<std::string> gone;
    const auto edit = [&](const char* text, const char* shell = "", const char* where = "") {
        gone.clear();
        pipe_keep(pipe_chain_at(text, 0), shell, where, &all, &gone);
        std::string out = states(all) + " -";
        for (const std::string& g : gone) out += g;
        return out;
    };
    const auto done = [&] {
        for (size_t i = 0; i < all.size(); ++i) all[i].state = PipeResult::kDone, all[i].file = std::to_string(i + 1);
    };
    check("all to run", edit("cat a | sort | tee b"), "ddw -");
    done();
    check("nothing changed", edit("cat a  |  sort | tee b"), "D1D2D3 -");
    check("the last changed", edit("cat a | sort | wc"), "D1D2d -3");
    done();
    check("a step put in", edit("cat a | grep x | sort | wc"), "D1ddd -23");
    done();
    check("one taken off the end", edit("cat a | grep x | sort"), "D1D2D3 -4");
    check("the first changed", edit("cat b | grep x | sort"), "ddd -123");
    done();
    check("its errors go on too", edit("cat b |& grep x | sort"), "ddd -123");
    done();
    check("another shell", edit("cat b |& grep x | sort", "zsh"), "ddd -123");
    done();
    check("another folder", edit("cat b |& grep x | sort", "zsh", "/x"), "ddd -123");
}

static void page() {
    const PipeChain c = pipe_chain_at("cat a | sort | tee b", 0);
    std::vector<PipeResult> all;
    std::vector<std::string> gone;
    pipe_keep(c, "", "", &all, &gone);
    all[0].state = all[1].state = PipeResult::kDone;
    all[0].bytes = 2048, all[0].lines = 1200, all[0].took_ns = 4'000'000, all[0].shown = "a\tb\n\x01z\n3\n4\n5\n6\n7\n8\n";
    all[1].status = 2, all[1].errors = "sort: no\n", all[1].took_ns = 1'500'000'000;
    const PipePage p = pipe_page(c, all, 1, "/x");
    check("the page", p.text,
          "In /x\n\n"
          "  1  cat a   1,200 lines, 2 KB, 4 ms\n     a       b\n     .z\n     3\n     4\n     5\n     6\n     \xE2\x80\xA6 1,194 more lines\n\n"
          "\xE2\x96\xB8 2  sort   nothing, 1.5 s   exit 2\n     sort: no\n\n"
          "  3  tee b\n     Waits for you: Enter runs it\n     tee is not known to only read\n\n"
          "Enter run the step   r run all again   s stop   o whole output\n");
    std::string steps, heads;
    for (const int s : p.step_of) steps += s < 0 ? '-' : static_cast<char>('1' + s);
    for (const u32 h : p.heads) heads += " " + std::to_string(h);
    check("its lines' steps", steps + heads, "--11111111-22-333-- 2 11 14");
}

int main() {
    found();
    writing();
    keeping();
    page();
    running();
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
