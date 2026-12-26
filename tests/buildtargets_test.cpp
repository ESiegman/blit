// CMake's and Meson's targets read the same, the ones a file is built into,
// and Meson's commands with a build type and a target chosen (buildtargets.hpp).
#include <cstdio>
#include <string>

#include "buildtargets.hpp"
#include "cmakeproj.hpp"

using namespace blit;

static int failed = 0;
static void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static std::string names(const std::vector<BuildTarget>& ts) {
    std::string out;
    for (const BuildTarget& t : ts) out += (out.empty() ? "" : ", ") + t.name + " (" + t.kind + ")";
    return out;
}

static std::string of(const std::vector<BuildTarget>& ts, const std::string& file) {
    std::string by;
    const std::string out = names(targets_of_file(ts, file, &by));
    return out + (by.empty() ? "" : " by " + by);
}

// (As Meson 1.13 writes it, with less in each.)
static const char* const kMeson = R"([
{"name": "util", "id": "util@sta", "type": "static library", "defined_in": "/p/meson.build", "filename": ["/p/build/libutil.a"], "extra_files": ["/p/util.h"],
 "target_sources": [{"language": "c", "sources": ["/p/util.c"], "generated_sources": []}, {"linker": ["cc"], "parameters": []}], "subproject": null},
{"name": "app", "id": "app@exe", "type": "executable", "defined_in": "/p/meson.build", "filename": ["/p/build/app"], "extra_files": [],
 "target_sources": [{"language": "c", "sources": ["/p/app.c"], "generated_sources": []}], "subproject": null},
{"name": "app", "id": "ddc@@app@exe", "type": "executable", "defined_in": "/p/sub/meson.build", "filename": ["/p/build/sub/app"], "extra_files": [],
 "target_sources": [{"language": "c", "sources": ["/p/app.c"], "generated_sources": []}], "subproject": null},
{"name": "both", "id": "both@sha", "type": "shared library", "defined_in": "/p/meson.build", "filename": ["/p/build/libboth.so"], "extra_files": [],
 "target_sources": [{"language": "c", "sources": ["/p/both.c"], "generated_sources": []}], "subproject": null},
{"name": "both", "id": "both@sta", "type": "static library", "defined_in": "/p/meson.build", "filename": ["/p/build/libboth.a"], "extra_files": [],
 "target_sources": [{"language": "c", "sources": ["/p/both.c"], "generated_sources": []}], "subproject": null},
{"name": "gen", "id": "gen@cus", "type": "custom", "defined_in": "/p/meson.build", "filename": ["/p/build/x.txt"], "extra_files": [],
 "target_sources": [{"language": "unknown", "sources": ["gen.py"], "generated_sources": []}], "subproject": null}])";

int main() {
    const std::vector<BuildTarget> m = meson_build_targets(kMeson, "/p/build");
    is("Meson's, each by a name meson compile takes for it alone", names(m),
       "util (static library), ./app (executable), sub/app (executable), ./both:shared_library (shared library), ./both:static_library (static library), gen (custom)");
    is("a source's one", of(m, "/p/util.c"), "util (static library)");
    is("a file a target names beside its sources", of(m, "/p/util.h"), "util (static library)");
    is("a source of two", of(m, "/p/app.c"), "./app (executable), sub/app (executable)");
    is("a source named from the folder of its meson.build", of(m, "/p/gen.py"), "gen (custom)");
    is("nothing read", names(meson_build_targets("{not json", "/p/build")), "");

    CmakeModel c;
    c.targets.push_back({"app", "EXECUTABLE", {}, {"/p/src/main.cpp", "/p/src/geo.cpp"}, {"/p/include/listed.h"}, {}});
    c.targets.push_back({"core", "STATIC_LIBRARY", {}, {"/p/lib/geo.cpp", "/p/lib/a.cpp"}, {}, {}});
    c.targets.push_back({"heads", "INTERFACE_LIBRARY", {}, {}, {"/p/include/geo.h"}, {}});
    c.targets.push_back({"docs", "UTILITY", {}, {}, {"/p/docs/index.md"}, {}});
    const std::vector<BuildTarget> t = cmake_build_targets(c);
    is("CMake's, but an interface library, which is not built", names(t), "app (executable), core (static library), docs (custom target)");
    is("a source's", of(t, "/p/src/geo.cpp"), "app (executable)");
    is("a header its target names", of(t, "/p/include/listed.h"), "app (executable)");
    is("a header beside the source of its name", of(t, "/p/lib/geo.h"), "core (static library) by /p/lib/geo.cpp");
    is("one in another folder than any source of its name: the first's", of(t, "/p/include/geo.h"), "app (executable) by /p/src/geo.cpp");
    is("a custom target's", of(t, "/p/docs/index.md"), "docs (custom target)");
    is("a file of none", of(t, "/p/README.md"), "");
    is("a file with no name but its extension", of(t, "/p/.clangd"), "");

    is("nothing chosen", with_meson("meson compile -C build", "", ""), "meson compile -C build");
    is("a target", with_meson("meson compile -C 'my build'", "", "sub/app"), "meson compile -C 'my build' sub/app");
    is("a type: the folder told it before", with_meson("meson compile -C 'my build'", "release", "app"), "meson configure 'my build' --buildtype=release && meson compile -C 'my build' app");
    is("the first build: set up with it", with_meson("meson setup build && meson compile -C build", "debugoptimized", "app"), "meson setup build --buildtype=debugoptimized && meson compile -C build app");
    is("set up again with it", with_meson("meson setup --reconfigure build", "minsize", "app"), "meson setup --reconfigure build --buildtype=minsize");
    is("the tests of a folder of that type", with_meson("meson test -C build", "release", "app"), "meson configure build --buildtype=release && meson test -C build");
    is("a clean is of it all", with_meson("meson compile -C build --clean", "release", "app"), "meson compile -C build --clean");
    is("a type the task names", with_meson("meson setup build --buildtype=plain", "release", ""), "meson setup build --buildtype=plain");

    is("the folder a command builds", build_dir_named("cmake -S . -B build && cmake --build 'my build' --parallel"), "my build");
    is("Meson's", build_dir_named("meson setup out/d && meson compile -C out/d"), "out/d");
    is("none", build_dir_named("make -j8"), "");
    if (!failed) std::printf("buildtargets: ok\n");
    return failed != 0;
}
