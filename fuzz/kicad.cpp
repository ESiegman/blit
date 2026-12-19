// libFuzzer: KiCad (kicad.hpp): an S-expression, read as a netlist and as
// a schematic (its sheets the bytes after the first NUL, each sheet asked
// for the next part), each design said in words and checked against the
// pins an .ioc would give; and port pins' names.
#include <cstdint>
#include <string>
#include <vector>

#include "ioc.hpp"
#include "kicad.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string_view rest = fuzz::bytes(data, size);
    const std::string_view root = fuzz::take(&rest);
    const blit::Sx sx = blit::sx_parse(root);
    (void)sx.get("net"), (void)sx.str(0), (void)sx.num(1);
    int asked = 0;
    const blit::KicadDesign sch = blit::kicad_schematic(root, [&rest, &asked](const std::string&) {
        return ++asked > 32 ? std::string() : std::string(fuzz::take(&rest));
    });
    const blit::KicadDesign net = blit::kicad_netlist(root);
    std::vector<blit::IocPin> pins;
    for (const char* p : {"PA9", "PA10", "PC13", "PB6"}) pins.push_back({p, "USART1_TX", "LABEL", "", false});
    for (const blit::KicadDesign* d : {&sch, &net}) {
        for (const blit::KicadNet& n : d->nets) {
            (void)blit::kicad_unconnected(n);
            for (const blit::KicadNode& node : n.nodes) (void)blit::kicad_port_pin(node.name);
        }
        (void)blit::kicad_design_markdown(*d, "board.kicad_sch");
        const blit::KicadIocCheck c = blit::kicad_check_ioc(*d, pins, "STM32F103C8Tx");
        (void)blit::kicad_check_markdown(c, "board.kicad_sch", "board.ioc");
    }
    return 0;
}
