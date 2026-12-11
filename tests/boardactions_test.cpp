// Device actions (boardactions.hpp): STM32CubeProgrammer's option bytes
// and espefuse's summary read into rows (tests/boardactions/: their
// outputs as UM2237 and Espressif's documentation show them, not captured
// from a board), and what cannot be undone.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "boardactions.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string rows(const std::vector<BoardValue>& v) {
    std::string out, section;
    for (const BoardValue& r : v) {
        if (r.section != section) out += "[" + (section = r.section) + "] ";
        out += r.name + "=" + r.value + (r.words.empty() ? "" : " (" + r.words + ")") + (r.writable ? "" : " ro") + "; ";
    }
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/boardactions";
    check("option bytes", rows(parse_option_bytes(slurp(dir + "/ob-displ.txt"))),
          "[Read Out Protection] RDP=0xA5 (Level 0, no protection); [User Configuration] WDG_SW=0x1 (Software watchdog); nRST_STOP=0x1 (No reset generated when entering Stop mode); "
          "nRST_STDBY=0x1 (No reset generated when entering Standby mode); Data0=0xFF (User data 0); Data1=0xFF (User data 1); [Write Protection] WRP0=0xFF (Write protection not active on sectors 0-3); ");
    check("eFuses", rows(parse_efuses(slurp(dir + "/efuse-summary.txt"))),
          "[Config fuses] WR_DIS=0 (Disable programming of individual eFuses); RD_DIS=0 (Disable reading from BlOCK4-10); DIS_ICACHE=False (Set this bit to disable Icache); "
          "[Flash fuses] FLASH_TPUW=0 (Configures flash waiting time after power-up; in u nit of ms. If the value is less than 15; the waiti ng time is the configurable value); FLASH_ECC_MODE=16to18 byte (Flash ECC mode in ROM); "
          "[Identity fuses] MAC=34:85:18:00:11:22 (OK) (MAC address); WAFER_VERSION_MINOR_LO=2 (WAFER_VERSION_MINOR least significant bits); "
          "[Security fuses] SECURE_BOOT_EN=False (Set this bit to enable secure boot) ro; ");
    check("RDP level 2: for good", option_byte_effect("STM32F103C8", "RDP", "0xCC").substr(0, 40), "Read-out protection level 2 turns the ch");
    check("RDP level 1: not", option_byte_effect("STM32F103C8", "rdp", "0xBB"), "");
    check("another byte: not", option_byte_effect("STM32F103C8", "WDG_SW", "0x0"), "");
    // (However the number is written: STM32CubeProgrammer reads them as numbers.)
    check("RDP 0x00CC: for good", option_byte_effect("STM32F103C8", "RDP", "0x00CC").substr(0, 29), "Read-out protection level 2 t");
    check("RDP 0XCC: for good", option_byte_effect("STM32F103C8", "RDP", "0XCC").substr(0, 29), "Read-out protection level 2 t");
    check("RDP 0xAA: not", option_byte_effect("STM32F103C8", "RDP", "0x00AA"), "");
    check("H7 SECURITY set: for good", option_byte_effect("STM32H743ZI", "SECURITY", "1").substr(0, 30), "The SECURITY bit turns the STM");
    check("H7 SECURITY cleared: not", option_byte_effect("STM32H743ZI", "SECURITY", "0"), "");
    check("H5 PRODUCT_STATE: for good", option_byte_effect("STM32H563ZI", "PRODUCT_STATE", "0x17").substr(0, 17), "The product state");
    // Every write is asked about, in words.
    check("BOOT_ADD0 asked", option_byte_question("STM32H743ZI", "BOOT_ADD0", "0x0800").substr(0, 33), "It decides where the chip starts:");
    check("nSWBOOT0 asked", option_byte_question("STM32G071RB", "nSWBOOT0", "0").substr(0, 41), "It decides whether the chip starts from i");
    check("WRP asked", option_byte_question("STM32F103C8", "WRP0", "0x00").substr(0, 27), "It protects flash sectors: ");
    check("TZEN asked", option_byte_question("STM32L552ZE", "TZEN", "1").substr(0, 13), "TrustZone on ");
    check("RDP level 1 asked", option_byte_question("STM32F411CE", "RDP", "0xBB").substr(0, 28), "Read-out protection level 1:");
    check("anything else asked", option_byte_question("STM32F411CE", "nRST_STOP", "0").substr(0, 24), "Option bytes set how the");
    // (espefuse 5 with no -p: rich-click's box, a blank line padded with spaces after it.)
    check("rich-click's box", tool_error_line("Usage: espefuse [OPTIONS] COMMAND1 [ARGS]...\nTry 'espefuse -h' for help.\n\xE2\x95\xAD\xE2\x94\x80 Error \xE2\x94\x80\xE2\x94\x80\xE2\x95\xAE\n"
                                              "\xE2\x94\x82 Missing option '--port' / '-p'.  \xE2\x94\x82\n\xE2\x95\xB0\xE2\x94\x80\xE2\x94\x80\xE2\x95\xAF\n          \n"),
          "Error: Missing option '--port' / '-p'.");
    check("esptool's fatal error", tool_error_line("Connecting......\nA fatal error occurred: Could not open /dev/cu.x, the port is busy or doesn't exist.\n\n   \n"),
          "A fatal error occurred: Could not open /dev/cu.x, the port is busy or doesn't exist.");
    check("the last worded line", tool_error_line("one\ntwo  \n\x1B[0m   \n"), "two");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("boardactions: all passed\n");
    return failed ? 1 : 0;
}
