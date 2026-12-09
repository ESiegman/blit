// The files a change reaches (testpick.hpp): through includes and imports,
// however indirectly; a source's own header with it; nothing else.
#include <cstdio>
#include <string>

#include "testpick.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += s + " ";
    return out;
}

int main() {
    auto dep = [](std::string from, std::string to) {
        ArchDep d;
        d.from = std::move(from), d.to = std::move(to);
        return d;
    };
    const std::vector<ArchDep> deps = {
        dep("src/math.cpp", "include/math.hpp"), dep("src/vec.hpp", "include/math.hpp"), dep("tests/vec_test.cpp", "src/vec.hpp"),
        dep("tests/math_test.cpp", "include/math.hpp"), dep("tests/text_test.cpp", "src/text.hpp"),
        dep("pkg/api.py", "pkg/core.py"), dep("tests/test_api.py", "pkg/api.py"), dep("tests/test_other.py", "pkg/other.py"),
    };
    check("a source changed: its header's includers", joined(files_touched({"src/math.cpp"}, deps)), "include/math.hpp src/math.cpp src/vec.hpp tests/math_test.cpp tests/vec_test.cpp ");
    check("a module changed: its importers' importers", joined(files_touched({"pkg/core.py"}, deps)), "pkg/api.py pkg/core.py tests/test_api.py ");
    check("a test changed: itself", joined(files_touched({"tests/test_other.py"}, deps)), "tests/test_other.py ");
    check("a file nothing uses", joined(files_touched({"README.md"}, deps)), "README.md ");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("testpick: all passed\n");
    return failed ? 1 : 0;
}
