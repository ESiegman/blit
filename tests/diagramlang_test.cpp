// The diagram languages (diagramlang.hpp): PlantUML, D2 and C4 read from
// tests/diagrams (a file to each kind) and laid out; what is not drawn, and
// mistakes, named at their lines; and broken sources, which must only ever
// be mistakes. No font file: text is measured as a monospace font's would be.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "diagram.hpp"
#include "diagramlang.hpp"
#include "raster.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static std::string file(const std::string& name) {
    std::ifstream in(std::string(BLIT_DIAGRAMS) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static DiagramFont font;  // (not opened)

static u8 draw(const DiagramSaid& d, Drawing* out, std::string* err, DiagramGeometry* geo = nullptr) {
    DiagramStyle st;
    st.font = &font;
    st.size = 13;
    st.room = 1200;
    for (auto& ink : st.palette.ink) ink[0] = ink[1] = ink[2] = 0.8f;
    return diagram_make(d.mermaid, st, out, err, geo);
}

// The words drawn, apart by bars.
static std::string words(const DiagramSaid& d) {
    Drawing dr;
    std::string err, out;
    if (draw(d, &dr, &err) != kDiagramDrawn) return "not drawn: " + err;
    for (const DiagramItem& it : dr.items)
        if (it.kind == DiagramItem::kText) out += it.text + "|";
    for (const char mark : {'\x02', '\x03'}) std::erase(out, mark);  // (bold, italic)
    return out;
}

// What comes of a source, a line to each diagram: "drawn", what is left out
// of it, or why it is not.
static std::string comes(const std::vector<DiagramSaid>& all) {
    std::string out;
    for (const DiagramSaid& d : all) {
        Drawing dr;
        std::string err = d.why;
        out += out.empty() ? "" : " / ";
        if (!d.name.empty()) out += d.name + ": ";
        if (d.mermaid.empty() || draw(d, &dr, &err) != kDiagramDrawn) out += "NOT " + (d.mermaid.empty() ? err : diagram_mistake(d.mermaid, d.lines, err));
        else out += "drawn";
        for (const std::string& l : d.left_out) out += "; " + l;
    }
    return out;
}

static void has(const std::string& what, const std::string& all, std::initializer_list<const char*> parts) {
    for (const char* p : parts)
        if (all.find(p) == std::string::npos) check(what, all, std::string("... ") + p + " ...");
}

static std::string line_of(const DiagramSaid& d, const std::string& about) {
    for (const DiagramSaidNode& n : d.nodes)
        if (n.about == about) return std::to_string(n.line);
    return "no node";
}

int main() {
    // Which language a fence and a file are in.
    check("fences", std::string(diagram_fence("PlantUML")->name) + diagram_fence("puml")->name + diagram_fence("d2")->name + diagram_fence("c4")->name + diagram_fence("mermaid")->name + (diagram_fence("cpp") ? "?" : ""),
          "PlantUMLPlantUMLD2C4Mermaid");
    check("files", std::string(diagram_file_language("/a.b/x.PUML")->name) + diagram_file_language("x.d2")->name + diagram_file_language("x.mmd")->name + (diagram_file_language("d2") || diagram_file_language("/x/.d2") ? "?" : ""), "PlantUMLD2Mermaid");
    check("a memory map's, and a linker script's", std::to_string(memmap_file("a.memmap") && memmap_file("/x/a.LD") && memmap_file("a.lds") && !memmap_file("a.d2") && !memmap_file("ld") && memmap_script("a.ld") && !memmap_script("a.memmap")), "1");
    check("fences in a text", std::to_string(diagram_fences_in("# x\n```d2\na\n```\n")) + std::to_string(diagram_fences_in("  ~~~ plantuml\n")) + std::to_string(diagram_fences_in("```cpp\nd2\n```\n")), "110");

    // Every kind, drawn; what each has that is not, by its line.
    const struct {
        const char *name, *want;
    } kinds[] = {
        {"sequence.puml", "Signing in: drawn; line 4: a participant's colour is not drawn; line 16: a message's colour is not drawn"},
        {"class.puml", "drawn; line 2: !theme is not drawn (the colours are blit's)"},
        {"objects.puml", "drawn"},
        {"entities.puml", "drawn"},
        {"usecase.puml", "drawn; line 3: skinparam is not drawn (the colours are blit's)"},
        {"components.puml", "drawn; line 25: an arrow's end \"(\" is not drawn"},
        {"deployment.puml", "drawn; line 30: an arrow's end \"+\" is not drawn"},
        {"activity.puml", "drawn"},
        {"state.puml", "drawn; line 7: regions side by side (--) are laid out as one"},
        {"mindmap.puml", "drawn; line 10: an item's colour is not drawn"},
        {"wbs.puml", "drawn"},
        {"gantt.puml", "The project: drawn; line 16: a task's colours are not drawn"},
        {"boxes.d2", "A small shop: drawn; line 31: an icon is not drawn"},
        {"tables.d2", "drawn"},
        {"sequence.d2", "drawn"},
        {"boards.d2", "drawn / inside a: drawn / broken: drawn / 1: drawn / 2: drawn"},
        {"containers.c4", "Container diagram for Internet Banking System: drawn; line 18: the legend is not drawn (each box says its kind)"},
        {"context.mmd", "System context: drawn"},
    };
    for (const auto& k : kinds) check(k.name, comes(diagram_file_language(k.name)->read(file(k.name))), k.want);

    // What is in them.
    const auto one = [](const char* name) { return diagram_file_language(name)->read(file(name)).front(); };
    has("a sequence's words", words(one("sequence.puml")), {"User|", "Web app|", "Behind the wall|", "[known]|", "say hello|", "Done|", "lost|", "ref see the other page|"});
    has("a class's words", words(one("class.puml")), {"«abstract»|", "# name : String|", "+ area() : double|", "made by|", "corners|", "0..*|", "A square|", "+ side : double|", "Loose words|"});
    has("a use case's words", words(one("usecase.puml")), {"Head chef|", "the food|", "«include»|", "with salt|"});
    has("an activity's words", words(one("activity.puml")), {"Shop|", "In stock?|", "takes a week|", "Wait a day|", "The end|", "rain|"});
    has("a state's words", words(one("state.puml")), {"Working hard|", "waits for work|", "loaded / start|", "H|"});
    has("a table's words", words(one("tables.d2")), {"users|", "user_id|", "FK|", "#peek(n int)|", "(s string, eof bool)|", "+rewind()|"});
    has("a shop's words", words(one("boxes.d2")), {"A small shop|", "buys; pays|", "many|", "jobs|"});
    has("a container's words", words(one("containers.c4")), {"[Container: SQL Database]|", "[sync, JDBC]|", "[System]|"});

    // Where each is said, and in the drawing by the same name.
    check("a class's line", line_of(one("class.puml"), "Circle"), "12");
    check("a component's line", line_of(one("components.puml"), "Folder 3"), "15");
    check("a D2 thing's line", line_of(one("boxes.d2"), "Web pages"), "17");
    for (const auto& k : kinds)
        for (const DiagramSaid& d : diagram_file_language(k.name)->read(file(k.name))) {
            Drawing dr;
            DiagramGeometry geo;
            std::string err;
            (void)draw(d, &dr, &err, &geo);
            for (const DiagramSaidNode& n : d.nodes) {
                bool there = false;
                for (const DiagramGeometry::Box& b : geo.boxes) there = there || b.name == n.id;
                if (!there && std::string(k.name) != "gantt.puml" && std::string(k.name) != "mindmap.puml") check(std::string(k.name) + ": placed", n.id + " " + n.about + " is nowhere", "a box");
            }
        }

    // Dates worked out: weekends and a holiday closed, two days after another's end.
    has("a Gantt chart's dates", one("gantt.puml").mermaid, {"2026-03-02, 2026-03-07", "2026-03-09, 2026-03-24", "2026-03-26, 2026-04-01", "milestone, t3, 2026-04-01, 0d", "2026-03-09, 2026-04-01"});

    // Mistakes and what is not drawn at all, at their lines.
    const struct {
        const char *what, *language, *source, *want;
    } wrong[] = {
        {"half an arrow", "puml", "@startuml\nclass A\n\nA --|>\n@enduml\n", "NOT line 4: a class is wanted either side of the arrow"},
        {"an open package", "puml", "class A\npackage p {\nclass B\n", "NOT line 2: a } is wanted for this"},
        {"a kind not drawn", "puml", "@startuml\nrobust \"Web\" as W\n@enduml\n\n@startjson\n{}\n@endjson\n", "NOT line 2: PlantUML's timing diagrams are not drawn / NOT line 5: PlantUML's JSON diagrams are not drawn"},
        {"the old activity diagrams", "puml", "(*) --> \"First\"\n", "NOT line 1: PlantUML's old activity diagrams, (*) --> \"what is done\", are not drawn (write start, :what is done; and stop)"},
        {"an if with no end", "puml", "start\nif (a) then (b)\n:c;\nstop\n", "NOT line 2: a \"endif\" is wanted for this"},
        {"a task that waits for itself", "puml", "@startgantt\n[A] starts at [B]'s end\n[B] starts at [A]'s end\n@endgantt\n", "NOT line 2: [A] waits for itself"},
        {"a file asked for", "puml", "!include other.puml\nA -> B : x\n", "drawn; line 1: !include is not followed (no other file is read)"},
        {"an unknown item", "puml", "@startwbs\n* a\na -> b\n@endwbs\n", "NOT line 3: no item is called a"},
        {"an arrow to nothing", "d2", "a -> b\nc ->\n", "NOT line 2: something is wanted at the arrow's end"},
        {"an open map", "d2", "a\nb: {\n  c\n", "NOT line 2: a } is wanted for this"},
        {"an unknown shape", "d2", "a: {\n  shape: blob\n}\n", "NOT line 2: D2 has no shape called blob"},
        {"an unknown variable", "d2", "a\nb: ${none}\n", "NOT line 2: no variable is called none"},
        {"a glob, a grid, an import", "d2", "a: {grid-rows: 2; b; c}\n*.style.fill: red\nx: @other\n", "drawn; line 1: a grid is not drawn (laid out like any other container); line 2: a glob (*) is not followed; line 3: @other is not followed (no other file is read)"},
        {"no such connection", "d2", "a -> b\n(b -> a)[0].style.stroke: red\n", "NOT line 2: there is no such connection yet"},
        {"a macro cut short", "c4", "Person(a, \"A\")\nSystem_Boundary(b, \"B\") {\n", "NOT line 2: a } is wanted for this"},
        {"Mermaid's own", "mermaid", "flowchart TD\n  a --> \n", "NOT line 2: "},
    };
    for (const auto& w : wrong) {
        const std::string got = comes(diagram_fence(w.language)->read(w.source));
        check(w.what, std::string(w.want).ends_with(": ") ? got.substr(0, std::string(w.want).size()) : got, w.want);
    }

    // Words with marks of Mermaid's own in them, as they are.
    has("awkward words", words(diagram_fence("d2")->read("a: \"50% ; | <b> #1; \\\"q\\\" `x` [y] {z} & &amp; end\"\na -> b: \"--> |x| %% no\"\n").front()), {"50% ; | <b> #1; \"q\" `x`|[y] {z} & &amp; end|", "--> |x| %% no|"});
    has("Mermaid's entities, each read once", words(diagram_fence("mermaid")->read("flowchart TD\n  a[\"1 &amp;lt; 2 #rarr; &eacute; #9829; &#x3BB; #quot;x#quot; #5\"] --> b; c[#hearts;] --> b\n").front()), {"1 &lt; 2 → é ♥ λ \"x\" #5|", "♥|"});
    has("in a message", words(diagram_fence("puml")->read("A -> B : 50% ; #1 : \"q\"\n").front()), {"50% ; #1 : \"q\"|"});

    // Broken: cut short at each line, and with bytes changed: a mistake or a picture, never more.
    u32 seed = 12345;
    auto random = [&](size_t n) {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<size_t>(seed >> 8) % n;
    };
    for (const auto& k : kinds) {
        const std::string whole = file(k.name);
        const DiagramLanguage* l = diagram_file_language(k.name);
        for (size_t at = whole.find('\n'); at != std::string::npos; at = whole.find('\n', at + 1)) (void)comes(l->read(whole.substr(0, at)));
        for (int round = 0; round < 60; ++round) {
            std::string s = whole;
            for (int n = 0; n < 3; ++n) {
                const size_t at = random(s.size());
                if (random(2)) s.erase(at, 1 + random(6));
                else s.insert(at, 1, "{}()[]|:;.-><\"'\n*#@$"[random(20)]);
                if (s.empty()) s = "x";
            }
            for (const DiagramSaid& d : l->read(s)) {
                if (d.mermaid.empty()) check(std::string(k.name) + ": why it is not drawn", d.why.empty() ? "nothing said" : "said", "said");
                // (what is read must be drawn: a Mermaid mistake is blit's own)
                Drawing dr;
                std::string err;
                if (!d.mermaid.empty() && draw(d, &dr, &err) != kDiagramDrawn && std::string(k.name) != "context.mmd") check(std::string(k.name) + " changed, round " + std::to_string(round), err + "\n" + s + "\n---\n" + d.mermaid, "drawn");
            }
        }
    }

    // stroke-dasharray: 4 is 4 on, 4 off, and 1 2 3 goes round twice, as SVG has it.
    const auto dashes = [](std::vector<float> pattern) {
        RasterLines line;
        line.begin(false), line.add(0, 0), line.add(20, 0);
        const RasterLines got = raster_dash(line, pattern.data(), pattern.size());
        std::string out;
        for (size_t f = 0; f < got.figures(); ++f) out += std::to_string(std::lround(got.pts[got.starts[f]].x)) + "-" + std::to_string(std::lround(got.pts[got.end_of(f) - 1].x)) + " ";
        return out;
    };
    check("one length", dashes({4}), "0-4 8-12 16-20 ");
    check("three", dashes({1, 2, 3}), "0-1 3-6 7-9 12-13 15-18 19-20 ");
    check("two, as it was", dashes({6, 4}), "0-6 10-16 ");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("diagram languages: ok\n");
    return 0;
}
