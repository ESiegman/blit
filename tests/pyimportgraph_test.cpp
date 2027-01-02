// A Python project's import graph (pyimportgraph.hpp): its modules at a
// depth, its cycles, and import-linter's contracts read and checked.
#include <cstdio>
#include <string>

#include "pyimportgraph.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static PyImport imp(const char* from, const char* to, const char* path, u32 line) {
    PyImport i;
    i.from = from, i.to = to, i.path = path, i.line = line;
    return i;
}

int main() {
    const std::vector<PyImport> imports = {
        imp("shop.api.views", "shop.domain.orders", "shop/api/views.py", 3),
        imp("shop.domain.orders", "shop.db.tables", "shop/domain/orders.py", 2),
        imp("shop.db.tables", "shop.domain.orders", "shop/db/tables.py", 9),  // (a cycle, and a lower layer importing a higher)
        imp("shop.domain.orders", "shop.api.views", "shop/domain/orders.py", 4),
        imp("shop.util", "shop.db.tables", "shop/util.py", 1),
    };
    const char* ini =
        "[importlinter]\nroot_package = shop\n\n"
        "[importlinter:contract:layers]\nname = Layered\ntype = layers\nlayers =\n    shop.api\n    shop.domain\n    shop.db\n\n"
        "[importlinter:contract:nodb]\nname = Util stays out of the database\ntype = forbidden\nsource_modules =\n    shop.util\nforbidden_modules =\n    shop.db\n";
    const std::vector<PyContract> c = py_contracts(ini, false);
    check("contracts", std::to_string(c.size()), "2");
    if (c.size() == 2) {
        check("layers name", c[0].name, "Layered");
        check("layers type", c[0].type, "layers");
        check("layers", std::to_string(c[0].layers.size()) + c[0].layers[0] + c[0].layers[2], "3shop.apishop.db");
        check("forbidden", c[1].type + " " + c[1].sources[0] + " " + c[1].forbidden[0], "forbidden shop.util shop.db");
    }
    const char* toml =
        "[tool.importlinter]\nroot_package = \"shop\"\n\n[[tool.importlinter.contracts]]\nname = \"Layered\"\ntype = \"layers\"\nlayers = [\n  \"shop.api\",\n  \"shop.domain | shop.util\",\n  \"shop.db\",\n]\n\n"
        "[[tool.importlinter.contracts]]\nname = \"No db\"\ntype = \"forbidden\"\nsource_modules = [\"shop.util\"]\nforbidden_modules = [\"shop.db\"]\n";
    const std::vector<PyContract> t = py_contracts(toml, true);
    check("toml contracts", std::to_string(t.size()), "2");
    if (t.size() == 2) {
        check("toml layers", std::to_string(t[0].layers.size()) + "|" + t[0].layers[1], "3|shop.domain | shop.util");
        check("toml forbidden", t[1].name + " " + t[1].sources[0] + " " + t[1].forbidden[0], "No db shop.util shop.db");
    }

    // Comments, in and after an array; a # in a string.
    const std::vector<PyContract> noted = py_contracts(
        "[[tool.importlinter.contracts]]  # one\nname = \"No #db\"  # its name\ntype = 'forbidden'\nsource_modules = [\"shop.util\"]  # \"shop.api\"\n"
        "forbidden_modules = [  # these\n  \"shop.db\",  # not \"shop.x\"\n  # \"shop.y\",\n  'shop.z', \"shop.w\"]  # all\n",
        true);
    check("with comments", std::to_string(noted.size()), "1");
    if (noted.size() == 1) {
        std::string all = noted[0].name + "|" + noted[0].type + "|";
        for (const std::string& m : noted[0].sources) all += m + " ";
        for (const std::string& m : noted[0].forbidden) all += m + " ";
        check("with comments: what it says", all, "No #db|forbidden|shop.util shop.db shop.z shop.w ");
    }
    // Layers in containers: each container's own, in either form.
    const std::vector<PyImport> within = {imp("a.low.x", "a.high", "a/low/x.py", 1), imp("b.high", "b.low", "b/high.py", 2), imp("a.low", "b.high", "a/low/__init__.py", 3), imp("b.low", "b.high.y", "b/low.py", 4)};
    for (const bool as_toml : {false, true}) {
        const std::vector<PyContract> in = as_toml ? py_contracts("[[tool.importlinter.contracts]]\nname = \"In\"\ntype = \"layers\"\ncontainers = [\"a\", \"b\"]\nlayers = [\"high\", \"low\"]\n", true)
                                                   : py_contracts("[importlinter:contract:in]\nname = In\ntype = layers\ncontainers =\n    a\n    b\nlayers =\n    high\n    low\n", false);
        std::string bad;
        for (const auto& [name, i] : py_graph(within, 0, in).broken) bad += name + ":" + i.from + ">" + i.to + ";";
        check("layers in containers", bad, "In:a.low.x>a.high;In:b.low>b.high.y;");
    }

    PyGraph g = py_graph(imports, 0, c);
    check("modules", std::to_string(g.modules.size()), "4");
    check("cycles", std::to_string(g.cycles.size()), "1");
    if (!g.cycles.empty()) check("cycle", g.cycles[0].members[0] + "," + g.cycles[0].members[1] + "," + g.cycles[0].members[2], "shop.api.views,shop.db.tables,shop.domain.orders");
    std::string broken;
    for (const auto& [name, i] : g.broken) broken += name + ":" + i.from + ">" + i.to + ";";
    check("broken", broken, "Layered:shop.db.tables>shop.domain.orders;Layered:shop.domain.orders>shop.api.views;Util stays out of the database:shop.util>shop.db.tables;");

    // At two levels: shop.api, shop.domain, shop.db, shop.util.
    g = py_graph(imports, 2, c);
    std::string mods;
    for (const std::string& m : g.modules) mods += m + " ";
    check("depth 2", mods, "shop.api shop.db shop.domain shop.util ");
    check("depth 2 edges", std::to_string(g.edges.size()), "5");
    // The siblings of a layer: one layer, so neither breaks it.
    g = py_graph({imp("shop.util", "shop.domain.x", "shop/util.py", 1), imp("shop.db.t", "shop.util", "shop/db/t.py", 1)}, 0, t);
    broken.clear();
    for (const auto& [name, i] : g.broken) broken += name + ":" + i.from + ">" + i.to + ";";
    check("siblings", broken, "Layered:shop.db.t>shop.util;");

    g = py_graph(imports, 0, c);
    const DiagramPage page = py_graph_page(g, c, 0, "/p");
    const std::string& md = page.details;
    const std::string chart = page.diagrams.empty() ? std::string() : page.diagrams[0].source;
    check("mermaid", std::to_string(chart.starts_with("graph LR\n")) + std::to_string(chart.find("mshop_db_tables --> mshop_domain_orders") != std::string::npos) +
                         std::to_string(md.find("mermaid") == std::string::npos), "111");
    std::string nodes;
    for (const DiagramNode& n : page.nodes) nodes += n.id + " " + n.about + " " + n.file + ":" + std::to_string(n.line) + "\n";
    check("a module's node", std::to_string(nodes.find("mshop_db_tables shop.db.tables: imports ") != std::string::npos) + std::to_string(nodes.find(" /p/shop/") != std::string::npos), "11");
    check("cycle page", std::to_string(md.find("[shop/db/tables.py:9](/p/shop/db/tables.py#L9)") != std::string::npos), "1");
    check("kept or broken", std::to_string(md.find("**Layered** (layers): broken by 2 imports") != std::string::npos), "1");
    // What to cut: each ring's imports that break a contract, before those that keep to it.
    if (!g.cycles.empty()) {
        std::string cut;
        for (const ArchCut& x : g.cycles[0].cuts) cut += x.from + ">" + x.to + ":" + std::to_string(x.deps[0].line) + ";";
        check("what to cut", cut, "shop.db.tables>shop.domain.orders:9;shop.domain.orders>shop.api.views:4;");
    }
    check("marked on the page", std::to_string(md.find("**cut** shop.db.tables \xE2\x86\x92 shop.domain.orders at [shop/db/tables.py:9]") != std::string::npos) +
                                    std::to_string(md.find("  - shop.domain.orders \xE2\x86\x92 shop.db.tables at ") != std::string::npos), "11");
    check("and thick in the picture", std::to_string(chart.find("linkStyle 1,2 stroke:#d33,stroke-width:4px\n") != std::string::npos) + std::to_string(chart.find("linkStyle 0,3 stroke:#d33\n") != std::string::npos), "11");

    // ignore_imports: accepted, in either form; a * is one name, a ** one or more.
    auto said = [](const std::vector<std::pair<std::string, PyImport>>& v) {
        std::string out;
        for (const auto& [name, i] : v) out += name + ":" + i.from + ">" + i.to + ";";
        return out;
    };
    for (const bool as_toml : {false, true}) {
        const std::vector<PyContract> in =
            as_toml ? py_contracts("[[tool.importlinter.contracts]]\nname = \"L\"\ntype = \"layers\"\nlayers = [\"shop.api\", \"shop.domain\", \"shop.db\"]\nignore_imports = [\n  \"shop.db.tables -> shop.domain.orders\",  # till the move\n]\n"
                                   "[[tool.importlinter.contracts]]\nname = \"F\"\ntype = \"forbidden\"\nsource_modules = [\"shop.util\"]\nforbidden_modules = [\"shop.db\"]\nignore_imports = [\"shop.* -> shop.db.*\"]\n", true)
                    : py_contracts("[importlinter:contract:l]\nname = L\ntype = layers\nlayers =\n    shop.api\n    shop.domain\n    shop.db\nignore_imports =\n    # till the move\n    shop.db.tables -> shop.domain.orders\n"
                                   "[importlinter:contract:f]\nname = F\ntype = forbidden\nsource_modules = shop.util\nforbidden_modules = shop.db\nignore_imports = shop.* -> shop.db.*\n", false);
        const PyGraph a = py_graph(imports, 0, in);
        check("accepted", said(a.accepted), "L:shop.db.tables>shop.domain.orders;F:shop.util>shop.db.tables;");
        check("the others still break it", said(a.broken), "L:shop.domain.orders>shop.api.views;");
        const std::string page_of = py_graph_page(a, in, 0, "/p").details;
        check("shown as accepted", std::to_string(page_of.find("**L** (layers): broken by 1 import, 1 accepted\n") != std::string::npos) + std::to_string(page_of.find("**F** (forbidden): kept, 1 accepted\n") != std::string::npos) +
                                       std::to_string(page_of.find("accepted (ignore_imports): shop.util imports shop.db.tables at [shop/util.py:1]") != std::string::npos), "111");
    }
    auto let = [&](const char* pattern) {
        PyContract f;
        f.name = "F", f.type = "forbidden", f.sources = {"a"}, f.forbidden = {"b"}, f.ignored = {{"a.x", pattern}};
        return said(py_graph({imp("a.x", "b.c.d", "a/x.py", 1)}, 0, {f}).accepted).empty() ? "no" : "yes";
    };
    check("patterns", std::string(let("b.c.d")) + let("b.*.d") + let("b.**") + let("**.d") + let("**") + let("b.c") + let("b.*") + let("*") + let("b.c.d.e") + let("b.c.d.**"), "yesyesyesyesyesnonononono");
    // "from b import c", c a module: b itself is accepted with it, but not where another of its modules is not.
    {
        PyContract f;
        f.name = "F", f.type = "forbidden", f.sources = {"a"}, f.forbidden = {"b"}, f.ignored = {{"a.x", "b.c"}};
        check("a package with its module", said(py_graph({imp("a.x", "b", "a/x.py", 1), imp("a.x", "b.c", "a/x.py", 1)}, 0, {f}).broken), "");
        check("and another module", said(py_graph({imp("a.x", "b", "a/x.py", 1), imp("a.x", "b.c", "a/x.py", 1), imp("a.x", "b.d", "a/x.py", 1)}, 0, {f}).broken), "F:a.x>b;F:a.x>b.d;");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pyimportgraph: all passed\n");
    return failed ? 1 : 0;
}
