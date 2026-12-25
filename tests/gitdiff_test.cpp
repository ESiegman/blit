// A diff another program wrote coloured line by line, and the file a line of
// `git diff --stat` is of (git.hpp).
#include <cstdio>
#include <string>
#include <vector>

#include "git.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Each line's style, a digit a line.
static std::string styles(const std::string& text) {
    std::vector<u32> off;
    std::vector<u8> style;
    diff_colours(text, &off, &style);
    std::string out;
    for (size_t at = 0, k = 0; at < text.size(); at = text.find('\n', at) + 1) {
        while (k + 1 < off.size() && off[k + 1] <= at) ++k;
        out += static_cast<char>('0' + style.at(k));
        if (text.find('\n', at) == std::string::npos) break;
    }
    return out;
}

int main() {
    check("lines that look like headings, in a hunk",
          styles("diff --git a/q.sql b/q.sql\nindex 1..2 100644\n--- a/q.sql\n+++ b/q.sql\n@@ -1,3 +1,3 @@\n one\n--- a comment\n+++i;\n two\n@@ -9 +9 @@ f\n-x\n\\ No newline at end of file\n+y\n"),
          "4444302103241");
    check("with no \"diff --git\" (glab's), the next file's headings after a hunk", styles("--- a/a\n+++ b/a\n@@ -1 +1 @@\n--- x\n+++ y\n--- a/b\n+++ b/b\n@@ -0,0 +1 @@\n+z\n"), "443214431");
    check("an empty line, a Windows one", styles("@@ -1,3 +1,2 @@\n\n\r\n-- gone\n"), "3002");
    check("none", styles(""), "");
    check("a plain name", stat_name_now("src/a.c"), "src/a.c");
    check("renamed", stat_name_now("a.c => b.c"), "b.c");
    check("in a folder", stat_name_now("src/{old.c => new.c}"), "src/new.c");
    check("a folder's", stat_name_now("src/{old => new}/x.c"), "src/new/x.c");
    check("into a folder", stat_name_now("src/{ => sub}/x.c"), "src/sub/x.c");
    check("out of one", stat_name_now("src/{sub => }/x.c"), "src/x.c");
    check("out of the first", stat_name_now("{sub => }/x.c"), "x.c");
    check("cut at its start", stat_name_now(".../{old => new}/x.c"), ".../new/x.c");
    check("cut within the brace", stat_name_now(".../old => new}/x.c"), "...new/x.c");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("gitdiff: all passed\n");
    return failed ? 1 : 0;
}
