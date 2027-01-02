// The architecture's rules (src/editor/archrules.hpp and what it rests on):
// TOML read, each file's dependencies in C++ and Python, the rules held
// against them, the baseline, what to cut to break a cycle, what modules
// show to each other, and a project followed as it is typed in. With a
// folder given (blit's own), its layers.toml holds against its sources.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "archlive.hpp"
#include "archnames.hpp"
#include "archpages.hpp"
#include "archrules.hpp"
#include "fsio.hpp"
#include "tomllines.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}
static std::string names(const std::vector<ArchName>& v) {
    std::string out;
    for (const ArchName& n : v) out += (out.empty() ? "" : " ") + n.name + ":" + n.kind + ":" + std::to_string(n.line);
    return out;
}
static ArchFile file(const char* path, const char* text) { return {path, text, 0}; }
static std::string deps_of(const std::vector<ArchFile>& files) {
    std::string out;
    for (const ArchDep& d : arch_deps(files)) out += (out.empty() ? "" : " ") + d.from + ":" + std::to_string(d.line) + ">" + d.to;
    return out;
}
static ArchRules rules_of(const std::string& text) {
    ArchRules r;
    std::vector<ArchMistake> wrong;
    check("the rules read", arch_rules_read(text, &r, &wrong));
    for (const ArchMistake& m : wrong) check("nothing wrong with them", std::to_string(m.line) + ": " + m.why, "");
    return r;
}
static std::string wrong_of(const std::string& text) {
    ArchRules r;
    std::vector<ArchMistake> wrong;
    if (!arch_rules_read(text, &r, &wrong)) return "not rules";
    std::string out;
    for (const ArchMistake& m : wrong) out += (out.empty() ? "" : " | ") + std::to_string(m.line) + ": " + m.why;
    return out;
}
static std::string breaks_of(const ArchVerdict& v) {
    std::string out;
    for (const ArchBreak& b : v.breaks) out += (out.empty() ? "" : " | ") + b.dep.from + ":" + std::to_string(b.dep.line) + (b.known ? " (known) " : " ") + b.message;
    return out;
}
static std::vector<std::string> paths(const std::vector<ArchFile>& files) {
    std::vector<std::string> out;
    for (const ArchFile& f : files) out.push_back(f.path);
    return out;
}
static ArchVerdict held(const std::string& rules, const std::vector<ArchFile>& files, const std::string& baseline = {}) {
    return arch_check(rules_of(rules), paths(files), arch_deps(files), arch_baseline(baseline));
}

static void toml() {
    TomlValue t;
    std::string why;
    u32 line = 0;
    check("TOML read", toml_read("# a comment\n"
                                 "title = \"a \\\"b\\\" \\u00e9\"  # after\n"
                                 "raw = 'C:\\dir'\n"
                                 "n = 1_000\nhex = 0xff\nf = -2.5e1\non = true\nday = 2026-12-24 10:00:00\n"
                                 "list = [\n  \"one\",  # first\n  \"two\",\n]\n"
                                 "long = \"\"\"\nx\ny\"\"\"\n"
                                 "in = { a = 1, b.c = \"d\" }\n"
                                 "[a.b]\nk = \"v\"\n[[a.c]]\nk = 1\n[[a.c]]\nk = 2\n",
                                 &t, &why, &line));
    check("a string's escapes", t.find("title")->text, "a \"b\" \xC3\xA9");
    check("a literal string", t.find("raw")->text, "C:\\dir");
    check("numbers", t.find("n")->number == 1000 && t.find("hex")->number == 255 && t.find("f")->number == -25);
    check("true, a date", t.find("on")->number == 1 && t.find("day")->kind == TomlValue::kDate);
    check("an array over lines", joined(t.find("list")->strings()), "one two");
    check("a string over lines", t.find("long")->text, "x\ny");
    check("an inline table, a dotted key", t.find("in")->find("b")->find("c")->text, "d");
    check("a table in a table", t.find("a")->find("b")->find("k")->text, "v");
    check("an array of tables, its lines", t.find("a")->find("c")->items.size() == 2 && t.find("a")->find("c")->items[1].line == 21);
    auto bad = [](const char* text) {
        TomlValue v;
        std::string w;
        u32 l = 0;
        return toml_read(text, &v, &w, &l) ? std::string("read") : std::to_string(l) + ": " + w;
    };
    check("no value", bad("a = 1\nb = \n"), "2: A value expected here");
    check("a bare word", bad("a = yes\n"), "1: \"yes\" is no value (a string is written in quotes)");
    check("an open string", bad("a = \"x\n"), "1: A string that is not closed");
    check("twice", bad("a = 1\na = 2\n"), "2: \"a\" is given twice");
    check("a table twice", bad("[a]\n[a]\n"), "2: [a] is given twice");
    check("an open array", bad("a = [1,\n2"), "2: An array that is not closed");
    check("something after it", bad("a = 1 b\n"), "1: Something after the value that is no comment");
}

static void dependencies() {
    check("C++: beside it, by its path's end, the nearest of two; not in a comment, a raw string or the middle of a line",
          deps_of({file("a/util.h", ""), file("a/x.cpp", "// #include \"b/only.h\"\n#include \"util.h\"\n#  include <only.h>\nauto s = R\"(\n#include \"b/util.h\"\n)\";\nauto c = '\"';\n#include \"deep/util.h\"\n"),
                   file("b/deep/util.h", ""), file("b/only.h", ""), file("b/util.h", ""), file("c/deep/util.h", "")}),
          "a/x.cpp:2>a/util.h a/x.cpp:3>b/only.h a/x.cpp:8>b/deep/util.h");
    check("<time.h> is the system's, \"time.h\" the project's", deps_of({file("a.c", "#include <time.h>\n"), file("b.c", "#include \"time.h\"\n"), file("time.h", "")}), "b.c:1>time.h");
    check("Python: absolute, relative, over lines, a module of a package, not what a docstring shows",
          deps_of({file("shop/__init__.py", ""), file("shop/api/__init__.py", ""),
                   file("shop/api/views.py", "\"\"\"Say:\nimport shop.db\n\"\"\"\nfrom shop.domain import (\n    orders,  # these\n    users,\n)\nfrom ..db import tables as t\nimport json, shop.util\n"),
                   file("shop/db/__init__.py", ""), file("shop/db/tables.py", ""), file("shop/domain/__init__.py", ""), file("shop/domain/orders.py", ""), file("shop/domain/users.py", ""),
                   file("shop/json.py", ""), file("shop/util.py", "")}),
          "shop/api/views.py:4>shop/domain/__init__.py shop/api/views.py:4>shop/domain/orders.py shop/api/views.py:4>shop/domain/users.py shop/api/views.py:8>shop/db/__init__.py "
          "shop/api/views.py:8>shop/db/tables.py shop/api/views.py:9>shop/util.py");
    check("Python: from a folder under the root, the importing file's first",
          deps_of({file("a/lib/mod.py", ""), file("b/lib/mod.py", ""), file("b/main.py", "import lib.mod\n"), file("src/pkg/x.py", ""), file("tests/t.py", "import pkg.x\n")}),
          "b/main.py:1>b/lib/mod.py tests/t.py:1>src/pkg/x.py");
}

static const std::vector<ArchFile>& firmware() {
    static const std::vector<ArchFile> f = {
        file("app/main.c", "#include \"hal/gpio.h\"\n#include \"drivers/spi_regs.h\"\n"),
        file("app/ui.h", "void ui(void);\n"),
        file("drivers/spi.c", "#include \"spi.h\"\n#include \"hal/gpio.h\"\n#include \"app/ui.h\"\n"),
        file("drivers/spi.h", ""),
        file("drivers/spi_regs.h", ""),
        file("hal/gpio.h", ""),
        file("tools/gen.py", ""),
    };
    return f;
}
static const char* kFirmware = "[[layer]]\nname = \"app\"\nfiles = [\"app/**\"]\n\n[[layer]]\nname = \"drivers\"\nfiles = [\"drivers/**\"]\npublic = [\"drivers/spi.h\"]\n\n"
                               "[[layer]]\nname = \"hal\"\nfiles = [\"hal/**\"]\nuses = []\n";

static void rules() {
    const ArchVerdict v = held(kFirmware, firmware());
    check("in the file's order: a layer below may be used, one above not; what is not public",
          breaks_of(v), "app/main.c:2 spi_regs.h is drivers's own: the others may use only drivers/spi.h | drivers/spi.c:3 drivers may not use app, which is above it");
    check("files in no layer", joined(v.unlisted), "tools/gen.py");
    check("uses said: only those", breaks_of(held("[[layer]]\nname = \"a\"\nfiles = [\"app/**\"]\nuses = [\"d\"]\n[[layer]]\nname = \"d\"\nfiles = [\"drivers/**\"]\nuses = [\"*\"]\n[[layer]]\nname = \"h\"\nfiles = [\"hal/**\"]\n",
                                                  firmware())),
          "app/main.c:1 a may not use h: it uses only d");
    check("forbidden, but for some; its reason",
          breaks_of(held("[[forbid]]\nfrom = \"**/*.c\"\nto = [\"hal/**\", \"app/ui.h\"]\nexcept = \"app/*\"\nwhy = \"through the driver's own header\"\n", firmware())),
          "drivers/spi.c:2 **/*.c may not use hal/**, app/ui.h: through the driver's own header | drivers/spi.c:3 **/*.c may not use hal/**, app/ui.h: through the driver's own header");
    const ArchVerdict a = held(std::string(kFirmware) + "[[allow]]\nfrom = \"drivers\"\nto = \"app/ui.h\"\nwhy = \"till the callback\"\n[[allow]]\nfrom = \"hal\"\nto = \"app\"\n", firmware());
    check("allowed: said no more; an allow nothing needs", breaks_of(a) + " idle " + std::to_string(a.idle.size() == 1 ? a.idle[0] : 0),
          "app/main.c:2 spi_regs.h is drivers's own: the others may use only drivers/spi.h idle 18");
    check("excluded files break nothing, and are in no list", breaks_of(held("exclude = [\"drivers/**\", \"tools/**\"]\n" + std::string(kFirmware), firmware())), "");
    const ArchRules x = rules_of("exclude = [\"gen/**\", \"**/*.pb.h\"]\nseverity = \"warning\"\n[[forbid]]\nfrom = \"a/*\"\nto = \"b/*\"\n");
    check("a folder left out whole, a file by its name", x.excluded("gen") && x.excluded("gen/a/b.c") && x.excluded("x/y.pb.h") && !x.excluded("x") && x.severity == 2);

    // (A layer's files are given as .gitignore's are: a set of characters, and one character.)
    check("a set in a pattern", breaks_of(held("[[layer]]\nname = \"a\"\nfiles = [\"[ax]pp/**\"]\n[[layer]]\nname = \"d\"\nfiles = [\"drivers/sp?.[ch]\"]\nuses = []\n", firmware())), "drivers/spi.c:3 d may not use a: it uses no other layer");

    // Python, by the same rules.
    const std::vector<ArchFile> shop = {file("shop/api/views.py", "from shop.domain import orders\n"), file("shop/db/tables.py", "from shop.api import views\n"), file("shop/domain/orders.py", "import shop.db.tables\n")};
    const char* order = "no_cycles = [\"layers\", \"files\"]\n[[layer]]\nname = \"api\"\nfiles = [\"shop/api/**\"]\n[[layer]]\nname = \"domain\"\nfiles = [\"shop/domain/**\"]\n[[layer]]\nname = \"db\"\nfiles = [\"shop/db/**\"]\n";
    check("Python: the layer above imported; its cycle not said twice", breaks_of(held(order, shop)), "shop/db/tables.py:1 db may not use api, which is above it");

    check("another tool's file", wrong_of("[tool]\nx = 1\n"), "not rules");
    check("what is wrong with the rules, at their lines",
          wrong_of("colour = 1\n[[layer]]\nname = \"a\"\nfiles = \"a/**\"\nuses = [\"b\"]\n[[layer]]\nfiles = [\"b/**\"]\n[[forbid]]\nfrom = \"c\"\nto = \"a\"\n[[allow]]\nto = \"a\"\n"),
          "1: No such setting: colour (exclude, severity, no_cycles, [[layer]], [[forbid]], [[allow]]) | 5: uses names no layer: b | 6: A layer needs a name | "
          "8: No layer is named c (a file is written with its folder or ending) | 11: [[allow]] needs a from and a to");
    check("half typed", wrong_of("[[layer]]\nname = \"a\"\nfiles = [\"a/**\"]\nuses = [\n"), "5: An array that is not closed");
}

static void baseline() {
    const std::string saved = arch_baseline_text(held(kFirmware, firmware()));
    check("saved, one line each", arch_baseline(saved).contains("layer drivers/spi.c -> app/ui.h") && arch_baseline(saved).contains("private app/main.c -> drivers/spi_regs.h") && arch_baseline(saved).size() == 2);
    std::vector<ArchFile> files = firmware();
    check("nothing new", std::to_string(held(kFirmware, files, saved).fresh()), "0");
    files[2].text = "\n\n#include \"app/ui.h\"\n";  // (moved: the same break)
    files[5].text = "#include \"app/ui.h\"\n";
    files[0].text = "";  // (mended)
    const ArchVerdict v = held(kFirmware, files, saved);
    check("a new one told from the old", breaks_of(v), "drivers/spi.c:3 (known) drivers may not use app, which is above it | hal/gpio.h:1 hal may not use app: it uses no other layer");
    check("one new", std::to_string(v.fresh()), "1");
    check("the mended one", joined(v.mended), "private app/main.c -> drivers/spi_regs.h");

    std::vector<ArchFile> ring = {file("a.h", "#include \"b.h\"\n"), file("b.h", "#include \"a.h\"\n"), file("c.h", "")};
    const char* files_only = "no_cycles = \"files\"\n[[layer]]\nname = \"all\"\nfiles = [\"**\"]\n";
    const std::string had = arch_baseline_text(held(files_only, ring));
    check("a cycle in the baseline", held(files_only, ring, had).fresh() == 0 && held(files_only, ring).fresh() == 1);
    ring[1].text = "#include \"a.h\"\n#include \"c.h\"\n", ring[2].text = "#include \"a.h\"\n";
    check("the cycle grown: new", held(files_only, ring, had).fresh() > 0);
    ring[0].text = "";
    check("the cycle gone: mended", joined(held(files_only, ring, had).mended), "cycle of files: a.h | b.h");
}

static ArchEdges graph(std::initializer_list<std::tuple<const char*, const char*, int>> es) {
    ArchEdges out;
    for (const auto& [a, b, n] : es)
        for (int k = 0; k < n; ++k) out[{a, b}].push_back({std::string(a) + ".c", std::string(b) + ".h", static_cast<u32>(k + 1), ""});
    return out;
}
static std::string cuts_of(const std::vector<ArchCycle>& cs) {
    std::string out;
    for (const ArchCycle& c : cs) {
        out += (out.empty() ? "" : " | ") + joined(c.members) + ":";
        for (const ArchCut& x : c.cuts) out += " " + x.from + ">" + x.to;
    }
    return out;
}
// Whether the edges but for the cuts have no cycle.
static bool free_of_cycles(ArchEdges e, const std::vector<ArchCycle>& cs) {
    for (const ArchCycle& c : cs)
        for (const ArchCut& x : c.cuts) e.erase({x.from, x.to});
    return arch_cycles(e).empty();
}

static void cycles() {
    check("no cycle", cuts_of(arch_cycles(graph({{"a", "b", 1}, {"b", "c", 1}, {"a", "c", 1}}))), "");
    const std::vector<ArchCycle> two = arch_cycles(graph({{"a", "b", 5}, {"b", "a", 1}, {"b", "c", 3}, {"c", "a", 2}, {"x", "y", 1}, {"y", "x", 2}, {"c", "x", 1}}));
    check("the fewest lines to cut in each", cuts_of(two), "a b c: b>a c>a | x y: x>y");
    check("a way round", arch_ring_text(two[0]), "b \xE2\x86\x92 a \xE2\x86\x92 b");
    check("one edge that both rings share", cuts_of(arch_cycles(graph({{"a", "b", 1}, {"b", "c", 1}, {"c", "a", 1}, {"b", "d", 1}, {"d", "a", 1}}))), "a b c d: a>b");
    check("what the rules forbid is cut first", cuts_of(arch_cycles(graph({{"a", "b", 1}, {"b", "a", 2}}), [](const ArchCut& c) { return c.from == "b" ? 2u : 3u; })), "a b: b>a");
    // Against every subset, for graphs of 5 nodes.
    u32 seed = 7;
    auto next = [&] { return seed = seed * 1103515245u + 12345u, seed >> 16; };
    for (int round = 0; round < 40; ++round) {
        ArchEdges e;
        std::vector<std::pair<std::string, std::string>> keys;
        for (char a = 'a'; a < 'f'; ++a)
            for (char b = 'a'; b < 'f'; ++b)
                if (a != b && next() % 5 < 2) {
                    const std::pair<std::string, std::string> k{std::string(1, a), std::string(1, b)};
                    e[k].resize(1 + next() % 4), keys.push_back(k);
                }
        const std::vector<ArchCycle> got = arch_cycles(e);
        size_t cost = 0, least = ~size_t{0};
        for (const ArchCycle& c : got)
            for (const ArchCut& x : c.cuts) cost += x.deps.size();
        std::vector<std::vector<size_t>> out(5);
        for (size_t set = 0; keys.size() < 14 && set < (size_t{1} << keys.size()); ++set) {
            size_t sum = 0;
            for (auto& o : out) o.clear();
            for (size_t k = 0; k < keys.size(); ++k)
                if (set >> k & 1) sum += e[keys[k]].size();
                else out[static_cast<size_t>(keys[k].first[0] - 'a')].push_back(static_cast<size_t>(keys[k].second[0] - 'a'));
            if (sum >= least) continue;
            int n = 0;
            arch_components(out, &n);
            if (n == 5) least = sum;
        }
        check("no cycle is left", free_of_cycles(e, got));
        if (keys.size() < 14) check("and no fewer would do", std::to_string(cost), std::to_string(least));
    }
    // Too large for the exact way: a ring of 200 with chords, one line of which closes it.
    ArchEdges big;
    auto name = [](int k) { return "f" + std::to_string(1000 + k); };
    for (int k = 0; k < 199; ++k) {
        big[{name(k), name(k + 1)}].resize(1);
        if (k + 7 < 200) big[{name(k), name(k + 7)}].resize(1);
    }
    big[{name(199), name(0)}].resize(1);
    const std::vector<ArchCycle> c = arch_cycles(big);
    check("a large ring: the one line", c.size() == 1 && c[0].cuts.size() == 1 && c[0].cuts[0].from == name(199) && !c[0].fewest);
}

static void shown() {
    check("C++'s names",
          names(arch_names("a.hpp", "#pragma once\n#define GUARD\n#define TWICE(x) ((x) * 2)\nnamespace n {\nstruct Ahead;\nstruct Point {\n    int x = 0;\n    int len() const { return x; }\n};\n"
                                    "enum Kind : int { kOne, kTwo = 2 };\nenum class Mode { kFast };\ntemplate <class T, int N = 3>\nT twice(T v) {\n    return v * 2;\n}\n"
                                    "using Names = std::vector<int>;\ntypedef int (*Hook)(int);\ninline constexpr int kMost = 3;\nextern int count;\n[[nodiscard]] std::map<int, int> made(const Point& p);\n"
                                    "int Point::len() const { return 0; }\nbool operator==(const Point&, const Point&);\nnamespace detail {\nint hidden();\n}\nstruct Point make_point(void);\n"
                                    "template <class T>\nconcept Small = sizeof(T) < 4;\n}  // namespace n\nextern \"C\" {\nvoid c_call(void);\n}\n")),
          "TWICE:macro:3 Point:class:6 Kind:type:10 Mode:type:11 twice:function:13 Names:type:16 Hook:type:17 kMost:variable:18 count:variable:19 made:function:20 make_point:function:26 "
          "Small:type:28 c_call:function:31");
    check("a plain enum's values", joined(arch_names("a.h", "enum { kA, kB = 4 };\nenum E { kC };\n")[2].also), "kC");
    check("C's statics are its own", names(arch_names("a.c", "static int mine(void) { return 1; }\nint ours(void) { return mine(); }\n")), "ours:function:2");
    check("Python's names",
          names(arch_names("a.py", "\"\"\"def doc(): pass\"\"\"\nimport os\nLIMIT = 3\n_own = 1\nx: int = 2\nif x == 3:\n    y = 1\ndef run(\n    a=1,\n):\n    inner = 1\nasync def go(): pass\nclass Shop:\n    size = 1\n")),
          "LIMIT:variable:3 x:variable:5 run:function:8 go:function:12 Shop:class:13");
    check("and its __all__", names(arch_names("a.py", "__all__ = [\n    \"run\", '_odd',\n]\ndef run(): pass\ndef other(): pass\n_odd = 1\n")), "run:function:4 _odd:variable:6");

    const std::vector<ArchFile> files = {file("app/a.c", "#include \"hal/all.h\"\nint main(void) { return gpio_read(PIN_A); }\n"), file("app/b.c", "#include \"hal/all.h\"\n// gpio_write is not used\n"),
                                         file("hal/all.h", "#include \"gpio.h\"\n"), file("hal/gpio.h", "enum pins { PIN_A, PIN_B };\nint gpio_read(int);\nvoid gpio_write(int, int);\n"), file("hal/own.h", "")};
    const std::vector<ArchDep> deps = arch_deps(files);
    const std::vector<ArchShown> s = arch_shown(files, deps, [](const std::string& p) { return arch_module(p, 1); });
    check("the modules", s.size() == 2 && s[0].module == "app" && s[0].files.empty() && s[1].module == "hal" && s[1].files.size() == 1 && s[1].own == 2);
    check("who uses its file", joined(s[1].files[0].users) + " of " + joined(s[1].files[0].modules), "app/a.c app/b.c of app");
    const std::vector<ArchFile> direct = {files[3], file("app/a.c", "#include \"hal/gpio.h\"\nint main(void) { return gpio_read(PIN_A); }\n")};
    const std::vector<ArchShown> d = arch_shown(direct, arch_deps(direct), [](const std::string& p) { return arch_module(p, 1); });
    check("its names used, and not", names(d[1].files[0].used) + " / " + names(d[1].files[0].unused), "pins:type:1 gpio_read:function:2 / gpio_write:function:3");
    check("an include's own path is no use", joined(arch_used(file("a.c", "# include \"gpio_read/pins.h\"\n"), direct[0])), "");
    check("what an include is there for", joined(arch_used(direct[1], direct[0])), "pins gpio_read");
}

// The three views of the modules' cycles: the matrix's page, the sketch's list and the report of what to cut. Each as "a b: 2 lines".
static std::string matrix_cycles(const ArchModules& m, const ArchDsm& d) {
    std::vector<std::string> of(m.cycles.size());
    for (size_t k = 0; k < d.names.size(); ++k)
        if (d.cycle[k] >= 0) of[static_cast<size_t>(d.cycle[k])] += (of[static_cast<size_t>(d.cycle[k])].empty() ? "" : " ") + d.names[k];
    std::string out;
    for (const std::string& s : of) out += s + "; ";
    return out;
}
static std::string page_cycles(const std::string& md, const std::string& from, const std::string& to, const std::string& head, const std::string& end) {
    const size_t lo = md.find(from), hi = std::min(md.find(to, lo + 1), md.size());
    std::string out;
    for (size_t at = md.find(head, lo); at < hi; at = md.find(head, at + 1)) {
        std::string one = md.substr(at + head.size(), md.find(end, at + head.size()) - at - head.size());
        std::erase(one, ',');
        out += one + "; ";
    }
    return out;
}
static void agree(const char* what, const ArchModules& m, const std::string& want) {
    const ArchDsm d = arch_dsm(m);
    const std::string matrix = arch_matrix_page(m, d), cuts = arch_cuts_page("/p", m.word(), m.cycles, {}, {});
    check((std::string(what) + ": the matrix's marks").c_str(), matrix_cycles(m, d), want);
    check((std::string(what) + ": the list the matrix and the sketch have").c_str(), page_cycles(arch_cycles_section(m), "## Cycles", "\n## ", "- **", "**"), want);
    check((std::string(what) + ": the list is on the matrix's page").c_str(), matrix.ends_with(arch_cycles_section(m)));
    check((std::string(what) + ": the cut report").c_str(), page_cycles(cuts, "## Between " + std::string(m.word()), "\n## ", "### ", "\n"), want);
    std::string marks;
    for (size_t k = 0; k < m.cycles.size(); ++k) {
        check((std::string(what) + ": a mark links to its cycle").c_str(), matrix.find("[\xE2\x86\xBB](blit-arch:cuts:" + std::to_string(k) + ")") != std::string::npos);
        const u32 line = arch_cuts_line(cuts, k);
        size_t at = 0;
        for (u32 n = 0; n < line; ++n) at = cuts.find('\n', at) + 1;
        check((std::string(what) + ": the link's line").c_str(), cuts.compare(at, 4, "### ") == 0);
    }
    const size_t n = d.names.size();
    for (size_t r = 0; r < n; ++r)
        for (size_t c = r + 1; c < n; ++c)
            if (d.cells[r][c] && !d.excepted[r * n + c]) check((std::string(what) + ": above the diagonal is in a cycle").c_str(), d.cycle[r] >= 0 && d.cycle[r] == d.cycle[c]);
}
static std::string arrows(const std::set<std::pair<std::string, std::string>>& es) {
    std::string out;
    for (const auto& [a, b] : es) out += (out.empty() ? "" : " ") + a + ">" + b;
    return out;
}
static std::string arrows(const ArchEdges& es) {
    std::set<std::pair<std::string, std::string>> out;
    for (const auto& [e, ds] : es) out.insert(e);
    return arrows(out);
}

static void views() {
    auto of = [](const std::string& rules, const std::vector<ArchFile>& files) { return arch_modules(rules.empty() ? ArchRules{} : rules_of(rules), paths(files), arch_deps(files)); };
    // Two folders in one layer, a folder in two: by folder there is another cycle than by layer.
    const std::vector<ArchFile> files = {file("ui/view.c", "#include \"lib/public.h\"\n"), file("ui/view.h", ""), file("net/wire.c", "#include \"ui/view.h\"\n#include \"lib/inner.h\"\n"), file("net/wire.h", ""),
                                         file("lib/public.h", ""), file("lib/public.c", "#include \"net/wire.h\"\n"), file("lib/inner.h", "")};
    agree("by folder", of("", files), "lib net ui; ");
    const std::string split = "[[layer]]\nname = \"front end\"\nfiles = [\"ui/**\", \"net/**\"]\n[[layer]]\nname = \"api\"\nfiles = [\"lib/public.*\"]\n[[layer]]\nname = \"inner\"\nfiles = [\"lib/**\"]\nuses = []\n";
    const ArchModules m = of(split, files);
    agree("by layer", m, "api front end; ");
    const ArchSketch s = arch_rules_sketch(m.rules);
    check("the sketch's parts", joined(s.boxes), "front end api inner");
    check("and its arrows", arrows(s.edges), "api>inner front end>api front end>inner");
    const ArchReflexion r = arch_rules_reflexion(m, s);
    check("as allowed, not allowed, never used", arrows(r.convergent) + " | " + arrows(r.divergent) + " | " + arrows(r.absent), "front end>api front end>inner | api>front end | ");
    check("drawn, each name its box's label", arch_reflexion_mermaid(s, r),
          "flowchart TD\n    layer1[\"front end\"]\n    layer2[\"api\"]\n    layer3[\"inner\"]\n    layer1 --> layer2\n    layer1 --> layer3\n"
          "    layer2 -->|1 dependency not allowed| layer1\n    linkStyle 2 stroke:#e5534b,stroke-width:2px,color:#e5534b\n");
    // What an [[allow]] lets be closes no cycle in any of them.
    const ArchModules let = of(split + "[[allow]]\nfrom = \"api\"\nto = \"front end\"\n", files);
    agree("with an exception", let, "");
    const ArchDsm d = arch_dsm(let);
    check("its dependency is in the matrix all the same, marked", arch_matrix_page(let, d).find(") \xE2\x9C\x93 |") != std::string::npos);
    const ArchReflexion lr = arch_rules_reflexion(let, s);
    check("and in the sketch", arrows(lr.excepted) + " | " + arrows(lr.divergent), "api>front end | ");
    // `uses` said: one never used is missed, but not what may use any.
    const ArchModules u = of("[[layer]]\nname = \"ui\"\nfiles = [\"ui/**\"]\nuses = [\"lib\", \"net\"]\n[[layer]]\nname = \"net\"\nfiles = [\"net/**\"]\nuses = [\"*\"]\n[[layer]]\nname = \"lib\"\nfiles = [\"lib/**\"]\nuses = []\n"
                             "[[forbid]]\nfrom = \"net\"\nto = \"lib/inner.h\"\n", files);
    const ArchReflexion ur = arch_rules_reflexion(u, arch_rules_sketch(u.rules));
    check("never used; a file forbidden", arrows(ur.convergent) + " | " + arrows(ur.divergent) + " | " + arrows(ur.absent), "net>ui ui>lib | lib>net net>lib | ui>net");
    agree("with uses", u, "lib net ui; ");
}

static void first_rules() {
    std::vector<ArchFile> files = firmware();
    const std::string text = arch_rules_start(paths(files), arch_deps(files));
    const ArchVerdict v = held(text, files);
    check("rules to start from: what the code does, but for its cycle", breaks_of(v), "drivers/spi.c:3 drivers may not use app: it uses only hal");
    check("every file in a layer", joined(v.unlisted), "");
    files = {file("a.py", "import b\n"), file("b.py", "")};
    check("a project with no folders", breaks_of(held(arch_rules_start(paths(files), arch_deps(files)), files)), "");
}

static void live() {
    namespace fs = std::filesystem;
    std::string dir = (fs::temp_directory_path() / "blit-archXXXXXX").string();
    if (!mkdtemp(dir.data())) return check("a folder to try it in", false);
    fs::create_directories(dir + "/hal"), fs::create_directories(dir + "/app"), fs::create_directories(dir + "/gen");
    auto write = [&](const char* name, const char* text) {
        std::string err;
        check("written", fs_write(dir + "/" + name, text, &err));
    };
    write("hal/gpio.h", "\n"), write("app/ui.h", "\n"), write("app/main.c", "#include \"hal/gpio.h\"\n"), write("gen/x.h", "\n");
    ArchRules r = rules_of("exclude = [\"gen/**\"]\n[[layer]]\nname = \"app\"\nfiles = [\"app/**\"]\n[[layer]]\nname = \"hal\"\nfiles = [\"hal/**\"]\n");
    ArchLive l;
    using Text = std::shared_ptr<const std::string>;
    auto look = [&](bool disk) { return l.follow(dir, r, disk, std::vector<ArchTyped>()); };
    auto type = [&](bool disk, const char* path, const Text& text) {
        std::vector<ArchTyped> t(1);
        t[0].path = path, t[0].text = text;
        return l.follow(dir, r, disk, t);
    };
    auto now = [&] { return breaks_of(arch_check(r, l.files(), l.deps(), {})); };
    check("read", look(true));
    check("what is there", joined(l.files()) + " " + now(), "app/main.c app/ui.h hal/gpio.h ");
    check("nothing changed: nothing read", !look(true) && l.read() == 0);
    const auto typed = std::make_shared<const std::string>("#include \"app/ui.h\"\n");
    check("typed", type(false, "hal/gpio.h", typed));
    check("one file looked at", std::to_string(l.read()), "1");
    check("the break, not saved", now(), "hal/gpio.h:1 hal may not use app, which is above it");
    check("the same text: nothing to do", !type(false, "hal/gpio.h", typed));
    check("undone", type(false, "hal/gpio.h", nullptr) && now().empty());
    check("a file typed in that is not saved yet", type(false, "hal/new.h", typed) && now() == "hal/new.h:1 hal may not use app, which is above it");
    check("and not lost at a look at the disk", look(true) || !now().empty());
    write("hal/gpio.h", "#include \"later.h\"\n");
    type(true, "hal/new.h", nullptr);
    check("written: read again", now(), "");
    write("app/later.h", "\n");
    look(true);
    check("a file made: what named it already depends on it", now(), "hal/gpio.h:1 hal may not use app, which is above it");
    fs::remove(dir + "/app/later.h");
    look(true);
    check("and taken away", now(), "");
    fs::remove_all(dir);
}

// blit's own layers, as layers.toml says them.
static void own(const std::string& root) {
    std::string text;
    check("layers.toml is there", fs_read(root + "/layers.toml", &text));
    const ArchRules r = rules_of(text);
    ArchLive l;
    l.follow(root, r, true, {});
    const ArchVerdict v = arch_check(r, l.files(), l.deps(), {});
    check("blit keeps to its layers", breaks_of(v), "");
    check("every source is in one", joined(v.unlisted), "");
    check("every [[allow]] is needed", v.idle.empty());
    check("they were read", l.files().size() > 1000 && l.deps().size() > 5000);
    const ArchModules now = arch_modules(r, l.files(), l.deps());
    agree("blit", now, "");
    check("nor any between files in the cut report", cuts_of(arch_file_cycles(now.held, &now.verdict)), "");
    const ArchReflexion sketch = arch_rules_reflexion(now, arch_rules_sketch(r));
    check("blit's sketch: nothing not allowed, the Lua API its exception", arrows(sketch.divergent) + " | " + arrows(sketch.excepted), " | editor>app");
    // Without its exception the Lua API ties the editor to the app: the same cycle in each view.
    ArchRules strict = r;
    strict.allow.clear();
    agree("blit, with no exception", arch_modules(strict, l.files(), l.deps()), "app editor; ");
}

// The files a search in a project finds: those of its own sources that have
// such a line, by the machine's find and grep.
static void searched() {
    ::setenv("SHELL", "/bin/sh", 1);  // (fs_run's: a CI runner's account may have /usr/bin/false)
    const std::string dir = std::filesystem::temp_directory_path().string() + "/blit-archsearch-" + std::to_string(::getpid());
    std::string err;
    auto put = [&](const std::string& path, const std::string& text) {
        std::error_code bad;
        std::filesystem::create_directories(std::filesystem::path(dir + "/" + path).parent_path(), bad);
        check("a file of the search", fs_write(dir + "/" + path, text, &err));
    };
    put("a.cppm", "export module a;\n"), put("src/it's b.cpp", "  module  a ;\n"), put("src/c.cpp", "module ab;\n"), put("src/d.txt", "module a;\n");
    put("build/e.cpp", "module a;\n"), put("build-debug/f.cpp", "module a;\n"), put(".git/g.cpp", "module a;\n"), put("node_modules/h.cpp", "module a;\n"), put("x.app/i.cpp", "module a;\n");
    auto found = [&](const std::string& pattern) {
        std::string out;
        if (!fs_run(dir, arch_search_command({"cppm", "cpp"}, pattern), &out)) return std::string("could not look");
        std::vector<std::string> v;
        for (size_t at = 0; at < out.size();) {
            const size_t nl = std::min(out.find('\n', at), out.size());
            v.push_back(out.substr(at, nl - at));
            at = nl + 1;
        }
        std::ranges::sort(v);
        return joined(v);
    };
    check("a line searched for in a project's sources", found("module[[:space:]]+a([^[:alnum:]_.]|$)"), "./a.cppm ./src/it's b.cpp");
    check("one that none has", found("nothing of it"), "");
    std::error_code bad;
    std::filesystem::remove_all(dir, bad);
}

// What the other languages, MATLAB and documents say, read past what a scan could trip on.
static void said_in_files() {
    check("MATLAB: a % in a string is no comment, one after it is",
          deps_of({file("a.m", "fprintf('%d', helper(3));\nx = \"50%\"; y = other(x');\ns = 'it''s %'; third(1); % fourth(1)\n"), file("fourth.m", "function fourth(x)\nend\n"), file("helper.m", "function y = helper(x)\nend\n"),
                   file("other.m", "function y = other(x)\nend\n"), file("third.m", "function third(x)\nend\n")}),
          "a.m:1>helper.m a.m:2>other.m a.m:3>third.m");
    check("Python: no blank before the names' (", deps_of({file("a.py", "from pkg import(b, c)\n"), file("pkg/__init__.py", ""), file("pkg/b.py", ""), file("pkg/c.py", "")}), "a.py:1>pkg/__init__.py a.py:1>pkg/b.py a.py:1>pkg/c.py");
    // (A long run of blanks, and a quote that is never closed.)
    const std::string blanks(1u << 20, ' ');
    std::vector<ArchFile> files = {file("p/A.kt", ""), file("p/B.kt", "package p\nclass B\n"), file("w/a.js", ""), file("w/b.js", "")};
    files[0].text = "package p\n" + blanks + "\n  import p.B\n" + blanks;
    files[2].text = "import x from './b.js';\nimport '" + blanks;
    check("a huge blank run", deps_of(files), "p/A.kt:3>p/B.kt w/a.js:1>w/b.js");
    std::string stale;
    for (const ArchStale& s : arch_stale_refs("`~/.espressif/eim_idf.json` `/etc/hosts.txt` `/opt/x.py` `src/gone.c` `gone.py`\n", "/nowhere", "/nowhere", {})) stale += s.ref + " ";
    check("a document's files: the project's alone", stale, "src/gone.c gone.py ");
}

// Links to folders: one back up the tree is not gone round, one to a folder
// beside it not read twice, one out of the tree read once.
static void linked() {
    std::string dir = std::filesystem::temp_directory_path().string() + "/blit-archlink-XXXXXX", err;
    if (!::mkdtemp(dir.data())) return check("a folder for the test", false);
    const std::string p = dir + "/p";
    for (const char* f : {"/p/src/a.py", "/p/src/deep/b.py", "/p/.real/c.py", "/out/d.py", "/out/e/f.py"}) {
        std::filesystem::create_directories((dir + f).substr(0, (dir + f).rfind('/')));
        check("written", fs_write(dir + f, "x = 1\n", &err));
    }
    std::filesystem::create_directory_symlink("../..", p + "/src/deep/up");
    std::filesystem::create_directory_symlink("src", p + "/again");
    std::filesystem::create_directory_symlink(".real", p + "/hidden");
    std::filesystem::create_directory_symlink("../out", p + "/other");
    std::filesystem::create_directory_symlink("../out/e", p + "/part");
    std::filesystem::create_directory_symlink("..", dir + "/out/back");
    std::string got;
    for (const ArchFile& f : arch_python_files(p, {})) got += f.path + " ";
    std::error_code bad;
    std::filesystem::remove_all(dir, bad);
    check("each file once", got, "hidden/c.py other/d.py other/e/f.py src/a.py src/deep/b.py ");
}

// The Python files alone: the others do not use up how many are read.
static void python_alone() {
    std::string dir = std::filesystem::temp_directory_path().string() + "/blit-archpy-XXXXXX", err;
    if (!::mkdtemp(dir.data())) return check("a folder for the test", false);
    for (const char* name : {"/a.c", "/b.cpp", "/c.m", "/d.py", "/e.sv", "/f.py"}) check("written", fs_write(dir + name, "import x\n", &err));
    std::string got;
    for (const ArchFile& f : arch_python_files(dir, {}, 2)) got += f.path + ":" + std::to_string(f.lines) + " ";
    check("two files at most: both of the Python ones", got, "d.py:1 f.py:1 ");
    std::stop_source stop;
    stop.request_stop();
    check("stopped: none", arch_python_files(dir, stop.get_token()).empty());
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

int main(int argc, char** argv) {
    toml();
    dependencies();
    rules();
    baseline();
    cycles();
    shown();
    views();
    first_rules();
    live();
    searched();
    python_alone();
    said_in_files();
    linked();
    if (argc > 1) own(argv[1]);
    if (!failed) std::printf("the architecture's rules: ok\n");
    return failed ? 1 : 0;
}
