// A Python project's dependencies read (pydeps.hpp): the pins of uv.lock,
// poetry.lock and a requirements file, names as pip compares them, the
// distribution a module is installed as.
#include <cstdio>
#include <map>
#include <string>

#include "pydeps.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string flat(const std::map<std::string, std::string>& m) {
    std::string out;
    for (const auto& [k, v] : m) out += k + "=" + v + " ";
    return out;
}

int main() {
    check("normal", normal_name("Zope.Interface_x"), "zope-interface-x");
    check("uv.lock", flat(lock_pins("version = 1\n\n[[package]]\nname = \"Requests\"\nversion = \"2.32.3\"\nsource = { registry = \"x\" }\n\n"
                                    "[[package]]\nname = \"typing_extensions\"\nversion = \"4.12.2\"\r\n",
                                    true)),
          "requests=2.32.3 typing-extensions=4.12.2 ");
    check("requirements", flat(lock_pins("# pinned\nnumpy==2.1.0  # the arrays\nrequests[socks]==2.32.3 ; python_version>'3'\n-e .\nflask>=3\n", false)),
          "numpy=2.1.0 requests=2.32.3 ");
    check("a module's distribution", distribution_of("sklearn.linear_model"), "scikit-learn");
    check("its own name", distribution_of("my_pkg.sub"), "my-pkg");
    check("a package of a namespace", distribution_of("google.protobuf.message"), "protobuf");
    check("another of it", distribution_of("google.cloud.storage"), "google-cloud-storage");
    check("a namespace alone: not known", distribution_of("google.maps"), "");
    check("a name imported from a module", distribution_of("requests.get"), "requests");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pydeps: all passed\n");
    return failed ? 1 : 0;
}
