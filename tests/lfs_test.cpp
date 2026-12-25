// What `git lfs` is asked and answers (lfs.hpp): a path as --include takes
// it, a pointer file, the files listed.
#include <cstdio>
#include <string>

#include "lfs.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("a plain path as it is", lfs_include("data/big file-1.bin"), "data/big file-1.bin");
    check("what a pattern would read as more", lfs_include("a[1]/b*,c?.bin"), "a?1?/b??c?.bin");
    check("spaces at its ends", lfs_include(" a b "), "?a b?");
    LfsPointer p;
    check("a pointer", lfs_pointer("version https://git-lfs.github.com/spec/v1\noid sha256:ab\nsize 12\n", &p) ? p.oid + " " + std::to_string(p.size) : "no", "sha256:ab 12");
    std::string got;
    for (const LfsFile& f : lfs_ls_files("4d7a * data/a b.bin\n5e8b - x.bin\n")) got += f.oid + (f.here ? " here " : " not ") + f.path + "|";
    check("the files", got, "4d7a here data/a b.bin|5e8b not x.bin|");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("lfs: all passed\n");
    return failed ? 1 : 0;
}
