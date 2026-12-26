// A Simulink model read without Simulink (slx.hpp): its systems, blocks,
// lines (branches too) and subsystems, today's layout and an older
// model's inline one; the page (slxpage.hpp), what is marked on it, and a
// fixed-point run compared with a floating-point one on it.
#include <cstdio>
#include <string>
#include <string_view>

#include "entities.hpp"
#include "slx.hpp"
#include "slxflow.hpp"
#include "slxpage.hpp"
#include "xmltree.hpp"

using namespace blit;

// (archive.cpp's extracting writes files: nothing here extracts, so the
// test does without fsio.cpp and all it brings.)
namespace blit {
bool fs_mkdirs(const std::string&, std::string* why) { return *why = "not in this test", false; }
bool fs_write(const std::string&, std::string_view, std::string* why, unsigned) { return *why = "not in this test", false; }
}  // namespace blit

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static const char* kRoot =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<System>\n  <P Name=\"Location\">[0, 0, 800, 600]</P>\n"
    "  <Block BlockType=\"Sin\" Name=\"Sine Wave\" SID=\"1\">\n    <P Name=\"Position\">[40, 40, 70, 70]</P>\n    <P Name=\"Amplitude\">2</P>\n    <P Name=\"Frequency\">2*pi*50</P>\n  </Block>\n"
    "  <Block BlockType=\"SubSystem\" Name=\"Controller\" SID=\"3\">\n    <P Name=\"Ports\">[1, 1]</P>\n    <System Ref=\"system_3\"/>\n  </Block>\n"
    "  <Block BlockType=\"Scope\" Name=\"Scope\" SID=\"2\">\n    <P Name=\"NumInputPorts\">2</P>\n  </Block>\n"
    "  <Line>\n    <P Name=\"ZOrder\">1</P>\n    <P Name=\"Src\">1#out:1</P>\n    <Branch>\n      <P Name=\"Dst\">3#in:1</P>\n    </Branch>\n    <Branch>\n      <P Name=\"Dst\">2#in:1</P>\n    </Branch>\n  </Line>\n"
    "  <Line>\n    <P Name=\"Src\">3#out:1</P>\n    <P Name=\"Dst\">2#in:2</P>\n  </Line>\n</System>\n";
static const char* kSub =
    "<System>\n  <Block BlockType=\"Inport\" Name=\"In1\" SID=\"4\"/>\n  <Block BlockType=\"Gain\" Name=\"Kp\" SID=\"5\">\n    <P Name=\"Gain\">0.5</P>\n  </Block>\n"
    "  <Block BlockType=\"Outport\" Name=\"Out1\" SID=\"6\"/>\n  <Line><P Name=\"Src\">4#out:1</P><P Name=\"Dst\">5#in:1</P></Line>\n  <Line><P Name=\"Src\">5#out:1</P><P Name=\"Dst\">6#in:1</P></Line>\n</System>\n";

int main() {
    const SlxModel m = slx_from_parts({{"simulink/blockdiagram.xml", "<ModelInformation><Model Name=\"plant\"><P Name=\"Solver\">ode45</P></Model></ModelInformation>"},
                                       {"simulink/systems/system_root.xml", kRoot},
                                       {"simulink/systems/system_3.xml", kSub}},
                                      "file");
    check("characters by number, and what only looks like one", entities_read("a&#10;b&#xA;c &#956;&#x3BC; &#8364; &#x1F600; &amp;#65; &#; &#x; &#xD800; &#0; &#65"),
          "a\nb\nc \u03BC\u03BC \u20AC \U0001F600 &#65; &#; &#x; &#xD800; &#0; &#65");
    check("name", m.name, "plant");
    check("systems", std::to_string(m.systems.size()) + (m.systems.size() == 2 ? " " + m.systems[0].path + " " + m.systems[1].path : ""), "2 plant plant/Controller");
    if (m.systems.size() == 2) {
        std::string blocks;
        for (const SlxBlock& b : m.systems[0].blocks) blocks += b.sid + ":" + b.type + ":" + b.name + "(" + std::to_string(b.params.size()) + ")" + b.system + " ";
        check("blocks, Position and Ports left out", blocks, "1:Sin:Sine Wave(2) 3:SubSystem:Controller(0)system_3 2:Scope:Scope(1) ");
        std::string lines;
        for (const SlxLine& l : m.systems[0].lines) lines += l.src + ">" + l.dst + " ";
        check("lines, each branch", lines, "1#out:1>3#in:1 1#out:1>2#in:1 3#out:1>2#in:2 ");
        check("the subsystem's", std::to_string(m.systems[1].blocks.size()) + " " + std::to_string(m.systems[1].lines.size()), "3 2");
    }
    // An older model: its systems inline in blockdiagram.xml.
    const SlxModel old = slx_from_parts({{"simulink/blockdiagram.xml",
                                          "<ModelInformation><Model Name=\"old\"><System><Block BlockType=\"SubSystem\" Name=\"S\" SID=\"7\"><System><Block BlockType=\"Gain\" Name=\"G\" SID=\"8\"/></System></Block></System></Model></ModelInformation>"}},
                                        "old");
    check("inline", std::to_string(old.systems.size()) + (old.systems.size() == 2 ? " " + old.systems[1].path + " " + old.systems[1].blocks[0].name : ""), "2 old/S G");

    const SlxFlow flow = slx_flow(m);
    const DiagramPage page = slx_page(m, flow, {}, nullptr, "/p/plant.slx");
    check("summary", page.heading + "\n" + page.details.substr(0, page.details.find("\n\n", page.details.find("\n\n") + 2)), "Simulink model plant\n# Simulink model plant\n\n2 systems, 6 blocks, read from plant.slx (Simulink not needed to read it; to run it, \"Run the Simulink model (sim)\").");
    const std::string md = page.diagrams.empty() ? std::string() : page.diagrams[0].source;
    check("drawn", std::to_string(page.diagrams.size()) + std::to_string(md.find("  b1 -->|1\xE2\x86\x92" "1| b3\n") != std::string::npos) +
                       std::to_string(md.find("b3[[\"Controller<br/>SubSystem \xC2\xB7 continuous\"]]") != std::string::npos),
          "211");
    std::string nodes;
    for (const DiagramNode& n : page.nodes) nodes += std::to_string(n.diagram) + " " + n.id + " " + std::to_string(n.into) + " " + n.about + "\n";
    check("the subsystem goes into its system", std::to_string(nodes.find("0 b3 1 Controller: SubSystem") != std::string::npos), "1");
    check("a block's parameters, said", std::to_string(nodes.find(" Sine Wave: Sin \xC2\xB7 Amplitude = 2; Frequency = 2*pi*50 \xC2\xB7 continuous\n") != std::string::npos), "1");
    check("parameters", std::to_string(page.details.find("| Sine Wave | Sin | continuous |  | Amplitude = 2; Frequency = 2\\*pi\\*50 |") != std::string::npos), "1");
    // A loop, two rates, generated code and a comparison marked on it.
    const SlxModel marked = slx_from_parts({{"simulink/blockdiagram.xml", "<ModelInformation><Model Name=\"loop\"/></ModelInformation>"},
                                            {"simulink/systems/system_root.xml",
                                             "<System><Block BlockType=\"UnitDelay\" Name=\"Z\" SID=\"1\"><P Name=\"SampleTime\">0.1</P></Block><Block BlockType=\"Sum\" Name=\"S\" SID=\"2\"/>"
                                             "<Block BlockType=\"Gain\" Name=\"K\" SID=\"3\"/><Block BlockType=\"ZeroOrderHold\" Name=\"H\" SID=\"4\"><P Name=\"SampleTime\">0.2</P></Block>"
                                             "<Line><P Name=\"Src\">1#out:1</P><P Name=\"Dst\">2#in:1</P></Line><Line><P Name=\"Src\">2#out:1</P><Branch><P Name=\"Dst\">3#in:1</P></Branch><Branch><P Name=\"Dst\">4#in:1</P></Branch></Line>"
                                             "<Line><P Name=\"Src\">3#out:1</P><P Name=\"Dst\">2#in:2</P></Line></System>"}},
                                           "loop");
    const SlxFlow round = slx_flow(marked);
    GenLinks links;
    links.of[2] = {{"/p/gen/loop.c", 12, 14, 0, false, "K = 2 * S;"}, {"/p/gen/loop.vhd", 40, 42, 0, false, "K <= S;"}};
    const DiagramPage all = slx_page(marked, round, links, nullptr, "/p/loop.slx", 2);
    auto has = [](const std::string& text, const char* what) { return text.find(what) != std::string::npos ? std::string(what) : "no " + std::string(what); };
    check("its rates and its loop, under its name", all.diagrams[0].about, "Sample times: 0.1 s, 0.2 s\nAlgebraic loop: S \xE2\x86\x92 K \xE2\x86\x92 S");
    check("the loop's lines in red", has(all.diagrams[0].source, "linkStyle 1,3 stroke:#e5484d"), "linkStyle 1,3 stroke:#e5484d");
    check("its blocks too", has(all.diagrams[0].source, "class b2,b3 k"), "class b2,b3 k");
    check("one block chosen, its code", std::to_string(all.chosen) + " " + all.nodes[2].about + " " + std::to_string(all.nodes[2].code.size()) + " " + all.nodes[2].code[1].file + ":" + std::to_string(all.nodes[2].code[1].from),
          "2 K: Gain \xC2\xB7 0.1 s \xC2\xB7 in an algebraic loop 2 /p/gen/loop.vhd:40");
    check("its code in the tables", has(all.details, "[loop.c:12](/p/gen/loop.c#L12), [loop.vhd:40](/p/gen/loop.vhd#L40)"), "[loop.c:12](/p/gen/loop.c#L12), [loop.vhd:40](/p/gen/loop.vhd#L40)");
    std::vector<FixSignal> runs(4);
    const char* names[] = {"Z", "K:1", "loop/H", "elsewhere"};
    for (size_t k = 0; k < 4; ++k) {
        runs[k].name = names[k];
        for (int i = 0; i < 10; ++i) {
            const double off = k == 1 && i >= 3 ? 0.5 : k == 2 && i >= 4 ? 0.5 : 0;
            runs[k].t.push_back(i), runs[k].ft.push_back(i), runs[k].fv.push_back(i), runs[k].v.push_back(i + off);
        }
    }
    const SlxCompared c = slx_compare(runs, {FixTolerance::kValue, 0.1}, "two tables");
    const std::vector<size_t> of = slx_signal_blocks(marked, round, c.signals);
    check("columns by a block's name, an output's, a path", std::to_string(of[0]) + std::to_string(of[1]) + std::to_string(of[2]) + (of[3] == ~size_t{0} ? "-" : "?"), "023-");
    const std::vector<size_t> first = slx_first_apart(round, c, of);
    check("where they come apart: before what it feeds", std::to_string(first.size()) + " " + c.signals[first[0]].name, "1 K:1");
    const DiagramPage apart = slx_page(marked, round, links, &c, "/p/loop.slx");
    check("said of the whole", apart.said, "2 of 4 signals too far apart, first K:1, which is too far apart from 3 s: 0.5 apart at most (1 step of 0.5)");
    check("the first in red, the next in amber, the one that agrees in green", has(apart.diagrams[0].source, "stroke:#e5484d,stroke-width:3px\n  class b3 ") + has(apart.diagrams[0].source, "stroke:#d29922,stroke-width:3px\n  class b4 ") +
          has(apart.diagrams[0].source, "stroke:#3fb950,stroke-width:2px\n  class b1 "), "stroke:#e5484d,stroke-width:3px\n  class b3 stroke:#d29922,stroke-width:3px\n  class b4 stroke:#3fb950,stroke-width:2px\n  class b1 ");
    check("each on a diagram of its own, and what is no block's", std::to_string(apart.diagrams.size()) + " " + std::to_string(apart.nodes[2].into) + " " + apart.diagrams[2].name + " " + std::to_string(apart.diagrams[2].plots->size()) + " " + apart.diagrams[4].name,
          "5 2 loop/K: fixed point against floating point 2 Signals that are no block's");
    const DiagramPage tables = fix_page(c);
    check("with no model", std::to_string(tables.diagrams.size()) + " " + tables.nodes[1].about + " " + std::to_string(tables.nodes[1].into), "5 K:1 is too far apart from 3 s: 0.5 apart at most (1 step of 0.5) 2");

    SlxModel none;
    std::string why;
    const bool read = slx_read("not a zip", "x", &none, &why);
    check("not one", std::to_string(read) + " " + why.substr(0, 20), "0 not a Simulink model");
    // A zip of parts stored as they are, each within a limit, their sum past it.
    const auto zip = [](const std::vector<std::pair<std::string, std::string>>& parts) {
        std::string out, dir;
        const auto le = [](std::string& to, u32 v, int n) {
            for (int i = 0; i < n; ++i) to += static_cast<char>(v >> (8 * i));
        };
        const auto field = [&](std::string& to, const std::string& name, const std::string& data) {
            le(to, 20, 2), le(to, 0, 2), le(to, 0, 2), le(to, 0, 4), le(to, 0, 4);  // (version, flags, method 0, time and date, no checksum)
            le(to, static_cast<u32>(data.size()), 4), le(to, static_cast<u32>(data.size()), 4), le(to, static_cast<u32>(name.size()), 2), le(to, 0, 2);
        };
        for (const auto& [name, data] : parts) {
            const u32 at = static_cast<u32>(out.size());
            le(out, 0x04034b50, 4), field(out, name, data);
            out += name + data;
            le(dir, 0x02014b50, 4), le(dir, 20, 2), field(dir, name, data);
            le(dir, 0, 2), le(dir, 0, 2), le(dir, 0, 2), le(dir, 0, 4), le(dir, at, 4);
            dir += name;
        }
        const u32 at = static_cast<u32>(out.size()), n = static_cast<u32>(parts.size());
        out += dir;
        le(out, 0x06054b50, 4), le(out, 0, 4), le(out, n, 2), le(out, n, 2), le(out, static_cast<u32>(dir.size()), 4), le(out, at, 4), le(out, 0, 2);
        return out;
    };
    const std::string model = zip({{"simulink/blockdiagram.xml", "<ModelInformation><Model Name=\"plant\"/></ModelInformation>"}, {"simulink/systems/system_root.xml", kRoot}, {"simulink/systems/system_3.xml", kSub}});
    why.clear();
    const bool whole = slx_read(model, "plant", &none, &why);
    check("a model's file", std::to_string(whole) + why + " " + std::to_string(none.systems.size()), "1 2");
    const bool over = slx_read(model, "plant", &none, &why, std::string(kRoot).size() + 100);
    check("more in it than is read: refused", std::to_string(over) + " " + why.substr(0, 26), "0 a Simulink model with more");
    // A long value is cut between characters, not inside one.
    std::string degrees = "x";
    for (int i = 0; i < 100; ++i) degrees += "\u00B0";
    const SlxModel hot = slx_from_parts({{"simulink/blockdiagram.xml", "<ModelInformation><Model Name=\"hot\"/></ModelInformation>"},
                                         {"simulink/systems/system_root.xml", "<System><Block BlockType=\"Constant\" Name=\"T\" SID=\"1\"><P Name=\"Value\">" + degrees + "</P></Block></System>"}}, "hot");
    check("a long value in the table", std::to_string(slx_page(hot, slx_flow(hot), {}, nullptr, "/p/hot.slx").details.find("| Value = " + degrees.substr(0, 1 + 2 * 79) + "\u2026 |") != std::string::npos), "1");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("slx: all passed\n");
    return failed ? 1 : 0;
}
