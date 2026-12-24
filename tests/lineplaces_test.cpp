// The places in the sources that lines of a compiler's output are of
// (lineplaces.hpp), in its assembly and its IR alike: what links the source,
// the IR and the assembly side by side. The dumps in tests/ir/link are real
// (make.sh there): Clang 23's and GCC 16's of dot.cpp, whose loop is
// unrolled and whose functions are inlined at -O2, for RISC-V and another
// target each, at -O0 and -O2.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "asm.hpp"
#include "ir.hpp"

using namespace blit;

// (The adapters, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded llvm_ir, mlir_ir, gimple_ir, rtl_ir;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&llvm_ir, &mlir_ir, &gimple_ir, &rtl_ir};

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string dir = "tests/ir/link";

static std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

struct Shown {
    std::vector<std::string> rows;
    LinePlaces places;

    Shown(const std::string& text, LinePlaces p) : places(std::move(p)) {
        std::istringstream s(text);
        for (std::string l; std::getline(s, l);) rows.push_back(l.substr(std::min(l.find_first_not_of(' '), l.size())));
        places.settle("/src/dot.cpp", "/src");
    }
    bool is_of(size_t row, const std::string& f, u32 line, bool first) const {
        const auto at = places.of(row);
        for (size_t i = 0; i < (first ? std::min<size_t>(1, at.size()) : at.size()); ++i)
            if (places.files[at[i].file] == f && at[i].line == line) return true;
        return false;
    }
    // How many lines of a place there are, with a word in them.
    size_t count(const std::string& f, u32 line, const std::string& word = {}, bool first = false) const {
        size_t n = 0;
        for (size_t k = 0; k < rows.size(); ++k) n += is_of(k, f, line, first) && has(rows[k], word);
        return n;
    }
    size_t all(const std::string& word) const {
        return static_cast<size_t>(std::ranges::count_if(rows, [&](const std::string& r) { return has(r, word); }));
    }
    static bool has(const std::string& row, const std::string& word) { return row.find(word) != std::string::npos; }
};

static Shown assembly(const std::string& name) {
    AsmView v = read_asm(file(name), "/src/dot.cpp");
    check(name + ": places for each line", std::to_string(v.places.ends.size()), std::to_string(v.line.size()));
    return Shown(v.text, std::move(v.places));
}
static Shown ir(const std::string& lang, const std::string& name) {
    IrShown v = ir_adapter(lang)->show(file(name), "/src/dot.cpp", false);
    check(name + ": places for each line", std::to_string(v.places.ends.size()), std::to_string(v.line.size()));
    return Shown(v.text, std::move(v.places));
}

// Line 4 is flip's exclusive or, inlined four times into the loop
// unrolled and once more after it; line 11 the loop's body; clip.hpp's line
// 1 a header's function, inlined at line 16.
static void copies(const std::string& what, const Shown& s, bool optimized, const std::string& flips, const std::string& store, const std::string& clip, bool calls) {
    const size_t made = optimized ? 5 : 1;
    check(what + ": the exclusive ors there are", std::to_string(s.all(flips)), std::to_string(made));
    check(what + ": every copy of the function inlined is of its line", std::to_string(s.count({}, 4, flips)), std::to_string(made));
    check(what + ": every copy of the loop's body is of its line", std::to_string(optimized ? s.count({}, 11, store, true) : s.count({}, 11, store, true) > 0), optimized ? "4" : "1");
    check(what + ": a header's function is of the header's line", std::to_string(s.count("/clip.hpp", 1, clip) > 0), "1");
    // Where the compiler says where it inlined a call, that line has the code too.
    check(what + ": and of the line it was inlined at", std::to_string(s.count({}, 16, clip) > 0), calls && optimized ? "1" : "0");
    check(what + ": as the loop's line has the function's", std::to_string(s.count({}, 11, flips)), calls && optimized ? "4" : "0");
}

static void real() {
    // (Each target's: the exclusive or, a store through `out` in the loop unrolled or not, and clip's comparison.)
    struct Target {
        std::string name, flips, store, plain_store, clip;
    };
    for (const bool o : {false, true}) {
        const std::string level = o ? "-O2" : "-O0";
        for (const Target& t : {Target{"riscv64", "xori ", ", 0(a1)", "sw ", "li "}, Target{"x86_64", "$5, ", ", (%rsi)", "movl ", "cmp"}}) {
            copies("clang" + level + " " + t.name + " IR", ir("llvm-ir", "clang-" + t.name + level + ".ll"), o, "= xor ", "store volatile", o ? "@llvm.smin" : "icmp sgt", true);
            copies("clang" + level + " " + t.name + " assembly", assembly("clang-" + t.name + level + ".s"), o, t.flips, o ? t.store : t.plain_store, t.clip, true);
        }
        for (const Target& t : {Target{"riscv64", "xor", ",0(a1)", "sw ", "li "}, Target{"other", "eor ", ", [x1]", "str ", "cmp"}}) {
            copies("gcc" + level + " " + t.name + " IR", ir("gimple", "gcc-" + t.name + level + ".optimized"), o, " ^ 5", "={v}", "MIN_EXPR", false);
            copies("gcc" + level + " " + t.name + " RTL", ir("gcc-rtl", "gcc-" + t.name + level + ".final"), o, t.name == "other" ? "{xorsi3}" : "{*xordi3}", "(set (mem/v", "255", false);
            copies("gcc" + level + " " + t.name + " assembly", assembly("gcc-" + t.name + level + ".s"), o, t.flips, o ? t.store : t.plain_store, t.clip, false);
        }
    }
}

// MLIR's places are its own, a call's by the places of both (tests/ir/sum.mlir, as ir_test.cpp reads it).
static void mlir() {
    IrShown v = ir_adapter("mlir")->show(file("../sum.mlir"), "/src/sum.cpp", false);
    check("MLIR: places for each line", std::to_string(v.places.ends.size()), std::to_string(v.line.size()));
    v.places.settle("/src/sum.cpp", "/src");
    std::istringstream s(v.text);
    std::string l, smin, func, last;
    for (size_t k = 0; std::getline(s, l); ++k) {
        std::string at;
        for (const LinePlaces::Place& p : v.places.of(k)) at += " " + v.places.files[p.file] + ":" + std::to_string(p.line);
        if (l.find("llvm.intr.smin") != std::string::npos) smin = at;
        if (l.find("@_Z4normRK5Point(") != std::string::npos && l.find("llvm.func") != std::string::npos) func = at;
        else if (!func.empty() && last.empty() && l == "  }") last = at;
    }
    check("MLIR: a header's function inlined, and the line it was inlined at", smin, " /src/clip.hpp:1 :15");
    check("MLIR: a function's places, at its end, are where it starts too", func + last, " :8 :8");
}

// How a place is named, read from forms the dumps have not.
static void forms() {
    const std::string nested =
        "\t.text\n\t.file\t0 \"/src\" \"dot.cpp\"\n\t.file\t1 \"inc\" \"a.hpp\"\n\t.file\t2 \"/usr/include\" \"b.hpp\"\nf:\n"
        "\t.loc\t2 7 1 # /usr/include/b.hpp:7:1 @[ ./inc/../inc/a.hpp:3:5 @[ dot.cpp:9:2 ] ]\n\tnop\n"
        "\t.loc\t2 0 0 # /usr/include/b.hpp:0:0 @[ dot.cpp:0:2 @[ dot.cpp:12:2 ] ]\n\tret\n\t.loc\t0 5 1\n\tret\n.L1:\n\tnop\n";
    AsmView v = read_asm(nested, "/src/dot.cpp");
    const Shown s(v.text, std::move(v.places));
    auto places = [&](size_t row) {
        std::string out;
        for (const LinePlaces::Place& p : s.places.of(row)) out += (out.empty() ? "" : " ") + s.places.files[p.file] + ":" + std::to_string(p.line);
        return out;
    };
    check("a label is of no place", places(0), "");
    check("inlined twice over: each place, the innermost first", places(1), "/usr/include/b.hpp:7 /src/inc/a.hpp:3 :9");
    check("the compiler's own code (line 0): the call's place", places(2), ":12");
    check("and the next's has no call left of the one before", places(3), ":5");
    check("a row past the end", places(99), "");
    LinePlaces two;
    two.add(two.file("clip.hpp"), 1), two.line_done();
    two.add(two.file("./clip.hpp"), 1), two.line_done();
    two.settle("/src/dot.cpp", "/src", "ssh://box");
    check("two names of a file are one, on its machine", std::to_string(two.files.size()) + " " + two.files[0] + " " + std::to_string(two.of(0)[0] == two.of(1)[0]), "1 ssh://box/src/clip.hpp 1");

    const std::string table = "f:\n.LM1:\n\tret\n\t.section\t.debug_line,\"\",@progbits\n";
    check("assembly with its lines in a table: asked for again so that it says them", std::to_string(asm_lines_options(table + "\t.ident\t\"GCC: (GNU) 16.2.0\"\n").size()), "1");
    check("not a compiler blit knows how to ask", std::to_string(asm_lines_options(table + "\t.ident\t\"Other 1.0\"\n").size()), "0");
    check("nor one that says them", std::to_string(asm_lines_options("\t.loc 1 2 3\n" + table + "\t.ident\t\"GCC: (GNU) 16.2.0\"\n").size()), "0");
}

// Which IR goes between a source and its assembly, and what compiler makes both.
static void between() {
    const std::string clang = "@@ clang++\nclang version 23.1.8\n", gcc = "@@ g++\ng++ (GCC) 16.2.0\nCopyright (C) 2026 Free Software Foundation, Inc.\n";
    auto name = [](const IrChoice& c) { return c.ir ? c.name() : std::string("none"); };
    check("Clang's own", name(ir_between({"clang++", "a.cpp"}, clang + gcc)), "LLVM IR");
    check("GCC's own", name(ir_between({"g++", "a.cpp"}, clang + gcc)), "GIMPLE, optimized");
    check("a compiler that makes none: one there that does", name(ir_between({"nvc++", "a.cpp"}, clang)), "LLVM IR");
    check("none there", name(ir_between({"nvc++", "a.cpp"}, "")), "none");
    auto join = [](const std::vector<std::string>& v) {
        std::string out;
        for (const std::string& w : v) out += (out.empty() ? "" : " ") + w;
        return out;
    };
    const IrAdapter& llvm = *ir_adapter("llvm-ir");
    check("the file's own compiler, with its options whole", join(ir_compiler(llvm, {"clang++", "-Wall", "-O2", "a.cpp"}, clang)), "clang++ -Wall -O2 a.cpp");
    const std::vector<std::string> other = ir_compiler(llvm, {"riscv64-unknown-elf-g++", "-Wall", "-O2", "a.cpp"}, clang);
    check("another, for the same target", join(other), "clang++ --target=riscv64-unknown-elf -O2 a.cpp");
    check("and the assembly by it", join(compile_view_command(other, AsmKind::kAssembly, {"-O3"})),
          "clang++ -S -g -fno-asynchronous-unwind-tables -o - --target=riscv64-unknown-elf -O2 -O3 a.cpp");
    check("a launcher takes no option", join(compile_view_command({"ccache", "g++", "-c", "a.cpp"}, AsmKind::kAssembly)), "g++ -S -g -fno-asynchronous-unwind-tables -o - a.cpp");
}

// A build's database written on Windows, as CMake writes one for cl.
void windows_database() {
    const std::string text = R"([{"directory":"C:/src/app/build","command":"C:\\VS\\cl.exe /nologo -DNAME=\\\"x\\\" \"-IC:\\Program Files\\inc\" -c C:\\src\\app\\main.cpp","file":"C:\\src\\app\\main.cpp"}])";
    std::vector<std::string> words;
    std::string at, got;
    check("a Windows file found as blit writes its path", compile_entry(text, "/C:/src/app/main.cpp", &words, &at) ? at : "none", "/C:/src/app/build");
    const CompileDatabase db(text);
    check("and in the database read once", db.find("/C:/src/app/main.cpp") ? db.find("/C:/src/app/main.cpp")->dir : "none", "/C:/src/app/build");
    for (const std::string& w : words) got += w + "|";
    check("its command's words, backslashes kept", got, "C:\\VS\\cl.exe|/nologo|-DNAME=\"x\"|-IC:\\Program Files\\inc|-c|C:\\src\\app\\main.cpp|");
    check("whose options they are", std::string(!words.empty() && msvc_driver(words[0]) ? "cl's" : "GCC's") + (msvc_driver("/usr/bin/clang++") ? " cl's" : " GCC's"), "cl's GCC's");
}

// A database read once and asked about each file: as compile_entry answers.
void database_of_many() {
    std::string text = "[";
    for (int i = 0; i < 300; ++i)
        text += std::string(i ? "," : "") + R"({"directory":"/b","command":"c++ -DN=)" + std::to_string(i) + " -c ../s/f" + std::to_string(i % 200) + R"(.cpp","file":"../s/f)" + std::to_string(i % 200) + R"(.cpp"})";
    text += "]";
    const CompileDatabase db(text);
    check("each file once", std::to_string(db.commands().size()) + " " + std::to_string(compile_files(text).size()), "200 200");
    bool same = true;
    for (const CompileCommand& c : db.commands()) {
        std::vector<std::string> words;
        std::string at;
        const CompileCommand* one = db.find(c.file);
        same = same && one && compile_entry(text, c.file, &words, &at) && one->words == words && one->dir == at;
    }
    check("the same command as asked for one at a time", same ? "same" : "not", "same");
    check("a file it has none for", db.find("/s/none.cpp") ? "one" : "none", "none");
    check("no database", CompileDatabase("").find("/s/f1.cpp") ? "one" : "none", "none");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc > 1) dir = argv[1];
    real();
    mlir();
    forms();
    between();
    windows_database();
    database_of_many();
    if (failed) std::printf("%d failed\n", failed);
    else std::puts("ok");
    return failed ? 1 : 0;
}
