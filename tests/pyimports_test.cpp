// A Python module renamed: the imports and uses of it in another module's
// text, changed (pyimports.hpp).
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "pyimports.hpp"

using namespace blit;

static int failed = 0;

// The text with the edits made (last first), against what it should be.
static void check(const char* what, const std::string& text, const char* self, const char* from, const char* to, const std::string& want) {
    std::vector<PyImportEdit> edits = python_import_edits(text, self, from, to);
    std::ranges::sort(edits, [](const PyImportEdit& a, const PyImportEdit& b) { return a.line != b.line ? a.line > b.line : a.col > b.col; });
    std::string got = text;
    for (const PyImportEdit& e : edits) {
        size_t at = 0;
        for (u32 i = 0; i < e.line; ++i) at = got.find('\n', at) + 1;
        got.replace(at + e.col, e.len, e.text);
    }
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("import, and its uses", "import util\nprint(util.x, my.util.x, f(util=util))\nutil2 = 1\n", "app", "util", "helpers", "import helpers\nprint(helpers.x, my.util.x, f(util=helpers))\nutil2 = 1\n");
    check("as another name", "import a.b as util\nutil.x\n", "app", "a.b", "a.c", "import a.c as util\nutil.x\n");
    check("from its package", "from a import (  # these\n    b,  # b\n    d)\nb.x; q.b\n", "app", "a.b", "a.c", "from a import (  # these\n    c,  # b\n    d)\nc.x; q.b\n");
    check("both ways", "import util\nfrom . import util\nutil.x\n", "app", "util", "helpers", "import helpers\nfrom . import helpers\nhelpers.x\n");

    // A package renamed: what is under it, by its whole name.
    check("a module under it imported", "import pkg.sub.mod\npkg.sub.mod.x()\npkg.subs.y\n", "app", "pkg.sub", "pkg.core", "import pkg.core.mod\npkg.core.mod.x()\npkg.subs.y\n");
    check("under it, as another name", "import pkg.sub.mod as m\npkg.sub.mod.x\n", "app", "pkg.sub", "pkg.core", "import pkg.core.mod as m\npkg.sub.mod.x\n");

    // Relative imports, from any number of packages up.
    check("one dot", "from .old import x\nfrom . import old\nold.y\n", "pkg.a", "pkg.old", "pkg.new", "from .new import x\nfrom . import new\nnew.y\n");
    check("two dots", "from ..pkg import old\nfrom ..pkg.old import x\nold.y\n", "top.other.a", "top.pkg.old", "top.pkg.new", "from ..pkg import new\nfrom ..pkg.new import x\nnew.y\n");
    check("three dots", "from ... import old\nfrom ...old.z import x\n", "top.p.q.a", "top.old", "top.new", "from ... import new\nfrom ...new.z import x\n");
    check("more dots than packages", "from ... import old\nfrom ....old import x\n", "p.a", "old", "new", "from ... import old\nfrom ....old import x\n");
    check("where its own name is not known", "from . import old\nfrom .old import x\n", "", "old", "new", "from . import old\nfrom .old import x\n");
    check("the last part of the name", "from .x.y import c\n", "pkg.a", "pkg.x.y", "pkg.x.z", "from .x.z import c\n");
    check("a part in its middle", "from .x.y.w import c\n", "pkg.a", "pkg.x.y", "pkg.x.long", "from .x.long.w import c\n");
    check("a package's own text", "from .old import x\nfrom . import old\n", "pkg.__init__", "pkg.old", "pkg.new", "from .new import x\nfrom . import new\n");
    check("within what is renamed", "from .x import c\nfrom . import x\nfrom .. import a\n", "pkg.a.m", "pkg.a", "pkg.b", "from .x import c\nfrom . import x\nfrom .. import b\n");
    check("moved within the package", "from .old import x\n", "pkg.a", "pkg.old", "pkg.sub.old", "from .sub.old import x\n");
    check("moved out of the package", "from .old.y import x\n", "pkg.a", "pkg.old", "lib.old", "from lib.old.y import x\n");

    // A parameter of that name is not the module, nor is it in the function's body.
    auto scope = [&](const char* what, const std::string& body, const std::string& want) { check(what, "import util\n" + body, "app", "util", "tools", "import tools\n" + want); };
    scope("a parameter", "def f(util, x=util.y):\n    z = util.x\n\n    return util\nutil.x\n", "def f(util, x=tools.y):\n    z = util.x\n\n    return util\ntools.x\n");
    scope("its annotation and default", "def f(a: util.T, *, util: util.T = util.z) -> util.T:\n    util.x\nutil.x\n", "def f(a: tools.T, *, util: tools.T = tools.z) -> tools.T:\n    util.x\ntools.x\n");
    scope("on one line", "def f(util): return util.x\nutil.x\n", "def f(util): return util.x\ntools.x\n");
    scope("a list and a string over lines", "def f(\n    a,\n    util,\n):\n    s = '''\nutil\n'''\n    g(\nutil.x)\n    util.y\nutil.x\n", "def f(\n    a,\n    util,\n):\n    s = '''\nutil\n'''\n    g(\nutil.x)\n    util.y\ntools.x\n");
    scope("a method; the next one has none", "class A:\n    async def f(self, util):\n        util.x\n    def g(self):\n        util.x\n", "class A:\n    async def f(self, util):\n        util.x\n    def g(self):\n        tools.x\n");
    scope("a function in one", "def f(util):\n    def g(a):\n        util.x\n    util.y\n", "def f(util):\n    def g(a):\n        util.x\n    util.y\n");
    scope("a lambda", "g(lambda util: util.x, util.y)\nh = lambda a, util=util.z: util.x\nutil.x\n", "g(lambda util: util.x, tools.y)\nh = lambda a, util=tools.z: util.x\ntools.x\n");
    scope("a lambda with another in it", "g(lambda util: lambda y: util.x, util.y)\n", "g(lambda util: lambda y: util.x, tools.y)\n");
    scope("given a value: with its uses", "util = util.wrap()\nutil.x\nf(util=util)\n", "tools = tools.wrap()\ntools.x\nf(util=tools)\n");
    check("a package's first name as a parameter", "import pkg.old\ndef f(pkg):\n    pkg.old.x\npkg.old.x\n", "app", "pkg.old", "pkg.new", "import pkg.new\ndef f(pkg):\n    pkg.old.x\npkg.new.x\n");

    // Strings are text; an f-string's expressions are code.
    const char *f = "util", *t = "tools";
    auto uses = [&](const char* what, const std::string& line, const std::string& want) { check(what, "import util\n" + line + "\nutil.z\n", "app", f, t, "import tools\n" + want + "\ntools.z\n"); };
    uses("a string", "'util.x {util.x}' \"\\\" util.x\"  # util.x", "'util.x {util.x}' \"\\\" util.x\"  # util.x");
    uses("an f-string", "f'util.x {util.x} util.x'", "f'util.x {tools.x} util.x'");
    uses("its braces doubled", "f'{{util.x}} {{{util.x}}}'", "f'{{util.x}} {{{tools.x}}}'");
    uses("its formats", "Rf\"{util.x!r:>{util.w}} {util.y:util.x}\"", "Rf\"{tools.x!r:>{tools.w}} {tools.y:util.x}\"");
    uses("strings in its expressions", "f'{d[\"util.x\"]} {g(f\"{util.x}\")} {util.x != 1}'", "f'{d[\"util.x\"]} {g(f\"{tools.x}\")} {tools.x != 1}'");
    uses("the same quotes again (3.12)", "f'{d['util.x']} {util.x}'", "f'{d['util.x']} {tools.x}'");
    uses("shown with its text", "f'{util=} {util = !r} {util==1}'", "f'{tools=} {tools = !r} {tools==1}'");
    uses("a dict and a lambda", "f'{ {1: util.x}[1]} {(lambda: util.x)()}'", "f'{ {1: tools.x}[1]} {(lambda: tools.x)()}'");
    uses("over lines", "f'''util.x\n{util.x} ' {\nutil.y}\n''' + '''\n{util.x}'''", "f'''util.x\n{tools.x} ' {\ntools.y}\n''' + '''\n{util.x}'''");
    uses("a character by its name", "f'\\N{EM DASH}{util.x}\\'{util.y}'", "f'\\N{EM DASH}{tools.x}\\'{tools.y}'");
    uses("no f before it", "buf'{util.x}' if x else rb'{util.x}'", "buf'{util.x}' if x else rb'{util.x}'");
    uses("not closed", "f'{util.x", "f'{tools.x");
    std::string deep = "import util\n";
    for (int i = 0; i < 200'000; ++i) deep += i % 2 ? "f'{" : "{x:{";
    (void)python_import_edits(deep, "app", "util", "tools");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pyimports: all passed\n");
    return failed ? 1 : 0;
}
