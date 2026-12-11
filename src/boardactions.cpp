// Device actions: see boardactions.hpp.
#include "boardactions.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

template <class F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        f(l);
        at = nl + 1;
    }
}

bool is_word(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

}  // namespace

std::vector<BoardValue> parse_option_bytes(std::string_view out) {
    std::vector<BoardValue> rows;
    std::string section;
    bool in = false;
    each_line(out, [&](std::string_view l) {
        const std::string_view t = trim(l);
        if (t.starts_with("OPTION BYTES BANK")) {
            in = true;
            return;
        }
        if (!in || t.empty()) return;
        // (A section: "Read Out Protection:", nothing after its colon.)
        if (t.back() == ':' && t.find(" : ") == std::string_view::npos) {
            section = std::string(t.substr(0, t.size() - 1));
            return;
        }
        const size_t colon = t.find(':');
        if (colon == std::string_view::npos) return;
        const std::string_view name = trim(t.substr(0, colon));
        if (!is_word(name)) return;
        std::string_view rest = trim(t.substr(colon + 1));
        BoardValue v;
        v.section = section, v.name = std::string(name);
        const size_t paren = rest.find('(');
        v.value = std::string(trim(rest.substr(0, paren)));
        if (paren != std::string_view::npos) {
            std::string_view w = rest.substr(paren + 1);
            if (!w.empty() && w.back() == ')') w.remove_suffix(1);
            v.words = std::string(trim(w));
        }
        if (v.value.empty()) return;
        rows.push_back(std::move(v));
    });
    return rows;
}

std::vector<BoardValue> parse_efuses(std::string_view out) {
    std::vector<BoardValue> rows;
    std::string section;
    bool in = false;
    each_line(out, [&](std::string_view l) {
        const std::string_view t = trim(l);
        if (t.starts_with("EFUSE_NAME")) {
            in = true;
            return;
        }
        if (!in || t.empty() || t.starts_with("---")) return;
        if (t.ends_with("fuses:")) {
            section = std::string(t.substr(0, t.size() - 1));
            return;
        }
        // (value, then R/W, R/-, -/W or -/-, then (hex).)
        auto take_value = [](BoardValue& v, std::string_view val) {
            val = trim(val);
            for (const std::string_view rw : {" R/W", " R/-", " -/W", " -/-"}) {
                const size_t at = val.rfind(rw);
                if (at == std::string_view::npos || (at + rw.size() < val.size() && val[at + rw.size()] != ' ')) continue;
                v.writable = rw[3] == 'W';
                val = trim(val.substr(0, at));
                break;
            }
            v.value = std::string(val);
        };
        // (A line that starts with spaces goes on with the last row: more of
        // its words, or its value, when that did not fit on its line.)
        if (l.starts_with(" ") && !rows.empty()) {
            if (t.starts_with("= ")) take_value(rows.back(), t.substr(2));
            else if (const size_t eq = t.rfind(" = "); eq != std::string_view::npos) rows.back().words += " " + std::string(trim(t.substr(0, eq))), take_value(rows.back(), t.substr(eq + 3));
            else rows.back().words += " " + std::string(t);
            return;
        }
        // "NAME (BLOCK0)   words   = value R/W (0x0)"
        const size_t sp = t.find(' ');
        if (sp == std::string_view::npos || !is_word(t.substr(0, sp))) return;
        BoardValue v;
        v.section = section;
        v.name = std::string(t.substr(0, sp));
        const size_t eq = t.rfind(" = ");
        std::string_view mid = trim(t.substr(sp, eq == std::string_view::npos ? std::string_view::npos : eq - sp));
        if (mid.starts_with("(")) {
            const size_t close = mid.find(')');
            mid = trim(mid.substr(close == std::string_view::npos ? mid.size() : close + 1));
        }
        v.words = std::string(mid);
        if (eq != std::string_view::npos) take_value(v, t.substr(eq + 3));
        rows.push_back(std::move(v));
    });
    return rows;
}

namespace {

std::string upper(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

// An option byte's value as a number, as STM32CubeProgrammer reads it
// ("0xCC", "0x00cc", "0XCC", "204"; "cc", hex digits alone, too); false
// when it is not one.
bool ob_number(std::string_view value, unsigned long long* out) {
    std::string v(value);
    for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (v.empty()) return false;
    char* end = nullptr;
    *out = std::strtoull(v.c_str(), &end, 0);
    if (end && *end == '\0') return true;
    if (v.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
    *out = std::strtoull(v.c_str(), &end, 16);
    return end && *end == '\0';
}

std::string lower_key(std::string_view chip) {
    std::string out;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool chip_is(std::string_view chip, std::string_view family) { return lower_key(chip).starts_with(family); }

// A field of a register: its bits, and what its values mean.
struct Field {
    const char* name;
    u32 shift, width;
    const char* words;  // what it is
    int prg = -2;       // the register written (offset), -1 RDP's lock/unlock, -2 read only
};

std::string hex(u32 v, int digits) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%0*X", digits, v);
    return b;
}

std::string rdp_words(u32 v) {
    if (v == 0xAA) return "Level 0, no protection";
    if (v == 0xCC) return "Level 2, the debug port off for good";
    return "Level 1, the flash cannot be read by a debugger; going back to level 0 erases it";
}

}  // namespace

// (The flash interface's base and the option registers' offsets, each
// family's own, as ST's CMSIS device headers give them
// (github.com/STMicroelectronics/cmsis-device-<family>, Include/):
//   H7  stm32h743xx.h  FLASH_R_BASE 0x52002000: OPTSR_CUR 0x1C, PRAR_CUR1 0x28, SCAR_CUR1 0x30, WPSN_CUR1 0x38, BOOT_CUR 0x40
//   F2/F4/F7  stm32f207xx.h, stm32f411xe.h, stm32f767xx.h  FLASH_R_BASE 0x40023C00: OPTCR 0x14
//   L4/G4  stm32l476xx.h, stm32g474xx.h  FLASH_R_BASE 0x40022000: OPTR 0x20, WRP1AR 0x2C, WRP1BR 0x30
//   G0  stm32g071xx.h  FLASH_R_BASE 0x40022000: the same offsets, OPTR's fields elsewhere
//   WB  stm32wb55xx.h  FLASH_REG_BASE 0x58004000 (AHB4): OPTR 0x20, WRP1AR 0x2C, WRP1BR 0x30
//   WL  stm32wl55xx.h  FLASH_REG_BASE 0x58004000 (AHB3): the same
//   L5  stm32l552xx.h  FLASH_R_BASE_NS 0x40022000: OPTR 0x40, WRP1AR 0x58, WRP1BR 0x5C (the non-secure
//       alias, which a debugger reads with TrustZone on or off)
//   F0/F1/F3  stm32f072xb.h, stm32f103xb.h, stm32f303xc.h  FLASH_R_BASE 0x40022000: OBR 0x1C, WRPR 0x20;
//       OBR's RDPRT one bit on the F1, two on the F0/F3 (3: level 2).)
Stm32Options stm32_options(std::string_view chip) {
    const std::string c = lower_key(chip);
    Stm32Options o;
    auto at = [&](u32 base, std::initializer_list<std::pair<const char*, u32>> offs) {
        o.base = base;
        for (const auto& [name, off] : offs) o.regs.push_back({name, base + off});
    };
    if (c.starts_with("stm32h7")) {  // (the _CUR registers, written through their _PRG)
        o.family = "stm32h7x";
        at(0x52002000, {{"OPTSR_CUR", 0x1C}, {"PRAR_CUR1", 0x28}, {"SCAR_CUR1", 0x30}, {"WPSN_CUR1", 0x38}, {"BOOT_CUR", 0x40}});
        o.rdp_reg = 0, o.rdp_shift = 8;
    } else if (c.starts_with("stm32f2") || c.starts_with("stm32f4") || c.starts_with("stm32f7")) {
        o.family = "stm32f2x";
        at(0x40023C00, {{"OPTCR", 0x14}});
        o.rdp_reg = 0, o.rdp_shift = 8;
    } else if (c.starts_with("stm32wb") || c.starts_with("stm32wl")) {
        o.family = "stm32l4x";
        at(0x58004000, {{"OPTR", 0x20}, {"WRP1AR", 0x2C}, {"WRP1BR", 0x30}});
        o.rdp_reg = 0, o.rdp_shift = 0;
    } else if (c.starts_with("stm32l5")) {
        o.family = "stm32l4x";
        at(0x40022000, {{"OPTR", 0x40}, {"WRP1AR", 0x58}, {"WRP1BR", 0x5C}});
        o.rdp_reg = 0, o.rdp_shift = 0;
    } else if (c.starts_with("stm32l4") || c.starts_with("stm32g0") || c.starts_with("stm32g4")) {
        o.family = "stm32l4x";
        at(0x40022000, {{"OPTR", 0x20}, {"WRP1AR", 0x2C}, {"WRP1BR", 0x30}});
        o.rdp_reg = 0, o.rdp_shift = 0;
    } else if (c.starts_with("stm32f0") || c.starts_with("stm32f1") || c.starts_with("stm32f3")) {
        o.family = "stm32f1x";
        at(0x40022000, {{"OBR", 0x1C}, {"WRPR", 0x20}});
        o.rdp_reg = 0, o.rdp_shift = 1, o.rdp_bits = true, o.rdp_mask = c.starts_with("stm32f1") ? 1 : 3;
    }
    return o;
}

std::string option_registers_read(const Stm32Options& o, const std::string& probe_rs, const std::string& openocd) {
    if (o.regs.empty()) return {};
    // (probe-rs read prints the words in hex, "0bc6aaf0"; OpenOCD's mdw
    // "0x5200201c: 0bc6aaf0", on its standard error.)
    std::string rs, ocd, names;
    for (const OptionRegister& r : o.regs) {
        char a[16];
        std::snprintf(a, sizeof a, "0x%08X", r.addr);
        rs += "v=$(\"$S\" read" + probe_rs + " b32 " + a + " 1 2>&1) || { echo \"$v\" >&2; exit 1; }; echo \"BLIT-OPT " + r.name + " $(printf '%s' \"$v\" | tr -d ' \\n' | tail -c 8)\"; ";
        ocd += " -c 'mdw " + std::string(a) + "'";
        names += " " + r.name;
    }
    std::string cmd = "if S=$(pick probe-rs); then " + rs;
    if (!openocd.empty())
        cmd += "elif command -v openocd >/dev/null 2>&1; then out=$(" + openocd + ocd + " -c exit 2>&1) || { echo \"$out\" >&2; exit 1; }; set --" + names +
               "; printf '%s\\n' \"$out\" | while read -r a v rest; do case $a in 0x*:) echo \"BLIT-OPT $1 $v\"; shift;; esac; done; ";
    return cmd + "else echo 'Reading the option bytes needs STM32CubeProgrammer, probe-rs or OpenOCD (File > Install a missing program\xE2\x80\xA6 installs probe-rs or OpenOCD)' >&2; exit 127; fi";
}

std::vector<BoardValue> decode_option_registers(std::string_view chip, std::string_view out) {
    const Stm32Options o = stm32_options(chip);
    std::vector<std::pair<std::string, u32>> got;
    each_line(out, [&](std::string_view l) {
        l = trim(l);
        if (!l.starts_with("BLIT-OPT ")) return;
        l.remove_prefix(9);
        const size_t sp = l.find(' ');
        if (sp == std::string_view::npos) return;
        const std::string v(trim(l.substr(sp + 1)));
        if (v.empty() || v.find_first_not_of("0123456789abcdefABCDEFx") != std::string::npos) return;
        got.emplace_back(std::string(l.substr(0, sp)), static_cast<u32>(std::stoul(v, nullptr, 16)));
    });
    std::vector<BoardValue> rows;
    auto value_of = [&](std::string_view name, u32* v) {
        for (const auto& [n, x] : got)
            if (n == name) return *v = x, true;
        return false;
    };
    auto fields = [&](const char* section, std::string_view reg, std::initializer_list<Field> fs) {
        u32 v = 0;
        if (!value_of(reg, &v)) return;
        for (const Field& f : fs) {
            const u32 mask = f.width >= 32 ? 0xFFFFFFFFu : ((1u << f.width) - 1u);
            const u32 x = (v >> f.shift) & mask;
            BoardValue b;
            b.section = section, b.name = f.name;
            b.value = f.width == 1 ? std::to_string(x) : hex(x, static_cast<int>((f.width + 3) / 4));
            b.words = f.words;
            if (std::string_view(f.name) == "RDP") b.words = rdp_words(x);
            b.writable = f.prg != -2;
            b.reg = f.prg;
            b.mask = mask << f.shift, b.shift = f.shift;
            rows.push_back(std::move(b));
        }
    };
    if (o.family == "stm32h7x") {
        fields("Read Out Protection", "OPTSR_CUR", {{"RDP", 8, 8, "", -1}});
        fields("User Configuration", "OPTSR_CUR",
               {{"BOR_LEV", 2, 2, "Brown-out reset level (0: off, 1-3: 2.1, 2.4, 2.7 V)", 0x20},
                {"IWDG1_SW", 4, 1, "1: the watchdog started by software, 0: by hardware", 0x20},
                {"NRST_STOP_D1", 6, 1, "1: no reset entering Stop mode", 0x20},
                {"NRST_STBY_D1", 7, 1, "1: no reset entering Standby mode", 0x20},
                {"FZ_IWDG_STOP", 17, 1, "1: the watchdog runs in Stop mode", 0x20},
                {"FZ_IWDG_SDBY", 18, 1, "1: the watchdog runs in Standby mode", 0x20},
                {"ST_RAM_SIZE", 19, 2, "DTCM given to ST's secure code", 0x20},
                {"SECURITY", 21, 1, "1: secure access mode on (cannot be turned off from here)", -2},
                {"IO_HSLV", 29, 1, "1: I/O high speed at low voltage", 0x20},
                {"SWAP_BANK_OPT", 31, 1, "1: banks 1 and 2 swapped", 0x20}});
        fields("PCROP (bank 1)", "PRAR_CUR1",
               {{"PROT_AREA_START1", 0, 12, "first 256-byte block protected", 0x2C},
                {"PROT_AREA_END1", 16, 12, "last block (start > end: none)", 0x2C},
                {"DMEP1", 31, 1, "1: the area erased with a regression to level 0", 0x2C}});
        fields("Secure area (bank 1)", "SCAR_CUR1", {{"SEC_AREA_START1", 0, 12, "first block of the secure area", -2}, {"SEC_AREA_END1", 16, 12, "last block (start > end: none)", -2}});
        fields("Write Protection (bank 1)", "WPSN_CUR1", {{"WRPSN1", 0, 8, "a bit per 128 KB sector: 0 protected, 1 not", 0x3C}});
        fields("Boot", "BOOT_CUR", {{"BOOT_ADD0", 0, 16, "boot address with BOOT0 low (<< 16)", 0x44}, {"BOOT_ADD1", 16, 16, "boot address with BOOT0 high (<< 16)", 0x44}});
    } else if (o.family == "stm32f2x") {
        fields("Read Out Protection", "OPTCR", {{"RDP", 8, 8, "", -1}});
        fields("User Configuration", "OPTCR",
               {{"BOR_LEV", 2, 2, "Brown-out reset level (3: off)", -2},
                {"WDG_SW", 5, 1, "1: the watchdog started by software", -2},
                {"nRST_STOP", 6, 1, "1: no reset entering Stop mode", -2},
                {"nRST_STDBY", 7, 1, "1: no reset entering Standby mode", -2}});
        fields("Write Protection", "OPTCR", {{"nWRP", 16, 12, "a bit per sector: 0 protected", -2}});
    } else if (o.family == "stm32l4x") {
        // (Written at the register's own offset: OPTR is 0x20 on most, 0x40
        // on the L5. The fields of OPTR from each family's CMSIS header.)
        const std::string c = lower_key(chip);
        auto off = [&](std::string_view name) {
            for (const OptionRegister& r : o.regs)
                if (r.name == name) return static_cast<int>(r.addr - o.base);
            return -2;
        };
        const int optr = off("OPTR"), wrpa = off("WRP1AR"), wrpb = off("WRP1BR");
        const bool g0 = c.starts_with("stm32g0"), wbl = c.starts_with("stm32wb") || c.starts_with("stm32wl"), l5 = c.starts_with("stm32l5");
        fields("Read Out Protection", "OPTR", {{"RDP", 0, 8, "", -1}});
        if (g0) {
            fields("User Configuration", "OPTR",
                   {{"BOR_EN", 8, 1, "1: brown-out reset on", optr},
                    {"BORR_LEV", 9, 2, "Brown-out reset level, rising (0: 2.1 V ... 3: 2.8 V)", optr},
                    {"BORF_LEV", 11, 2, "Brown-out reset level, falling (0: 2.0 V ... 3: 2.7 V)", optr},
                    {"nRST_STOP", 13, 1, "1: no reset entering Stop mode", optr},
                    {"nRST_STDBY", 14, 1, "1: no reset entering Standby mode", optr},
                    {"IWDG_SW", 16, 1, "1: the watchdog started by software", optr},
                    {"WWDG_SW", 19, 1, "1: the window watchdog started by software", optr},
                    {"nBOOT_SEL", 24, 1, "1: BOOT0 from nBOOT0, 0: from the BOOT0 pin", optr},
                    {"nBOOT1", 25, 1, "with BOOT0, where it boots", optr},
                    {"nBOOT0", 26, 1, "BOOT0 when nBOOT_SEL is 1", optr}});
        } else {
            // (An STM32WB's and WL's BOR_LEV is a bit up, at 9: bit 8 is ESE,
            // the radio stack's security, which only ST's firmware sets.)
            if (wbl) fields("User Configuration", "OPTR", {{"ESE", 8, 1, "1: the wireless stack's security on (set by ST's firmware)", -2}});
            fields("User Configuration", "OPTR",
                   {{"BOR_LEV", wbl ? 9u : 8u, 3, "Brown-out reset level (0: 1.7 V ... 4: 2.8 V)", optr},
                    {"nRST_STOP", 12, 1, "1: no reset entering Stop mode", optr},
                    {"nRST_STDBY", 13, 1, "1: no reset entering Standby mode", optr},
                    {"IWDG_SW", 16, 1, "1: the watchdog started by software", optr},
                    {"WWDG_SW", 19, 1, "1: the window watchdog started by software", optr}});
            if (l5)
                fields("User Configuration", "OPTR",
                       {{"SWAP_BANK", 20, 1, "1: banks 1 and 2 swapped", optr},
                        {"DBANK", 22, 1, "1: the flash as two banks", optr},
                        {"nSWBOOT0", 26, 1, "0: BOOT0 from nBOOT0, 1: from the BOOT0 pin", optr},
                        {"nBOOT0", 27, 1, "BOOT0 when nSWBOOT0 is 0", optr},
                        {"TZEN", 31, 1, "1: TrustZone on (set with STM32CubeProgrammer)", -2}});
            else
                fields("User Configuration", "OPTR", {{"nBOOT1", 23, 1, "with BOOT0, where it boots", optr}});
            if (wbl || c.starts_with("stm32g4"))
                fields("User Configuration", "OPTR",
                       {{"nSWBOOT0", 26, 1, "0: BOOT0 from nBOOT0, 1: from the BOOT0 pin", optr}, {"nBOOT0", 27, 1, "BOOT0 when nSWBOOT0 is 0", optr}});
        }
        // (The areas' page numbers: 8 bits on the L4 and WB, 7 on the G4, WL
        // and L5, 6 on the G0.)
        const u32 pages = g0 ? 6 : (l5 || c.starts_with("stm32g4") || c.starts_with("stm32wl")) ? 7 : 8;
        const char* a0 = l5 ? "WRP1A_PSTRT" : "WRP1A_STRT";
        const char* a1 = l5 ? "WRP1A_PEND" : "WRP1A_END";
        const char* b0 = l5 ? "WRP1B_PSTRT" : "WRP1B_STRT";
        const char* b1 = l5 ? "WRP1B_PEND" : "WRP1B_END";
        fields("Write Protection", "WRP1AR", {{a0, 0, pages, "first page of area A", wrpa}, {a1, 16, pages, "last page (start > end: none)", wrpa}});
        fields("Write Protection", "WRP1BR", {{b0, 0, pages, "first page of area B", wrpb}, {b1, 16, pages, "last page (start > end: none)", wrpb}});
    } else if (o.family == "stm32f1x") {
        // (The F1's OBR: RDPRT bit 1, the user bits from 2, Data0 at 10. The
        // F0's and F3's: RDPRT bits 1-2, the user bits from 8, Data0 at 16.)
        u32 obr = 0;
        if (value_of("OBR", &obr)) {
            const u32 x = (obr >> 1) & o.rdp_mask;
            BoardValue b;
            b.section = "Read Out Protection", b.name = "RDPRT", b.value = std::to_string(x);
            b.words = x == 0 ? "Level 0, no protection" : x == 1 ? "Level 1, the flash cannot be read by a debugger; going back erases it" : "Level 2, the debug port off for good";
            b.reg = -1, b.mask = o.rdp_mask << 1, b.shift = 1;
            rows.push_back(std::move(b));
        }
        if (o.rdp_mask == 1)
            fields("User Configuration", "OBR",
                   {{"WDG_SW", 2, 1, "1: the watchdog started by software", -2}, {"nRST_STOP", 3, 1, "1: no reset entering Stop mode", -2}, {"nRST_STDBY", 4, 1, "1: no reset entering Standby mode", -2},
                    {"Data0", 10, 8, "user data 0", -2}, {"Data1", 18, 8, "user data 1", -2}});
        else
            fields("User Configuration", "OBR",
                   {{"WDG_SW", 8, 1, "1: the watchdog started by software", -2}, {"nRST_STOP", 9, 1, "1: no reset entering Stop mode", -2}, {"nRST_STDBY", 10, 1, "1: no reset entering Standby mode", -2},
                    {"nBOOT1", 12, 1, "with BOOT0, where it boots", -2}, {"VDDA_MONITOR", 13, 1, "1: the analog supply watched", -2},
                    {"Data0", 16, 8, "user data 0", -2}, {"Data1", 24, 8, "user data 1", -2}});
        fields("Write Protection", "WRPR", {{"WRP", 0, 32, "a bit per group of pages: 0 protected", -2}});
    }
    return rows;
}

int option_rdp_level(std::string_view chip, std::string_view out) {
    for (const BoardValue& r : decode_option_registers(chip, out)) {
        if (r.name == "RDPRT") return r.value == "0" ? 0 : r.value == "1" ? 1 : 2;
        if (r.name != "RDP") continue;
        const u32 v = static_cast<u32>(std::stoul(r.value, nullptr, 16));
        return v == 0xAA ? 0 : v == 0xCC ? 2 : 1;
    }
    return -1;
}

std::string option_byte_warning(std::string_view chip, std::string_view name, std::string_view value) {
    (void)chip;
    const std::string n = upper(name);
    unsigned long long v = 0;
    const bool number = ob_number(value, &v);
    // (Level 0 is RDP 0xAA, or RDPRT 0 on an F0/F1/F3; level 2, RDP 0xCC
    // or RDPRT 3, is option_byte_effect's.)
    const bool level1 = (n == "RDP" && !(number && (v == 0xAA || v == 0xCC))) || (n == "RDPRT" && !(number && (v == 0 || v >= 2)));
    if (level1) return "Read-out protection level 1: the debugger can no longer read the flash, and going back to level 0 erases all of it, the program and any data kept there";
    return {};
}

std::string option_byte_effect(std::string_view chip, std::string_view name, std::string_view value) {
    const std::string n = upper(name);
    std::string val(value);
    for (char& c : val) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    unsigned long long v = 0;
    const bool number = ob_number(value, &v);
    // (Read-out protection level 2 is 0xCC on every STM32 with RDP; on the
    // H7 it is RDP too; on an F0 or F3, RDPRT's two bits set, 3. Level 2
    // turns the debug port off and freezes the option bytes: there is no
    // way back, not even for ST.)
    if ((n == "RDP" && ((number && (v == 0xCC || v == 2)) || val == "level2")) || (n == "RDPRT" && number && v >= 2))
        return "Read-out protection level 2 turns the chip's debug port off and freezes its option bytes for good: no debugger or programmer can reach it again, and no erase undoes it";
    // (An STM32H7's SECURITY: secure access mode, set once, never cleared
    // (RM0433, "Secure access mode"). An STM32H5's PRODUCT_STATE only moves
    // on, Open to Provisioning to Closed or Locked (RM0481).)
    if (n == "SECURITY" && chip_is(chip, "stm32h7") && (!number || v != 0))
        return "The SECURITY bit turns the STM32H7's secure access mode on for good: it cannot be turned off again, by any erase or by ST";
    if (n == "PRODUCT_STATE" && chip_is(chip, "stm32h5"))
        return "The product state only moves on (Open, Provisioning, Closed, Locked): it does not go back, and a closed or locked chip's debug port stays shut";
    return {};
}

std::string option_byte_question(std::string_view chip, std::string_view name, std::string_view value) {
    const std::string n = upper(name);
    unsigned long long v = 0;
    const bool number = ob_number(value, &v);
    if (n == "RDP" || n == "RDPRT") {
        if (std::string warn = option_byte_warning(chip, name, value); !warn.empty()) return warn;
        if (number && (n == "RDPRT" ? v == 0 : v == 0xAA)) return "Read-out protection back to level 0: from level 1 the whole flash is erased, the program and any data kept in it";
    }
    if (n.starts_with("BOOT_ADD") || n.starts_with("NSBOOTADD") || n.starts_with("SECBOOTADD") || n.starts_with("BOOTADD"))
        return "It decides where the chip starts: a wrong address leaves it starting nothing (as if dead) until it is reached under reset and set back";
    if (n.starts_with("NBOOT") || n.starts_with("NSWBOOT") || n.starts_with("BOOT_SEL") || n.starts_with("NBOOT_SEL") || n == "BOOT_LOCK")
        return "It decides whether the chip starts from its flash or from ST's boot ROM: a wrong one leaves the firmware not running at reset";
    if (n.starts_with("WRP") || n.starts_with("NWRP") || n.starts_with("PCROP") || n.starts_with("PROT_AREA") || n.starts_with("SEC_AREA") || n.starts_with("HDP"))
        return "It protects flash sectors: protected ones cannot be flashed or erased until the protection is taken off, and a protected vector table breaks every flash";
    if (n == "TZEN") return "TrustZone on or off: turning it off again takes a read-out protection regression, which erases the whole flash";
    if (n.starts_with("SWAP_BANK") || n == "BFB2" || n == "DUALBANK" || n == "DBANK" || n == "NDBANK" || n == "DB1M")
        return "It changes how the flash banks are laid out or which one the chip starts from: what blit flashed may no longer be where the chip looks";
    if (n.find("WDG") != std::string::npos) return "The watchdog's start: started by hardware, firmware that does not feed it resets the chip over and over";
    if (n == "SECURITY" && chip_is(chip, "stm32h7")) return "The SECURITY bit, once set, is never cleared";
    return "Option bytes set how the chip starts and what it protects: a wrong value can keep it from starting until it is reached under reset";
}

std::string tool_error_line(std::string_view out) {
    // Each line with its colours, box-drawing characters (U+2500 to U+257F)
    // and the spaces around them taken out.
    std::vector<std::string> lines;
    for (size_t at = 0; at <= out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view raw = out.substr(at, nl - at);
        std::string t;
        for (size_t i = 0; i < raw.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(raw[i]);
            if (c == 0x1B && i + 1 < raw.size() && raw[i + 1] == '[') {
                i += 2;
                while (i < raw.size() && !std::isalpha(static_cast<unsigned char>(raw[i]))) ++i;
            } else if (c == 0xE2 && i + 2 < raw.size() && (static_cast<unsigned char>(raw[i + 1]) == 0x94 || static_cast<unsigned char>(raw[i + 1]) == 0x95)) {
                i += 2, t += ' ';
            } else if (c != '\r') {
                t += static_cast<char>(c);
            }
        }
        const size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
        lines.push_back(a == std::string::npos ? std::string() : t.substr(a, b - a + 1));
        at = nl + 1;
    }
    auto worded = [](const std::string& l) { return std::any_of(l.begin(), l.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)); }); };
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].starts_with("A fatal error occurred:") || lines[i].starts_with("Error:")) return lines[i];
        if (lines[i] == "Error")  // (rich-click's box: its title, the message in the lines under)
            for (size_t j = i + 1; j < lines.size(); ++j)
                if (worded(lines[j])) return "Error: " + lines[j];
    }
    for (size_t i = lines.size(); i-- > 0;)
        if (worded(lines[i])) return lines[i];
    return {};
}

}  // namespace blit
