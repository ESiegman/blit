// Octave in MATLAB's place: the command that runs a statement in it
// (matlab.hpp), what its session writes (matlabsession.hpp), how it is
// started and its helpers (octavesession.hpp), and its errors and warnings
// as problems (buildmatlab.cpp). Its output here is Octave 11.3's.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "fsio.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "octavesession.hpp"

using namespace blit;

static int failed = 0;
static std::string folder;  // (a test's folder)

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

// An error's places: given before its report, and each line of the report
// that names one of them.
static void report_places() {
    MatlabStream s;
    std::vector<MatlabSaid> all;
    s.feed("\x01" "Bq1\nhalf\x01" "Pq1 4 solve>helper|/w/my code/solve.m\n\x01" "Pq1 9 Shape.area|/w/Shape.m\n\x01" "Pq1 9 main|\n\x01" "Xq1\nError using  x\n\x01" "Eq1 1\n", &all);
    std::string got;
    for (const MatlabSaid& e : all) {
        got += std::to_string(e.kind) + e.text + " ";
        for (const MatlabPlace& p : e.places) got += "[" + p.name + "|" + p.file + "|" + std::to_string(p.line) + "]";
    }
    check("the places are the error's", got, "1 0half\n 2Error using  x [solve>helper|/w/my code/solve.m|4][Shape.area|/w/Shape.m|9][main||9]5 ");
    all.clear();
    s.feed("\x01" "Bq2\n\x01" "Xq2\nno\n\x01" "Eq2 1\n", &all);
    check("and no other's", std::to_string(all.at(1).places.size()), "0");

    const auto links = [](std::string_view report, const std::vector<MatlabPlace>& places) {
        std::string out;
        for (const std::string& l : matlab_report_links(report, places)) out += l + "|";
        return out;
    };
    const std::vector<MatlabPlace> stack = {{"helper", "/w/solve.m", 4}, {"Shape.area", "/w/Shape.m", 9}, {"main", "/w/main.m", 9}};
    check("a function of the file's, a method, a caller; the code under each is nowhere",
          links("Error using solve>helper (line 4)\nno (line 9) here\n\nError in Shape/area (line 9)\n    a = solve(x);\n\nError in main (line 9)\n    s.area", stack), "/w/solve.m:4|||/w/Shape.m:9|||/w/main.m:9||");
    check("MATLAB's own function first, with no line; a frame that is not in the stack", links("Error using horzcat\nDims\n\nError in other (line 4)\n\nError in main (line 9)", stack), "|||||/w/main.m:9|");
    check("the same function twice: each its own place", links("Error in f (line 2)\nError in f (line 5)\nError in f (line 2)", {{"f", "/f.m", 2}, {"f", "/f.m", 5}, {"f", "/g.m", 2}}), "/f.m:2|/f.m:5|/g.m:2|");
    check("a file that cannot be read", links("Error: File: bad file.m Line: 3 Column: 5\nInvalid expression.", {{"bad file.m", "/w/bad file.m", 3}}), "/w/bad file.m:3||");
    check("Octave's", links("error: no\nerror: called from\n    solve>helper at line 4 column 3\n    main at line 9 column 1\n", stack), "||/w/solve.m:4|/w/main.m:9||");
}

static void prompts_in_output() {
    // A program that prints a line of prompts of its own: its text, not
    // MATLAB waiting; the prompt before a mark (at K>>, what is asked
    // runs inside what stopped) is one.
    MatlabStream s;
    check("a line printed like a prompt", said(s, "\x01" "Bq1\n>> not one\n>> \nmore\n\x01" "Eq1 0\n>> "), "begin(q1,)text(q1,>> not one\n>> \nmore\n)end(q1,0)prompt(,ready)");
    check("stopped inside it, then asked", said(s, "\x01" "Bq2\nK>> \x01" "Bq3\n3\n\x01" "Eq3 0\n"), "begin(q2,)prompt(,stopped)begin(q3,)text(q3,3\n)end(q3,0)");
    check("quit: at >>, nothing asked is open", said(s, ">> \x01" "Bq4\n\x01" "Eq4 0\n>> x\n"), "prompt(,ready)begin(q4,)end(q4,0)prompt(,ready)text(,x\n)");
}

static std::string temp_folder() {
    const char* const t = std::getenv("TMPDIR");
    return t && *t ? t : "/tmp";
}

static void written(const std::string& path, const std::string& text) {
    std::string err;
    if (!fs_write(path, text, &err)) check("written", err, "");
}

static void program(const std::string& path, const std::string& text) {
    for (size_t at = path.find('/', 1); at != std::string::npos; at = path.find('/', at + 1)) ::mkdir(path.substr(0, at).c_str(), 0755);
    written(path, text);
    ::chmod(path.c_str(), 0755);
}

// What a shell prints for a command of blit's.
static std::string ran(const std::string& shell, const std::string& command) {
    const std::string in = folder + "/command";
    std::string out;
    written(in, command);
    if (std::FILE* f = ::popen((shell + " " + in + " 2>/dev/null").c_str(), "r")) {
        char c[512];
        while (const size_t n = std::fread(c, 1, sizeof c, f)) out.append(c, n);
        ::pclose(f);
    }
    std::string found;
    const bool looked = matlab_found(out, &found);
    if (const size_t at = found.find(folder); at != std::string::npos) found.replace(at, folder.size(), "@");
    return found + (looked ? "" : "(not looked)");
}

// Which MATLAB: the PATH's (its own program, a link to it, or a script that
// runs it), else the newest; here, and by the command another machine is given.
static void which() {
    std::string dir = temp_folder() + "/blit-which-XXXXXX";
    if (!::mkdtemp(dir.data())) return;
    char real[4096];
    folder = ::realpath(dir.c_str(), real) ? real : dir;
    const std::string home = folder + "/home", was_home = std::getenv("HOME") ? std::getenv("HOME") : "", was_path = std::getenv("PATH") ? std::getenv("PATH") : "";
    ::setenv("HOME", home.c_str(), 1);
    ::unsetenv("BLIT_PROGRAM_DIRS");
    auto at = [](std::string root) {
        if (root.starts_with(folder)) root.replace(0, folder.size(), "@");
        return root;
    };
    program(home + "/MATLAB/R2097a/bin/matlab", "#!/bin/sh\n");
    program(home + "/.local/MATLAB/R2098b/bin/matlab", "#!/bin/sh\n");
    program(home + "/bin/matlab", "#!/bin/sh\nexec something-else \"$@\"\n");
    program(folder + "/tools/bin/matlab", "#!/bin/sh\nexec \"" + home + "/MATLAB/R2097a/bin/matlab\" -nosplash \"$@\"\n");
    program(folder + "/lab/m/bin/matlab", "#!/bin/sh\n");
    program(folder + "/lab/m/toolbox/local/x.m", "");
    check("nothing on the PATH: the newest, wherever it is", at(matlab_root_fresh("")), "@/home/.local/MATLAB/R2098b");
    check("a script on the PATH that names a MATLAB: that one", at(matlab_root_fresh(folder + "/tools/bin")), "@/home/MATLAB/R2097a");
    check("one that names none: not a MATLAB in the home folder", at(matlab_root_fresh(home + "/bin")), "@/home/.local/MATLAB/R2098b");
    check("and the next on the PATH", at(matlab_root_fresh(home + "/bin:" + folder + "/lab/m/bin")), "@/lab/m");
    const std::vector<MatlabInstall> all = matlab_installs(home + "/bin", home);
    check("the list: no folder that is no MATLAB", std::to_string(std::ranges::count_if(all, [&](const MatlabInstall& m) { return m.root == home || m.on_path; })), "0");

    ::setenv("PATH", "/usr/bin:/bin", 1);
    program(home + "/MATLAB/R2099a/bin/matlab", "#!/bin/sh\n");
    program(home + "/my tools/it's/R2096a/bin/matlab", "#!/bin/sh\n");
    for (const char* const shell : {"/bin/sh", "/usr/bin/zsh", "/bin/zsh"}) {
        if (::access(shell, X_OK) != 0) continue;
        check((std::string("there, by its release: ") + shell).c_str(), ran(shell, matlab_find_command("R2098b")), "@/home/.local/MATLAB/R2098b/bin/matlab");
        check((std::string("there, a folder with a space and a quote: ") + shell).c_str(), ran(shell, matlab_find_command(home + "/my tools/it's/R2096a")), "@/home/my tools/it's/R2096a/bin/matlab");
        // (What the start screen asks of a machine: any of them, here one under the home folder.)
        check((std::string("there, any at all: ") + shell).c_str(), ran(shell, "sh -c 'for f in " + matlab_patterns() + "; do case \"$f\" in *R2097a*) [ -x \"$f\" ] && echo \"$f\";; esac; done; echo blit-looked'"), "@/home/MATLAB/R2097a/bin/matlab");
        check((std::string("there, one it has not: ") + shell).c_str(), ran(shell, matlab_find_command("R2001 a")), "");
        if (!matlab_installs("", "").empty()) continue;  // (a machine with a MATLAB of its own)
        check((std::string("there, the newest in any folder: ") + shell).c_str(), ran(shell, matlab_find_command("")), "@/home/MATLAB/R2099a/bin/matlab");
    }
    check("no answer is not none", ran("/bin/sh", "exit 1"), "(not looked)");
    ::setenv("HOME", was_home.c_str(), 1);
    ::setenv("PATH", was_path.c_str(), 1);
    std::filesystem::remove_all(folder);
}

// exit in the code run in blit's session ends the run, not MATLAB: said in
// its place, but not in a text or a comment (a real Octave runs the function, if there is one).
static void exits() {
    const std::string helper(matlab_session_helper());
    const size_t from = helper.find("function out = exits_said(out)"), to = helper.find("\nend\n\n", from);
    check("the function", from != std::string::npos && to != std::string::npos ? "there" : "", "there");
    const char* octave = nullptr;
    for (const char* const p : {"/usr/bin/octave-cli", "/usr/local/bin/octave-cli", "/opt/homebrew/bin/octave-cli"})
        if (::access(p, X_OK) == 0) octave = p;
    std::string dir = temp_folder() + "/blit-exits-XXXXXX";
    if (!octave || from == std::string::npos || !::mkdtemp(dir.data())) return;
    folder = dir;
    written(folder + "/exits_said.m", helper.substr(from, to + 5 - from));
    written(folder + "/in.m", "exit\nx = 'exit'; y = \"a, exit(2)\"; % then exit\nif x', exit(3); end\nquit, disp('it''s; quit');\nz = a.'; exit;\nexiting = 1;");
    written(folder + "/says.m", "addpath('" + folder + "'); fputs(stdout, exits_said(fileread('" + folder + "/in.m')));");
    std::string out;
    if (std::FILE* f = ::popen((std::string(octave) + " --norc --quiet " + folder + "/says.m 2>/dev/null").c_str(), "r")) {
        char c[512];
        while (const size_t n = std::fread(c, 1, sizeof c, f)) out.append(c, n);
        ::pclose(f);
    }
    check("exits", out, "blit_session('exit', 0)\nx = 'exit'; y = \"a, exit(2)\"; % then exit\nif x', blit_session('exit', 3); end\nblit_session('exit', 0), disp('it''s; quit');\nz = a.'; blit_session('exit', 0);\nexiting = 1;");
    std::filesystem::remove_all(folder);
}

// A figure's name is worked out in one place: the pictures blit shows and
// the ones it exports are both called what it says.
static void titles() {
    const auto times = [](std::string_view in, std::string_view what) {
        size_t n = 0;
        for (size_t at = in.find(what); at != std::string_view::npos; at = in.find(what, at + 1)) ++n;
        return std::to_string(n);
    };
    const std::string_view helper = matlab_session_helper(), picture = matlab_picture_function();
    check("figure_title is with the pictures", times(picture, "function called = figure_title(f)"), "1");
    check("and in the session's helper once", times(helper, "function called = figure_title(f)"), "1");
    check("a group's title (sgtitle) is in it", times(picture, "subplottext") == "0" ? "no" : "yes", "yes");
    check("and nowhere else", times(helper, "subplottext"), times(picture, "subplottext"));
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
    report_places();
    prompts_in_output();
    which();
    exits();
    titles();
    section();
    cells();
    started();
    read_problems();
    if (!failed) std::printf("matlaboctave: all passed\n");
    return failed ? 1 : 0;
}
