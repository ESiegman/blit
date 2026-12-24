// YAML as JSON (yaml.hpp): the YAML of the tools blit reads (simulators'
// regressions, FuseSoC's cores, Bender's manifests, Kaitai's descriptions).
#include <cstdio>
#include <string>

#include "yaml.hpp"

using namespace blit;

static int failed = 0;

static void is(const char* yaml, const char* want) {
    std::string js, why;
    const std::string got = yaml_json(yaml, &js, &why) ? js : "(" + why + ")";
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", yaml, want, got.c_str());
    ++failed;
}
static void wrong(const std::string& yaml) {
    std::string js, why;
    if (!yaml_json(yaml, &js, &why) && !why.empty()) return;
    std::printf("FAIL: read, and should not be: %.60s\n    got      %.60s\n", yaml.c_str(), js.c_str());
    ++failed;
}

int main() {
    is("a: 1\nb: two\n", R"({"a":1,"b":"two"})");
    is("a:\n  - 1\n  - x: 2\n    y: 3\n", R"({"a":[1,{"x":2,"y":3}]})");
    is("- - 1\n  - 2\n- - 3\n", "[[1,2],[3]]");
    is("a: [1, {b: 2}, 'it''s']\n", R"({"a":[1,{"b":2},"it's"]})");
    is("a: [1,\n  2]\n", R"({"a":[1,2]})");
    is("a: |\n  one\n   two\n\n  three\nb: 1\n", R"({"a":"one\n two\n\nthree\n","b":1})");
    is("a: >-\n  one\n  two\n", R"({"a":"one two"})");
    is("a: don't # said\n", R"({"a":"don't"})");
    is("'a b': \"x\\ty\"\n", R"({"a b":"x\ty"})");
    is("a: x # no\nb: 'x # yes'\n", R"({"a":"x","b":"x # yes"})");
    is("a:\nb: ~\n", R"({"a":null,"b":null})");
    wrong("a:\n\t- b\n");
    wrong("a: [1\n");
    wrong("a: " + std::string(100'000, '['));
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("ok");
    return 0;
}
