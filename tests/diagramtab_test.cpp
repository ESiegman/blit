// A diagram tab's picture (diagramtab.hpp): a page's diagram laid out with
// its heading and its line above it, its nodes' places for choosing one,
// the chosen node lit, a diagram that cannot be drawn said in its place.
// No font file: text is measured as a monospace font's would be, the same
// on every system.
#include <cstdio>
#include <string>

#include "diagramtab.hpp"
#include "dot.hpp"
#include "mdparse.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string texts(const Drawing& d) {
    std::string out;
    for (const DiagramItem& it : d.items)
        if (it.kind == DiagramItem::kText) out += it.text + "|";
    return out;
}

int main() {
    DiagramFont font;  // (not opened)
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 1e6f;
    for (auto& ink : st.palette.ink) ink[0] = ink[1] = ink[2] = 0.8f;
    st.palette.ink[kMdAccent][0] = 1, st.palette.ink[kMdAccent][1] = 0.5f, st.palette.ink[kMdAccent][2] = 0;

    DiagramPage page;
    page.title = "Test";
    page.heading = "Two boxes";
    page.diagrams.push_back({"first", "flowchart TD\n  A[\"top\"] --> B[\"bottom\"]\n", {}, {}});
    page.diagrams.push_back({"second", "", "Nothing here to draw", {}});
    page.nodes.push_back({0, "B", "the bottom box", "/p/b.c", 3, -1});
    page.nodes.push_back({0, "A", "the top box", {}, 0, 1});
    page.nodes.push_back({1, "C", "in the second", {}, 0, -1});

    Drawing d;
    std::vector<DiagramPlaced> placed;
    std::string err;
    const bool drawn = diagram_tab_draw(page, 0, -1, st, &d, &placed, &err);
    check("drawn", std::to_string(drawn) + err, "1");
    const std::string t = texts(d);
    check("the heading and the part's name above it", std::to_string(t.starts_with("Two boxes|first  (1 of 2)|")), "1");
    check("the boxes' text", std::to_string(t.find("top|") != std::string::npos) + std::to_string(t.find("bottom|") != std::string::npos), "11");
    // (reading order: A above B, whatever order the page lists them in)
    check("placed, in reading order", std::to_string(placed.size()) + " " + std::to_string(placed.size() == 2 ? placed[0].node : -9) + " " + std::to_string(placed.size() == 2 ? placed[1].node : -9), "2 1 0");
    if (placed.size() == 2) {
        check("below the words", std::to_string(placed[0].y > st.size * 3), "1");
        check("inside the drawing", std::to_string(placed[1].x + placed[1].w <= d.w && placed[1].y + placed[1].h <= d.h), "1");
        const DiagramPlaced& b = placed[1];
        check("a point in a box: its node", std::to_string(diagram_tab_at(placed, b.x + b.w / 2, b.y + b.h / 2)), "0");
        check("a point in none", std::to_string(diagram_tab_at(placed, 1, 1)), "-1");
    }
    check("the first, then on, round", std::to_string(diagram_tab_step(placed, -1, 1)) + std::to_string(diagram_tab_step(placed, 1, 1)) + std::to_string(diagram_tab_step(placed, 0, 1)), "101");
    check("back: the last, then back", std::to_string(diagram_tab_step(placed, -1, -1)) + std::to_string(diagram_tab_step(placed, 0, -1)), "01");
    check("none to step through", std::to_string(diagram_tab_step({}, -1, 1)), "-1");

    // The chosen node lit: a style line of its own.
    check("lit", diagram_lit("flowchart TD\n  A --> B", "B", "#112233", "#445566"), "flowchart TD\n  A --> B\n    style B fill:#112233,stroke:#445566,stroke-width:3px\n");
    check("a state diagram lit too", std::to_string(diagram_lit("stateDiagram-v2\n  s1 --> s2\n", "s1", "#000000", "#ffffff").find("style s1 fill:#000000") != std::string::npos), "1");
    check("a sequence diagram as it is", diagram_lit("sequenceDiagram\n  a->>b: hi\n", "a", "#000000", "#ffffff"), "sequenceDiagram\n  a->>b: hi\n");
    check("hex", diagram_hex({1, 0.5f, 0, 1}), "#ff8000");
    Drawing lit;
    (void)diagram_tab_draw(page, 0, 0, st, &lit, nullptr, &err);
    bool accent = false;
    for (const DiagramItem& it : lit.items)
        if (it.kind == DiagramItem::kShape && it.stroke.r > 0.99f && it.stroke.g > 0.49f && it.stroke.g < 0.51f && it.stroke.b < 0.01f) accent = true;
    check("the chosen box outlined in the accent", std::to_string(accent), "1");

    // A part with nothing to draw: why, in its place.
    Drawing none;
    std::vector<DiagramPlaced> none_placed;
    err.clear();
    const bool second = diagram_tab_draw(page, 1, -1, st, &none, &none_placed, &err);
    check("not drawn, and why", std::to_string(second) + " " + err + " " + std::to_string(none_placed.size()), "0 Nothing here to draw 0");
    check("why, said", std::to_string(texts(none).find("second  (2 of 2)|Nothing here to draw|") != std::string::npos), "1");
    check("a size for its picture", std::to_string(none.w > 0 && none.h > 0), "1");

    // A page's tables as a view tab's text: headings, the columns lined up
    // under a rule, Markdown's marks taken out.
    const DiagramText tt = diagram_tables("# system\n\nxc7z020 \xC2\xB7 **4** blocks\n\n## Blocks\n\n| Block | IP |\n|---|---|\n| axi\\_gpio\\_0 | `axi_gpio` |\n| ps7 | [a\\|b](x.md) |\n\nSee [it](/p/it.c#L3).\n");
    check("the tables' text", tt.text,
          "system\n\nxc7z020 \xC2\xB7 4 blocks\n\nBlocks\n\nBlock        IP\n\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80   \xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\naxi_gpio_0   axi_gpio\nps7          a|b\n\nSee it.\n");
    std::string runs;
    for (size_t i = 0; i < tt.off.size(); ++i) runs += std::to_string(tt.off[i]) + ":" + std::to_string(tt.style[i]) + " ";
    check("its colours: headings and the header in the accent, the rule quieter", runs, "0:3 7:0 29:3 36:0 37:3 53:4 111:0 ");

    std::string links;
    for (const std::string& l : tt.links) links += l + ",";
    check("each line's link, Enter's place (a table's row's, a paragraph's)", links, ",,,,,,,,,x.md,,/p/it.c#L3,");

    // A DOT graph's nodes, as a diagram tab chooses them: nK, the line first naming each.
    std::vector<DotNode> dn;
    std::string dwhy;
    dot_to_mermaid("digraph g {\n  a [label=\"App\"];\n  a -> b;\n  c;\n}\n", &dwhy, &dn);
    std::string listed;
    for (const DotNode& n : dn) listed += n.id + "=" + n.label + "@" + std::to_string(n.line) + " ";
    check("a DOT graph's nodes, their labels and lines", listed, "a=App@2 b=@3 c=@4 ");
    // Braces that only group (a rank, a scope of defaults) end where they end:
    // what comes after them is still in the subgraph they are in.
    dn.clear();
    const std::string grouped = dot_to_mermaid("digraph g {\n  subgraph cluster_x {\n    label=\"X\";\n    { rank=same; a; b; }\n    c;\n  }\n  d;\n}\n", &dwhy, &dn);
    const size_t box = grouped.find("subgraph"), end = std::min(grouped.find("end", box), grouped.size());
    const std::string within = grouped.substr(std::min(box, end), end - std::min(box, end));
    check("a brace that groups: what follows it is in its subgraph still, and what follows that is not", std::string(within.find("n2") != std::string::npos ? "c in, " : "c out, ") + (within.find("n3") == std::string::npos ? "d out" : "d in"), "c in, d out");

    // A quoted name the text ends in the middle of (as it is typed).
    for (const char* half : {"digraph g { a -> \"b", "digraph g { \"", "digraph g { a [label=\"b\\", "digraph g { a [label=\"b\\\""}) {
        dn.clear();
        dot_to_mermaid(half, &dwhy, &dn);
        for (const DotNode& n : dn) check("a name with no closing quote stays within the text", std::to_string(n.id.size() + n.label.size() < 8), "1");
    }

    // A link's address with brackets or spaces in it, in a drawn page's text and as Markdown's reader takes it.
    check("an address", std::string(md_address(" /a/b.v#L3 ")) + "|" + std::string(md_address("/a/b.v \"its title\"")) + "|" + std::string(md_address("</a (1)/b c.v> 'x'")), "/a/b.v#L3|/a/b.v|/a (1)/b c.v");
    check("a space in it", std::string(md_address("/My Files (1)/top.v#L3")) + "|" + std::string(md_address("/My Files/top.v (its title)")) + "|" + std::string(md_address("")), "/My Files (1)/top.v#L3|/My Files/top.v|");
    {
        const DiagramText linked = diagram_tables("See [top.v:3](/home/Downloads (1)/my top.v#L3), then more.\n");
        check("a link with brackets in its address", linked.text + linked.links[0], "See top.v:3, then more.\n/home/Downloads (1)/my top.v#L3");
        const DiagramText odd = diagram_tables("See [&#91;0]](</p/a(b/c.v#L3>), then more.\n");
        check("one whole between < and >, text that starts with a [", odd.text + odd.links[0], "See [0], then more.\n/p/a(b/c.v#L3");
    }

    // Another node chosen: its colours alone change, so the layout before is
    // drawn again; a longer label is laid out anew.
    st.kept = std::make_shared<DiagramKept>();
    std::vector<DiagramPlaced> before, after;
    std::string geos[3];
    for (int k = 0; k < 3; ++k) {
        DiagramGeometry geo;
        if (k == 2) page.diagrams[0].source += "  A --> C[\"a third\"]\n";
        diagram_tab_draw(page, 0, k == 1 ? 0 : -1, st, &d, k == 1 ? &after : &before, &err, &geo);
        geos[k] = geo.dump();
        check("the layout kept, for a change of colours", std::to_string(st.kept->found()), k ? "1" : "0");
    }
    check("everything in its place", geos[1], geos[0]);
    check("not where the graph is another", std::to_string(geos[2] != geos[0]), "1");
    DiagramStyle fresh = st;
    fresh.kept = nullptr;
    page.diagrams[0].source.resize(page.diagrams[0].source.rfind("  A -->"));
    Drawing anew, again;
    st.kept = std::make_shared<DiagramKept>();
    diagram_tab_draw(page, 0, -1, st, &again, nullptr, &err);
    diagram_tab_draw(page, 0, 0, st, &again, nullptr, &err);
    diagram_tab_draw(page, 0, 0, fresh, &anew, nullptr, &err);
    auto looks = [](const Drawing& x) {
        std::string out;
        for (const DiagramItem& it : x.items) out += std::to_string(it.fill.r) + "," + std::to_string(it.fill.g) + "," + std::to_string(it.stroke.r) + "," + std::to_string(it.stroke.g) + "," + std::to_string(it.width) + "," + it.text + ";";
        return out;
    };
    check("lit as it is when laid out anew", looks(again), looks(anew));

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("diagramtab: all passed\n");
    return failed ? 1 : 0;
}
