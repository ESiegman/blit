// Task runners' files (taskfiles.hpp, toml.hpp): TOML as JSON (tables,
// arrays of tables, dotted keys, strings of all four kinds, and where a
// file stops being TOML), a justfile's recipes (parameters, attributes,
// imports, modules, what looks like a recipe and is none), and pixi's tasks
// (features and their environments, platforms, arguments, pyproject.toml).
#include <cstdio>
#include <map>
#include <string>

#include "taskfiles.hpp"
#include "toml.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string toml(std::string_view text) {
    std::string js;
    size_t line = 0;
    return toml_to_json(text, &js, &line) ? js : "line " + std::to_string(line);
}

static std::string text_of(const std::vector<RunnerTask>& tasks) {
    std::string out;
    for (const RunnerTask& t : tasks) {
        out += (out.empty() ? "" : " | ") + t.name;
        if (!t.asks.empty()) out += "(" + t.asks + ")";
        if (t.typed) out += "?";
        for (const std::string& e : t.envs) out += " @" + e;
    }
    return out;
}

int main() {
    // ---- TOML
    check("keys, tables, dotted keys", toml("a = 1\nb.c = true\n[t]\nx = \"y\"\n[t.u]\nz = [1, 2,\n  3, ] # a comment\n"), R"({"a":1,"b":{"c":true},"t":{"x":"y","u":{"z":[1,2,3]}}})");
    check("arrays of tables", toml("[[p]]\nn = 1\n[[p]]\nn = 2\n[p.q]\nr = 3\n"), R"({"p":[{"n":1},{"n":2,"q":{"r":3}}]})");
    check("strings", toml("a = \"x\\ty\\u00e9\"\nb = 'c:\\d'\nc = \"\"\"\none\ntwo \\\n   three\"\"\"\nd = '''\nit's'''\n"), "{\"a\":\"x\\ty\xC3\xA9\",\"b\":\"c:\\\\d\",\"c\":\"one\\ntwo three\",\"d\":\"it's\"}");
    check("inline tables, quoted keys", toml("t = { cmd = \"make\", \"a b\" = [ { x = 1 } ] }\n"), R"({"t":{"cmd":"make","a b":[{"x":1}]}})");
    check("a line that is no TOML", toml("a = 1\n\nb = \n"), "line 3");
    check("a string that does not end", toml("a = 1\nb = \"x\n"), "line 2");
    check("a key twice", toml("a = 1\na = 2\n"), "line 2");

    // ---- just
    std::map<std::string, std::string> files;
    const RunnerRead read = [&](const std::string& p, std::string* out) {
        const auto f = files.find(p);
        if (f == files.end()) return false;
        *out = f->second;
        return true;
    };
    const RunnerOs on_linux{true, false, "linux-64"}, on_mac{false, true, "osx-arm64"};
    const char* const plain = R"(set shell := ["bash", "-uc"]
version := "1.0"
long := '''
fake: thing
'''
alias b := build
export RUST_LOG := "debug"

# Builds it.
default: build test
@build TARGET="all" *FLAGS:
    make {{TARGET}} {{FLAGS}}
    not-a-recipe: here
test: (build "all")
    ./t
deploy host +files:
    scp {{files}} {{host}}
_hidden:
    true
[private]
secret:
    true
[confirm("Sure?")]
clean:
    rm -rf build
[linux]
open:
    xdg-open .
[macos]
[group('desk')]
open:
    open .
[windows]
winonly:
    dir
greet name=(uppercase("a:b") + "c") $MODE='x:y': && test
    echo hi
)";
    check("a justfile", text_of(just_recipes(plain, on_linux, read)), "default | build | test | deploy(host +files) | clean? | open | greet");
    check("another system's recipes", text_of(just_recipes("[linux]\na:\n  x\n[macos]\nb:\n  x\n[unix]\nc:\n  x\n", on_mac, read)), "b | c");
    check("a machine that is not known", text_of(just_recipes("[linux]\na:\n  x\n[macos]\nb:\n  x\n[windows]\nc:\n  x\n", RunnerOs{}, read)), "a | b");
    files = {{"ci/common.just", "lint:\n  x\nimport 'more.just'\n"}, {"ci/more.just", "fmt:\n  x\n"}, {"docs/mod.just", "serve port:\n  x\nmod api\n"}, {"docs/api.just", "gen:\n  x\n"}};
    check("imports and modules", text_of(just_recipes("import 'ci/common.just'\nimport? 'none.just'\nmod docs\nmod? gone\nall:\n  x\n", on_linux, read)), "lint | fmt | docs::serve(port) | docs::api::gen | all");
    files = {{"me.just", "import 'me.just'\na:\n  x\n"}};
    check("a file that imports itself", text_of(just_recipes("import 'me.just'\n", on_linux, read)), "a");

    // ---- pixi
    const auto pixi = [&](std::string_view text, bool py, const RunnerOs& os) {
        std::vector<RunnerTask> out;
        size_t line = 0;
        return pixi_tasks(text, py, os, &out, &line) ? text_of(out) : "line " + std::to_string(line);
    };
    const char* const toml_file = R"([workspace]
name = "x"
[tasks]
build = "make"
test = { cmd = "pytest", depends-on = ["build"] }
_inner = "true"
greet = { cmd = "echo {{ who }}", args = ["who", { arg = "how", default = "hi" }] }
opt = { cmd = "echo", args = [{ arg = "a", default = "b" }] }
[target.linux-64.tasks]
gpu = "nvidia-smi"
[target.osx-arm64.tasks]
metal = "xctrace"
[feature.lint.tasks]
lint = "ruff check"
[feature.py.tasks]
unit = "pytest"
[feature.unused.tasks]
never = "true"
[environments]
lint = { features = ["lint"], no-default-feature = true }
py311 = ["py"]
py312 = ["py"]
)";
    check("pixi.toml", pixi(toml_file, false, on_linux), "gpu | build | test | greet(who how=hi) | opt | lint @lint | unit @py311 @py312");
    check("pixi.toml, on a Mac", pixi(toml_file, false, on_mac), "metal | build | test | greet(who how=hi) | opt | lint @lint | unit @py311 @py312");
    check("pyproject.toml", pixi("[project]\nname = 'x'\n[tool.pixi.tasks]\nserve = 'python -m http.server'\n", true, on_linux), "serve");
    check("one that is being typed", pixi("[tasks]\nbuild = \n", false, on_linux), "line 2");

    if (!failed) std::printf("taskfiles: all good\n");
    return failed ? 1 : 0;
}
