// What is looked at before a debugger is started (programlook.hpp): whether
// a program reads its input, the program a core is of, the languages a
// folder's sources are in; and files whose own sizes are no file's, read as
// having nothing to say.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "programlook.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got, bool want) { check(what, std::string(got ? "yes" : "no"), want ? "yes" : "no"); }

static void put(std::string* s, size_t at, u64 v, int bytes) {
    if (s->size() < at + static_cast<size_t>(bytes)) s->resize(at + static_cast<size_t>(bytes));
    for (int i = 0; i < bytes; ++i) (*s)[at + static_cast<size_t>(i)] = i < 8 ? static_cast<char>(v >> (8 * i)) : char{};
}

static std::string at;  // (the test's folder)
static std::string file(const std::string& name, const std::string& bytes) {
    const std::string path = at + "/" + name;
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
}

// An ELF program with one undefined symbol of that name, its section headers' entries of `size` bytes.
static std::string elf(const std::string& symbol, u32 size = 64, u32 count = 3) {
    std::string s("\x7f" "ELF\x02\x01\x01", 7);
    s.resize(64);
    const std::string names = std::string(1, '\0') + symbol + std::string(1, '\0');
    put(&s, 40, 1024, 8), put(&s, 58, size, 2), put(&s, 60, count, 2);
    put(&s, 256, 0, 24), put(&s, 280, 1, 4), put(&s, 303, 0, 1);  // (the null symbol, then it)
    s.resize(1024), s.replace(512, names.size(), names);
    s.resize(1024 + 192);
    put(&s, 1024 + 64 + 4, 11, 4), put(&s, 1024 + 64 + 24, 256, 8), put(&s, 1024 + 64 + 32, 48, 8), put(&s, 1024 + 64 + 40, 2, 4);  // .dynsym, its names in section 2
    put(&s, 1024 + 128 + 4, 3, 4), put(&s, 1024 + 128 + 24, 512, 8), put(&s, 1024 + 128 + 32, names.size(), 8);
    return s;
}

// A Mach-O program with one undefined symbol, a first command of `first` bytes before its LC_SYMTAB.
static std::string macho(const std::string& symbol, u32 first, u32 commands = 2) {
    std::string s(32, '\0');
    const std::string names = std::string(1, '\0') + symbol + std::string(1, '\0');
    put(&s, 0, 0xFEEDFACF, 4), put(&s, 16, commands, 4), put(&s, 20, 40, 4);
    put(&s, 32, 0x1b, 4), put(&s, 36, first, 4), put(&s, 40, 0, 8);
    put(&s, 48, 2, 4), put(&s, 52, 24, 4), put(&s, 56, 256, 4), put(&s, 60, 1, 4), put(&s, 64, 512, 4), put(&s, 68, names.size(), 4);
    put(&s, 256, 1, 4), put(&s, 260, 1, 1), put(&s, 271, 0, 1);
    s.resize(512 + names.size());
    s.replace(512, names.size(), names);
    return s;
}

static void programs() {
    check("an ELF that reads", binary_reads_input(file("reads", elf("scanf"))), true);
    check("one that does not", binary_reads_input(file("not", elf("puts"))), false);
    check("a Mach-O that reads", binary_reads_input(file("machreads", macho("_getchar", 16))), true);
    check("one that does not", binary_reads_input(file("machnot", macho("_puts", 16))), false);
    check("no file", binary_reads_input(at + "/none"), false);
    // Sizes no program has.
    check("section headers larger than any", binary_reads_input(file("big", elf("scanf", 0xFFFF, 0xFFFF))), false);
    check("and smaller", binary_reads_input(file("small", elf("scanf", 8))), false);
    check("a command past the rest", binary_reads_input(file("past", macho("_getchar", 0xFFFFFFF8u, 1000))), false);
    check("of no size", binary_reads_input(file("zero", macho("_getchar", 0))), false);
}

static void cores() {
    // (An ELF core: NT_PRPSINFO names the program, NT_FILE the files it had mapped.)
    std::string notes;
    auto note = [&](u32 type, const std::string& desc) {
        const size_t s = notes.size();
        put(&notes, s, 5, 4), put(&notes, s + 4, desc.size(), 4), put(&notes, s + 8, type, 4);
        notes += std::string("CORE\0\0\0\0", 8) + desc;
        notes.resize((notes.size() + 3) & ~size_t{3});
    };
    std::string info(136, '\0');
    info.replace(40, 5, "count");
    std::string mapped;
    put(&mapped, 0, 2, 8), put(&mapped, 8, 4096, 8), put(&mapped, 16 + 47, 0, 1);
    mapped += std::string("/lib/libc.so\0/p/count\0", 22);
    note(3, info), note(0x46494c45, mapped);
    auto core = [&](u32 entry, u32 count) {
        std::string s("\x7f" "ELF\x02\x01\x01", 7);
        s.resize(64);
        put(&s, 16, 4, 2), put(&s, 32, 64, 8), put(&s, 54, entry, 2), put(&s, 56, count, 2);
        s.resize(120);
        put(&s, 64, 4, 4), put(&s, 72, 120, 8), put(&s, 96, notes.size(), 8);
        return s + notes;
    };
    check("the program of a core", core_program(file("core.1", core(56, 1))), "/p/count");
    check("a table larger than any", core_program(file("core.2", core(0xFFFF, 0xFFFF))), "");
    check("no core", core_program(file("core.3", "text")), "");
}

static void sources() {
    auto kinds = [&](const std::string& root, size_t most = 20000) {
        const SourceKinds is = source_kinds(at + "/" + root, most);
        return std::string(is.cxx ? "C++" : "") + (is.ada ? " Ada" : "");
    };
    file("c/main.c", ""), file("c/lib/deep/util.c", ""), file("c/inc/util.h", "");
    check("a C project", kinds("c"), "");
    file("c/build/x.cpp", ""), file("c/build-debug/CMakeFiles/id.cpp", ""), file("c/.cache/y.cc", ""), file("c/node_modules/z/a.cc", "");
    check("and what is not its own", kinds("c"), "");
    file("lib/lib/engine.cpp", ""), file("lib/main.c", "");
    check("C++ in lib/", kinds("lib"), "C++");
    file("deep/engine/core/render/draw.cc", "");
    check("C++ further down", kinds("deep"), "C++");
    file("ada/units/main.adb", "");
    check("Ada", kinds("ada"), " Ada");
    for (int i = 0; i < 30; ++i) file("many/a" + std::to_string(i) + ".c", "");
    check("more than is looked at", kinds("many", 20), "C++");
    check("no folder", kinds("none"), "");
}

int main() {
    std::string dir = (fs::temp_directory_path() / "programlook-XXXXXX").string();
    if (!::mkdtemp(dir.data())) return 1;
    at = dir;
    programs();
    cores();
    sources();
    fs::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("programlook: all passed\n");
    return failed ? 1 : 0;
}
