// Two versions of a branch compared (rangediff.hpp): git range-diff's output
// read (also where git wrote no abbreviated hash, a dash for each letter),
// the tab's text, and the versions as they are typed.
#include <cstdio>
#include <string>
#include <vector>

#include "rangediff.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string typed(std::string_view s) {
    std::string a, b;
    range_typed(s, &a, &b);
    return a + "|" + b;
}

int main() {
    const std::string out =
        "1:  1111111 = 1:  aaaaaaa Start: 2 = 3\n"
        "2:  2222222 ! 3:  bbbbbbb Two\n"
        "    @@ f: one\n"
        "      two\n"
        "    - +TWO\n"
        "    + +TWO!\n"
        "    \n"
        "    1:  9999999 = 1:  8888888 not a commit\n"
        "3:  3333333 < -:  ------- Gone\n"
        "-:  ------- > 2:  ccccccc New\n";
    RangeDiff d;
    d.commits = parse_range_diff(out);
    std::string s;
    for (const RangeCommit& c : d.commits)
        s += std::to_string(c.kind) + " " + std::to_string(c.old_n) + c.old_hash + " " + std::to_string(c.new_n) + c.new_hash + " " + c.subject + " " + std::to_string(c.diff.size()) + "; ";
    check("commits paired", s, "0 11111111 1aaaaaaa Start: 2 = 3 0; 1 22222222 3bbbbbbb Two 6; 2 33333333 0 Gone 0; 3 0 2ccccccc New 0; ");
    check("none unpaired", range_unpaired(d.commits) ? "yes" : "no", "no");
    check("one unpaired", range_unpaired(parse_range_diff("1:  1111111 < -:  ------- Two\n-:  ------- > 1:  ccccccc Two\n")) ? "yes" : "no", "yes");
    d.was = "origin/side", d.was_at = "3333333", d.now = "side", d.now_at = "bbbbbbb", d.base = "origin/main";
    d.commits[1].diff.resize(4);
    const RangePage p = range_page(d);
    check("the tab", p.text,
          "origin/side (3333333)  \xE2\x86\x92  side (bbbbbbb)  \xC2\xB7 each since it left origin/main\n"
          "4 commits: 1 changed, 1 new, 1 gone, 1 the same\n"
          "Enter opens or closes a difference \xC2\xB7 s shows the commit\n"
          "The first sign is between the versions, the second the commit's own\n"
          "\n"
          "= 1 1111111  1 aaaaaaa  Start: 2 = 3\n"
          "! 2 2222222  3 bbbbbbb  Two\n"
          "    @@ f: one\n"
          "      two\n"
          "    - +TWO\n"
          "    + +TWO!\n"
          "- 3 3333333  - -        Gone\n"
          "+ - -        2 ccccccc  New");
    d.commits[1].open = false;
    check("one closed", range_page(d).text.find("3 bbbbbbb  Two  \xE2\x80\xA6 4 lines\n- 3") != std::string::npos ? "yes" : "no", "yes");
    check("lines' commits", std::to_string(p.lines.size()) + " " + std::to_string(p.lines[5]) + std::to_string(p.lines[10]) + std::to_string(p.lines[12]), "13 013");
    check("nothing to compare", range_page(RangeDiff{}).text.find("Neither has a commit of its own") != std::string::npos ? "yes" : "no", "yes");
    check("typed: one", typed(" v1 "), "v1|HEAD");
    check("two", typed("v1 v2"), "v1|v2");
    check("two dots", typed("v1..v2"), "v1|v2");
    check("three", typed("v1...v2"), "v1|v2");
    check("a space of its own", typed("side@{2 days ago} side"), "side@{2 days ago}|side");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}
