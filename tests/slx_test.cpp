// A Simulink model read without Simulink (slx.hpp): its systems, blocks,
// lines (branches too) and subsystems, today's layout and an older
// model's inline one; the page.
#include <cstdio>
#include <string>
#include <string_view>

#include "slx.hpp"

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

    const DiagramPage page = slx_page(m, "/p/plant.slx");
    check("summary", page.heading + "\n" + page.details.substr(0, page.details.find("\n\n", page.details.find("\n\n") + 2)), "Simulink model plant\n# Simulink model plant\n\n2 systems, 6 blocks, read from plant.slx (Simulink not needed to read it; to run it, \"Run the Simulink model (sim)\").");
    const std::string md = page.diagrams.empty() ? std::string() : page.diagrams[0].source;
    check("drawn", std::to_string(page.diagrams.size()) + std::to_string(md.find("  b1 -->|1\xE2\x86\x92" "1| b3\n") != std::string::npos) +
                       std::to_string(md.find("b3[[\"Controller<br/><i>SubSystem</i>\"]]") != std::string::npos),
          "211");
    std::string nodes;
    for (const DiagramNode& n : page.nodes) nodes += std::to_string(n.diagram) + " " + n.id + " " + std::to_string(n.into) + " " + n.about + "\n";
    check("the subsystem goes into its system", std::to_string(nodes.find("0 b3 1 Controller: SubSystem") != std::string::npos), "1");
    check("a block's parameters, said", std::to_string(nodes.find(" Sine Wave: Sin \xC2\xB7 Amplitude = 2; Frequency = 2*pi*50\n") != std::string::npos), "1");
    check("parameters", std::to_string(page.details.find("| Sine Wave | Sin | Amplitude = 2; Frequency = 2*pi*50 |") != std::string::npos), "1");
    SlxModel none;
    std::string why;
    const bool read = slx_read("not a zip", "x", &none, &why);
    check("not one", std::to_string(read) + " " + why.substr(0, 20), "0 not a Simulink model");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("slx: all passed\n");
    return failed ? 1 : 0;
}
