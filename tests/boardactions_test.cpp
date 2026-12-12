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
    // The H743's option bytes read through probe-rs (FLASH_OPTSR_CUR as the
    // review's board had it, 0x0BC6AAF0), with no STM32CubeProgrammer.
    {
        const std::string out = "BLIT-OPT OPTSR_CUR 0bc6aaf0\nBLIT-OPT PRAR_CUR1 000000ff\nBLIT-OPT SCAR_CUR1 800000ff\nBLIT-OPT WPSN_CUR1 000000ff\nBLIT-OPT BOOT_CUR 1ff00800\n";
        const std::vector<BoardValue> v = decode_option_registers("STM32H743ZITx", out);
        check("H7: RDP", v.empty() ? std::string() : v[0].name + "=" + v[0].value + " " + v[0].words, "RDP=0xAA Level 0, no protection");
        std::string bor, swap;
        for (const BoardValue& r : v) {
            if (r.name == "BOR_LEV") bor = r.value;
            if (r.name == "SWAP_BANK_OPT") swap = r.value;
        }
        check("H7: BOR_LEV", bor, "0x0");
        check("H7: SWAP_BANK_OPT", swap, "0");
        check("H7: level 0", std::to_string(option_rdp_level("STM32H743ZITx", out)), "0");
        check("H7: level 1", std::to_string(option_rdp_level("STM32H743ZITx", "BLIT-OPT OPTSR_CUR 0bc6bbf0\n")), "1");
        check("H7: level 2", std::to_string(option_rdp_level("STM32H743ZITx", "BLIT-OPT OPTSR_CUR 0bc6ccf0\n")), "2");
        check("H7: not read", std::to_string(option_rdp_level("STM32H743ZITx", "Error: no probe\n")), "-1");
        check("H7: OpenOCD's driver", stm32_options("STM32H743ZITx").family, "stm32h7x");
        check("F4: OpenOCD's driver", stm32_options("STM32F411CEUx").family, "stm32f2x");
        check("L4: RDP the low byte", std::to_string(option_rdp_level("STM32L476RG", "BLIT-OPT OPTR ffeff8bb\n")), "1");
        check("F1: RDPRT", std::to_string(option_rdp_level("STM32F103C8", "BLIT-OPT OBR 03fffffe\n")), "1");
        check("a chip not known: no read", option_registers_read(stm32_options("nRF52840"), "", ""), "");
    }
    // Each family's own FLASH registers (EMB-20), from ST's CMSIS device
    // headers: where they are read, and the offset a field is written at.
    {
        auto regs = [](std::string_view chip) {
            const Stm32Options o = stm32_options(chip);
            std::string s;
            char b[32];
            for (const OptionRegister& r : o.regs) std::snprintf(b, sizeof b, "%s%s@%08X", s.empty() ? "" : " ", r.name.c_str(), r.addr), s += b;
            return s;
        };
        // (A field's value, and the offset from the FLASH base it is written
        // at, "-" when it is read only.)
        auto field = [](std::string_view chip, std::string_view out, std::string_view name) {
            for (const BoardValue& r : decode_option_registers(chip, out)) {
                if (r.name != name) continue;
                char b[16];
                std::snprintf(b, sizeof b, "%X", static_cast<unsigned>(r.reg));
                return r.value + " " + (r.writable && r.reg >= 0 ? std::string(b) : std::string("-"));
            }
            return std::string("none");
        };
        check("H7 registers", regs("STM32H743ZITx"), "OPTSR_CUR@5200201C PRAR_CUR1@52002028 SCAR_CUR1@52002030 WPSN_CUR1@52002038 BOOT_CUR@52002040");
        check("F2 registers", regs("STM32F207ZG"), "OPTCR@40023C14");
        check("F4 registers", regs("STM32F411CEUx"), "OPTCR@40023C14");
        check("F7 registers", regs("STM32F767ZI"), "OPTCR@40023C14");
        check("L4 registers", regs("STM32L476RG"), "OPTR@40022020 WRP1AR@4002202C WRP1BR@40022030");
        check("G4 registers", regs("STM32G474RE"), "OPTR@40022020 WRP1AR@4002202C WRP1BR@40022030");
        check("G0 registers", regs("STM32G071RB"), "OPTR@40022020 WRP1AR@4002202C WRP1BR@40022030");
        check("WB registers", regs("STM32WB55RG"), "OPTR@58004020 WRP1AR@5800402C WRP1BR@58004030");
        check("WL registers", regs("STM32WL55JC"), "OPTR@58004020 WRP1AR@5800402C WRP1BR@58004030");
        check("L5 registers", regs("STM32L552ZE"), "OPTR@40022040 WRP1AR@40022058 WRP1BR@4002205C");
        check("F0 registers", regs("STM32F072RB"), "OBR@4002201C WRPR@40022020");
        check("F1 registers", regs("STM32F103C8"), "OBR@4002201C WRPR@40022020");
        check("F3 registers", regs("STM32F303VC"), "OBR@4002201C WRPR@40022020");
        check("WB: OpenOCD's driver", stm32_options("STM32WB55RG").family, "stm32l4x");
        check("L5: OpenOCD's driver", stm32_options("STM32L552ZE").family, "stm32l4x");
        check("F0: OpenOCD's driver", stm32_options("STM32F072RB").family, "stm32f1x");
        // (The read goes to the family's address.)
        check("WB: read at 0x58004020", std::to_string(option_registers_read(stm32_options("STM32WB55RG"), "", "").find("0x58004020") != std::string::npos), "1");
        check("L5: read at 0x40022040", std::to_string(option_registers_read(stm32_options("STM32L552ZE"), "", "").find("0x40022040") != std::string::npos), "1");
        // L4: BOR_LEV at bit 8, written at OPTR's 0x20.
        check("L4: BOR_LEV", field("STM32L476RG", "BLIT-OPT OPTR 000003aa\n", "BOR_LEV"), "0x3 20");
        check("L4: nBOOT1", field("STM32L476RG", "BLIT-OPT OPTR 008000aa\n", "nBOOT1"), "1 20");
        check("L4: WRP1A_END", field("STM32L476RG", "BLIT-OPT WRP1AR 00ff0000\n", "WRP1A_END"), "0xFF 2C");
        // G4: the same, with nSWBOOT0 and nBOOT0; 7-bit pages.
        check("G4: nSWBOOT0", field("STM32G474RE", "BLIT-OPT OPTR 040000aa\n", "nSWBOOT0"), "1 20");
        check("G4: WRP1B_END", field("STM32G474RE", "BLIT-OPT WRP1BR 00ff0000\n", "WRP1B_END"), "0x7F 30");
        // G0: brown-out in BOR_EN/BORR_LEV/BORF_LEV, nRST_STOP at 13, nBOOT1 at 25.
        check("G0: nRST_STOP", field("STM32G071RB", "BLIT-OPT OPTR 000020aa\n", "nRST_STOP"), "1 20");
        check("G0: nRST_STDBY", field("STM32G071RB", "BLIT-OPT OPTR 000020aa\n", "nRST_STDBY"), "0 20");
        check("G0: nBOOT1", field("STM32G071RB", "BLIT-OPT OPTR 020000aa\n", "nBOOT1"), "1 20");
        check("G0: BORR_LEV", field("STM32G071RB", "BLIT-OPT OPTR 000006aa\n", "BORR_LEV"), "0x3 20");
        check("G0: no BOR_LEV", field("STM32G071RB", "BLIT-OPT OPTR 000006aa\n", "BOR_LEV"), "none");
        check("G0: WRP1A_END", field("STM32G071RB", "BLIT-OPT WRP1AR 00ff0000\n", "WRP1A_END"), "0x3F 2C");
        // WB: BOR_LEV at bit 9 (bit 8 ESE, read only); 8-bit pages.
        check("WB: BOR_LEV", field("STM32WB55RG", "BLIT-OPT OPTR 000002aa\n", "BOR_LEV"), "0x1 20");
        check("WB: ESE", field("STM32WB55RG", "BLIT-OPT OPTR 000001aa\n", "ESE"), "1 -");
        check("WB: nBOOT0", field("STM32WB55RG", "BLIT-OPT OPTR 080000aa\n", "nBOOT0"), "1 20");
        check("WB: WRP1A_END", field("STM32WB55RG", "BLIT-OPT WRP1AR 00ff0000\n", "WRP1A_END"), "0xFF 2C");
        check("WB: level 1", std::to_string(option_rdp_level("STM32WB55RG", "BLIT-OPT OPTR 3dffe1bb\n")), "1");
        check("WB: level 0", std::to_string(option_rdp_level("STM32WB55RG", "BLIT-OPT OPTR 3dffe1aa\n")), "0");
        // WL: as the WB, 7-bit pages.
        check("WL: BOR_LEV", field("STM32WL55JC", "BLIT-OPT OPTR 000008aa\n", "BOR_LEV"), "0x4 20");
        check("WL: WRP1A_END", field("STM32WL55JC", "BLIT-OPT WRP1AR 00ff0000\n", "WRP1A_END"), "0x7F 2C");
        // L5: OPTR at 0x40, WRP1AR at 0x58; no nBOOT1; TZEN read only.
        check("L5: BOR_LEV", field("STM32L552ZE", "BLIT-OPT OPTR 000004aa\n", "BOR_LEV"), "0x4 40");
        check("L5: nSWBOOT0", field("STM32L552ZE", "BLIT-OPT OPTR 040000aa\n", "nSWBOOT0"), "1 40");
        check("L5: TZEN", field("STM32L552ZE", "BLIT-OPT OPTR 800000aa\n", "TZEN"), "1 -");
        check("L5: no nBOOT1", field("STM32L552ZE", "BLIT-OPT OPTR 008000aa\n", "nBOOT1"), "none");
        check("L5: WRP1A_PEND", field("STM32L552ZE", "BLIT-OPT WRP1AR 00ff0000\n", "WRP1A_PEND"), "0x7F 58");
        check("L5: WRP1B_PSTRT", field("STM32L552ZE", "BLIT-OPT WRP1BR 000000ff\n", "WRP1B_PSTRT"), "0x7F 5C");
        check("L5: level 1", std::to_string(option_rdp_level("STM32L552ZE", "BLIT-OPT OPTR 7fef78bb\n")), "1");
        // F0/F3: RDPRT two bits (3: level 2), the user bits from 8.
        check("F0: level 1", std::to_string(option_rdp_level("STM32F072RB", "BLIT-OPT OBR 00ff0002\n")), "1");
        check("F0: level 2", std::to_string(option_rdp_level("STM32F072RB", "BLIT-OPT OBR 00ff0006\n")), "2");
        check("F3: level 0", std::to_string(option_rdp_level("STM32F303VC", "BLIT-OPT OBR 00ff0000\n")), "0");
        check("F3: nRST_STOP", field("STM32F303VC", "BLIT-OPT OBR 00000200\n", "nRST_STOP"), "1 -");
        check("F0: Data0", field("STM32F072RB", "BLIT-OPT OBR 00550000\n", "Data0"), "0x55 -");
        check("F1: level 1 still a bit", std::to_string(option_rdp_level("STM32F103C8", "BLIT-OPT OBR 00000006\n")), "1");
        check("F1: nRST_STOP at 3", field("STM32F103C8", "BLIT-OPT OBR 00000008\n", "nRST_STOP"), "1 -");
        check("F0: RDPRT 3 for good", option_byte_effect("STM32F072RB", "RDPRT", "3").substr(0, 29), "Read-out protection level 2 t");
        check("F0: RDPRT 3 not level 1", option_byte_warning("STM32F072RB", "RDPRT", "3"), "");
    }
    check("RDP level 1: asked first", option_byte_warning("STM32H743", "RDP", "0xBB").substr(0, 30), "Read-out protection level 1: t");
    check("RDP level 0: not asked", option_byte_warning("STM32H743", "RDP", "0xAA"), "");
    check("RDP 0x00AA: not asked", option_byte_warning("STM32H743", "RDP", "0x00AA"), "");
    check("RDPRT 1: asked first", option_byte_warning("STM32F103C8", "RDPRT", "1").substr(0, 28), "Read-out protection level 1:");
    check("RDPRT 0: back to level 0", option_byte_question("STM32F103C8", "RDPRT", "0").substr(0, 36), "Read-out protection back to level 0:");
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
