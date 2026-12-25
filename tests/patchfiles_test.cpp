// The files a patch changes (patchfiles.hpp): git's diffs (a change, a new
// file, one deleted, a rename with and without changes, quoted names, a
// line taken out that begins "-- "), and plain diff -u's with their times.
#include <cstdio>
#include <string>
#include <vector>

#include "patchfiles.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::vector<PatchFile>& got, const std::vector<PatchFile>& want) {
    if (got == want) return;
    auto show = [](const std::vector<PatchFile>& v) {
        std::string out;
        for (const PatchFile& f : v) out += "[" + f.from + " > " + f.to + "] ";
        return out;
    };
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, show(want).c_str(), show(got).c_str());
    ++failed;
}

int main() {
    check("git: a change, a new file, one deleted",
          patch_files("diff --git a/src/a.c b/src/a.c\n"
                      "index 1111111..2222222 100644\n"
                      "--- a/src/a.c\n"
                      "+++ b/src/a.c\n"
                      "@@ -1,3 +1,3 @@\n"
                      " one\n"
                      "--- a line taken out that looks like a header\n"
                      "+++ and one put in that does too\n"
                      " three\n"
                      "diff --git a/new.txt b/new.txt\n"
                      "new file mode 100644\n"
                      "index 0000000..3333333\n"
                      "--- /dev/null\n"
                      "+++ b/new.txt\n"
                      "@@ -0,0 +1 @@\n"
                      "+hello\n"
                      "diff --git a/old.txt b/old.txt\n"
                      "deleted file mode 100644\n"
                      "index 4444444..0000000\n"
                      "--- a/old.txt\n"
                      "+++ /dev/null\n"
                      "@@ -1 +0,0 @@\n"
                      "-bye\n"),
          {{"src/a.c", "src/a.c"}, {"", "new.txt"}, {"old.txt", ""}});
    check("git: renames, one changed, one not; a quoted name",
          patch_files("diff --git a/x.txt b/dir/y.txt\n"
                      "similarity index 100%\n"
                      "rename from x.txt\n"
                      "rename to dir/y.txt\n"
                      "diff --git a/p q.txt b/r s.txt\n"
                      "similarity index 80%\n"
                      "rename from p q.txt\n"
                      "rename to r s.txt\n"
                      "--- a/p q.txt\n"
                      "+++ b/r s.txt\n"
                      "@@ -1 +1 @@ a function, with a comma\n"
                      "-a\n"
                      "+b\n"
                      "diff --git \"a/caf\\303\\251.txt\" \"b/caf\\303\\251.txt\"\n"
                      "--- \"a/caf\\303\\251.txt\"\n"
                      "+++ \"b/caf\\303\\251.txt\"\n"
                      "@@ -1 +1 @@\n"
                      "-x\n"
                      "+y\n"),
          {{"x.txt", "dir/y.txt"}, {"p q.txt", "r s.txt"}, {"caf\xc3\xa9.txt", "caf\xc3\xa9.txt"}});
    check("git: copies, one changed, one not (the file copied stays)",
          patch_files("diff --git a/x.txt b/y.txt\n"
                      "similarity index 100%\n"
                      "copy from x.txt\n"
                      "copy to y.txt\n"
                      "diff --git a/x.txt b/z w.txt\n"
                      "similarity index 80%\n"
                      "copy from x.txt\n"
                      "copy to z w.txt\n"
                      "--- a/x.txt\n"
                      "+++ b/z w.txt\t\n"
                      "@@ -1 +1 @@\n"
                      "-a\n"
                      "+b\n"
                      "diff --git a/x.txt b/x.txt\n"
                      "--- a/x.txt\n"
                      "+++ b/x.txt\n"
                      "@@ -1 +1 @@\n"
                      "-a\n"
                      "+c\n"),
          {{"", "y.txt"}, {"", "z w.txt"}, {"x.txt", "x.txt"}});
    check("diff -u: times after a tab, CRLF, two files",
          patch_files("--- orig/main.c\t2024-01-01 10:00:00.000000000 +0100\r\n"
                      "+++ new/main.c\t2024-01-02 10:00:00.000000000 +0100\r\n"
                      "@@ -1,2 +1,2 @@\r\n"
                      "-int x;\r\n"
                      "+int y;\r\n"
                      " int z;\r\n"
                      "--- orig/lib.h\n"
                      "+++ new/lib.h\n"
                      "@@ -5 +5,2 @@\n"
                      "-a\n"
                      "+b\n"
                      "+c\n"),
          {{"main.c", "main.c"}, {"lib.h", "lib.h"}});
    check("nothing that is a patch", patch_files("hello\nworld\n"), {});
    std::printf(failed ? "%d failed\n" : "patchfiles: all passed\n", failed);
    return failed ? 1 : 0;
}
