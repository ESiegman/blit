// A Sphinx inventory read (sphinxinv.hpp): its four header lines, then its
// zlib part's entries by the domain they are of, $ in a URI standing for the name.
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
                                "uv_run c:function 1 loop.html#c.$ -\n"
                                "uv_run.mode c:functionParam 1 loop.html#c.uv_run -\n"
                                "fmt::print cpp:function 1 api.html#_CPPv4N3fmt5printE -\n"
                                "a label std:label -1 user/basics.html#a-label A label\n";
    uLongf n = compressBound(static_cast<uLong>(entries.size()));
    std::string packed(n, '\0');
    compress(reinterpret_cast<Bytef*>(packed.data()), &n, reinterpret_cast<const Bytef*>(entries.data()), static_cast<uLong>(entries.size()));
    packed.resize(n);
    const std::string inv = "# Sphinx inventory version 2\n# Project: NumPy\n# Version: 2.1\n# The remainder of this file is compressed using zlib.\n" + packed;
    const SphinxNames names = sphinx_read(inv);
    std::string got;
    for (const auto& [domain, all] : names.domains)
        for (const auto& [name, uri] : all) got += domain + " " + name + " " + uri + "|";
    check("entries", got, "c uv_run loop.html#c.uv_run|cpp fmt::print api.html#_CPPv4N3fmt5printE|py numpy.array reference/generated/numpy.array.html#numpy.array|py numpy.ndarray reference/arrays.html#numpy.ndarray|");
    const auto found = [&](const char* domain, const char* name) {
        const std::string* const uri = names.find(domain, name);
        return uri ? *uri : std::string("none");
    };
    check("a name in its own domain alone", found("c", "uv_run") + " " + found("py", "uv_run") + " " + found("cpp", "print") + " " + found("rst", "x"), "loop.html#c.uv_run none none none");
    check("no inventory", std::to_string(sphinx_read("not one").read), "0");
    check("one by its first line", std::to_string(sphinx_inventory(inv)) + std::to_string(sphinx_inventory("<html>Sign in</html>")) + std::to_string(sphinx_inventory("")), "100");
    check("cut short, nothing", std::to_string(sphinx_read(inv.substr(0, inv.size() - packed.size() + 1)).read), "0");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("sphinxinv: all passed\n");
    return failed ? 1 : 0;
}
