// A Cortex-M's SWO trace (itm.hpp): the ITM's and DWT's packets decoded,
// the stimulus ports' text, and what the DWT says counted and written out.
#include <cstdio>
#include <string>
#include <vector>

#include "itm.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::vector<ItmEvent> decode(const std::vector<u8>& bytes, ItmDecoder* d = nullptr) {
    ItmDecoder own;
    std::vector<ItmEvent> out;
    (d ? d : &own)->feed(bytes.data(), bytes.size(), &out);
    return out;
}

static std::string text(const std::vector<ItmEvent>& es) {
    std::map<u8, std::string> pending;
    std::string out;
    for (const ItmEvent& e : es) swo_text(e, &pending, &out);
    return out;
}

int main() {
    // Sync, then port 0's characters one at a time and four at a time.
    check("port 0's characters", text(decode({0, 0, 0, 0, 0, 0x80, 0x01, 'h', 0x01, 'i', 0x03, 'a', 'b', 'c', '\n'})), "hiabc\n");
    // Port 1 (header 0x09: address 1, one byte), lines after "[1] ".
    check("another port's lines", text(decode({0x09, 'o', 0x09, 'k', 0x09, '\n', 0x09, 'x'})), "[1] ok\r\n");
    // A two-byte write: little-endian.
    check("two bytes", text(decode({0x02, 'A', 'B'})), "AB");
    // A zero byte in a payload is the payload's, not sync's.
    {
        const auto es = decode({0x03, 0, 0, 0, 0});
        check("zeros in a payload", std::to_string(es.size()) + " " + std::to_string(es.empty() ? 99 : es[0].value), "1 0");
    }
    // Exception trace: header 0x0E (address 1, hardware, 2 bytes): 15 entered (0x100F), exited (0x200F).
    // PC samples: 0x17 (address 2, hardware, 4 bytes), and 0x15 0x00 asleep.
    // Local timestamps: 0xC0 with 100 (0x64) between, 0x10 0x20 (format 2: 1, 2).
    const std::vector<u8> hw = {0x0E, 0x0F, 0x10, 0xC0, 0x64, 0x0E, 0x0F, 0x20, 0x17, 0x01, 0x02, 0x00, 0x08, 0x17, 0x01, 0x02, 0x00, 0x08,
                                0x17, 0x41, 0x02, 0x00, 0x08, 0x15, 0x00, 0x70, 0x20, 0x94, 0x81, 0x01, 0x0E, 0x10, 0x10};
    ItmDecoder d;
    const auto es = decode(hw, &d);
    std::string kinds;
    for (const ItmEvent& e : es) kinds += std::to_string(e.kind) + ":" + std::to_string(e.value) + "@" + std::to_string(e.time) + " ";
    check("the hardware packets, at their times", kinds, "1:15@0 1:15@100 2:134218241@100 2:134218241@100 2:134218305@100 3:0@100 4:0@100 1:16@102 ");
    SwoStats s;
    for (const ItmEvent& e : es) s.take(e);
    check("the report", swo_report(s, [](u32 pc) { return pc == 0x08000201 ? std::string("main") : std::string(); }),
          "SWO trace: 4 PC samples (1 asleep), 2 exceptions seen, 1 overflows\n"
          "\nExceptions\n"
          "  SysTick                 1 entries, 100 ticks inside (100 each)\n"
          "  IRQ 0                   1 entries, 0 ticks inside (0 each)\n"
          "\nWhere the time goes (PC samples)\n"
          "   50.0%         2  main\n"
          "   25.0%         1  (asleep)\n"
          "   25.0%         1  0x08000241\n");
    check("names", swo_exception_name(3) + " " + swo_exception_name(14) + " " + swo_exception_name(53), "HardFault PendSV IRQ 37");
    if (!failed) std::printf("itm: all passed\n");
    return failed ? 1 : 0;
}
