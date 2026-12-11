// Device actions: see boardactions.hpp.
#include "boardactions.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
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

bool chip_is(std::string_view chip, std::string_view family) {
    std::string c;
    for (const char ch : chip)
        if (ch != '-' && ch != '_' && ch != ' ') c += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return c.starts_with(family);
}

}  // namespace

std::string option_byte_effect(std::string_view chip, std::string_view name, std::string_view value) {
    const std::string n = upper(name);
    std::string val(value);
    for (char& c : val) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    unsigned long long v = 0;
    const bool number = ob_number(value, &v);
    // (Read-out protection level 2 is 0xCC on every STM32 with RDP; on the
    // H7 it is RDP too. Level 2 turns the debug port off and freezes the
    // option bytes: there is no way back, not even for ST.)
    if (n == "RDP" && ((number && (v == 0xCC || v == 2)) || val == "level2"))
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
        if (number && v == 0xAA) return "Read-out protection back to level 0: from level 1 the whole flash is erased, the program and any data kept in it";
        return "Read-out protection level 1: the debugger can no longer read the flash, and going back to level 0 erases all of it";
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
