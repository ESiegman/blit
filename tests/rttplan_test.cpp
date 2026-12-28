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
    // (OpenOCD's `stdio` leaves SYS_WRITE0 and SYS_WRITEC out: nothing of an
    // STM32H743's came. And without a debugger, its program stood at its
    // first `bkpt 0xAB` when OpenOCD came: sent on.)
    b.rtt = false, b.semihosting = true, b.probe_kind = "stlink";
    const std::string words = board_streams(b, "openocd", without, [] { return u16{4000}; }, "/tmp/x", true).openocd_words;
    check("OpenOCD's semihosting: every call that prints", words.contains("arm semihosting_redirect tcp 4000 all") ? "all" : words, "all");
    const size_t to = words.find("semihosting_redirect"), on = words.find("== 0xbeab} resume");
    check("and a program that stands at one is sent on, its text taken", on != std::string::npos && to < on ? "resumed" : words, "resumed");
    check("in a debug session it is gdb's to run", board_streams(b, "openocd", without, [] { return u16{4000}; }, "/tmp/x", false).openocd_words, "");
    // (An STM32H743 whose PLL gave its trace output no clock.)
    std::string log = "Info : Listening on port 46999 for tpiu_swo_trace connections\nError: Error!\nblit-swo: not enabled\r\nInfo : next\n";
    check("SWO not enabled: told", swo_refused(&log), "OpenOCD could not set up the chip's SWO output, so the SWO tab stays empty");
    check("and blit's own line taken out", log, "Info : Listening on port 46999 for tpiu_swo_trace connections\nError: Error!\nInfo : next\n");
    std::string echoed = "monitor if {[catch {x enable}]} {echo \"blit-swo: not enabled\"}\n";
    check("the command itself, repeated, is not it", swo_refused(&echoed), "");
    std::string dark = "blit-swo: no trace clock\n";
    check("an STM32H743 whose PLL1 has its R output off: told what to turn on", swo_refused(&dark),
          "SWO has no clock, so its tab stays empty: the core runs from PLL1, whose R output is off. Turn it on in the program (DIVR1EN in RCC_PLLCFGR)");
    b.chip = "STM32H743ZITx";
    b.swo_cpu_hz = 200000000;
#define ITM "enable; itm ports on; mmw 0xE000EDFC 0x01000000 0; mww 0xE0000FB0 0xC5ACCE55; mww 0xE0000E80 0x0001000F; mww 0xE0001000 0x0001161F"
    const std::string h7 = swo_commands(b, 4000)[1];
    b.chip = "STM32F411CE";
    check("an STM32H7: its clock looked at before its SWO block is", h7,
          "if {[catch {if {([read_memory 0x58024410 32 1] >> 3 & 7) == 3 && !([read_memory 0x5802442C 32 1] >> 18 & 1)} {echo \"blit-swo: no trace clock\"} "
          "else {[lindex [tpiu names] 0] " ITM "}}]} {echo \"blit-swo: not enabled\"}");
    check("another chip's: only enabled", swo_commands(b, 4000)[1], "if {[catch {[lindex [tpiu names] 0] " ITM "}]} {echo \"blit-swo: not enabled\"}");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("rtt plan: ok\n");
    return 0;
}
