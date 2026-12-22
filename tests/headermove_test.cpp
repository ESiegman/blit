// The #includes that name a file moved (headermove.hpp): what each language
// of its table includes, comments and strings left out; and the edits, on a
// project of the test's own (a set of paths): named from beside the file,
// from the folders the build searches, a folder moved whole, the moved
// file's own includes, one no known folder explains, and what is left alone.
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "headermove.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string names(const std::string& text, const std::string& path) {
    std::string out;
    for (const IncludeName& n : include_names(text, path)) {
        out += (out.empty() ? "" : " ") + text.substr(n.start, n.end - n.start);
        if (n.name != text.substr(n.start + 1, n.end - n.start - 2) || n.angled != (text[n.start] == '<')) out += "(!)";
    }
    return out;
}

struct Project {
    std::set<std::string> files;  // (as they are after the moves)
    std::vector<std::string> dirs;
    // The text of the file now at `path`, with its includes changed.
    std::string made(const std::string& path, std::string text, const FileMoves& moves) const {
        const IncludeMove how{moves, "/p", [&](const std::string& p) { return files.contains(p); }, [&](const std::string&) { return dirs; }};
        std::vector<IncludeEdit> edits = include_move_edits(text, path, how);
        for (const IncludeEdit& e : std::vector<IncludeEdit>(edits.rbegin(), edits.rend())) text.replace(e.start, e.end - e.start, e.text);
        return text;
    }
};

static void test_paths() {
    const FileMoves moves = {{"/p/a", "/p/b"}, {"/p/a/x.h", "/p/c/x.h"}};
    check("a file in a folder moved", moved_to(moves, "/p/a/y/z.h"), "/p/b/y/z.h");
    check("the longest move wins", moved_to(moves, "/p/a/x.h"), "/p/c/x.h");
    check("a name that only starts so", moved_to(moves, "/p/ab.h"), "/p/ab.h");
    check("back", moved_back(moves, "/p/c/x.h") + " " + moved_back(moves, "/p/b/q.h") + " " + moved_back(moves, "/p/q.h"), "/p/a/x.h /p/a/q.h /p/q.h");
    check("plain", path_plain("/p//a/./b/../c.h") + " " + path_plain("/../a") + " " + path_plain("ssh://me@box/p/../a.h"), "/p/a/c.h /a ssh://me@box/a.h");
}

static void test_names() {
    check("C", names("#include \"a.h\"\n  #  include\t<b/c.h> // x\n#import \"d.h\"\n#include_next \"e.h\"\n#include MACRO\n#includes \"f.h\"\n", "/p/x.c"), "\"a.h\" <b/c.h> \"d.h\"");
    check("header units and embed", names("import \"a.hpp\";\nexport import <b.hpp>;\nimport std;\nimportant(\"no\");\n#embed \"logo.bin\" limit(4)\n", "x.cppm"), "\"a.hpp\" <b.hpp> \"logo.bin\"");
    check("asked for", names("#if __has_include(\"a.h\") && __has_include( <b.h> )\n#elif __has_embed(\"c\")\n#endif\n", "x.hpp"), "\"a.h\" <b.h> \"c\"");
    check("comments and strings", names("// #include \"a.h\"\n/*\n#include \"b.h\"\n*/ #include \"c.h\"\nauto s = R\"q(\n#include \"d.h\"\n)q\";\nint n = 1'000;\n#include \"e.h\"\nconst char* t = \"/*\";\n#include \"f.h\"\n", "x.cpp"),
          "\"c.h\" \"e.h\" \"f.h\"");
    check("unfinished", names("#include \"a.h\n#include <b.h\n#include \"\"\n#include", "x.c"), "");
    check("line ends of Windows", names("#include \"a.h\"\r\n#include \"b.h\"\r\n", "x.c"), "\"a.h\" \"b.h\"");
    check("Verilog", names("`include \"defs.svh\"\n  `include <sys.vh>\n// `include \"no.vh\"\n`define X 4'b0\n`include \"y.vh\"\n#include \"no.h\"\n", "/p/top.sv"), "\"defs.svh\" <sys.vh> \"y.vh\"");
    check("assembly", names(".include \"macros.inc\"\n    .incbin \"font.bin\"\n#include \"regs.h\"\n", "boot.s"), "\"macros.inc\" \"font.bin\"");
    check("assembly through the preprocessor", names(".include \"macros.inc\"\n#include \"regs.h\"\n", "boot.S"), "\"macros.inc\" \"regs.h\"");
    check("others have none", names("#include \"a.h\"\n", "/p/x.py") + names("#include \"a.h\"\n", "/p.c/x"), "");
    check("which do", std::string(includes_others("a/b.hpp") ? "1" : "0") + (includes_others("a.vh") ? "1" : "0") + (includes_others("a.md") ? "1" : "0") + (includes_others("Makefile") ? "1" : "0"), "1100");
}

static void test_edits() {
    // A header renamed beside what includes it, and in the folder the build searches.
    Project p{{"/p/src/main.cpp", "/p/src/new.hpp", "/p/include/lib/shape.hpp", "/p/src/other.hpp"}, {"/p/include"}};
    const FileMoves ren = {{"/p/src/old.hpp", "/p/src/new.hpp"}};
    check("renamed beside", p.made("/p/src/main.cpp", "#include \"old.hpp\"\n#include \"other.hpp\"\n#include <vector>\n", ren), "#include \"new.hpp\"\n#include \"other.hpp\"\n#include <vector>\n");
    check("./ kept", p.made("/p/src/main.cpp", "#include \"./old.hpp\"\n", ren), "#include \"./new.hpp\"\n");
    const FileMoves deeper = {{"/p/include/shape.hpp", "/p/include/lib/shape.hpp"}};
    check("moved in the include folder", p.made("/p/src/main.cpp", "#include \"shape.hpp\"\n#include <shape.hpp>\n", deeper), "#include \"lib/shape.hpp\"\n#include <lib/shape.hpp>\n");
    // Out of the include folder to beside the source: the search path no longer finds it.
    const FileMoves out = {{"/p/include/new.hpp", "/p/src/new.hpp"}};
    check("still found by its name", p.made("/p/src/main.cpp", "#include \"new.hpp\"\n", out), "#include \"new.hpp\"\n");
    check("out of the search path", p.made("/p/src/main.cpp", "#include <new.hpp>\n", out), "#include \"new.hpp\"\n");
    // From beside to the include folder: named from there, not by "../".
    const FileMoves in = {{"/p/src/shape.hpp", "/p/include/lib/shape.hpp"}};
    check("into the include folder", p.made("/p/src/main.cpp", "#include \"shape.hpp\"\n", in), "#include \"lib/shape.hpp\"\n");
    // Nothing known of the build: from beside.
    Project q{{"/p/src/main.cpp", "/p/util/log.h", "/p/src/a/log.h"}, {}};
    check("no folders known", q.made("/p/src/main.cpp", "#include \"log.h\"\n", {{"/p/src/log.h", "/p/util/log.h"}}), "#include \"../util/log.h\"\n");
    check("a folder above it leads there", q.made("/p/src/main.cpp", "#include \"lib/log.h\"\n", {{"/p/lib/log.h", "/p/util/log.h"}}), "#include \"util/log.h\"\n");
    check("another of the name", q.made("/p/src/main.cpp", "#include \"a/log.h\"\n", {{"/p/b/log.h", "/p/util/log.h"}}), "#include \"a/log.h\"\n");
    // A folder moved whole: what is in it names its own files as before, others name it anew.
    Project r{{"/p/core/a.hpp", "/p/core/b.hpp", "/p/main.cpp", "/p/top.hpp"}, {"/p"}};
    const FileMoves dir = {{"/p/src/base", "/p/core"}};
    check("into a folder moved", r.made("/p/main.cpp", "#include \"src/base/a.hpp\"\n", dir), "#include \"core/a.hpp\"\n");
    check("within a folder moved", r.made("/p/core/a.hpp", "#include \"b.hpp\"\n#include \"../../top.hpp\"\n#include <top.hpp>\n", dir), "#include \"b.hpp\"\n#include \"../top.hpp\"\n#include <top.hpp>\n");
    // The moved file's own, when it leaves its neighbours.
    Project s{{"/p/lib/x/a.hpp", "/p/lib/b.hpp"}, {}};
    check("the file moved, its neighbours not", s.made("/p/lib/x/a.hpp", "#include \"b.hpp\"\n", {{"/p/lib/a.hpp", "/p/lib/x/a.hpp"}}), "#include \"../b.hpp\"\n");
    // Two that change places.
    Project t{{"/p/a.h", "/p/b.h", "/p/m.c"}, {}};
    check("two swapped", t.made("/p/m.c", "#include \"a.h\"\n#include \"b.h\"\n", {{"/p/a.h", "/p/b.h"}, {"/p/b.h", "/p/a.h"}}), "#include \"b.h\"\n#include \"a.h\"\n");
    // Verilog's and assembly's, and another machine's.
    Project v{{"/p/rtl/top.sv", "/p/rtl/inc/defs.svh"}, {}};
    check("Verilog", v.made("/p/rtl/top.sv", "`include \"defs.svh\"\n", {{"/p/rtl/defs.svh", "/p/rtl/inc/defs.svh"}}), "`include \"inc/defs.svh\"\n");
    Project a{{"/p/boot/start.s", "/p/boot/m2.inc"}, {}};
    check("assembly", a.made("/p/boot/start.s", ".include \"m.inc\"\n", {{"/p/boot/m.inc", "/p/boot/m2.inc"}}), ".include \"m2.inc\"\n");
    const FileMoves far = {{"ssh://box/p/a.h", "ssh://box/p/inc/a.h"}};
    const IncludeMove how{far, "ssh://box/p", [](const std::string& f) { return f == "ssh://box/p/inc/a.h"; }, [](const std::string&) { return std::vector<std::string>(); }};
    const auto edits = include_move_edits("#include \"a.h\"\n", "ssh://box/p/m.c", how);
    check("another machine's", edits.empty() ? "" : edits[0].text, "\"inc/a.h\"");
}

int main() {
    test_paths();
    test_names();
    test_edits();
    if (failed == 0) std::printf("headermove: all passed\n");
    return failed ? 1 : 0;
}
