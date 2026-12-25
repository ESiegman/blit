// Octave in MATLAB's place: the command that runs a statement in it
// (matlab.hpp), what its session writes (matlabsession.hpp), how it is
// started and its helpers (octavesession.hpp), and its errors and warnings
// as problems (buildmatlab.cpp). Its output here is Octave 11.3's.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "fsio.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "octavesession.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string said(MatlabStream& s, std::string_view bytes) {
    static const char* const kNames[] = {"text", "begin", "error", "figure", "live", "end", "prompt"};
    std::vector<MatlabSaid> all;
    s.feed(bytes, &all);
    std::string out;
    for (const MatlabSaid& e : all) out += std::string(kNames[e.kind]) + "(" + e.id + "," + e.text + (e.kind == MatlabSaid::kEnd ? std::to_string(e.status) : e.kind == MatlabSaid::kPrompt ? (e.stopped ? "stopped" : "ready") : "") + ")";
    return out;
}

static std::string problems(std::string_view text) {
    BuildScan scan("/w", [](const std::string& f) { return f == "/w/main.m" || f == "/w/deep.m" || f == "/w/calls.m" || f == "/w/+pkg/one.m"; });
    scan.feed(text);
    scan.finish();
    std::string got;
    for (const BuildProblem& p : scan.found()) got += p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + std::to_string(p.severity) + " " + p.message + "\n";
    return got;
}

static void commands() {
    const std::string h = "/c/octave";
    check("matlab -batch: Octave's", octave_command("matlab -batch 'main; x'", "", "/usr/bin/octave", h),
          "BLIT_STATEMENT='main; x' /usr/bin/octave --no-gui --quiet -p /c/octave --eval blit_run");
    check("after a cd, and what follows kept", octave_command("cd '/w a' && matlab -batch \"a b\" && echo done", "", "octave", h),
          "cd '/w a' && BLIT_STATEMENT=\"a b\" octave --no-gui --quiet -p /c/octave --eval blit_run && echo done");
    check("MATLAB by its path", octave_command("/M/bin/matlab -batch t", "/M/bin/matlab", "octave", h), "BLIT_STATEMENT=t octave --no-gui --quiet -p /c/octave --eval blit_run");
    check("no helpers there: the statement itself", octave_command("matlab -batch 't'", "", "octave", ""), "octave --no-gui --quiet --eval 't'");
    check("no MATLAB in it: as it was", octave_command("make && echo matlab -batch x", "", "octave", h), "make && echo matlab -batch x");
    const std::string either = matlab_or_octave_command("matlab -batch 't'");
    check("another machine: whichever it has", std::to_string(either.find("command -v matlab") != std::string::npos) + std::to_string(either.find("octave --no-gui --quiet --eval") != std::string::npos) + either.substr(either.size() - 4), "11 't'");
}

static void stream() {
    MatlabStream s(true);
    check("a run", said(s, ">> \x01" "Bq1\nx = 1\n\x01" "Lq1 /p/a.png\n\x01" "Fq1 /p/a.png\n\x01" "Eq1 0\n>> "),
          "prompt(,ready)begin(q1,)text(q1,x = 1\n)live(q1,/p/a.png)figure(q1,/p/a.png)end(q1,0)prompt(,ready)");
    check("stopped in the debugger", said(s, "stopped in f at line 3 [/w/f.m]\n3: x\ndebug> "), "text(,stopped in f at line 3 [/w/f.m]\n3: x\n)prompt(,stopped)");
    MatlabStream m;
    check("a picture said in the middle of a line", said(m, "\x01" "Bq2\n10%\x01" "Lq2 /p/a.png\n 20%\n"), "begin(q2,)live(q2,/p/a.png)text(q2,10% 20%\n)");
    check("output that ends without a newline, then the end", said(m, "done\x01" "Eq2 0\n>> "), "text(q2,done\n)end(q2,0)prompt(,ready)");
    check("and an error's", said(m, "\x01" "Bq3\nhalf\x01" "Xq3\nno such thing\n\x01" "Eq3 1\n"), "begin(q3,)text(q3,half\n)error(q3,no such thing)end(q3,1)");
    check("several prompts, nothing printed between them: each at once", said(m, ">> >> K>> "), "prompt(,ready)prompt(,ready)prompt(,stopped)");
    check("no prompt: a line not ended yet", said(m, ">> x"), "");
    check("ended, then one", said(m, "y\n>>"), "prompt(,ready)text(,xy\n)prompt(,ready)");
    said(m, "\x01" "Bq2\n");
    check("Octave's prompt is MATLAB's text", said(m, "debug> \n"), "text(q2,debug> \n)");
}

static void section() {
    const std::string script = "%% A\nx = f(1);\n%% B\ny = 2;\nfunction r = f(v)\n  r = v;\nend\n";
    check("a section, with the script's functions at their lines", matlab_section("x = f(1);", script), "x = f(1);\n\n\n\n%blit-function function r = f(v)\n%blit-function   r = v;\n%blit-function end\n");
    check("one that has them itself", matlab_section("y = 2;\nfunction r = f(v)\n  r = v;\nend", script), "y = 2;\nfunction r = f(v)\n  r = v;\nend");
    check("a script with none", matlab_section("x = 1", "x = 1\nfunctional = 2\n"), "x = 1");
}

static void cells() {
    const std::string first = "k = 2;\nfunction r = f(v)\n  if v(end) > 1, r = 'end'; end\nend\nx = f(3);";
    check("a cell with a function: after its code, whose lines stay", matlab_cell(first, {}),
          "k = 2;\n\n\n\nx = f(3);\n%blit-function %% f\n%blit-function function r = f(v)\n%blit-function   if v(end) > 1, r = 'end'; end\n%blit-function end\n");
    check("the next one has it too", matlab_cell("f(1)\n", {first}), "f(1)\n%blit-function %% f\n%blit-function function r = f(v)\n%blit-function   if v(end) > 1, r = 'end'; end\n%blit-function end\n");
    check("the last of a name", matlab_cell("f", {"function f\n1\nend", "function f\n2\nend"}), "f\n%blit-function %% f\n%blit-function function f\n%blit-function 2\n%blit-function end\n");
    check("none", matlab_cell("% function g\nx = 1", {"y = 2"}), "% function g\nx = 1");
}

static void started() {
    const std::vector<std::string> argv = octave_session_argv("/usr/bin/octave", "/c/octave", "/s/it's", 42);
    check("its session's start", argv.front() + "|" + argv[argv.size() - 2], "/usr/bin/octave|blit_session('start', '/s/it''s', 42);");
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp ? tmp : "/tmp") + "/octave-helpers-XXXXXX", err, text;
    if (!::mkdtemp(dir.data())) return check("a folder", "none", "one");
    check("the helpers written", std::to_string(octave_helpers_write(dir + "/h", &err)) + err, "1");
    for (const OctaveHelper& h : octave_helpers()) {
        check("one of them", std::to_string(fs_read(dir + "/h/" + std::string(h.name), &text) && text == h.text), "1");
        ::unlink((dir + "/h/" + std::string(h.name)).c_str());
    }
    ::rmdir((dir + "/h/live").c_str());
    ::rmdir((dir + "/h").c_str());
    ::rmdir(dir.c_str());
}

static void read_problems() {
    check("an error in a script's own function, after a warning in one",
          problems("warning: Slow.\nwarning: called from\n    lack at line 2 column 3\n    main at line 2 column 1\n    blit_run at line 16 column 5\n\n"
                   "error: 'contains' undefined near line 3, column 7\n\nThe \xE2\x80\x98" "contains\xE2\x80\x99 function is not yet implemented in Octave.\n\n"
                   "Please read <https://www.octave.org/missing.html> to learn how you can\ncontribute missing functionality.\n"
                   "error: called from\n    main>lack at line 5 column 3\n    main at line 2 column 1\n"),
          "/w/main.m:2:1 2 Slow.\n/w/main.m:5:3 1 'contains' undefined near line 3, column 7\n");
    check("one in a function that calls itself, at its first place", problems("error: Two\nerror: called from\n    deep at line 5 column 1\n    deep at line 3 column 3\n    calls at line 1 column 1\n"),
          "/w/deep.m:5:1 1 Two\n");
    check("a package's function", problems("error: no\nerror: called from\n    pkg.one at line 4 column 1\n"), "/w/+pkg/one.m:4:1 1 no\n");
    check("a syntax error names its file", problems("error: syntax error near line 3, column 6 in file /w/bad.m\nerror: called from\n    callsbad at line 1 column 1\n"), "/w/bad.m:3:6 1 syntax error\n");
    check("with no file of the project's", problems("error: 'nothere' undefined near line 1, column 1\nerror: called from\n    elsewhere at line 1 column 1\n"),
          "/w/octave:1:0 1 'nothere' undefined near line 1, column 1\n");
    check("another program's error: not Octave's", problems("error: something\nmore\n"), "");
}

int main() {
    commands();
    stream();
    section();
    cells();
    started();
    read_problems();
    if (!failed) std::printf("matlaboctave: all passed\n");
    return failed ? 1 : 0;
}
