// The cores systemd keeps, read (coredumps.hpp): coredumpctl's JSON, those
// whose core is gone left out; and one written out for a debugger, which
// only the user can read, and which goes once nothing holds it.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

int main() {
    std::vector<CoreDump> cores;
    const bool ok = coredumps_read(R"([{"time":1700000000000000,"pid":42,"uid":1000,"gid":1000,"sig":11,"corefile":"present","exe":"/home/me/app"},)"
                                   R"({"time":1700000001000000,"pid":43,"corefile":"missing","exe":"/usr/bin/x"}])",
                                   &cores);
    std::string got;
    for (const CoreDump& c : cores) got += std::to_string(c.pid) + " " + c.exe + " " + std::to_string(c.time) + "|";
    check("present ones", std::string(ok ? "" : "no ") + got, "42 /home/me/app 1700000000000000|");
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
    { const WrittenCore held(write(43)); check("held", mode(held.path) + " " + count(), "600 2"); }
    check("one left behind for days is gone, and one let go of", count() + " " + mode(core), "1 600");
    fs::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("coredumps: all passed\n");
    return failed ? 1 : 0;
}
