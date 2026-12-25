// What is folded (folds.hpp): many at once, none twice, those with nothing
// to hide left out, and the rows that leaves.
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "folds.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string rows(const Folds& f, const Buffer& b, u64 revision) {
    f.sync(b, revision);
    std::string out;
    for (u64 r = 0; r < f.rows(b.line_count()); ++r) out += (out.empty() ? "" : " ") + std::to_string(f.line_at(r) + 1);
    return out;
}

int main() {
    Buffer b;
    b.insert(0, "a\n b\n  c\n d\ne\nf");
    Folds f;
    const u64 before = f.generation();
    f.add_all(b, {{0, 3}, {1, 2}, {0, 3}, {4, 4}, {9, 12}});
    check("each once, those with nothing to hide not at all", std::to_string(f.all().size()), "2");
    check("the rows left", rows(f, b, 1), "1 5 6");
    const u64 after = f.generation();
    check("a change", after != before ? "yes" : "no", "yes");
    f.add_all(b, {{1, 2}});
    check("one there already: none", f.generation() == after && f.all().size() == 2 ? "yes" : "no", "yes");
    f.open_header(b, 0);
    check("the outer one opened, the one inside as it was", rows(f, b, 1), "1 2 4 5 6");
    f.clear();
    f.add_all(b, {{4, 5}});
    check("to the end of the text", rows(f, b, 1), "1 2 3 4 5");
    // As many as a long file has: each looked for among the others would take minutes.
    std::string text;
    std::vector<std::pair<u64, u64>> many;
    for (u64 i = 0; i < 100'000; ++i) text += "a\n b\n", many.emplace_back(2 * i, 2 * i + 1);
    Buffer big;
    big.insert(0, text);
    Folds g;
    g.add_all(big, many);
    g.sync(big, 1);
    check("a hundred thousand", std::to_string(g.all().size()) + " " + std::to_string(g.rows(big.line_count())), "100000 100001");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("folds: all passed\n");
    return failed ? 1 : 0;
}
