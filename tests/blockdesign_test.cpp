// A Vivado block design (.bd JSON) as a diagram tab's page (blockdesign.hpp):
// its blocks and connections as a Mermaid chart, each block's node said, its
// blocks, address map and wide nets as tables. The fixture (tests/blockdesign/system.bd) is written
// by hand in Vivado 2026.2's shape; see that folder's README.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "blockdesign.hpp"

using namespace blit;

static int failed = 0;

static void has(const char* what, const std::string& md, const std::string& want) {
    if (md.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n", what, want.c_str());
    ++failed;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/blockdesign";
    std::ifstream in(dir + "/system.bd");
    std::stringstream ss;
    ss << in.rdbuf();
    std::string why;
    const DiagramPage page = bd_page(ss.str(), &why);
    if (page.diagrams.size() != 1) {
        std::printf("FAIL: system.bd not read: %s\n", why.c_str());
        return 1;
    }
    const std::string& md = page.diagrams[0].source;
    const std::string& tables = page.details;
    has("title", page.title, "Block design: system");
    has("heading", page.heading, "system");
    has("what it is", page.about, "xc7z020clg400-1 \xC2\xB7 Vivado 2026.2 \xC2\xB7 4 blocks \xC2\xB7 validated. ");
    has("the tables' heading", tables, "# system\n\nxc7z020clg400-1 \xC2\xB7 Vivado 2026.2 \xC2\xB7 4 blocks \xC2\xB7 validated\n");
    if (tables.find("mermaid") != std::string::npos) std::printf("FAIL: a diagram in the tables\n"), ++failed;
    {
        std::string nodes;
        for (const DiagramNode& n : page.nodes) nodes += n.id + "=" + n.about + "\n";
        has("a block's node, said", nodes, "b1=axi_gpio_0 \xC2\xB7 axi_gpio 2.0\n");
        has("a port's node, said", nodes, "p6=The design's port leds_4bits (out)\n");
    }
    has("a block node", md, "  b0[\"processing_system7_0 \xC2\xB7 processing_system7\"]\n");
    has("a port node", md, "  p6([\"leds_4bits\"])\n");
    has("an interface out of the design, drawn outwards", md, "  b0 ==>|\"DDR\"| p4\n");
    has("GPIO to the LEDs", md, "  b1 ==>|\"GPIO\"| p6\n");
    has("AXI from the PS", md, "  b0 ==>|\"M_AXI_GP0\"| b2\n");
    has("an input port drives", md, "  p7 -->|\"aux_reset_in\"| b3\n");
    has("a three-pin net, from its driver", md, "  b3 -->|\"peripheral_aresetn\"| b1\n  b3 -->|\"peripheral_aresetn\"| b2\n");
    has("blocks table", tables, "| axi_gpio_0 | axi_gpio | 2.0 |\n");
    has("address map", tables, "| processing_system7_0 | Data | axi_gpio_0/S_AXI/Reg | `0x41200000` | 64K |\n");
    has("a wide net listed", tables, "| processing_system7_0_FCLK_CLK0 | processing_system7_0/FCLK_CLK0 | processing_system7_0/M_AXI_GP0_ACLK, axi_gpio_0/s_axi_aclk, ps7_0_axi_periph/aclk, rst_ps7_0_50M/slowest_sync_clk |\n");
    if (md.find("FCLK_CLK0\"|") != std::string::npos) std::printf("FAIL: the wide clock net drawn in the chart\n"), ++failed;

    why.clear();
    if (!bd_page("<?xml version=\"1.0\"?><bd:repository/>", &why).diagrams.empty() || why.find("before 2017") == std::string::npos)
        std::printf("FAIL: an XML block design: %s\n", why.c_str()), ++failed;
    why.clear();
    if (!bd_page("{\"a\": 1}", &why).diagrams.empty() || why.find("not a block design") == std::string::npos)
        std::printf("FAIL: JSON that isn't a block design: %s\n", why.c_str()), ++failed;

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}
