// A board's RTT planned (rtt.hpp): which of its channels carry defmt's
// frames, the same for the tools told of the channels up front and for
// those OpenOCD lists.
#include <cstdio>
#include <string>

#include "build.hpp"
#include "rtt.hpp"

using namespace blit;

namespace {
int failed = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s: %s, not %s\n", what, got.c_str(), want.c_str());
}
}  // namespace

int main() {
    RttElf with, without;
    with.block = without.block = true;
    with.addr = without.addr = 0x20000000, with.size = without.size = 168;
    with.defmt = true;
    const auto defmt = [](const char* mode, const RttElf& elf, int ch, const char* name) { return rtt_defmt(mode, elf, ch, name) ? "defmt" : "text"; };
    check("auto: the channel named so", defmt("", with, 1, "defmt"), "defmt");
    check("auto: an unnamed channel 0", defmt("", with, 0, ""), "defmt");
    check("auto: another unnamed one", defmt("", with, 1, ""), "text");
    check("auto: one of another name", defmt("", with, 0, "Terminal"), "text");
    check("auto: an ELF without defmt", defmt("", without, 0, "defmt"), "text");
    check("on: an ELF that does not say so", defmt("on", without, 0, ""), "defmt");
    check("on: one of another name", defmt("on", with, 0, "Terminal"), "text");
    check("off", defmt("off", with, 0, "defmt"), "text");
    // (A tool told of its channels, J-Link's: planned the same.)
    Board b;
    b.set = b.rtt = true;
    b.chip = "STM32F411CE";
    const BoardStreams s = board_streams(b, "jlink", with, [] { return u16{4000}; }, "/tmp/x", true);
    check("J-Link's channel 0", s.tabs.empty() ? "none" : s.tabs[0].defmt ? "defmt" : "text", "defmt");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("rtt plan: ok\n");
    return 0;
}
