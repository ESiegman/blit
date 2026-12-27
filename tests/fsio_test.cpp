// One name for one file (src/core/fsio.hpp): plain_path, is_same_file, with
// links in a folder of the test's own.
//   blit_fsio_test
#include "fsio.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace blit;

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n got: %s\nwant: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
void check(const std::string& what, bool ok) { check(what, ok ? "true" : "false", "true"); }

}  // namespace

int main() {
    namespace fs = std::filesystem;
    const char* tmp = std::getenv("TMPDIR");
    std::string made = (tmp && *tmp ? std::string(tmp) : std::string("/tmp")) + "/blit-fsio-XXXXXX";
    if (!::mkdtemp(made.data())) return std::printf("no folder to work in\n"), 1;
    const std::string d = fs::canonical(made).string();
    fs::create_directories(d + "/a/b");
    fs::create_directories(d + "/c");
    fs::create_directory_symlink("a/b", d + "/link");
    std::string err;
    check("files made", fs_write(d + "/a/x.txt", "x\n", &err) && fs_write(d + "/c/y.txt", "y\n", &err));
    fs::create_symlink("a/x.txt", d + "/x");

    // What is no file is not read: a named pipe, or a terminal (as a serial
    // port is one), would be waited for until its other end says something.
    std::string text = "before";
    check("a file read", fs_read(d + "/a/x.txt", &text) && text == "x\n");
    check("a named pipe made", ::mkfifo((d + "/pipe").c_str(), 0600) == 0);
    check("a named pipe is not read", !fs_read(d + "/pipe", &text) && text.empty());
    fs::remove(d + "/pipe");
    const int port = ::posix_openpt(O_RDWR | O_NOCTTY);
    check("a terminal made", port >= 0 && ::grantpt(port) == 0 && ::unlockpt(port) == 0);
    if (const char* name = port >= 0 ? ::ptsname(port) : nullptr) check("a terminal is not read", !fs_read(name, &text));
    if (port >= 0) ::close(port);
    check("a folder is not read", !fs_read(d, &text));
    check("/dev/null is empty", fs_read("/dev/null", &text) && text.empty());

    check("as it is", plain_path(d + "/a/x.txt"), d + "/a/x.txt");
    check("a relative one stays so", plain_path("x.txt"), "x.txt");
    check("./", plain_path(d + "/./a/./x.txt"), d + "/a/x.txt");
    check("//", plain_path(d + "//a//x.txt"), d + "/a/x.txt");
    check("../", plain_path(d + "/a/../c/y.txt"), d + "/c/y.txt");
    check("of a name that is not there yet", plain_path(d + "/a/../c/new.txt"), d + "/c/new.txt");
    check("in a folder that is not there", plain_path(d + "/none/../c/new.txt"), d + "/c/new.txt");
    check("link/.. is where the link goes to", plain_path(d + "/link/../x.txt"), d + "/a/x.txt");
    check("and a folder's own name so", plain_path(d + "/link/.."), d + "/a");
    check("a link to a file keeps its name", plain_path(d + "/c/../x"), d + "/x");
    check("another machine's", plain_path("ssh://box/home/me/./a//b/../c.txt"), "ssh://box/home/me/a/c.txt");
    check("its ~/.. is that machine's to say", plain_path("ssh://box~/../c.txt"), "ssh://box~/../c.txt");
    check("nor written ~ after the host", plain_path("ssh://box/~/a/../../c.txt"), "ssh://box/~/a/../../c.txt");
    check("a .. below it", plain_path("ssh://box~/a/../c.txt") + " " + plain_path("ssh://box/~/a/../c.txt"), "ssh://box~/c.txt ssh://box/~/c.txt");
    check("its ~/", plain_path("ssh://box~/./c.txt"), "ssh://box~/c.txt");
    check("its home folder", plain_path("ssh://box~"), "ssh://box~");
    check("none", plain_path(""), "");

    check("one path", is_same_file(d + "/a/x.txt", d + "/a/x.txt"));
    check("a link to it", is_same_file(d + "/x", d + "/a/x.txt"));
    check("two files", !is_same_file(d + "/a/x.txt", d + "/c/y.txt"));
    check("one not there", !is_same_file(d + "/a/x.txt", d + "/none"));
    check("another machine's of that name", !is_same_file(d + "/a/x.txt", "ssh://box" + d + "/a/x.txt"));

    // A folder's list: by name, a link as what it leads to, one to nothing left out where only what works is wanted.
    fs::create_symlink("gone", d + "/broken");
    const auto listed = [](const std::vector<FsEntry>& all) {
        std::string out;
        for (const FsEntry& e : all) out += (out.empty() ? "" : " ") + e.name + (e.dir ? "/" : "");
        return out;
    };
    std::string why;
    check("a folder's list", listed(fs_list(d, FsLinks::kAll, &why)) + why, "a/ broken c/ link/ x");
    check("what works of it", listed(fs_list(d, FsLinks::kWorking, &why)) + why, "a/ c/ link/ x");
    check("no folder: nothing, and why", listed(fs_list(d + "/none", FsLinks::kAll, &why)) + why, "there is no such folder");
    check("a file's", listed(fs_list(d + "/a/x.txt", FsLinks::kAll, &why)) + why, "it is not a folder");
    why.clear();
    check("kinds", std::to_string(fs_kind(d + "/link", &why)) + std::to_string(fs_kind(d + "/x", &why)) + std::to_string(fs_kind(d + "/broken", &why)) + why, "210");

    fs::remove_all(d);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ok\n");
    return failed ? 1 : 0;
}
