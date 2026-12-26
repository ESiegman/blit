// Live values in MATLAB and Octave (matlive.cpp): what is read in a file,
// the calls put into its copy, and what they wrote down as the text beside
// each line; then runs (matliverun.cpp) in a real Octave, where there is
// one: the values, a run stopped within a second, and no file changed.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <unistd.h>

#include "confine.hpp"
#include "matlive.hpp"
#include "matliverun.hpp"
#include "slowdown.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string functions(const char* text) {
    const MatliveFile f = matlive_read(text);
    std::string out = f.classdef ? "class" : f.script ? "script" : "";
    for (const MatliveFunction& x : f.functions) {
        out += (out.empty() ? "" : " | ") + x.name + " " + std::to_string(x.line + 1) + "-" + std::to_string(x.last + 1) + (x.takes ? " takes" : "");
        for (const std::string& o : x.outs) out += " " + o;
    }
    return out;
}

static MatlivePlan plan(const std::string& text, bool octave = false, const std::string& function = {}, const std::string& example = {}) {
    return matlive_plan(text, {"/p/fit.m", "copy", function, example, octave});
}

static std::string says(const MatliveValues& v) {
    std::string out;
    for (const auto& [line, said] : v.values) out += std::to_string(line + 1) + ": " + said + "\n";
    if (!v.error.empty()) out += "! " + std::to_string(v.error_line + 1) + ": " + v.error + (v.slow ? " [slow]" : "") + (v.parse ? " [parse]" : "") + "\n";
    return out;
}

static void reading() {
    check("a script and its functions", functions("x = 1;\ny = f(x);\nfunction r = f(a)\n  r = a;\nend\nfunction g\nend\n"), "script | f 3-5 takes r | g 6-7");
    check("functions with no end", functions("function [a, b] = f(x)\nif x, a = 1; end\nb = 2;\nfunction g()\ny = [1 2\n3 4];\n"), "f 1-3 takes a b | g 4-6");
    check("one nested is its function's", functions("function f(x)\n  function g()\n  end\ng();\nend\nfunction h\nend\n"), "f 1-5 takes | h 6-7");
    check("Octave's ends, and words in strings and comments", functions("function f (x)\n  # function no\n  y = \"a \\\" end\";\n  if (x) y = 2; endif\nendfunction\n%{\nfunction no\n%}\nf (1)\n"), "script | f 1-5 takes");
    check("a class", functions("% it\nclassdef Shape\nmethods\nfunction a(o)\nend\nend\nend\n"), "class");
    const MatliveFile f = matlive_read("function f\nend\n\nfunction g\nx = 1;\nend\n");
    check("the function at a line", std::string(matlive_function_at(f, 4)->name) + (matlive_function_at(f, 2) ? " some" : " none"), "g none");
    check("only Octave's", std::string(matlive_octave_only("x = 1; # it\n") ? "1" : "0") + (matlive_octave_only("x += 1\n") ? "1" : "0") + (matlive_octave_only("if a\nendif\n") ? "1" : "0") +
                               (matlive_octave_only("x = '#'; y = x == 1; % #\nif x, end\n") ? "1" : "0"), "1110");
}

static void putting() {
    check("a statement's value, in place of its end", plan("x = 1, y = x;  % c\n").code, "blit_live(-1);x = 1;blit_live(1,'x',x); y = x;blit_live(2,'y',y);  % c\n");
    check("a loop's, counted and told after it", plan("for i = 1:3\n  s(i) = i;\nend\n").code,
          "blit_live(-1);blit_n1=0;blit_n2=0;for i = 1:3;blit_n1=blit_n1+1;if blit_n1<9||~mod(blit_n1,1000),blit_live(1,'i',i);end;\n"
          "  s(i) = i;blit_n2=blit_n2+1;if blit_n2<9,blit_live(2,'s(i)',s(i));end;\nend;blit_live('more',1,blit_n1,2,blit_n2);\n");
    std::string parts;
    for (const char* s : {"s.y(k + 1, :) = 1", "c{k} += 2", "y(end+1) = k", "y(k) = []", "y(f(k)) = 1", "y(k).a = 1", "k(k) = 2", "y = k"}) {
        const std::string code = plan(std::string("for k = 1:3\n") + s + "\nend\n").code, from = code.substr(code.find("blit_live(2,") + 12);
        parts += from.substr(0, from.find(");end")) + " | ";
    }
    check("in a loop the part a pass sets, where asking again says it", parts, "'s.y(k + 1, :)',s.y(k + 1, :) | 'c{k}',c{k} | 'y',y | 'y',y | 'y',y | 'y',y | 'k',k | 'y',y | ");
    check("several at once, fields, indexes; none skipped", plan("[a, ~, b(2, 1).c] = f(1);\ns.fit.x(3) = 2;\nc{2} = 'a = 1';\n").code,
          "blit_live(-1);[a, ~, b(2, 1).c] = f(1);blit_live(1,'a',a,'b',b);\nblit_live(-2);s.fit.x(3) = 2;blit_live(2,'s.fit.x',s.fit.x);\nblit_live(-3);c{2} = 'a = 1';blit_live(3,'c',c);\n");
    check("no value of a command, a branch, a comparison's =", plan("hold on\nif a == 1, close all, end\nglobal g\n").code, "blit_live(-1);hold on\nblit_live(-2);if a == 1, close all, end\nblit_live(-3);global g\n");
    check("a statement over lines", plan("A = [1 2\n     3 4];\ny = 1 + ...\n  2\n").code, "blit_live(-1);A = [1 2\n     3 4];blit_live(1,'A',A);\nblit_live(-3);y = 1 + ...\n  2;blit_live(2,'y',y);\n");
    check("parfor on no workers", plan("parfor (i = 1:3, 4)\nend\n").code.substr(14, 24), "blit_n1=0;for (i = 1:3);");
    check("the file's name, not the copy's", plan("a = mfilename;\nb = mfilename('fullpath');\n").code, "blit_live(-1);a = 'fit';blit_live(1,'a',a);\nblit_live(-2);b = '/p/fit';blit_live(2,'b',b);\n");
    check("nothing before an arguments block", plan("function f(a)\n  arguments\n    a (1,1) double\n  end\nend\n", false, "f", "f(1);").code,
          "function copy()\nblit_live(-1);f(1);\nend\nfunction f(a)\n  arguments\n    a (1,1) double\n  end;if exist('a','var'),blit_live(1,'a',a);end;\nend\n");
    check("a function called, as its functions end", plan("function [a, b] = f(x)\na = x; b = 1;\n", false, "f", "f(2)").code,
          "function copy()\nblit_live(-1);[blit_o1,blit_o2]=f(2);blit_live(4,'a',blit_o1,'b',blit_o2);\n\n"
          "function [a, b] = f(x);if exist('x','var'),blit_live(1,'x',x);end;\nblit_live(-2);a = x;blit_live(2,'a',a); b = 1;blit_live(3,'b',b);\n");
    const MatlivePlan o = plan("x = f(1);\nfunction r = f(a)\nr = a;\nend\n", true);
    std::string from;
    for (const i32 l : o.from) from += std::to_string(l) + " ";
    check("Octave: a script's functions before what calls them", from, "-1 1 2 3 0 ");
    check("Octave: a clear that would take those too", plan("clear all\n", true).code + plan("clear -f;\n", true).code + plan("clear all\n").code,
          "blit_live(-1);clear -global;clear -variables\nblit_live(-1);clear blit_none;\nblit_live(-1);clear all\n");
    std::string names;
    for (const std::string& n : plan("y = data.x + k * sin(2); % z\n").names) names += n + " ";
    check("the names it uses", names, "data k sin y ");
}

static void saying() {
    const MatlivePlan p = plan("n = 2;\nfor i = 1:9\n  if i > 1, a = i; else, a = 0; end, b = a;\nend\n");
    std::string r = "a 1\nv 1 n=2\na 2\n";
    for (int i = 1; i <= 8; ++i) r += "v 2 i=" + std::to_string(i) + "\nv " + (i > 1 ? "3" : "4") + " a=" + std::to_string(i > 1 ? i : 0) + "\nv 5 b=" + std::to_string(i > 1 ? i : 0) + "\n";
    check("one column for each pass", says(matlive_values(p, r + "m 2 9\nd\n")),
          "1: n=2\n2: i=1 │ i=2 │ i=3 │ i=4 │ i=5 │ i=6 │ i=7 │ i=8 │ +1 more\n"
          "3: a=0, b=0 │ a=2, b=2 │ a=3, b=3 │ a=4, b=4 │ a=5, b=5 │ a=6, b=6 │ a=7, b=7 │ a=8, b=8\n");
    check("an error at its line", says(matlive_values(p, "a 1\nv 1 n=2\ne 3 Undefined 'q'.\x1f\x1f  (more)\nd\n")), "1: n=2\n! 3: Undefined 'q'. (more)\n");
    check("stopped by itself", says(matlive_values(p, "a 1\nv 1 n=2\na 2\ns 3\nd\n")), "1: n=2\n! 3: stopped: it had run for a second [slow]\n");
    check("and from outside: where it was", says(matlive_values(p, "a 1\nv 1 n=2\na 2\n")), "1: n=2\n! 2: stopped: it had run for a second [slow]\n");
    check("it ended the program", says(matlive_values(p, "a 1\nv 1 n=2\n", true)), "1: n=2\n! 1: the program ended here\n");
    check("not run at all: MATLAB's words", says(matlive_values(p, "e 0 Error: File: copy.m Line: 3 Column: 7\x1fInvalid expression.\nd\n")), "! 3: Invalid expression. [parse]\n");
    check("Octave's", says(matlive_values(p, "e 0 parse error near line 3 of file /t/copy.m\x1f\x1f  syntax error\x1f\x1f>>> x = = 1\x1f         ^\nd\n")), "! 3: syntax error [parse]\n");
    const MatlivePlan f = plan("function r = f(n)\nr = n;\n", false, "f", "f(1)");
    check("what a function is given and gives back", says(matlive_values(f, "a 1\nv 1 n=1\na 2\nv 2 r=1\nv 3 r=1\nd\n")), "1: n=1 ↦ r=1\n2: r=1\n");
    check("a long value cut", says(matlive_values(plan("s = 1;\n"), "v 1 s='" + std::string(60, 'x') + "'\nd\n")), "1: s='" + std::string(47, 'x') + "…\n");
}

// ---------------------------------------------------------------- run

static std::string slurp(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static void confined(const std::string& self, const std::string& dir) {
    namespace fs = std::filesystem;
    fs::create_directories(dir + "/ok");
    std::ofstream(dir + "/kept") << "as it was\n";
    const std::string script =
        "echo in >ok/new; echo no >made; echo no >kept; echo no >>kept; rm kept; mv kept ok/kept; ln kept ok/linked; mkdir sub; chmod 600 kept; echo gone >/dev/null; echo said";
    ProcessSpec spec;
    spec.argv = confined_argv(self, {dir + "/ok"}, {"/bin/sh", "-c", script});
    spec.cwd = dir;
    std::string out;
    fs::permissions(dir + "/kept", static_cast<fs::perms>(0644));
    const int rc = process_run(spec, &out, 20000);
    check("a program confined runs", out + std::to_string(rc), "said\n0");
    std::string left;
    for (const char* f : {"ok/new", "ok/kept", "ok/linked", "made", "sub"}) left += fs::exists(dir + "/" + f) ? std::string(f) + " " : "";
    check("writes in its folder, and nowhere else", left + slurp(dir + "/kept"), "ok/new as it was\n");
    check("a file's mode with it", std::to_string(static_cast<int>(fs::status(dir + "/kept").permissions())), std::to_string(0644));
}

// What MATLAB draws with asks the Mac for the temporary folder, whatever
// $TMPDIR says: names that begin as given are its to write there, no others.
static void temporary(const std::string& self, const std::string& dir) {
#ifdef __APPLE__
    char system[1024];
    if (const size_t n = ::confstr(_CS_DARWIN_USER_TEMP_DIR, system, sizeof system); !n || n > sizeof system) return;
    const std::string mine = ".blit-matlive-" + std::to_string(::getpid()) + ".", at = std::string(system) + "/" + mine;
    ProcessSpec spec;
    spec.argv = confined_argv(self, {dir + "/ok"}, {"/bin/sh", "-c", "mkdir \"$0a\" && echo in >\"$0a/b\"; echo no >\"$1\"; cat \"$0a/b\"", at, std::string(system) + "/x" + mine}, {mine});
    std::string out;
    (void)process_run(spec, &out, 20000);
    check("the temporary files it is given", out, "in\n");
    check("and no others", std::filesystem::exists(std::string(system) + "/x" + mine) ? "written" : "kept", "kept");
    std::filesystem::remove_all(at + "a");
    const auto& engines = matlive_engines();
    check("MATLAB's figures", engines.at(0).temporary.empty() ? "" : engines[0].temporary[0], ".org.cef.MATLABWindow.helper.");
#else
    (void)self, (void)dir;
#endif
}

static std::string ran(MatliveRunner& r, const std::string& path, const std::string& text, const std::string& name, const std::string& function = {}, const std::string& example = {}) {
    const MatlivePlan p = matlive_plan(text, {path, name, function, example, true});
    const MatliveSaid s = r.run({name, p.code, path, {}, {}}, {});
    return s.why.empty() ? says(matlive_values(p, s.record, s.gone)) : "not run: " + s.why;
}

static void octave(const std::string& self, const std::string& dir) {
    MatliveProgram octave;
    for (const MatliveProgram& p : matlive_programs())
        if (p.engine->octave) octave = p;
    if (!octave.engine) return void(std::printf("skipped: no Octave here\n"));
    namespace fs = std::filesystem;
    fs::create_directories(dir + "/p/private");
    std::ofstream(dir + "/p/private/twice.m") << "function r = twice(x)\nr = 2 * x;\nend\n";
    std::ofstream(dir + "/p/bad.m") << "function bad()\nerror('from bad');\nend\n";
    const std::string at = dir + "/p/fit.m";
    MatliveRunner r(octave, dir + "/live", dir + "/p", self);
    check("a script",
          ran(r, at, "clear all; close all\nx = linspace(0, 1, 100);\ns.a = 'it''s'; t = x > 0.5;\nfor k = 1:9\n  z(k) = twice(k);\nend\nm = [1 2; 3 4.5]\nmean(m(:))\nx(200) = NaN;\nw = sq(int8(3));\nfunction r = sq(a)\n  r = a * a;\nend\n", "c1"),
          "2: x=1x100 double 0..1\n3: s.a='it's', t=1x100 logical, 50 true\n4: k=1 │ k=2 │ k=3 │ k=4 │ k=5 │ k=6 │ k=7 │ k=8 │ +1 more\n"
          "5: z(k)=2 │ z(k)=4 │ z(k)=6 │ z(k)=8 │ z(k)=10 │ z(k)=12 │ z(k)=14 │ z(k)=16 │ +1 more\n"
          "7: m=[1 2; 3 4.5]\n8: ans=2.625\n9: x=1x200 double 0..1, 1 NaN\n10: w=int8(9)\n11: a=int8(3)\n12: r=int8(9)\n");
    check("a function on its example", ran(r, at, "function [t, n] = fit(xs, k)\nt = 0;\nfor x = xs\n  t += x;\nend\nn = numel(xs);\n", "c2", "fit", "fit([1 2 3])"),
          "1: xs=[1 2 3] ↦ t=6, n=3\n2: t=0\n3: x=1 │ x=2 │ x=3\n4: t=1 │ t=3 │ t=6\n6: n=3\n");
    check("an error in another file, at the line that called it", ran(r, at, "a = 1;\nbad();\nb = 2;\n", "c3"), "1: a=1\n! 2: from bad (bad.m:2)\n");
    check("not finished", ran(r, at, "a = 1;\nif a\n  b = 2;\n", "c4"), "! 3: syntax error at the end of the file (an end is missing) [parse]\n");
    // Nothing of one run is left for the next: no variable, no global, no random number.
    const std::string left = "global g\nif isempty(g), g = 1; else, g = 2; end\nq = exist('a', 'var');\nn = rand();\n";
    check("each run is on its own", ran(r, at, left, "c5") == ran(r, at, left, "c6") ? "the same" : "not", "the same");
    // Slow: stopped by the copy itself, in a call that never comes back, and
    // in a loop with nothing to say; the next runs all the same.
    for (const auto& [what, text, want] : {std::tuple{"a slow loop", "a = 1;\nwhile true\n  a = a + 1;\nend\nb = 2;\n", "! 3: stopped: it had run for a second [slow]\n"},
                                           {"a call that takes long", "a = 1;\nsystem('sleep 20');\nb = 2;\n", "! 2: stopped: it had run for a second [slow]\n"},
                                           {"a loop that says nothing", "a = 1;\nwhile true, end\n", "! 2: stopped: it had run for a second [slow]\n"}}) {
        std::string why;
        if (!r.ready({}, &why)) check(what, why, "ready");
        const i64 from = process_now_ms();
        const std::string got = ran(r, at, text, "s" + std::to_string(from));
        const i64 took = process_now_ms() - from;
        check(what, got.substr(got.find('!') == std::string::npos ? 0 : got.find('!')), want);
        // (A second for the code; the rest is a loaded machine's.)
        if (took > 3000 * kSlowdown) std::printf("FAIL %s: back after %lld ms\n", what, static_cast<long long>(took)), ++failed;
    }
    check("exit", ran(r, at, "a = 1;\nexit\n", "c7"), "1: a=1\n! 2: the program ended here\n");
    check("no file made or changed", ran(r, at, "f = fopen('new.txt', 'w');\ng = fopen('bad.m', 'a');\n[st, ~] = unlink('bad.m');\ns = system('echo no > made.txt 2>/dev/null') != 0;\n", "c8") +
                                         (fs::exists(dir + "/p/new.txt") || fs::exists(dir + "/p/made.txt") ? "made" : "none") + (slurp(dir + "/p/bad.m").starts_with("function bad()") ? " kept" : " changed"),
          "1: f=-1\n2: g=-1\n3: st=-1\n4: s=true\nnone kept");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--confined") return confined_main(argc, argv);
    reading();
    putting();
    saying();
    std::error_code ec;
    const std::string self = std::filesystem::absolute(argv[0]).string(), dir = std::filesystem::temp_directory_path(ec).string() + "/blit-matlive-" + std::to_string(::getpid());
    std::filesystem::create_directories(dir);
    confined(self, dir);
    temporary(self, dir);
    octave(self, dir);
    std::filesystem::remove_all(dir, ec);
    if (!failed) std::printf("matlive: ok\n");
    return failed ? 1 : 0;
}
