// blit's own folder for temporary files, and a path as its folder has it
// (fsio.hpp: private_tmp, private_tmp_new, path_inside).
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "fsio.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string mode(const std::string& path) {
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) return "none";
    char b[16];
    std::snprintf(b, sizeof b, "%s %o", S_ISDIR(st.st_mode) ? "folder" : "other", static_cast<unsigned>(st.st_mode & 0777));
    return st.st_uid == ::getuid() ? b : "another user's";
}

int main() {
    std::string top = (fs::temp_directory_path() / "blit-privatetmp-XXXXXX").string();
    if (!::mkdtemp(top.data())) return std::perror("mkdtemp"), 1;
    ::umask(022);
    ::setenv("TMPDIR", (top + "/").c_str(), 1);
    ::setenv("XDG_CACHE_HOME", (top + "/cache").c_str(), 1);

    std::string why;
    const std::string mine = private_tmp(&why);
    check("in the folder for temporary files", mine.substr(0, top.size() + 6), top + "/blit-");
    check("this user's alone", mode(mine), "folder 700");
    check("the same one each time", private_tmp(), mine);
    check("no name that is known before", mine.find(std::to_string(::getpid())) == std::string::npos && mine.size() == top.size() + 12 ? "yes" : mine, "yes");
    fs::remove_all(mine);
    const std::string again = private_tmp();
    check("made again once it has gone", mode(again) + (again == mine ? ", the same" : ", another"), "folder 700, another");

    const std::string a = private_tmp_new("reduce", &why), b = private_tmp_new("reduce", &why);
    check("a new one each time", mode(a) + ", " + mode(b) + (a == b ? ", the same" : ", another"), "folder 700, folder 700, another");
    check("by its name", a.substr(0, top.size() + 13), top + "/blit-reduce-");
    ::setenv("TMPDIR", (top + "/none").c_str(), 1);
    const std::string other = private_tmp_new("x", &why);
    check("no such folder for them: in blit's cache", other.substr(0, cache_dir().size() + 12) + " " + mode(other), cache_dir() + "/tmp/blit-x- folder 700");

    check("a path as its folder has it", std::string(path_inside("/home/build/p/src/a.c", "/home/build/p")) + " " + std::string(path_inside("/home/build/p/src/a.c", "/home/build/p/")), "/src/a.c /src/a.c");
    check("one in another, as it is", std::string(path_inside("/home/build/p2/a.c", "/home/build/p")) + " " + std::string(path_inside("/p", "/p")), "/home/build/p2/a.c /p");
    fs::remove_all(top);
    if (!failed) std::printf("privatetmp: all passed\n");
    return failed != 0;
}
