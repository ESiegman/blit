// What a compiler made of a C++ file, read from its object: coroutines'
// frames (src/editor/coroframe.hpp), virtual tables (vtables.hpp), what
// exceptions add (excost.hpp), and the command and the tables blit makes of
// them (cxxobject.hpp). The objects are GCC's and clang's of one program for
// x86-64, AArch64, RISC-V, Arm and a Mac (tests/cxxlayout/make.sh), and the
// sizes are held against what the linked programs said when they were run.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "coroframe.hpp"
#include "cxxobject.hpp"
#include "debuginfo.hpp"
#include "excost.hpp"
#include "fsio.hpp"
#include "objcode.hpp"
#include "strutil.hpp"
#include "vtables.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:  " + got + "\nwant: " + want); }
void same(const std::string& what, u64 got, u64 want) { same(what, std::to_string(got), std::to_string(want)); }

std::string bytes_of(const std::string& name) {
    std::string b, why;
    check("read " + name, fs_read_whole(dir + "/" + name, &b, &why, u64{64} << 20, {}), why);
    return b;
}
std::shared_ptr<const BinFile> object(std::string bytes, const std::string& name = "x.o") {
    std::string why;
    auto f = bin_read({"", name, std::make_shared<const std::string>(std::move(bytes)), {}}, &why);
    return f;
}

// What the linked programs said, "gcc-x86-64 104 vtable for ui::Dot" by its
// name and what it is of. (GCC keeps what is seldom run apart, under the same
// name: both are the function.)
std::map<std::string, u64> sizes() {
    std::map<std::string, u64> out;
    std::map<std::string, int> frames;
    const std::string text = bytes_of("sizes.txt");
    for (const std::string_view l : str_split(text, '\n')) {
        const size_t a = l.find(' '), b = l.find(' ', a + 1);
        if (b == std::string_view::npos) continue;
        const std::string name(l.substr(0, a)), one(l.substr(a + 1, b - a - 1)), rest(l.substr(b + 1));
        if (one == "frame") out[name + (frames[name]++ ? " once" : " serve")] = std::strtoull(rest.c_str(), nullptr, 10);
        else out[name + " " + rest] += std::strtoull(one.c_str(), nullptr, 10);
    }
    return out;
}

// A table's row by its first cells, its cells kept with a | between.
std::string row(const CxxTable& t, const std::string& start) {
    for (const std::string_view l : str_split(t.tsv, '\n')) {
        std::string s(l);
        std::ranges::replace(s, '\t', '|');
        if (s.starts_with(start + "|")) return s;
    }
    return "(no row " + start + ")\n" + t.tsv;
}
// The one whose cell of a column is a word.
std::string row_of(const CxxTable& t, size_t column, const std::string& word) {
    for (const std::string_view l : str_split(t.tsv, '\n')) {
        const auto cells = str_split(l, '\t');
        if (column >= cells.size() || cells[column] != word) continue;
        std::string s(l);
        std::ranges::replace(s, '\t', '|');
        return s;
    }
    return "(no " + word + ")\n" + t.tsv;
}

struct Kind {
    std::string name;
    bool gcc = false, runs = false;
};
const std::vector<Kind> kKinds = {{"gcc-x86-64", true, true}, {"gcc-riscv", true, true}, {"gcc-arm", true, false}, {"clang-x86-64", false, true}, {"clang-aarch64", false, true}, {"clang-mac", false, false}};

CxxShown shown(const Kind& k, CxxLayout what, const std::string& type, u32 line, bool stays = true) {
    CxxAsk ask;
    ask.what = what, ask.source = ask.file = "sample.cpp", ask.type = type;
    CxxObject o;
    o.bytes = bytes_of(k.name + (!type.empty() ? "-tables.o" : ".o"));
    o.listing = bytes_of(k.name + ".list");
    o.text = bytes_of("sample.cpp");
    o.plain_unwinds = stays;
    return cxx_layout(ask, std::move(o), line, {});
}

// The section names' sizes added up: those of an exceptions' table, of the unwinder's.
u64 section_bytes(const BinFile& f, std::initializer_list<std::string_view> starts) {
    u64 n = 0;
    for (const BinSection& s : f.sections)
        if (std::ranges::any_of(starts, [&](std::string_view w) { return s.name.starts_with(w); })) n += s.size;
    return n;
}

void test_frames(const Kind& k, const std::map<std::string, u64>& said) {
    const auto f = object(bytes_of(k.name + ".o"));
    std::string why;
    const auto info = f ? DebugInfo::read(f, {}, &why) : nullptr;
    check(k.name + " is read", info != nullptr, why);
    if (!info) return;
    const std::vector<CoroFrame> all = coro_frames(*f, *info, ObjectCode::read(*f, bytes_of(k.name + ".list")), bytes_of("sample.cpp"), "sample.cpp");
    same(k.name + ": its coroutines", all.size(), 2);
    for (const CoroFrame& c : all) {
        const bool serve = c.name == "net::Server::serve(Wait const&, int)";
        check(k.name + ": a coroutine's name", serve || c.name == "once(int)", c.name);
        const std::string what = k.name + (serve ? " serve" : " once");
        if (k.runs) same(what + ": the size it asked for as it ran", c.size, said.at(what));
        same(what + ": its lines", std::to_string(c.line) + "-" + std::to_string(c.last_line), serve ? "8-18" : "25-30");
        same(what + ": where it can stop", c.suspends, serve ? 2 : 1);
        // (Every byte of it is of one thing.)
        u64 at = 0;
        for (const CoroItem& x : c.items) {
            same(what + ": what is at " + std::to_string(at), x.at, at);
            at = x.at + x.size;
            check(what + ": every piece says why", !x.why.empty(), std::to_string(x.at));
        }
        same(what + ": they are all of it", at, c.size);
    }
    const CxxTable once = shown(k, CxxLayout::kFrames, "", 27).table;
    check(k.name + ": the cursor's own", once.title == "Frame: once(int)", once.title);
    if (k.name != "clang-mac") check(k.name + ": a variable used after", row_of(once, 3, "kept").ends_with("|8|variable|kept|double|used on line 29, after the co_await on line 28|26"), row_of(once, 3, "kept"));
    check(k.name + ": what it waits on", row_of(once, 4, "Wait").ends_with("|awaiter||Wait|what the co_await on line 28 waits on: Wait{n}|28"), row_of(once, 4, "Wait"));
    check(k.name + ": the promise", row_of(once, 2, "promise").ends_with("|4|promise||Task::promise_type|the promise: what its caller and it talk through|"), row_of(once, 2, "promise"));
    const CxxShown list = shown(k, CxxLayout::kFrames, "", 1);
    same(k.name + ": the list's own tables", list.each.size(), 2);
    check(k.name + ": the list", list.table.title == "Coroutine frames: sample.cpp" && list.table.said.starts_with("2 coroutines, "), list.table.title + "\n" + list.table.said);
    if (k.name == "clang-aarch64" || k.name == "clang-mac") return;  // (optimized by clang: few names are left)
    const CxxTable serve = shown(k, CxxLayout::kFrames, "", 14).table;
    const std::vector<std::pair<std::string, std::string>> rows = {
        {"count", "|4|parameter|count|int|a parameter: copied in, as its caller may be gone when it is resumed; used on line 12 when the loop on line 12 comes round, after the co_await on line 14|8"},
        {"first", "|parameter|first|const Wait &|a parameter by reference: only its address is kept, so what it refers to has to outlive the coroutine; used on line 17, after the co_await on line 14|8"},
        {"buffer", "|64|variable|buffer|char[64]|used on line 15, after the co_await on line 14|9"},
        {"asked", "|4|variable|asked|int|not named after the co_await on line 14: there only to be destroyed, or for a debugger|10"},
        {"i", "|4|variable|i|int|used on line 15, after the co_await on line 14|12"},
    };
    for (const auto& [name, end] : rows) check(k.name + ": " + name, row_of(serve, 3, name).ends_with(end), row_of(serve, 3, name));
    if (k.gcc) check(k.name + ": the object it is called on", row_of(serve, 3, "this").find("|the object it was called on: only its address is kept, so that has to outlive it|8") != std::string::npos, row_of(serve, 3, "this"));
    if (k.gcc) check(k.name + ": what a co_yield waits on", serve.tsv.find("what the co_yield on line 15 waits on: buffer[i] + static_cast<int>(got)\t15") != std::string::npos, serve.tsv);
}

void test_tables(const Kind& k, const std::map<std::string, u64>& said, std::map<bool, std::string>* first) {
    const CxxTable dot = shown(k, CxxLayout::kTables, "ui::Dot", 1).table, circle = shown(k, CxxLayout::kTables, "ui::Circle", 1).table;
    if (k.runs) {
        const auto size = [&](const CxxTable& t, const std::string& name) { check(k.name + ": " + name + "'s size as linked", t.said.find(" virtual tables, " + std::to_string(said.at(k.name + " vtable for " + name)) + " bytes, ") != std::string::npos, t.said); };
        size(dot, "ui::Dot"), size(circle, "ui::Circle");
    }
    const bool wide = k.name != "gcc-arm";
    same(k.name + ": Dot", dot.said, std::string("ui::Dot: 3 virtual tables, ") + (wide ? "168" : "84") + " bytes, 12 slots, 10 its own, and " + (wide ? "32" : "16") + " bytes to build one with. An object has 3 pointers to them in its " + (wide ? "48" : "24") + " bytes");
    same(k.name + ": Circle, of which the file makes none", circle.said, std::string("ui::Circle: 2 virtual tables, ") + (wide ? "104" : "52") + " bytes, 9 slots, 8 its own. An object has 2 pointers to them in its " + (wide ? "40" : "24") + " bytes");
    // Every compiler lays them out alike, and what is said of each word is the same.
    const auto [it, fresh] = first->try_emplace(wide, dot.tsv + circle.tsv);
    if (!fresh) same(k.name + ": as the other compilers'", dot.tsv + circle.tsv, it->second);
    if (!wide) return;
    for (const char* want : {"24|0|ui::Base::two()|inherited|ui::Base||61", "40|2|ui::Dot::~Dot() and delete|overrides|ui::Base||", "48|3|ui::Dot::area() const|new|ui::Dot||72",
                             "0||how far on the virtual base ui::Saved is: 32||||", "64||table of ui::Shape, 16 bytes into the object: the object starts at -16||||",
                             "96|2|ui::Dot::area() const|overrides|ui::Shape|this \xE2\x88\x92 16|72", "144|0|ui::Dot::save()|overrides|ui::Saved|this + the distance the table has 24 bytes back|73"})
        same(k.name + ": a word of Dot's", row(dot, std::string(want).substr(0, std::string(want).find('|'))), want);
    for (const char* want : {"24|1|ui::Circle::~Circle() and delete|overrides|ui::Shape||65", "40|3|ui::Shape::name() const|inherited|ui::Shape||52", "56|5|ui::Circle::spin()|new|ui::Circle||68",
                             "80|0|ui::Circle::save()|overrides|ui::Saved|this \xE2\x88\x92 16|67"})
        same(k.name + ": a word of Circle's", row(circle, std::string(want).substr(0, std::string(want).find('|'))), want);
}

void test_exceptions(const Kind& k, const std::map<std::string, u64>& said) {
    const auto f = object(bytes_of(k.name + ".o"));
    std::string why;
    const auto info = f ? DebugInfo::read(f, {}, &why) : nullptr;
    if (!info) return check(k.name + " is read", false, why);
    const ExceptionCost all = exception_cost(*f, ObjectCode::read(*f, bytes_of(k.name + ".list")), info.get());
    u64 table = 0, unwind = all.shared;
    std::map<std::string, const FunctionCost*> named;
    for (const FunctionCost& c : all.functions) table += c.table, unwind += c.unwind, named[c.name] = &c;
    // (What the object has of each, all of it given to a function. Arm keeps a function's table in its unwinding's section.)
    if (k.name == "gcc-arm") {
        same(k.name + ": its tables and its unwinding", table + unwind, section_bytes(*f, {".ARM.ex"}));
    } else {
        const u64 whole = section_bytes(*f, {".gcc_except_table", "__TEXT,__gcc_except_tab"});
        check(k.name + ": its tables", table <= whole && table + 16 > whole, std::to_string(table) + " of " + std::to_string(whole));
        if (k.name != "clang-mac") same(k.name + ": its unwinding", unwind, section_bytes(*f, {".eh_frame"}));
    }
    for (const char* name : {"caught(int)", "locked(int)", "check(int)", "quiet(int)", "plain(int)"}) {
        check(k.name + ": there is " + name, named.contains(name));
        if (!named.contains(name)) return;
        // (RISC-V's linker makes code shorter.)
        if (k.runs && k.name != "gcc-riscv") same(k.name + ": the code of " + name + " as linked", named[name]->code, said.at(k.name + " " + name));
    }
    const FunctionCost &caught = *named["caught(int)"], &locked = *named["locked(int)"], &thrown = *named["check(int)"], &quiet = *named["quiet(int)"], &plain = *named["plain(int)"];
    const std::string words = exception_words(caught);
    check(k.name + ": what is caught", words.starts_with("catches Err and everything (lines 46") && words.ends_with("; destroys Lock on the way"), words);
    same(k.name + ": what is destroyed", exception_words(locked), "destroys Lock on the way");
    same(k.name + ": what is thrown", exception_words(thrown), "throws Err");
    same(k.name + ": what noexcept does", exception_words(quiet), "an exception that would leave it ends the program");
    same(k.name + ": a plain function", plain.landing + plain.throwing + plain.table, 0);
    check(k.name + ": the handlers are most of caught, not all", caught.landing > caught.code / 2 && caught.landing < caught.code, std::to_string(caught.landing) + " of " + std::to_string(caught.code));
    check(k.name + ": locked's is its destructor and going on", locked.landing && locked.landing < locked.code / 2 && locked.table, std::to_string(locked.landing));
    check(k.name + ": check has no table", thrown.throwing && !thrown.table && !thrown.landing, std::to_string(thrown.table));
    const CxxTable t = shown(k, CxxLayout::kExceptions, "", 1).table;
    check(k.name + ": the most first", t.tsv.find("\ncaught(int)\t") < t.tsv.find("\nlocked(int)\t") && t.tsv.find("\nlocked(int)\t") < t.tsv.find("\nplain(int)\t"), t.tsv);
    check(k.name + ": a coroutine's body is its own", t.tsv.find("\nonce(int), its body\t") != std::string::npos && t.tsv.find("everything, for its promise's unhandled_exception") != std::string::npos, t.tsv);
    check(k.name + ": what is there anyway is not added", t.said.find(" of unwinding entries are there without them too") != std::string::npos, t.said);
    const CxxTable bare = shown(k, CxxLayout::kExceptions, "", 1, false).table;
    check(k.name + ": where it is not, it is", bare.said.find("without them") == std::string::npos && row(bare, "plain(int)") == "plain(int)|" + std::to_string(plain.unwind) + "||||" + std::to_string(plain.unwind) + "|" + std::to_string(plain.code) + "||sample.cpp:37", bare.said + "\n" + row(bare, "plain(int)"));
}

// The numbers of one, counted by hand in gcc-x86-64.list and clang-aarch64.list.
void test_by_hand() {
    const auto cells = [](const std::string& name, const std::string& f) { return row(shown({name}, CxxLayout::kExceptions, "", 1).table, f); };
    same("GCC's locked", cells("gcc-x86-64", "locked(int)"), "locked(int)|50|30||20|68|78|destroys Lock on the way|sample.cpp:38");
    same("clang's locked", cells("clang-aarch64", "locked(int)"), "locked(int)|36|20||16|52|80|destroys Lock on the way|sample.cpp:38");
    same("clang's check", cells("clang-aarch64", "check(int)"), "check(int)|44||44||32|52|throws Err|sample.cpp:54");
}

void test_source() {
    const std::string text = R"(Task outer(std::vector<int> items, const Config &how, int n = 3) noexcept(true)
{
    auto lock = take();          // 3
    int before = 1, twice = 2;
    use(before);
    co_await tick();             // 6
    use(twice);
    { int before = 5; co_await tick(); use(before); }   // 8
    for (auto& item : items) {
        Result r = co_await fetch(item, how);   // 10
        if (!r) { co_yield 0; continue; }
        use(r);
    }
    auto inner = [&, n](int k) -> Task { long mine = k; co_await tick(); use(mine); };   // 14
    std::map<int, int> last{{1, 2}};
    co_return;
}
int plain(int a) { auto g = [] { co_return; }; return a; }
template <class T> Task gen() requires (sizeof(T) > 1) { do { co_yield T{}; } while (more()); }
struct S { S() : a{1} {} int a; Task run() const { co_await a; } };
)";
    const SourceCode s(text);
    const std::vector<CoroBody> all = coro_bodies(s);
    std::string got;
    for (const CoroBody& b : all) {
        got += std::to_string(b.first_line) + "-" + std::to_string(b.last_line) + ":";
        for (const CoroBody::Suspend& p : b.suspends) got += " " + std::to_string(p.line) + (p.yields ? "y " : "a ") + p.text + ";";
        got += "\n";
    }
    same("the coroutines of a file", got,
         "1-17: 6a tick(); 8a tick(); 10a fetch(item, how); 11y 0;\n14-14: 14a tick();\n18-18:\n19-19: 19y T{};\n20-20: 20a a;\n");
    if (all.size() != 5) return;
    const auto why = [&](size_t body, const char* name, u32 nth = 0) {
        const CoroWhy w = coro_why(s, all[body], name, nth);
        return std::to_string(w.line) + (w.needed ? " " : "! ") + w.why;
    };
    same("used later", why(0, "twice"), "4 used on line 7, after the co_await on line 6");
    same("used only before", why(0, "before"), "4! not named after the co_await on line 6: there only to be destroyed, or for a debugger");
    same("another of its name", why(0, "before", 1), "8 used on line 8, after the co_await on line 8");
    same("kept only to be destroyed", why(0, "lock"), "3! not named after the co_await on line 6: there only to be destroyed, or for a debugger");
    same("never across one", why(0, "last"), "15! never lives across a co_await: the compiler keeps every variable");
    same("in a loop", why(0, "r"), "10 used on line 12, after the co_yield on line 11");
    same("a parameter used in a loop", why(0, "how"), "1 a parameter by reference: only its address is kept, so what it refers to has to outlive the coroutine; used on line 10, after the co_await on line 6");
    same("a parameter with a default", why(0, "n"), "1 a parameter: copied in, as its caller may be gone when it is resumed; used on line 14, after the co_await on line 6");
    same("a lambda's own", why(1, "mine"), "14 used on line 14, after the co_await on line 14");
    same("one not there", why(0, "nothing"), "0 ");
}

void test_objcode() {
    const auto numbers = [](const char* t) {
        std::string s;
        for (const u64 n : ObjectCode::numbers(t)) s += (s.empty() ? "" : " ") + std::to_string(n);
        return s;
    };
    same("x86's number", numbers("mov    $0x90,%edi"), "144");
    same("AArch64's number", numbers("mov\tx0, #0x90                  \t// #144"), "144 144");
    same("RISC-V's number", numbers("li\ta0,152"), "152");
    same("an offset is none", numbers("ld\ta0,8(sp)"), "");
    const auto f = object(bytes_of("gcc-x86-64.o"));
    const ObjectCode code = ObjectCode::read(*f, bytes_of("gcc-x86-64.list"));
    // Every byte of a function is of an instruction, and a call says whose.
    for (const BinSymbol& s : f->symbols) {
        if (s.needed || s.kind != BinSymbol::kFunction || !s.size) continue;
        u64 at = s.addr;
        std::string calls;
        for (const CodeInsn& i : code.code(s.section, s.addr, s.addr + s.size)) {
            check(std::string(s.name) + ": its code has no gap", i.at == at, std::to_string(at));
            at = i.at + i.size;
            if (i.call) calls += std::string(i.callee) + " ";
        }
        same(std::string(s.name) + ": all of its code", at, s.addr + s.size);
        if (s.name == "_Z6lockedi") same("what locked calls", calls, "_ZN4LockC1Ev _Z5riskyi _ZN4LockD1Ev ");
    }
}

void test_command() {
    CxxAsk ask;
    ask.what = CxxLayout::kExceptions;
    ask.command = {"ccache", "/opt/x/bin/riscv64-linux-gnu-g++", "-O2", "-DNAME=\"a b\"", "-flto", "-MD", "-MF", "x.d", "-include", "all.hpp", "-gsplit-dwarf", "-o", "out/a.o", "-c", "/src/a.cpp"};
    ask.source = ask.file = "/src/a.cpp";
    const std::vector<std::string> c = cxx_object_command(ask);
    check("it is one command for sh", c.size() == 3 && c[0] == "sh" && c[1] == "-c");
    if (c.size() != 3) return;
    const auto has = [&](const char* what, const std::string& part, bool want = true) { check(what, (c[2].find(part) != std::string::npos) == want, part + "\n" + c[2]); };
    has("its own options kept, to an object of its own", "'/opt/x/bin/riscv64-linux-gnu-g++' -O2 '-DNAME=\"a b\"' -include all.hpp -g -fno-lto -gno-split-dwarf -Wno-error -c -o \"$d/o\" /src/a.cpp");
    has("what it made left alone", "out/a.o", false);
    has("nor its list of headers", "x.d", false);
    has("its own tools' objdump first", "for w in /opt/x/bin/riscv64-linux-gnu-objdump objdump llvm-objdump;");
    has("asked whether unwinding is there anyway", "-fno-exceptions -x 'c++' -c -o \"$d/plain\" -");
    ask.what = CxxLayout::kTables, ask.type = "ns::Shape", ask.command = {"clang++-22", "-c", "a.cpp"}, ask.source = "a.cpp", ask.file = "/src/it's.hpp";
    const std::string t = cxx_object_command(ask)[2];
    check("a class's tables are asked for by a class over it", t.find("struct blit_probe_ : ns::Shape { virtual void blit_key_(); };") != std::string::npos && t.find("#include \"/src/it") != std::string::npos, t);
    check("else the file's own, with type information, which the tables are told by", t.find("-frtti $more -c -o \"$d/o\" a.cpp") != std::string::npos, t);
    ask.command.clear();
    check("no command, none made", cxx_object_command(ask).empty());

    const CxxObject o = cxx_object_read("motd\nblit-part list\nYQpi\nCmMK\n\n.\nblit-part object\nAAEKAg0=\n.\nblit-part said\neDogZXJyb3I6\n.\nbye\n");
    same("its parts taken apart", o.listing + "|" + std::to_string(o.bytes.size()) + "|" + o.errors, "a\nb\nc\n|5|x: error:");
    check("one cut short is none", cxx_object_read("blit-part object\nAAEKAg0=\n").bytes.empty());
    same("a compiler's first error", cxx_first_error("In file included from a:1:\nb.cpp:3:1: error: no such thing\nb.cpp:4: error: x\n"), "no such thing");
    CxxObject none;
    none.errors = "a.cpp:1:2: error: expected ';'";
    ask.what = CxxLayout::kFrames;
    same("a file that does not compile", cxx_layout(ask, std::move(none), 1, {}).table.none, "a.cpp does not compile: expected ';'");
    CxxObject junk;
    junk.bytes = "not an object";
    check("what is no object is said", cxx_layout(ask, std::move(junk), 1, {}).table.none.starts_with("The compiler's object is not one blit reads"));
}

// Objects cut short, and with bytes changed: read without harm.
void test_damaged() {
    for (const Kind& k : kKinds) {
        if (k.name == "gcc-riscv" || k.name == "clang-x86-64") continue;  // (the larger ones)
        const std::string whole = bytes_of(k.name + "-tables.o"), list = bytes_of(k.name + ".list"), text = bytes_of("sample.cpp");
        u32 r = 7;
        for (int n = 0; n < 24; ++n) {
            std::string b = whole;
            if (n < 6) b.resize(b.size() * static_cast<size_t>(n + 1) / 7);
            else
                for (int i = 0; i < 40; ++i) r = r * 1103515245u + 12345u, b[(r >> 8) % b.size()] = static_cast<char>(r >> 3);
            for (const CxxLayout what : {CxxLayout::kFrames, CxxLayout::kTables, CxxLayout::kExceptions}) {
                CxxAsk ask;
                ask.what = what, ask.source = ask.file = "sample.cpp", ask.type = "ui::Circle";
                CxxObject o;
                o.bytes = b, o.listing = list, o.text = text;
                (void)cxx_layout(ask, std::move(o), 14, {});
            }
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/cxxlayout";
    const std::map<std::string, u64> said = sizes();
    std::map<bool, std::string> first;
    for (const Kind& k : kKinds) {
        test_frames(k, said);
        test_tables(k, said, &first);
        test_exceptions(k, said);
    }
    test_by_hand();
    test_source();
    test_objcode();
    test_command();
    test_damaged();
    if (!failed) std::printf("cxxlayout: all passed\n");
    return failed != 0;
}
