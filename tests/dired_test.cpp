// A folder as text (dired.hpp): what an edited text asks of the folder. Names
// with spaces at their ends, and hundreds of files renumbered at once.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "dired.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The entries in their lines as listed (the last `gone` of them deleted), and the text now.
static std::string plan(const std::vector<std::string>& names, const std::string& now, size_t gone = 0) {
    std::vector<DirLine> was;
    for (size_t i = 0; i < names.size(); ++i) was.push_back({names[i], i + gone < names.size() ? i : kDirGone});
    std::vector<DirOp> ops;
    std::string why, out;
    if (!dired_plan(was, now, &ops, &why)) return "no: " + why;
    for (const DirOp& op : ops) out += (op.kind == DirOp::kRename ? "[" + op.from + "] to [" + op.to + "]" : op.kind == DirOp::kTrash ? "trash [" + op.from + "]" : "make [" + op.to + "]") + "|";
    return out;
}

int main() {
    check("nothing changed", plan({" lead.txt", "trail.txt ", "x"}, " lead.txt\ntrail.txt \nx\n"), "");
    check("beside the same name without the space: neither touched", plan({"a", "a ", " a"}, "a\na \n a\n"), "");
    check("another renamed: only that one", plan({"a ", "b"}, "a \nc\n"), "[b] to [c]|");
    check("the one with a space renamed", plan({"a ", "b"}, "d\nb\n"), "[a ] to [d]|");
    check("its line gone: it goes, not the other", plan({"a", "a "}, "a\n", 1), "trash [a ]|");
    check("one after another", plan({"1", "2", "3"}, "2\n3\n4\n"), "[3] to [4]|[2] to [3]|[1] to [2]|");

    check("two that change places: not done", plan({"1", "2", "3"}, "2\n1\n4\n").substr(0, 24), "no: names that change pl");

    // Two thousand files each named as the next was: the last first, and soon.
    std::vector<std::string> names;
    std::string now;
    for (int i = 0; i < 2000; ++i) names.push_back("img" + std::to_string(10000 + i) + ".png"), now += "img" + std::to_string(10001 + i) + ".png\n";
    const auto began = std::chrono::steady_clock::now();
    const std::string got = plan(names, now);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
    check("renumbered: the last first", got.substr(0, got.find('|')), "[img11999.png] to [img12000.png]");
    check("each once", std::to_string(std::count(got.begin(), got.end(), '|')), "2000");
    check("in time", took < 2000 ? "yes" : std::to_string(took) + " ms", "yes");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("dired: ok\n");
    return 0;
}
