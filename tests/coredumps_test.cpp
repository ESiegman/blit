// The cores systemd keeps, read (coredumps.hpp): coredumpctl's JSON, those
// whose core is gone left out; and one written out for a debugger, which
// only the user can read, and which goes once nothing holds it.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "coredumps.hpp"
#include "fsio.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A core by its name, and under a longer one by its first bytes.
static void core_files() {
    const auto is = [](const char* what, std::string_view name, std::string_view head, bool want) { check(what, core_file(name, head) ? "yes" : "no", want ? "yes" : "no"); };
    std::string elf("\x7f" "ELF\x02\x01\x01", 7), mach("\xcf\xfa\xed\xfe", 4);
    elf.resize(64), mach.resize(64);
    elf[16] = 4, mach[12] = 4;
    std::string program = elf, big = elf;
    program[16] = 2;
    big[5] = 2, big[16] = 0, big[17] = 4;
    is("core", "core", "", true);
    is("with its process", "core.4312", "", true);
    is("a source", "core.cpp", "int main() {}\n", false);
    is("with its program and process", "core.inventory.4312", elf, true);
    is("a big-endian machine's", "core.app.7", big, true);
    is("a Mac's", "core.app.7", mach, true);
    is("a program of that name", "core.app", program, false);
    is("another name", "score", elf, false);
    is("nothing after the dot", "core.", "", false);
    is("cut short", "core.app.7", "\x7f" "ELF", false);
}

int main() {
    core_files();
    std::vector<CoreDump> cores;
    const bool ok = coredumps_read(R"([{"time":1700000000000000,"pid":42,"uid":1000,"gid":1000,"sig":11,"corefile":"present","exe":"/home/me/app"},)"
                                   R"({"time":1700000001000000,"pid":43,"corefile":"missing","exe":"/usr/bin/x"},)"
                                   R"({"time":1700000003000000,"pid":45,"corefile":"present","exe":null},)"
                                   R"({"time":1700000002000000,"pid":44,"sig":6,"corefile":"present","exe":"/home/me/b"}])",
                                   &cores);
    const auto listed_as = [](const std::vector<CoreDump>& of) {
        std::string said;
        for (const CoreDump& c : of) said += std::to_string(c.pid) + " " + c.exe + " " + std::to_string(c.time) + " " + std::to_string(c.sig) + "|";
        return said;
    };
    check("present ones whose program is named, the newest first", std::string(ok ? "" : "no ") + listed_as(cores), "44 /home/me/b 1700000002000000 6|42 /home/me/app 1700000000000000 11|");
    check("not JSON", coredumps_read("No coredumps found.", &cores) ? "yes" : "no", "no");
    // Written out, by a coredumpctl that says what it was asked in place of a core.
    namespace fs = std::filesystem;
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-coredumps.XXXXXX";
    if (!::mkdtemp(dir.data())) return std::printf("no folder to work in\n"), 1;
    fs::create_directories(dir + "/bin");
    std::ofstream(dir + "/bin/coredumpctl") << "#!/bin/sh\n[ \"$2\" = 7 ] && exit 1\necho \"$1 $2 $3\" > \"${4#--output=}\"\n";
    fs::permissions(dir + "/bin/coredumpctl", fs::perms::owner_all);
    ::setenv("PATH", (dir + "/bin:" + std::getenv("PATH")).c_str(), 1);
    ::setenv("SHELL", "/bin/sh", 1);  // (fs_run's: a CI runner's account may have /usr/bin/false)
    const std::string folder = dir + "/the cores";
    // Those it keeps, by a coredumpctl that says what it was asked as the program's name; one with none; one blit cannot read.
    const auto kept_as = [&](const char* script, i64 since) {
        std::ofstream(dir + "/bin/coredumpctl") << "#!/bin/sh\n" << script << "\n";
        std::vector<CoreDump> of;
        const CoresKept k = cores_kept(dir, since, &of);
        return std::string(k == CoresKept::kRead ? "read " : k == CoresKept::kNone ? "none " : "unread ") + listed_as(of);
    };
    std::ifstream was(dir + "/bin/coredumpctl");
    const std::string writes((std::istreambuf_iterator<char>(was)), {});
    constexpr const char* kSays = R"(echo "[{\"time\":5,\"pid\":1,\"corefile\":\"present\",\"exe\":\"$*\"}]")";
    check("all it keeps", kept_as(kSays, 0), "read 1 list --no-pager --json=short 5 0|");
    check("those since a time", kept_as(kSays, 1700000000), "read 1 list --no-pager --json=short -S @1700000000 5 0|");
    check("none", kept_as("exit 1", 0) + kept_as("true", 0), "none none ");
    check("not its JSON", kept_as("echo No coredumps found.", 0), "unread ");
    std::ofstream(dir + "/bin/coredumpctl") << writes;
    auto write = [&](i64 pid) {
        std::string said;
        fs_run(dir, core_write_command(pid, folder), &said, 20'000);
        return core_written(said);
    };
    auto mode = [](const std::string& path) {
        struct stat st{};
        char b[8] = "none";
        if (::stat(path.c_str(), &st) == 0) std::snprintf(b, sizeof b, "%o", static_cast<unsigned>(st.st_mode & 07777));
        return std::string(b);
    };
    auto count = [&] { return std::to_string(std::distance(fs::directory_iterator(folder), fs::directory_iterator())); };
    ::umask(022);
    const std::string core = write(42), again = write(42);
    std::string text;
    fs_read(core, &text);
    check("the core, asked of coredumpctl", text, "dump 42 --no-pager\n");
    check("in the folder given, by its process", core.substr(0, (folder + "/core.42.").size()), folder + "/core.42.");
    check("only the user's to read, as its folder is", mode(core) + " " + mode(folder), "600 700");
    check("another written meanwhile is another file", core != again && !again.empty() ? "yes" : "no", "yes");
    check("one that could not be written: nothing left of it", "[" + write(7) + "] " + count(), "[] 2");
    fs::last_write_time(again, fs::file_time_type::clock::now() - std::chrono::hours(24 * 5));
    { const WrittenFile held(write(43)); check("held", mode(held.path) + " " + count(), "600 2"); }
    check("one left behind for days is gone, and one let go of", count() + " " + mode(core), "1 600");
    // The cores in a folder (a Mac's /cores), the newest first; what is no core left out.
    const std::string kept = dir + "/kept";
    fs::create_directories(kept + "/core.9");
    int age = 0;
    for (const char* name : {"core.300", "core.1200", "core.7", "notes.txt", "core.cpp"}) {
        std::ofstream(kept + "/" + name) << "x";
        fs::last_write_time(kept + "/" + name, fs::file_time_type::clock::now() - std::chrono::minutes(++age * (std::string_view(name) == "core.1200" ? -1 : 1) + 10));
    }
    std::string listed;
    for (const CoreFile& f : cores_in(kept, 2)) listed += f.path.substr(kept.size() + 1) + (f.time > 0 ? " " : "? ");
    check("the cores in a folder", listed, "core.1200 core.300 ");
    check("no folder", std::to_string(cores_in(dir + "/none", 9).size()), "0");
    fs::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("coredumps: all passed\n");
    return failed ? 1 : 0;
}
