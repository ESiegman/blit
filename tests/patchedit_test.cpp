// A patch edited by hand (patchedit.hpp): its headings counted again (git's
// diffs, plain ones, a mailbox, a new file, CRLF), and a hunk edited in
// every way that still has to apply, tried against the text it is of.
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "patchedit.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string counted(std::string text) {
    const std::vector<LineEdit> edits = patch_recount(text);
    for (auto e = edits.rbegin(); e != edits.rend(); ++e) text.replace(e->start, e->end - e->start, e->text);
    return text;
}
static std::string headings(const std::string& text) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        if (text.compare(at, 2, "@@") == 0) out += text.substr(at, nl - at) + "/";
        at = nl + 1;
    }
    return out;
}

static std::vector<std::string> lines(const std::string& s) {
    std::vector<std::string> out;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = s.find('\n', at), end = nl == std::string::npos ? s.size() : nl + 1;
        out.push_back(s.substr(at, end - at));
        at = end;
    }
    return out;
}

// A patch of one hunk applied, strictly: where its heading says, each line
// it names there, its counts right ("!..." where it does not).
static std::string apply(const std::string& text, const std::string& patch) {
    const GitDiff d = parse_diff("diff --git a/f b/f\n" + patch.substr(patch.find("--- ")));
    if (d.hunks.size() != 1) return "!hunks";
    const std::vector<std::string> was = lines(text), p = lines(patch);
    const GitDiff::Hunk& h = d.hunks[0];
    size_t at = h.old_count ? h.old_start - 1 : h.old_start, i = 0;
    while (!p[i].starts_with("@@")) ++i;
    if (i + (h.last - h.first) != p.size()) return "!counts";
    std::string out;
    for (size_t k = 0; k < at; ++k) out += was[k];
    for (++i; i < p.size(); ++i) {
        std::string l = p[i].substr(1);
        if (i + 1 < p.size() && p[i + 1][0] == '\\') l.pop_back();
        if (p[i][0] == '\\') continue;
        if (p[i][0] != '+') {
            if (at >= was.size() || was[at] != l) return "!miss: " + l;
            ++at;
        }
        if (p[i][0] != '-') out += l;
    }
    for (; at < was.size(); ++at) out += was[at];
    return out;
}

static const char* const kHead = "diff --git a/f b/f\nindex 111..222 100644\n--- a/f\n+++ b/f\n";

int main() {
    const std::string two = std::string(kHead) + "@@ -1,3 +1,4 @@ f()\n a\n+b\n c\n d\n@@ -10,3 +11,2 @@\n j\n-k\n l\n";
    check("a right patch: nothing changed", counted(two), two);
    std::string s = two;
    s.insert(s.find("+b"), "+a2\n");
    check("a line added: its count, and where the next hunk is", headings(counted(s)), "@@ -1,3 +1,5 @@ f()/@@ -10,3 +12,2 @@/");
    s = two;
    s.replace(s.find("-k\n"), 3, "");
    check("a line of the old text out of the last hunk", headings(counted(s)), "@@ -1,3 +1,4 @@ f()/@@ -10,2 +11,2 @@/");
    s = two;
    s.erase(s.find("@@ -1,3"), s.find("@@ -10") - s.find("@@ -1,3"));
    check("a hunk taken out: the next where it is without it", headings(counted(s)), "@@ -10,3 +10,2 @@/");
    check("lines added at the end", headings(counted(two + "+m\n+n\n")), "@@ -1,3 +1,4 @@ f()/@@ -10,3 +11,4 @@/");
    check("one line left on a side", headings(counted(std::string(kHead) + "@@ -1,2 +1,2 @@\n-a\n+b\n")), "@@ -1 +1 @@/");
    check("every new line taken out", headings(counted(std::string(kHead) + "@@ -5,2 +5,2 @@\n-a\n-b\n")), "@@ -5,2 +4,0 @@/");
    check("a new file", headings(counted("diff --git a/n b/n\nnew file mode 100644\n--- /dev/null\n+++ b/n\n@@ -0,0 +1 @@\n+a\n+b\n")), "@@ -0,0 +1,2 @@/");
    check("a heading alone", headings(counted(std::string(kHead) + "@@ -1,2 +1,2 @@\n")), "@@ -1,2 +1,2 @@/");
    const std::string mail = "From 1a2b Mon Sep 17 00:00:00 2001\nSubject: [PATCH] x\n\n---\n f | 2 +-\n\n" + two + "-- \n2.43.0\n\n";
    check("a mailbox: git's signature is no line of the hunk's", counted(mail + mail), mail + mail);
    s = mail;
    s.replace(s.find(" l\n--"), 3, " l\n+m\n");
    check("a line added before it", headings(counted(s)), "@@ -1,3 +1,4 @@ f()/@@ -10,3 +11,3 @@/");
    const std::string plain = "--- a/x\t2026-01-01\n+++ b/x\t2026-01-02\n@@ -1,2 +1,2 @@\n-a\n+b\n c\n--- a/y\n+++ b/y\n@@ -1 +1 @@\n-p\n+q\n";
    check("diff -u's: a right one", counted(plain), plain);
    s = plain;
    s.replace(s.find(" c\n"), 3, "");
    check("a line out before the next file's heading, which is no hunk's", headings(counted(s)), "@@ -1 +1 @@/@@ -1 +1 @@/");
    const std::string sql = "--- a/x\n+++ b/x\n@@ -1,2 +1,2 @@\n a\n--- old\n+++ new\n@@ -9 +9 @@\n-p\n+q\n";
    check("lines that look like a heading, counted by theirs", counted(sql), sql);
    s = std::string(kHead) + "@@ -1,2 +1,2 @@\r\n a\r\n-b\r\n+c\r\n+d\r\n";
    check("CRLF", headings(counted(s)), "@@ -1,2 +1,3 @@\r/");
    check("a context line whose space was trimmed", headings(counted(std::string(kHead) + "@@ -1,3 +1,3 @@\n a\n\n-b\n+c\n+d\n")), "@@ -1,3 +1,4 @@/");
    check("a merge's combined diff: left", counted("diff --cc f\n--- a/f\n+++ b/f\n@@@ -1,2 -1,2 +1,9 @@@\n  a\n"), "diff --cc f\n--- a/f\n+++ b/f\n@@@ -1,2 -1,2 +1,9 @@@\n  a\n");

    // A hunk edited. The file is a..e in the index; the diff takes b away,
    // puts B and B2 in.
    const std::string index = "x\ny\na\nb\nc\nd\nz\n", work = "x\ny\na\nB\nB2\nc\nd\nz\n";
    const std::string diff = std::string(kHead) + "@@ -3,4 +3,5 @@ g()\n a\n-b\n+B\n+B2\n c\n d\n";
    const GitDiff d = parse_diff(diff);
    auto edit = [&](const char* what, const std::string& body, const std::string& want, bool staged = false) {
        const HunkEdit e = hunk_edited(diff, d, 0, "@@ -3,4 +3,5 @@ g()\n" + body, staged);
        if (!e.why.empty()) return check(what, "why: " + e.why, want);
        check(what, e.patch.empty() ? "nothing" : apply(staged ? work : index, e.patch), want);
    };
    edit("as it was", " a\n-b\n+B\n+B2\n c\n d\n", work);
    edit("an added line changed, one left out", " a\n-b\n+Bee\n c\n d\n", "x\ny\na\nBee\nc\nd\nz\n");
    edit("a - made a space: the line stays", " a\n b\n+B\n c\n d\n", "x\ny\na\nb\nB\nc\nd\nz\n");
    edit("a - line deleted: the line stays", " a\n+B\n c\n d\n", "x\ny\na\nb\nB\nc\nd\nz\n");
    edit("its - taken off, no space put there", " a\nb\n+B\n c\n d\n", "x\ny\na\nb\nB\nc\nd\nz\n");
    edit("a context line deleted: it stays", " a\n-b\n+B\n d\n", "x\ny\na\nB\nc\nd\nz\n");
    edit("a context line typed over: changed", " a\n-b\n+B\n see\n d\n", "x\ny\na\nB\nsee\nd\nz\n");
    edit("a context line made a -", " a\n-b\n+B\n-c\n d\n", "x\ny\na\nB\nd\nz\n");
    edit("a - line typed over: what the file has goes", " a\n-bee\n+B\n c\n d\n", "x\ny\na\nB\nc\nd\nz\n");
    edit("a line typed with no sign", " a\n-b\n+B\nnew\n c\n d\n", "x\ny\na\nB\nnew\nc\nd\nz\n");
    edit("no newline after the last", " a\n-b\n+B\n c\n d", "x\ny\na\nB\nc\nd\nz\n");
    edit("a \"\\ No newline\" where the file goes on", " a\n-b\n+B\n c\n d\n\\ No newline at end of file\n", "x\ny\na\nB\nc\nd\nz\n");
    edit("nothing left to stage", " a\n b\n c\n d\n", "nothing");
    edit("everything deleted: nothing", "", "nothing");
    edit("two headings", " a\n@@ -9 +9 @@\n+x\n", "why: it has more than one @@ heading: a hunk is edited at a time");
    edit("staged: as it was, nothing", " a\n-b\n+B\n+B2\n c\n d\n", "nothing", true);
    edit("staged: one line of it back", " a\n-b\n+B\n c\n d\n", "x\ny\na\nB\nc\nd\nz\n", true);
    edit("staged: all of it back", " a\n b\n c\n d\n", index, true);
    check("the lines kept are counted", std::to_string(hunk_edited(diff, d, 0, " a\n+B\n d\n", false).kept), "2");

    auto patch_of = [](const std::string& text, const std::string& edited, bool staged) { return hunk_edited(text, parse_diff(text), 0, edited, staged).patch; };
    check("a line put at a file's end that has none",
          patch_of(std::string(kHead) + "@@ -1 +1 @@\n-a\n\\ No newline at end of file\n+b\n\\ No newline at end of file\n", "@@\n-a\n+b\n+c\n", false),
          "--- a/f\n+++ b/f\n@@ -1 +1,2 @@\n-a\n\\ No newline at end of file\n+b\n+c\n");
    check("a CRLF file: a line typed ends as the others",
          patch_of(std::string(kHead) + "@@ -1,2 +1,2 @@\n a\r\n-b\r\n+c\r\n", "@@ -1,2 +1,2 @@\n a\r\n-b\r\n+c\r\n+d\n", false), "--- a/f\n+++ b/f\n@@ -1,2 +1,3 @@\n a\r\n-b\r\n+c\r\n+d\r\n");
    const std::string gone = "diff --git a/f b/f\ndeleted file mode 100755\nindex 1..0\n--- a/f\n+++ /dev/null\n@@ -1,2 +0,0 @@\n-a\n-b\n";
    check("a file deleted, some of it kept", patch_of(gone, "-a\n b\n", false), "--- a/f\n+++ b/f\n@@ -1,2 +1 @@\n-a\n b\n");
    check("a file deleted", patch_of(gone, "-a\n-b\n", false), gone);
    check("its deletion staged, a line put back", patch_of(gone, "-a\n b\n", true), "diff --git a/f b/f\nnew file mode 100755\n--- /dev/null\n+++ b/f\n@@ -0,0 +1 @@\n+b\n");
    check("a renamed file, staged: by its new name",
          patch_of("diff --git \"a/\\303\\251\" b/n\nrename from \\303\\251\nrename to n\n--- \"a/\\303\\251\"\n+++ b/n\n@@ -1 +1 @@\n-a\n+b\n", "-a\n+c\n", true),
          "--- a/n\n+++ b/n\n@@ -1 +1 @@\n-b\n+c\n");
    check("a quoted name", patch_of("diff --git \"a/\\303\\251\" \"b/\\303\\251\"\n--- \"a/\\303\\251\"\n+++ \"b/\\303\\251\"\n@@ -1 +1 @@\n-a\n+b\n", "-a\n+c\n", false),
          "--- \"a/\\303\\251\"\n+++ \"b/\\303\\251\"\n@@ -1 +1 @@\n-a\n+c\n");

    // Whatever is typed in a hunk, it applies; and a patch cut about has
    // headings that count what is there, and are right the second time.
    std::mt19937 rng(7);
    auto rnd = [&](size_t n) { return n ? rng() % n : 0; };
    for (int round = 0; round < 20000 && !failed; ++round) {
        std::vector<std::string> body = {" a\n", "-b\n", "+B\n", "+B2\n", " c\n", " d\n"};
        static const char* const kLines[] = {" a\n", "-b\n", "+c\n", "\n", "b\n", "+\n", " new\n", "- d\n", "  c\n", "\\ No newline at end of file\n", "#x\n", "--- a/q\n", "+++ b/q\n", "-- \n"};
        for (size_t n = rnd(6) + 1; n; --n) {
            const size_t at = rnd(body.size() + 1);
            switch (rnd(4)) {
                case 0: body.insert(body.begin() + static_cast<std::ptrdiff_t>(at), kLines[rnd(std::size(kLines))]); break;
                case 1:
                    if (at < body.size()) body.erase(body.begin() + static_cast<std::ptrdiff_t>(at));
                    break;
                case 2:
                    if (at < body.size()) body[at][0] = " +-x"[rnd(4)];
                    break;
                default:
                    if (at < body.size() && body[at].size() > 1) body[at].erase(rnd(body[at].size() - 1), 1);
            }
        }
        std::string text;
        for (const std::string& l : body) text += l;
        for (const bool staged : {false, true}) {
            const HunkEdit e = hunk_edited(diff, d, 0, text, staged);
            if (e.patch.empty()) continue;
            const std::string got = apply(staged ? work : index, e.patch);
            if (got.starts_with('!') || !got.starts_with("x\ny\n") || !got.ends_with("z\n")) check(("applies: " + text + "as " + e.patch).c_str(), got, "x y ... z");
        }
        const std::string once = counted(std::string(kHead) + "@@ -3,4 +3,5 @@ g()\n" + text + "@@ -20 +21 @@\n-p\n+q\n");
        check("counted twice as once", counted(once), once);
    }
    std::printf(failed ? "%d failed\n" : "patchedit: all passed\n", failed);
    return failed != 0;
}
