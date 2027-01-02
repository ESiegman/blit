// Two builds' ABI compared (src/editor/binabi.hpp): each checker's report
// and its dumps read, on what the real ones wrote of the libraries of
// tests/abi (make.sh), and the whole check run with stand-ins for them;
// the build of an earlier commit worked out, and its script run on a
// repository of its own.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "binabi.hpp"
#include "binfile.hpp"
#include "fsio.hpp"
#include "process.hpp"
#include "shell.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}

std::string text_of(const std::string& path) {
    std::string t;
    check("read " + path, fs_read(path, &t, 64u << 20));
    return t;
}

std::string words(const AbiReport& r) {
    static constexpr const char* kHow[] = {"removed", "changed", "added"};
    std::string s;
    for (const AbiChange& c : r.changes) {
        s += std::string(abi_verdict_name(c.verdict)) + ": " + kHow[c.how] + " " + c.name + " [" + c.symbol + "] " + c.was.file + ":" + std::to_string(c.was.line) + " " + c.now.file + ":" + std::to_string(c.now.line) + "\n";
        for (const std::string& d : c.details) s += "    " + d + "\n";
        for (const std::string& u : c.users) s += "    used by " + u + "\n";
    }
    for (const std::string& n : r.notes) s += "note " + n + "\n";
    return s;
}

const AbiChange* named(const AbiReport& r, const std::string& name) {
    for (const AbiChange& c : r.changes)
        if (c.name == name || abi_bare_type(c.name) == name) return &c;
    return nullptr;
}

void judged(const std::string& by, const AbiReport& r, const std::string& name, AbiVerdict v, AbiChange::How how, const std::string& detail = {}) {
    const AbiChange* c = named(r, name);
    check(by + ": " + name + ", " + abi_verdict_name(v), c && c->verdict == v && c->how == how, words(r));
    if (c && !detail.empty()) check(by + ": " + name + ": " + detail, std::ranges::find(c->details, detail) != c->details.end(), words(r));
}

AbiReport read(const AbiChecker& c, const std::string& name) {
    AbiReport r;
    std::string why;
    check(std::string(c.name) + " reads " + name, c.read(text_of(dir + "/" + name + (c.says ? ".abidiff" : ".xml")), &r, &why), why);
    abi_sort(&r);
    return r;
}

// What both say of the C++ library: a function gone, a field moved, one that is only new.
void shape() {
    using enum AbiVerdict;
    for (const AbiChecker& c : abi_checkers()) {
        const AbiReport r = read(c, "shape");
        const std::string by = c.name;
        const bool gail = c.says;
        judged(by, r, gail ? "int removed_one(int)" : "removed_one(int)", kBreaks, AbiChange::kRemoved);
        judged(by, r, "Point", kBreaks, AbiChange::kChanged, gail ? "'int x' offset changed from 0 to 8 bytes" : "The relative position of field x has been changed from 0 to 1");
        judged(by, r, gail ? "int added_one(int)" : "added_one(int)", kHarmless, AbiChange::kAdded);
        judged(by, r, "Options", kBreaks, AbiChange::kChanged, gail ? "type size changed from 8 to 12 bytes" : "Size of this type has been changed from 8 bytes to 12 bytes");
        judged(by, r, "Colour", kBreaks, AbiChange::kChanged, gail ? "'Colour::kGreen' from value '1' to '2'" : "Value of member kGreen has been changed from 1 to 2");
        judged(by, r, "Shape", kBreaks, AbiChange::kChanged);
        judged(by, r, gail ? "int c_api(int, int)" : "c_api", kBreaks, AbiChange::kChanged, gail ? "parameter 2: type size changed from 4 to 8 bytes" : "Type of 2nd parameter b has been changed from int (4 bytes) to long (8 bytes)");
        const AbiChange* const count = named(r, gail ? "int g_count" : "g_count");
        check(by + ": a variable that grew", count && count->what == AbiChange::kVariable && count->verdict == kBreaks, words(r));
        const AbiChange* const point = named(r, "Point");
        check(by + ": who uses the type", point && point->users.size() == 1 && point->users[0].ends_with("weigh(const Point*)") == gail && point->users[0].find("weigh(") != std::string::npos, words(r));
        check(by + ": the breaks first", !r.changes.empty() && r.changes.front().verdict == kBreaks && r.changes.back().verdict == kHarmless, words(r));
    }
}

// One of most kinds of change, in C.
void more() {
    using enum AbiVerdict;
    for (const AbiChecker& c : abi_checkers()) {
        const AbiReport r = read(c, "more");
        const bool gail = c.says;
        const auto is = [&](const std::string& name, AbiVerdict v, AbiChange::How how = AbiChange::kChanged) { judged(c.name, r, name, v, how); };
        is("Pad", kMayBreak);     // a field where there was padding: nobody older set it
        is("Tail", kMayBreak);    // one more at the end: who makes one makes it too small
        is("Gone", kBreaks);
        is("Ty", kBreaks);        // a float read as an int
        is("Inner", kBreaks);
        is("Outer", kBreaks);     // what it holds grew
        is("U", gail ? kMayBreak : kBreaks);
        is(gail ? "int gonevar" : "gonevar", kBreaks, AbiChange::kRemoved);
        is(gail ? "int newvar" : "newvar", kHarmless, AbiChange::kAdded);
        is(gail ? "int add(int)" : "add", kBreaks);
        is(gail ? "int drop(int, int)" : "drop", kBreaks);
        is(gail ? "void ret()" : "ret", kMayBreak);
        is(gail ? "unsigned int sgn(int)" : "sgn", kMayBreak);
        is(gail ? "int arr[4]" : "arr", kBreaks);
        if (gail) is("Bits", kBreaks);
        else is("E", kHarmless);  // (an enumerator put last; libabigail leaves it out as harmless)
    }
}

void places() {
    for (const AbiChecker& c : abi_checkers()) {
        AbiPlaces p;
        c.places(text_of(dir + "/v1/libshape." + (c.says ? "abi" : "dump")), &p);
        const auto at = [&](AbiChange::What what, const std::string& name) {
            AbiChange x;
            x.what = what, x.name = x.symbol = name;
            const AbiPlace* const a = p.of(x);
            return a ? a->file.substr(a->file.rfind('/') + 1) + ":" + std::to_string(a->line) : "nowhere";
        };
        const std::string got = at(AbiChange::kType, "struct Point") + " " + at(AbiChange::kType, "Shape") + " " + at(AbiChange::kFunction, "_Z11removed_onei") + " " + at(AbiChange::kVariable, "g_count");
        check(std::string(c.name) + ": where each is written", got == "shape.h:5 shape.h:18 shape.cpp:10 shape.h:31", got);
    }
}

void odds() {
    check("bits as bytes", abi_in_bytes("offset changed from 32 to 96 (in bits)") == "offset changed from 4 to 12 bytes", abi_in_bytes("offset changed from 32 to 96 (in bits)"));
    check("bits that are none", abi_in_bytes("offset changed from 3 to 4 (in bits)") == "offset changed from 3 to 4 bits");
    check("one number", abi_in_bytes("'int more', at offset 32 (in bits)") == "'int more', at offset 4 bytes", abi_in_bytes("'int more', at offset 32 (in bits)"));
    check("no unit", abi_in_bytes("a line") == "a line");
    const AbiChecker gail = abi_libabigail(), acc = abi_compliance_checker();
    AbiReport r;
    std::string why;
    check("nothing differs", gail.read("", &r, &why) && r.changes.empty() && abi_summary(r) == "no difference");
    check("no report of abidiff's", !gail.read("usage: something else\n", &r, &why) && !why.empty());
    check("no report of the checker's", !acc.read("<html></html>", &r, &why) && !why.empty());
    check("a cut report", !acc.read("<reports><report kind=\"bin", &r, &why));
    // Names alone, of a library with no debug information; a symbol with a version.
    r = {};
    check("names alone", gail.read("Functions changes summary: 0 Removed\n\n2 Removed function symbols not referenced by debug info:\n\n  [D] old_one@@LIB_1.2\n  [D] _Zfoo\n\n1 Added variable symbol not referenced by debug info:\n\n  [A] fresh\n", &r, &why) && r.changes.size() == 3, words(r));
    if (r.changes.size() == 3) check("its symbol without the version", r.changes[0].symbol == "old_one" && r.changes[0].verdict == AbiVerdict::kBreaks && r.changes[2].what == AbiChange::kVariable && r.changes[2].how == AbiChange::kAdded, words(r));
    // A virtual function after the others, a value taken out of an enum, a field in a type held by another.
    r = {};
    check("nested", gail.read("Leaf changes summary: 3 artifacts changed\n\n"
                              "'enum geo::Mode at a.cpp:2:1' changed:\n  1 enumerator deletion:\n    'geo::Mode::Auto' value '2'\n  one impacted interface:\n    function int geo::use(geo::Mode)\n"
                              "'struct geo::Box at a.cpp:1:1' changed:\n  1 member function insertion:\n    'method virtual void geo::Box::late()' at b.cpp:5:1, virtual at voffset 3/3    {_ZN3geo3Box4lateEv}\n  there are data member changes:\n"
                              "    type 'struct geo::Box::In' of 'geo::Box::in' changed:\n      type size changed from 32 to 64 (in bits)\n    and offset changed from 96 to 128 (in bits)\n"
                              "'struct geo::Late at a.cpp:9:1' changed:\n  1 member function insertion:\n    'method virtual void geo::Late::late()' at b.cpp:5:1, virtual at voffset 3/3    {_ZN3geo4Late4lateEv}\n", &r, &why), why);
    judged("nested", r, "geo::Mode", AbiVerdict::kMayBreak, AbiChange::kChanged, "removed 'geo::Mode::Auto' value '2'");
    judged("nested", r, "geo::Box", AbiVerdict::kBreaks, AbiChange::kChanged, "geo::Box::in: type size changed from 4 to 8 bytes");
    judged("nested", r, "geo::Late", AbiVerdict::kMayBreak, AbiChange::kChanged, "added 'virtual void geo::Late::late()', virtual at voffset 3/3");
}

std::shared_ptr<const BinFile> file(const std::string& path) {
    std::string why;
    BinInput in;
    in.path = path, in.bytes = std::make_shared<const std::string>(text_of(path));
    return bin_read(std::move(in), &why);
}

void script(const std::string& path, const std::string& text) {
    std::string why;
    check("write " + path, fs_write(path, "#!/bin/sh\n" + text, &why), why);
    ::chmod(path.c_str(), 0755);
}

// The whole check, the checkers played by scripts that give what the real
// ones wrote of these two libraries.
void whole(const std::string& tmp) {
    const std::string bin = tmp + "/bin", path = std::getenv("PATH");
    std::string why;
    check("mkdirs", fs_mkdirs(bin, &why), why);
    const std::string d = sh_word(dir);
    ::setenv("PATH", bin.c_str(), 1);
    check("not installed", abi_missing(abi_checkers()[0]) == "abidw" && abi_missing(abi_checkers()[1]) == "abi-dumper");
    ::setenv("PATH", (bin + ":" + path).c_str(), 1);
    const std::string which = "case $f in *v1*) v=v1;; *) v=v2;; esac\n";
    script(bin + "/abidw", "[ \"$1\" = --out-file ] || exit 1\nf=$3\n" + which + "cp " + d + "/$v/libshape.abi \"$2\"\n");
    script(bin + "/abidiff", "for a; do last=$a; done\ncat " + d + "/shape.abidiff\nexit 12\n");
    script(bin + "/abi-dumper", "f=$1\n" + which + "cp " + d + "/$v/libshape.dump \"$3\"\n");
    script(bin + "/abi-compliance-checker", "for a; do last=$a; done\ncp " + d + "/shape.xml \"$last\"\nexit 1\n");
    AbiSide was{dir + "/v1/libshape.so", "the older build", file(dir + "/v1/libshape.so"), dir + "/v1"}, now{dir + "/v2/libshape.so", "libshape.so", file(dir + "/v2/libshape.so"), dir + "/v2"};
    check("both are read", was.file && now.file && abi_reads(*was.file) && abi_reads(*now.file));
    for (const AbiChecker& c : abi_checkers()) {
        const std::string by = c.name;
        const auto r = abi_check(c, was, now, tmp, {}, &why);
        check(by + ": compared", r != nullptr, why);
        if (!r) continue;
        const AbiChange* const gone = named(*r, c.says ? "int removed_one(int)" : "removed_one(int)");
        check(by + ": where a function was", gone && gone->was.file == dir + "/v1/src/shape.cpp" && gone->was.line == 10 && gone->now.file.empty(), words(*r));
        const AbiChange* const point = named(*r, "Point");
        check(by + ": where a type is and was", point && point->now.file == dir + "/v2/inc/shape.h" && point->now.line == 5 && point->was.file == dir + "/v1/inc/shape.h", words(*r));
        const AbiChange* const wider = named(*r, c.says ? "int c_api(int, int)" : "c_api");
        check(by + ": where a changed function is", wider && wider->symbol == "c_api" && wider->now.file == dir + "/v2/src/shape.cpp" && wider->now.line == 12 && wider->was.file == dir + "/v1/src/shape.cpp", words(*r));
        for (const AbiChange& x : r->changes) check(by + ": " + x.name + " has a place", !x.now.file.empty() || !x.was.file.empty(), words(*r));
        check(by + ": the library's name is the same", !r->notes.empty() && r->notes[0].starts_with("Still known as libshape.so.1"), words(*r));
        const std::vector<BuildProblem> p = abi_problems(*r, "v1.0");
        const auto in = [&](const std::string& message, u32 line, u8 severity) { return std::ranges::any_of(p, [&](const BuildProblem& x) { return x.message.find(message) != std::string::npos && x.line == line && x.severity == severity; }); };
        check(by + ": the Problems", in("removed_one(int) was removed (v1.0 has it here)", 10, 1) && in("Point: ", 5, 1) && !in("added_one", 13, 1) && p.size() == r->count(AbiVerdict::kBreaks) + r->count(AbiVerdict::kMayBreak), words(*r));
    }
    // An older build made where the project still is: its places are its own sources', not what is there now.
    script(bin + "/abidiff", "sed 's#shape.cpp:#" + full_path(dir) + "/v1/src/shape.cpp:#g' " + d + "/shape.abidiff\nexit 12\n");
    AbiSide then = was;
    then.root = tmp + "/then", then.built_in = {"/nowhere", full_path(dir) + "/v1"};
    check("its sources", fs_mkdirs(tmp + "/then/src", &why) && fs_write(tmp + "/then/src/shape.cpp", text_of(dir + "/v1/src/shape.cpp"), &why), why);
    const auto r = abi_check(abi_checkers()[0], then, now, tmp, {}, &why);
    const AbiChange* const gone = r ? named(*r, "int removed_one(int)") : nullptr;
    check("where a function was, in them", gone && gone->was.file == tmp + "/then/src/shape.cpp" && gone->was.line == 10, r ? words(*r) : why);
    for (const FsEntry& e : fs_list(tmp)) check("nothing is left behind", !e.name.starts_with("abi-"), e.name);

    // What cannot be: a checker that fails, another processor's, no library.
    script(bin + "/abidw", "echo 'ERROR: cannot read it' >&2\nexit 1\n");
    check("a dump that failed", !abi_check(abi_checkers()[0], was, now, tmp, {}, &why) && why == "abidw could not read the older build: cannot read it", why);
    script(bin + "/abidw", "echo x > \"$2\"\n");
    script(bin + "/abidiff", "echo 'bad argument' >&2\nexit 1\n");
    check("a comparison that failed", !abi_check(abi_checkers()[0], was, now, tmp, {}, &why) && why == "libabigail: bad argument", why);
    const std::string bins = dir + "/../binaries/";
    AbiSide other{bins + "help-rv32.macho.o", "other.o", file(bins + "help-rv32.macho.o"), {}};
    check("a Mach-O", !abi_reads(*other.file) && !abi_check(abi_checkers()[0], other, now, tmp, {}, &why) && why.find("no ELF program") != std::string::npos, why);
    AbiSide program{bins + "prog-x64.elf", "prog", file(bins + "prog-x64.elf"), {}};
    check("a program is read too", abi_reads(*program.file));
    AbiSide bare{bins + "libhelp.so", "libhelp.so", file(bins + "libhelp.so"), {}};
    check("no debug information", !abi_check(abi_checkers()[1], bare, bare, tmp, {}, &why) && why.find("build it with -g") != std::string::npos, why);
    ::setenv("PATH", path.c_str(), 1);
}

int run(const std::string& command, std::string* out) {
    ProcessSpec s;
    s.argv = {"sh", "-c", command}, s.err = Stdio::kOut;
    return process_run(std::move(s), out, 60'000);
}

void put(const std::string& path, const std::string& text) {
    std::string why;
    check("write " + path, fs_mkdirs(parent_of(path), &why) && fs_write(path, text, &why), why);
}

void commits(const std::string& tmp) {
    // CMake's own build folder in the project, and one outside it.
    const std::string top = tmp + "/my lib", cache = tmp + "/cache";
    put(top + "/build/CMakeCache.txt", "CMAKE_HOME_DIRECTORY:INTERNAL=" + top + "\nCMAKE_CXX_FLAGS:STRING=-I" + top + "/inc -O2\nX_DIR:PATH=" + top + "2/x\nCMAKE_CACHEFILE_DIR:INTERNAL=" + top + "/build\n");
    AbiCommitBuild b = abi_commit_build(top, top, top + "/build/lib/libx.so", "make", {}, cache);
    check("the clone is in the cache", b.copy.starts_with(cache + "/abi/my lib-"), b.copy);
    check("the file there", b.file == b.copy + "/build/lib/libx.so" && b.run_in == b.copy, b.file);
    check("CMake's command", b.command == "cmake -S . -B build && cmake --build build --parallel", b.command);
    check("its cache, for the clone", b.cache == b.copy + "/build/CMakeCache.txt" && b.cache_text == "CMAKE_HOME_DIRECTORY:INTERNAL=" + b.copy + "\nCMAKE_CXX_FLAGS:STRING=-I" + b.copy + "/inc -O2\nX_DIR:PATH=" + top + "2/x\nCMAKE_CACHEFILE_DIR:INTERNAL=" + b.copy + "/build\n", b.cache_text);
    put(tmp + "/out/CMakeCache.txt", "CMAKE_HOME_DIRECTORY:INTERNAL=" + top + "/sub\n");
    b = abi_commit_build(top, top, tmp + "/out/libx.so", {}, {}, cache);
    check("a build folder outside the repository", b.file == b.copy + "-build/libx.so" && b.command == "cmake -S sub -B " + sh_word(b.copy + "-build") + " && cmake --build " + sh_word(b.copy + "-build") + " --parallel", b.file + "\n" + b.command);
    put(top + "/m/meson-private/cmd_line.txt", "[options]\nbuildtype = debug\nprefix = " + top + "/i\n\n[properties]\n");
    b = abi_commit_build(top, top, top + "/m/libx.so", {}, {}, cache);
    check("Meson's", b.command == "{ [ -d m/meson-private ] || meson setup m -Dbuildtype=debug " + sh_word("-Dprefix=" + b.copy + "/i", "=") + "; } && meson compile -C m", b.command);
    b = abi_commit_build(top, top + "/sub", top + "/sub/libx.so", "make -C " + top + "/sub", {}, cache);
    check("else the project's build", b.command == "make -C " + b.copy + "/sub" && b.run_in == b.copy + "/sub" && b.cache.empty(), b.command);

    // The script, on a repository: an older commit built, the project left as it is.
    const std::string repo = tmp + "/repo", q = sh_word(repo);
    put(repo + "/lib/a.txt", "one\n");
    std::string out, why;
    const std::string git = "git -c user.name=t -c user.email=t@t.invalid -c init.defaultBranch=main ";
    check("a repository", run("cd " + q + " && " + git + "init -q && git add . && " + git + "commit -qm one && printf 'two\\n' > lib/a.txt && " + git + "commit -qam two && printf 'mine\\n' > lib/a.txt && git rev-parse HEAD~1", &out) == 0, out);
    const std::string first = out.substr(0, 40);
    b = abi_commit_build(repo, repo, repo + "/out/lib.so", "mkdir -p out && cp lib/a.txt out/lib.so", {}, cache);
    const std::string at = tmp + "/s.sh";
    for (const auto& [hash, has] : {std::pair<std::string, std::string>{first, "one\n"}, {"main", "two\n"}, {first, "one\n"}}) {
        check("the script", fs_write(at, abi_commit_script(b, hash, b.command, {}), &why), why);
        check(hash + " builds", run("sh " + sh_word(at), &out) == 0, out);
        check(hash + "'s file", text_of(b.file) == has, text_of(b.file));
    }
    check("the project's own is not touched", text_of(repo + "/lib/a.txt") == "mine\n" && run("cd " + q + " && git status --porcelain && git worktree list | wc -l", &out) == 0 && out.starts_with(" M lib/a.txt\n") && out.find('1') != std::string::npos, out);
    check("a build that fails", fs_write(at, abi_commit_script(b, first, "false", {}), &why) && run("sh " + sh_word(at), &out) != 0 && fs_kind(b.file) != 1);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::fprintf(stderr, "usage: %s tests/abi\n", argv[0]), 2;
    dir = argv[1];
    const char* const t = std::getenv("TMPDIR");
    std::string tmp = std::string(t && *t ? t : "/tmp") + "/binabi-XXXXXX";
    if (!::mkdtemp(tmp.data())) return std::perror("mkdtemp"), 2;
    if (argc > 2) {  // (each checker's report, printed)
        for (const AbiChecker& c : abi_checkers()) std::printf("== %s\n%s\n", c.name, words(read(c, argv[2])).c_str());
        return 0;
    }
    shape();
    more();
    places();
    odds();
    whole(tmp);
    commits(tmp);
    std::string out;
    run("rm -rf " + sh_word(tmp), &out);
    if (!failed) std::printf("binabi: ok\n");
    return failed ? 1 : 0;
}
