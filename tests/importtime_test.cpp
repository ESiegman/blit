// What `python -X importtime` prints read into a profile (importtime.hpp):
// each module under the one that imported it, Python's own start apart, each
// module's file, an import that stopped part way.
#include <cstdio>
#include <string>

#include "importtime.hpp"
#include "profile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The tree, the heaviest first: name(total/self microseconds)[...].
static std::string tree(const Profile& p, u32 node = 0) {
    std::string out;
    for (const u32 k : p.nodes[node].kids) {
        out += (out.empty() ? "" : " ") + p.funcs[p.nodes[k].func].name + "(" + std::to_string(p.nodes[k].total / 1000) + "/" + std::to_string(p.nodes[k].self / 1000) + ")";
        if (const std::string in = tree(p, k); !in.empty()) out += "[" + in + "]";
    }
    return out;
}

static std::string read(const std::string& text, std::string* stopped = nullptr) {
    Profile p;
    std::string f, why;
    if (!parse_importtime(text, &p, &f, &why)) return "unread: " + why;
    p.finish();
    if (stopped) *stopped = f;
    return tree(p);
}

int main() {
    // (CPython 3.13's own, cut down.)
    const std::string text =
        "import time: self [us] | cumulative | imported package\n"
        "import time:       100 |        100 |   _io\n"
        "import time:       200 |        300 | encodings\n"
        "import time:        50 |         50 |   os\n"
        "import time:        70 |        120 | site\n"
        "a line of the program's own\n"
        "import time:        10 |         10 |     _json\n"
        "import time:        20 |         30 |   json.decoder\n"
        "import time:         5 |          5 |   json.encoder\r\n"
        "import time:        40 |         75 | json\n"
        "import time:         0 |          0 | sub.quick\n"
        "import time:         7 |          7 | last\n";
    check("known", is_importtime(text) ? "yes" : "no", "yes");
    check("after a word of the program's", is_importtime("hello\n" + text) ? "yes" : "no", "yes");
    check("not one", is_importtime("import time: a story") ? "yes" : "no", "no");
    check("each under the one that imported it", read(text), "Python's own start(420/0)[encodings(300/200)[_io(100/100)] site(120/70)[os(50/50)]] json(75/40)[json.decoder(30/20)[_json(10/10)] json.encoder(5/5)] last(7/7)");
    std::string stopped;
    const std::string with = text + "blit-module\tjson\t/lib/json/__init__.py\nblit-error\tImportError: no nosuch\n";
    check("the same with the script's lines", read(with, &stopped).substr(0, 24), "Python's own start(420/0");
    check("why it stopped", stopped, "ImportError: no nosuch");
    Profile p;
    std::string f, why;
    parse_importtime(with, &p, &f, &why);
    std::string file;
    for (const ProfileFunc& x : p.funcs)
        if (x.name == "json") file = x.file;
    check("a module's file", file, "/lib/json/__init__.py");
    check("its unit and kind", p.unit + " " + p.kind, "ns imports");
    check("a module loaded already (3.15's importtime=2)", read("import time:    cached |    cached | sys\nimport time: 3 | 3 | a\n"), "a(3/3)");
    check("nothing in it", read("no such module\n"), "unread: no line of python -X importtime's in it");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("importtime: all passed\n");
    return failed != 0;
}
