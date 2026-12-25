// A Sphinx inventory read (sphinxinv.hpp): its four header lines, then its
// zlib part's entries, Python's only, $ in a URI standing for the name.
#include <cstdio>
#include <string>

#include <zlib.h>

#include "sphinxinv.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const std::string entries = "numpy.array py:function 1 reference/generated/numpy.array.html#$ -\n"
                                "numpy.ndarray py:class 1 reference/arrays.html#numpy.ndarray -\n"
                                "a label std:label -1 user/basics.html#a-label A label\n";
    uLongf n = compressBound(static_cast<uLong>(entries.size()));
    std::string packed(n, '\0');
    compress(reinterpret_cast<Bytef*>(packed.data()), &n, reinterpret_cast<const Bytef*>(entries.data()), static_cast<uLong>(entries.size()));
    packed.resize(n);
    const std::string inv = "# Sphinx inventory version 2\n# Project: NumPy\n# Version: 2.1\n# The remainder of this file is compressed using zlib.\n" + packed;
    std::string got;
    for (const auto& [name, uri] : sphinx_read(inv)) got += name + " " + uri + "|";
    check("entries", got, "numpy.array reference/generated/numpy.array.html#numpy.array|numpy.ndarray reference/arrays.html#numpy.ndarray|");
    check("no inventory", std::to_string(sphinx_read("not one").size()), "0");
    check("one by its first line", std::to_string(sphinx_inventory(inv)) + std::to_string(sphinx_inventory("<html>Sign in</html>")) + std::to_string(sphinx_inventory("")), "100");
    check("cut short, nothing", std::to_string(sphinx_read(inv.substr(0, inv.size() - packed.size() + 1)).size()), "0");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("sphinxinv: all passed\n");
    return failed ? 1 : 0;
}
