// C, C++ and Lua cells of a note (src/editor/cellsplit.hpp, celltalk.hpp,
// nativekernel.hpp, luakernel.hpp): a cell's code taken apart, what is said
// between blit and their programs cut anywhere, and cells run one after
// another by each compiler and Lua there is here.
#include <signal.h>
#include <unistd.h>

#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "cellsplit.hpp"
#include "luakernel.hpp"
#include "nativekernel.hpp"
#include "process.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// ---------------------------------------------------------------- a cell's code taken apart

// Its items, each its kind and the names it makes.
static std::string items(const std::string& code, bool cpp = true) {
    static constexpr const char* kKinds[] = {"directive", "type", "function", "prototype", "variable", "binding", "other", "statement", "value"};
    std::string out;
    for (const CellItem& i : cell_split(code, cpp)) {
        out += (out.empty() ? "" : " | ") + std::string(kKinds[i.kind]);
        for (const std::string& n : i.names) out += " " + n;
        if (i.outside) out += " (outside)";
    }
    return out;
}

static void split() {
    check("a file's top", items("#include <a.h>\n#define N 3\nint x = 3, *p = &x, a[N] = {1, 2};\nint f(int a) { return a; }\nstruct P { int a; };\ntypedef int T;\nint g(int);"),
          "directive | directive N | variable x p a | function f | type P | type T | prototype g");
    check("what only a cell has", items("x += 1; f(x);\nfor (int i = 0; i < 3; ++i) { f(i); }\nx + 1"), "statement | value");
    check("a value is with no ; after it", items("x") + ", " + items("x;") + ", " + items("f(x) // so\n"), "value, statement, value");
    check("statements between variables", items("int a = 1;\na = 2;\nint b = a;\nb"), "variable a | statement | variable b | value");
    check("C++'s own", items("template <class T> T add(T a, T b) { return a + b; }\nusing V = std::vector<int>;\nnamespace n { int a; }\nauto [q, r] = p;\nstd::vector<std::map<int, int>> v{{1, 2}};\nauto f = [](int k) { return k; };"),
          "other add | other V | other | binding q r | variable v | variable f");
    check("a class with its functions outside it", items("class C { public: C(int n); int get() const; };\nC::C(int n) : n_(n) {}\nint C::get() const { return n_; }"), "type C | function | function get");
    check("what stands in no namespace", items("template <> struct std::hash<P> { int operator()(P) const { return 1; } };\nnamespace std { template <> struct less<P> {}; }"), "other (outside) | other (outside)");
    check("a type and variables of it", items("struct Q { int n; } q = {4}, *qp = &q;\nenum E { RED, GREEN = 5 };\ntypedef struct { int a; } P;", false), "type Q | variable q qp | type RED GREEN E | type P");
    check("pointers to functions and arrays", items("int (*fn)(int) = f;\nint (*row)[3];\nchar *names[] = {\"a;\", \"b}\"};", false), "variable fn | variable row | variable names");
    check("calls are not declarations", items("std::cout << x;\nstd::sort(v.begin(), v.end());\nputs(\"int x;\");"), "statement");
    check("an #if whole", items("#if 1\nint a;\n#else\nint b;\n#endif\nint c;"), "directive | variable c");
    check("strings and comments", items("const char* s = R\"x(int y; )\" })x\"; /* int z; */ // int w;\nchar c = '\"';"), "variable s | variable c");
    check("left open", items("int f() { return (1;\n").empty() ? "nothing" : "something", "something");
    check("nothing", items(" \n // only this\n"), "");
    check("words", [] {
        std::string s;
        for (const std::string& w : cell_words("P p = {1}; // not\n#define A b\n\"no\"")) s += w + " ";
        return s;
    }(), "P p define A b ");
    check("Lua's locals are the note's", lua_cell_code("local x, y = 1, 2\nlocal z\nlocal function f() local a = 1 end\nif x then local b end\nprint('local q')"),
          "      x, y = 1, 2\n      z = nil\n      function f() local a = 1 end\nif x then local b end\nprint('local q')");
}

// ---------------------------------------------------------------- what they say

static std::string said(const std::vector<CellTalk::Said>& all) {
    std::string out;
    bool text = false;
    for (const CellTalk::Said& s : all) {
        if (s.kind != CellTalk::Said::kText) text = false;
        switch (s.kind) {
            case CellTalk::Said::kReady: out += "ready(" + s.text + "," + std::to_string(s.pid) + ")"; break;
            case CellTalk::Said::kStart: out += " start" + std::to_string(s.cell); break;
            case CellTalk::Said::kText: out += text ? s.text : " text:" + s.text; text = true; break;
            case CellTalk::Said::kDone: out += " done" + std::to_string(s.cell) + "=" + std::to_string(s.status) + (s.error.empty() ? "" : "(" + s.error + ")"); break;
            case CellTalk::Said::kVariables: out += " vars" + std::to_string(s.cell) + " " + std::to_string(s.count) + ":" + s.text; break;
        }
    }
    return out;
}

static void talk() {
    const std::string m = "\x1eT0";
    const std::string bytes = "Lua 5.4\n77\n" + m + " 1 0\x1e" + "caf\xC3\xA9\n" + m + " 2 0\x1e" + "on" + m + "!\x1e" + "=Cell In[42]:3: bad" + m + " 3 1\x1e" + "x\x1fnumber\x1f\x1f" "3\x1d" + m + " 4 0\x1e";
    for (const size_t piece : {bytes.size(), size_t{1}, size_t{5}}) {
        LuaTalk t("T0");
        std::string asked = t.run(41, "a");
        asked += t.run(42, "b\n");
        asked += t.variables(9);
        check("asked", asked, "T0 run 2 1 41\naT0 run 3 2 42\nb\nT0 look 4 0 9\n");
        std::vector<CellTalk::Said> all;
        for (size_t at = 0; at < bytes.size(); at += piece)
            for (CellTalk::Said& s : t.heard(std::string_view(bytes).substr(at, piece))) all.push_back(std::move(s));
        check(std::to_string(piece) + " bytes at a time", said(all),
              "ready(Lua 5.4,77) start41 text:caf\xC3\xA9\n done41=0 start42 text:on done42=1(=Cell In[42], line 3: bad) vars9 1:name,type,shape,value\n\"x\",\"number\",\"\",\"3\"\n");
    }
    check("a compiler's places", cell_places("Cell In[7]:3:5: error: x\nCell In[7]: In f\nother.c:1:2"), "Cell In[7], line 3, column 5: error: x\nCell In[7]: In f\nother.c:1:2");
}

// ---------------------------------------------------------------- run

struct Program {
    Process p;
    std::unique_ptr<CellTalk> t;
    bool ok = false;
    std::string name;  // (what it says it is)
    i64 pid = 0;
    Program(std::unique_ptr<CellTalk> talk, const std::string& command) : t(std::move(talk)) {
        ProcessSpec s;
        s.argv = {"/bin/sh", "-c", command};
        s.in = s.out = s.err = Stdio::kPipe;
        s.session = true;
        ok = process_start(s, &p);
        if (!ok) return;
        write(asked(t->hello(), {}));
        for (const CellTalk::Said& r : until(CellTalk::Said::kReady)) name = r.text, pid = r.pid;
    }
    ~Program() {
        if (!ok) return;
        ::close(p.in), ::close(p.out), ::close(p.err);
        process_kill(p, SIGKILL);
        process_wait(p.pid);
    }
    void write(const std::string& line) const {
        for (size_t at = 0; at < line.size();) {
            const ssize_t k = ::write(p.in, line.data() + at, line.size() - at);
            if (k <= 0) return;
            at += static_cast<size_t>(k);
        }
    }
    std::vector<CellTalk::Said> until(CellTalk::Said::Kind kind) {
        std::vector<CellTalk::Said> all;
        char buf[4096];
        for (ssize_t k; (k = ::read(p.out, buf, sizeof buf)) > 0;) {
            heard.append(buf, static_cast<size_t>(k));
            for (CellTalk::Said& s : t->heard({buf, static_cast<size_t>(k)})) all.push_back(std::move(s));
            if (!all.empty() && all.back().kind == kind) return all;
        }
        return all;
    }
    // A cell run: what it printed, its status, and the first line of what is said of an error.
    std::string cell(const std::string& code, bool interrupted = false) {
        write(asked(t->run(++n_, code), code));
        if (interrupted) {
            ::usleep(4'000'000);  // (it is compiled first)
            ::kill(-p.pid, SIGINT);
        }
        std::string out;
        for (const CellTalk::Said& s : until(CellTalk::Said::kDone)) {
            if (s.kind == CellTalk::Said::kText) out += s.text;
            if (s.kind == CellTalk::Said::kDone) out += "=" + std::to_string(s.status) + (s.error.empty() ? "" : " " + s.error.substr(0, s.error.find('\n')));
        }
        return out;
    }
    // The blit that asked has gone: what it left for later runs without one
    // (each its own cell, one after another), and `next` reads all that was
    // asked and said since the program began, as it was kept (kernelkeep.hpp).
    std::string joined_again(std::unique_ptr<CellTalk> next, const std::vector<std::string>& later) {
        std::vector<CellTalk::Later> cells;
        for (const std::string& code : later) cells.push_back({++n_, code, {}, {}});
        t->later(&cells);
        for (const CellTalk::Later& c : cells) {
            notes.push_back({c.note, c.code, heard.size()});
            write(c.bytes);
            const std::string mark = t->done() + c.note.substr(0, c.note.find(' ')) + " ";
            char buf[4096];
            for (size_t at = std::string::npos; at == std::string::npos || heard.find(t->done().front(), at + 1) == std::string::npos; at = heard.find(mark)) {
                const ssize_t k = ::read(p.out, buf, sizeof buf);
                if (k <= 0) break;
                heard.append(buf, static_cast<size_t>(k));
            }
        }
        t = std::move(next);
        std::string out;
        for (size_t k = 0; k < notes.size(); ++k) {  // (each, then what was said until the next)
            t->recall(notes[k].note, notes[k].code);
            const size_t to = k + 1 < notes.size() ? notes[k + 1].after : heard.size();
            for (const CellTalk::Said& s : t->heard(std::string_view(heard).substr(notes[k].after, to - notes[k].after)))
                if (s.kind == CellTalk::Said::kDone) out += std::to_string(s.cell) + "=" + std::to_string(s.status) + " ";
        }
        t->recalled();
        return out;
    }
    std::string variables() {
        write(asked(t->variables(9), {}));
        const std::vector<CellTalk::Said> all = until(CellTalk::Said::kVariables);
        return all.empty() ? std::string() : all.back().text;
    }

private:
    const std::string& asked(const std::string& bytes, const std::string& code) {
        notes.push_back({t->note(), code, heard.size()});
        return bytes;
    }
    struct Note {
        std::string note, code;
        size_t after = 0;  // (as much had been said by then)
    };
    std::string heard;        // all it said,
    std::vector<Note> notes;  // and was asked
    u64 n_ = 0;
};

static bool there(const std::string& name) {
    ProcessSpec s;
    s.argv = {"/bin/sh", "-c", "command -v " + name};
    std::string out;
    return process_run(s, &out) == 0;
}

struct Step {
    std::string what, got, want;
};
static bool has(const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }
static std::string yes(bool b, const std::string& s) { return b ? "yes" : s; }

static std::vector<Step> cpp_cells(const std::string& cxx) {
    auto talk = std::make_unique<NativeTalk>("Tq7", true);
    const std::string command = "CXX=" + cxx + "; " + talk->command();
    Program p(std::move(talk), command);
    std::vector<Step> s;
    s.push_back({"it is ready", yes(!p.name.empty() && p.pid > 0, "no"), "yes"});
    s.push_back({"variables and a value", p.cell("#include <iostream>\n#include <vector>\n#include <string>\nusing namespace std;\nint x = 3;\nvector<int> v{1, 2, x};\nv"), "{1, 2, 3}\n=0"});
    s.push_back({"a function, statements, what was there", p.cell("int twice(int n) { return n * 2; }\nstruct P { int a, b; };\nP p{1, 2};\nauto [q, r] = p;\nfor (int i = 0; i < 2; ++i) cout << twice(i) << ' ';\nx += 5; v.push_back(x);"), "0 2 =0"});
    const std::string wrong = p.cell("int fine = 1;\nint undefined = nope + 1;");
    s.push_back({"an error, where it is", yes(has(wrong, "=1 ") && has(wrong, "Cell In["), wrong), "yes"});
    s.push_back({"what is beside it is not there", p.cell("fine").substr(0, 3), "=1 "});
    s.push_back({"joined by another blit, after two cells with none", p.joined_again(std::make_unique<NativeTalk>("Tq7", true), {"int left = twice(x);\nstruct R { int n = 6; };", "R z1; left += z1.n;"}), "1=0 2=0 3=1 4=1 5=0 6=0 "});
    s.push_back({"  which has all that was made", p.cell("int more = twice(left);\nmore + z1.n + p.a"), "51\n=0"});
    s.push_back({"another type of that name, and one made with the old one", p.cell("struct P { double z = 1.5; };\nP p3;\np3.z + p.a + twice(x) + q + r + v.back()"), "29.5\n=0"});
    s.push_back({"a crash takes back what the cell did", p.cell("x = 100;\nint* z = nullptr;\n*(volatile int*)z = 1;").substr(0, 4) + " " + p.cell("x"), "=139 8\n=0"});
    s.push_back({"nothing catches it", p.cell("#include <stdexcept>\nthrow std::runtime_error(\"bad thing\");"), "=1 std::runtime_error: bad thing"});
    s.push_back({"a template, a lambda, main() and what it returns", p.cell("template <class T> T add(T a, T b) { return a + b; }\nauto f = [](int k) { return k + x; };\nint main() { cout << add(f(1), 1) << endl; return 3; }"), "10\n=3"});
    s.push_back({"a function made anew", p.cell("static int twice(int n) { return n * 3; }\nstring s = \"h\\\"i\";\ntwice(2)"), "6\n=0"});
    s.push_back({"interrupted", p.cell("cout << \"on\" << endl;\nwhile (true) { x = x + 0; }", true), "on\n=130 interrupted"});
    s.push_back({"its variables", p.variables(), "name,type,shape,value\n\"x\",\"int\",\"\",\"8\"\n\"v\",\"std::vector<int>\",\"4\",\"{1, 2, 3, 8}\"\n\"p\",\"P\",\"\",\"<P>\"\n\"q\",\"int\",\"\",\"1\"\n\"r\",\"int\",\"\",\"2\"\n\"left\",\"int\",\"\",\"22\"\n\"z1\",\"R\",\"\",\"<R>\"\n\"more\",\"int\",\"\",\"44\"\n"
                                                 "\"p3\",\"P\",\"\",\"<P>\"\n\"s\",\"std::string\",\"3\",\"\"\"h\"\"i\"\"\"\n"});
    (void)p.cell("#include <map>\nmap<string, string> m;\nstring said = \"std::__1::pair<a,b >\";");
    const std::string more = p.variables();
    s.push_back({"a map's type as one writes it", yes(has(more, "\"m\",\"std::map<std::string, std::string>\""), more), "yes"});
    s.push_back({"a type in a string's value left as it is", yes(has(more, "std::__1::pair<a,b >"), more), "yes"});
    return s;
}

static std::vector<Step> c_cells(const std::string& cc) {
    auto talk = std::make_unique<NativeTalk>("Tq7", false);
    const std::string command = "CC=" + cc + "; " + talk->command();
    Program p(std::move(talk), command);
    std::vector<Step> s;
    s.push_back({"it is ready", yes(!p.name.empty() && p.pid > 0, "no"), "yes"});
    s.push_back({"variables and a value", p.cell("#include <math.h>\n#include <stdio.h>\nint x = 3;\ndouble y = 2;\nx + 1"), "4\n=0"});
    s.push_back({"a function and statements", p.cell("int twice(int n) { return n * 2; }\nfor (int i = 0; i < 2; ++i) printf(\"%d \", twice(i));\nx += 5; y = sqrt(y * 2);"), "0 2 =0"});
    s.push_back({"joined by another blit, after two cells with none", p.joined_again(std::make_unique<NativeTalk>("Tq7", false), {"int left = twice(x);", "left += 6;"}), "1=0 2=0 3=0 4=0 "});
    s.push_back({"  which has all that was made", p.cell("int more = twice(left);\nmore + x"), "52\n=0"});
    s.push_back({"types and what is made of them", p.cell("typedef struct { int a, b; } P;\nP p = {1, x};\nint a[] = {1, 2, 3};\nconst char *names[] = {\"a\", \"b\"};\nenum { RED, GREEN = 5 };\nint (*fn)(int) = twice;\np.b + a[1] + GREEN + fn(4)"), "23\n=0"});
    s.push_back({"another type of that name", p.cell("typedef struct { double z; } P;"), "=0"});
    const std::string old = p.cell("p.a");
    s.push_back({"what the old one made has gone", yes(has(old, "=1 "), old), "yes"});
    s.push_back({"a function made anew, the old one where it was given", p.cell("int twice(int n) { return n * 3; }\ntwice(2) * 100 + fn(2)"), "604\n=0"});
    s.push_back({"a crash takes back what the cell did", p.cell("x = 100;\nint *z = NULL;\n*(volatile int *)z = 1;").substr(0, 4) + " " + p.cell("x"), "=139 8\n=0"});
    s.push_back({"a function that gives nothing", p.cell("static void say(const char *s) { puts(s); }\nsay(names[1])"), "b\n=0"});
    s.push_back({"main()", p.cell("int main(int argc, char **argv) { printf(\"%d\\n\", argc); return x; }"), "1\n=8"});
    s.push_back({"its variables", p.variables(), "name,type,shape,value\n\"x\",\"int\",\"\",\"8\"\n\"y\",\"double\",\"\",\"2\"\n\"left\",\"int\",\"\",\"22\"\n\"more\",\"int\",\"\",\"44\"\n\"a\",\"int []\",\"3\",\"{1, 2, 3}\"\n\"names\",\"const char *[]\",\"2\",\"{a, b}\"\n" + [&] {
        const std::string v = p.variables();
        const size_t at = v.find("\"fn\"");
        return at == std::string::npos ? std::string() : v.substr(at);  // (an address)
    }()});
    return s;
}

static std::vector<Step> lua_cells(const std::string& lua) {
    auto talk = std::make_unique<LuaTalk>("Tq7");
    const std::string command = "LUA=" + lua + "; " + talk->command({});
    Program p(std::move(talk), command);
    std::vector<Step> s;
    s.push_back({"it is ready", yes(p.name.starts_with("Lua") && p.pid == p.p.pid, p.name), "yes"});
    s.push_back({"a local of one cell", p.cell("local x = 3\ny = {1, 2, a = 'b'}\nx + 1"), "4\n=0"});
    s.push_back({"is there in the next", p.cell("io.write('no line')\nlocal function f(n) return n * 2 end\nf(x), y"), "no line6\t{1, 2, a = \"b\"}\n=0"});
    s.push_back({"an error, where it is", p.cell("print('a')\nerror('bad')"), "a\n=1 Cell In[3], line 2: bad"});
    s.push_back({"joined by another blit, after two cells with none", p.joined_again(std::make_unique<LuaTalk>("Tq7"), {"local left = f(x)", "left = left + 1"}), "1=0 2=0 3=1 4=0 5=0 "});
    s.push_back({"  which has all that was made", p.cell("left"), "7\n=0"});
    s.push_back({"one of an earlier cell", p.cell("f(nil)").substr(0, 24), "=1 Cell In[2], line 2: a"});
    s.push_back({"it does not read", p.cell("x = = 3").substr(0, 24), "=1 Cell In[8], line 1: u"});
    s.push_back({"its input is empty", p.cell("io.read()"), "nil\n=0"});
    s.push_back({"its variables", p.variables().substr(0, 40), "name,type,shape,value\n\"f\",\"function\",\"\","});
    return s;
}

int main() {
    ::signal(SIGPIPE, SIG_IGN);
    split();
    talk();
    ::alarm(280);
    // (Each compiler's one after another, all of them at once.)
    std::vector<std::pair<std::string, std::future<std::vector<Step>>>> all;
    const auto each = [&](std::vector<std::string> names, std::vector<Step> (*run)(const std::string&)) {
        for (const std::string& n : names)
            if (there(n)) all.emplace_back(n, std::async(std::launch::async, run, n));
            else std::printf("%s: not here\n", n.c_str());
    };
#ifdef __APPLE__
    each({"clang++"}, cpp_cells), each({"clang"}, c_cells);
#else
    each({there("g++") ? "g++" : "g++-16", there("clang++") ? "clang++" : "clang++-22"}, cpp_cells);
    each({there("gcc") ? "gcc" : "gcc-16", there("clang") ? "clang" : "clang-22"}, c_cells);
#endif
    each({"lua", "luajit", "lua5.4"}, lua_cells);
    for (auto& [name, steps] : all)
        for (const Step& s : steps.get()) check(name + ": " + s.what, s.got, s.want);
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
