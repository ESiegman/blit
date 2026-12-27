// The commands that do one thing to a board, by the tool it is flashed with
// (boardcmd.hpp).
#include "boardcmd.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>

#include "build.hpp"
#include "esptools.hpp"
#include "flash.hpp"
#include "shell.hpp"
#include "zephyrproj.hpp"

namespace blit {

namespace {

// A chip's name as the tools take it: "ESP32-S3" is "esp32s3".
std::string chip_plain(std::string_view chip) {
    std::string out;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::string board_prelude(const Board& b) {
    std::string s = "pick() { for p; do command -v \"$p\" >/dev/null 2>&1 && { printf '%s' \"$p\"; return 0; }; done; return 1; }; ";
    if (!b.tool_dirs.empty()) {
        std::string dirs;
        for (const std::string& d : b.tool_dirs) dirs += sh_word(d) + ":";
        s += "PATH=" + dirs + "\"$PATH\"; ";
    }
    if (esp_chip(b.chip) || b.flash == "esptool" || b.probe_kind.starts_with("esp-")) s += esp_tools_sh();
    return s;
}

std::string board_run_of(const std::string& programs, const std::string& first, const std::string& tidy) {
    return "S=$(pick " + programs + ") || { echo \"" + first + " is not installed\" >&2; " + tidy + "exit 127; }; \"$S\"";
}

std::string esp_efuse_command(const Board& b, const std::string& words, const std::string& options) {
    const std::string to = " --chip " + sh_word(b.chip.empty() ? std::string("auto") : chip_plain(b.chip)) + (b.port.empty() ? std::string() : " -p " + sh_word(b.port));
    return board_run_of("espefuse espefuse.py", "espefuse") + to + " " + options + words +
           "; s=$?; [ $s != 0 ] || { R=$(pick esptool esptool.py) && \"$R\"" + to + " --after hard_reset chip_id >/dev/null 2>&1; }; exit $s";
}

std::string picotool_command(const Board& b, const std::string& words, bool start) {
    const std::string pick = board_run_of("picotool", "picotool");
    std::string c = pick.substr(0, pick.size() - 4) + bootsel_touch(b, "\"$S\"") + "\"$S\"" + words + picotool_device(b);
    // (picotool restarts a board that it took into the boot ROM itself, and
    // then has none to reboot; one that was in it already, or that a touch
    // took there, stays in it.)
    if (start) c += " && { \"$S\" reboot >/dev/null 2>&1 || true; }";
    return c;
}

std::string board_shown(const std::string& c) {
    const size_t p = c.find("S=$(pick ");
    if (p == std::string::npos) return c;
    const size_t name_end = c.find_first_of(" )", p + 9), s = c.find("\"$S\"", p);
    if (name_end == std::string::npos || s == std::string::npos) return c;
    return c.substr(0, p) + c.substr(p + 9, name_end - p - 9) + c.substr(s + 4, c.find("; s=$?; [", s) - s - 4);  // (an eFuse command's reset after it left out)
}

// (A board flashed through the chip's DFU boot ROM is reached the same
// way, over USB: it may have no debug probe at all.)
std::string cubeprog_connect(const Board& b, bool running) {
    if (flash_tool_for(b) == "dfu-util") return " -c port=usb1";
    return std::string(" -c port=SWD") + (running ? " mode=HOTPLUG" : "") + (b.probe.empty() ? std::string() : " sn=" + sh_word(probe_serial_bytes(b)));
}

std::string probe_rs_options(const Board& b) {
    const std::string probe = probe_rs_probe(b);
    return " --chip " + sh_word(b.chip) + (probe.empty() ? std::string() : " --probe " + sh_word(probe));
}

std::string openocd_start(const Board& b) {
    const std::string board = openocd_line(b);
    return board.empty() ? board : board + " -c init";
}

std::string pyocd_options(const Board& b) {
    const std::string device = b.flash_device.empty() ? chip_plain(b.chip) : b.flash_device;
    return " -t " + sh_word(device) + (b.probe.empty() ? std::string() : " -u " + sh_word(probe_serial_bytes(b)));
}

std::string jlink_run(const Board& b, const std::string& lines) {
    // (A subshell: the exit ends it alone, with J-Link Commander's status, its command file removed.)
    return "(f=$(mktemp) && printf '" + lines + "exit\\n' >\"$f\" && { " + board_run_of("JLinkExe", "JLinkExe (SEGGER's J-Link Commander)", "rm -f \"$f\"; ") + " -NoGui 1 -ExitOnError 1 -device " +
           sh_word(b.flash_device.empty() ? b.chip : b.flash_device) + " -if SWD -speed 4000 -autoconnect 1" + (b.probe.empty() ? std::string() : " -USB " + sh_word(b.probe)) + " -CommandFile \"$f\"; }; s=$?; rm -f \"$f\"; exit $s)";
}

namespace {

std::string hex_of(u64 v, int digits = 0) {
    char b[24];
    std::snprintf(b, sizeof b, digits > 4 ? "%08llx" : digits > 2 ? "%04llx" : digits > 0 ? "%02llx" : "%llx", static_cast<unsigned long long>(v));
    return b;
}

// One tool's words for reading and writing a running chip's memory.
struct MemoryTool {
    std::string_view flash;  // the flash tool it goes with
    const char* program;
    // The commands (each after board_prelude), "" when the board does not say enough for it.
    std::string (*read)(const Board& b, u64 at, u32 count, int bits);
    std::string (*write)(const Board& b, u64 at, const std::vector<u32>& values, int bits);
};

std::string openocd_words(const Board& b, const std::string& commands) {
    const std::string start = openocd_start(b);
    if (start.empty()) return {};
    return board_run_of("openocd", "openocd") + start + commands + " -c exit 2>&1";  // (its words go to its standard error)
}
const char* openocd_unit(int bits) { return bits == 8 ? "b" : bits == 16 ? "h" : "w"; }

constexpr MemoryTool kMemoryTools[] = {
    {"probe-rs", "probe-rs",
     [](const Board& b, u64 at, u32 count, int bits) {
         return b.chip.empty() ? std::string() : board_run_of("probe-rs", "probe-rs") + " read" + probe_rs_options(b) + " --non-interactive b" + std::to_string(bits) + " 0x" + hex_of(at) + " " + std::to_string(count);
     },
     [](const Board& b, u64 at, const std::vector<u32>& values, int bits) {
         if (b.chip.empty()) return std::string();
         std::string s = board_run_of("probe-rs", "probe-rs") + " write" + probe_rs_options(b) + " --non-interactive b" + std::to_string(bits) + " 0x" + hex_of(at);
         for (const u32 v : values) s += " 0x" + hex_of(v);
         return s;
     }},
    {"openocd", "openocd",
     [](const Board& b, u64 at, u32 count, int bits) { return openocd_words(b, " -c " + sh_word(std::string("md") + openocd_unit(bits) + " 0x" + hex_of(at) + " " + std::to_string(count))); },
     [](const Board& b, u64 at, const std::vector<u32>& values, int bits) {
         std::string s;
         for (const u32 v : values) s += " -c " + sh_word(std::string("mw") + openocd_unit(bits) + " 0x" + hex_of(at) + " 0x" + hex_of(v)), at += static_cast<u64>(bits / 8);
         return openocd_words(b, s);
     }},
    {"pyocd", "pyocd",
     [](const Board& b, u64 at, u32 count, int bits) {
         return board_run_of("pyocd", "pyocd") + " cmd --connect attach" + pyocd_options(b) + " -c " + sh_word("read" + std::to_string(bits) + " 0x" + hex_of(at) + " " + std::to_string(count * static_cast<u32>(bits / 8)));
     },
     [](const Board& b, u64 at, const std::vector<u32>& values, int bits) {
         std::string s = "write" + std::to_string(bits) + " 0x" + hex_of(at);
         for (const u32 v : values) s += " 0x" + hex_of(v);
         return board_run_of("pyocd", "pyocd") + " cmd --connect attach" + pyocd_options(b) + " -c " + sh_word(s);
     }},
    {"stm32cubeprogrammer", "STM32_Programmer_CLI",
     [](const Board& b, u64 at, u32 count, int bits) {
         return board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)") + cubeprog_connect(b, true) + " -r" + std::to_string(bits) + " 0x" + hex_of(at) + " " +
                std::to_string(count * static_cast<u32>(bits / 8));
     },
     [](const Board& b, u64 at, const std::vector<u32>& values, int bits) {
         std::string s = board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)") + cubeprog_connect(b, true) + " -w" + std::to_string(bits) + " 0x" + hex_of(at);
         for (const u32 v : values) s += " 0x" + hex_of(v, bits / 4);
         return s;
     }},
    {"jlink", "JLinkExe",
     [](const Board& b, u64 at, u32 count, int bits) { return jlink_run(b, "mem" + std::to_string(bits) + " " + hex_of(at) + ", " + hex_of(count) + "\\n"); },  // (all in hex)
     [](const Board& b, u64 at, const std::vector<u32>& values, int bits) {
         std::string s;
         for (const u32 v : values) s += "w" + std::to_string(bits / 8) + " " + hex_of(at) + ", " + hex_of(v) + "\\n", at += static_cast<u64>(bits / 8);
         return jlink_run(b, s);
     }},
};

// The board's row, or OpenOCD's for one whose own tool only talks to a boot
// ROM (esptool) but whose probe OpenOCD knows.
// The tool the board's memory is reached with: the one it is flashed with.
// Zephyr's west is told by its runner (whose names are the tools'); one that
// is no such tool (nrfutil, nrfjprog) drives a J-Link.
std::string memory_tool_for(const Board& b) {
    std::string tool = flash_tool_for(b);
    if (tool != "west") return tool;
    const std::string runner = zephyr_runner_for(b, false);
    if (std::ranges::any_of(kMemoryTools, [&](const MemoryTool& t) { return t.flash == runner; })) return runner;
    return b.probe_kind == "jlink" || runner.starts_with("nrf") ? "jlink" : tool;
}

BoardMemory memory(const Board& b, const std::function<std::string(const MemoryTool&)>& words) {
    BoardMemory m;
    const std::string tool = memory_tool_for(b);
    for (const MemoryTool& t : kMemoryTools)
        if (t.flash == tool || (t.flash == "openocd" && std::ranges::none_of(kMemoryTools, [&](const MemoryTool& o) { return o.flash == tool; }))) {
            const std::string c = words(t);
            if (c.empty()) break;
            m.command = board_prelude(b) + c;
            m.tool = t.program;
            return m;
        }
    m.why = tool.empty() ? "the board says no probe and no flash tool" : tool + " cannot reach a running chip's memory, and the board names no probe and chip that OpenOCD knows";
    if (tool == "probe-rs") m.why = "the board says no chip";
    if (tool == "openocd") m.why = "no OpenOCD interface and target are known for the board (its flash object's interface and target)";
    return m;
}

// One tool's words for saving a stretch of flash in a file.
struct SaveTool {
    std::string_view flash;
    const char* program;
    std::string (*save)(const Board& b, u64 at, u64 size, const std::string& file);
};
constexpr SaveTool kSaveTools[] = {
    {"esptool", "esptool",
     [](const Board& b, u64 at, u64 size, const std::string& file) {
         const std::string chip = chip_plain(b.chip);
         return board_run_of("esptool esptool.py", "esptool") + (chip.starts_with("esp") ? " --chip " + sh_word(chip) : std::string()) + (b.port.empty() ? std::string() : " -p " + sh_word(b.port)) +
                " read_flash 0x" + hex_of(at) + " 0x" + hex_of(size) + " " + sh_word(file);
     }},
    {"picotool", "picotool",
     [](const Board& b, u64 at, u64 size, const std::string& file) {  // (-f: from its program into its boot ROM, and back)
         return picotool_command(b, " save -r 0x" + hex_of(at) + " 0x" + hex_of(at + size) + " " + sh_word(file) + " -t bin", b.touch);
     }},
    {"openocd", "openocd",
     [](const Board& b, u64 at, u64 size, const std::string& file) { return openocd_words(b, " -c " + sh_word("dump_image {" + file + "} 0x" + hex_of(at) + " " + std::to_string(size))); }},
    {"pyocd", "pyocd",
     [](const Board& b, u64 at, u64 size, const std::string& file) {
         return board_run_of("pyocd", "pyocd") + " cmd --connect attach" + pyocd_options(b) + " -c " + sh_word("savemem 0x" + hex_of(at) + " " + std::to_string(size) + " \"" + file + "\"");
     }},
    {"stm32cubeprogrammer", "STM32_Programmer_CLI",
     [](const Board& b, u64 at, u64 size, const std::string& file) {
         return board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)") + cubeprog_connect(b, true) + " -u 0x" + hex_of(at) + " 0x" + hex_of(size) + " " + sh_word(file);
     }},
    {"jlink", "JLinkExe",
     [](const Board& b, u64 at, u64 size, const std::string& file) {
         return file.find_first_of("'%\\") != std::string::npos ? std::string() : jlink_run(b, "savebin " + file + ", " + hex_of(at) + ", " + hex_of(size) + "\\n");
     }},
};

}  // namespace

BoardMemory board_flash_save(const Board& b, u64 at, u64 size, const std::string& file) {
    BoardMemory m;
    // (A debugger sees an ESP32's flash only through its cache: esptool's, whatever flashes it.)
    const std::string tool = esp_chip(b.chip) ? "esptool" : memory_tool_for(b);
    for (const std::string_view name : {std::string_view(tool), std::string_view("openocd")})
        for (const SaveTool& t : kSaveTools)
            if (t.flash == name && m.command.empty())
                if (const std::string c = t.save(b, at, size, file); !c.empty()) m.command = board_prelude(b) + c, m.tool = t.program;
    if (m.command.empty()) m.why = tool.empty() ? "the board says no probe and no flash tool" : tool + " does not read flash back, and the board names no probe and chip that OpenOCD knows";
    return m;
}

std::string pico_flash_load(const Board& b, u64 at, const std::string& file) {
    return board_prelude(b) + picotool_command(b, " load -v " + sh_word(file) + " -t bin -o 0x" + hex_of(at), true);
}

BoardMemory board_memory_read(const Board& b, u64 at, u32 count, int bits) {
    return memory(b, [&](const MemoryTool& t) { return t.read(b, at, count, bits); });
}

BoardMemory board_memory_write(const Board& b, u64 at, const std::vector<u32>& values, int bits) {
    return memory(b, [&](const MemoryTool& t) { return t.write(b, at, values, bits); });
}

bool board_memory_values(std::string_view out, u64 at, u32 count, int bits, std::vector<u32>* values) {
    const auto hex = [](std::string_view t, u64* v) {
        if (t.starts_with("0x") || t.starts_with("0X")) t.remove_prefix(2);
        if (t.empty() || t.size() > 16) return false;
        *v = 0;
        for (const char c : t) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
            *v = *v << 4 | static_cast<u64>(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        return true;
    };
    const size_t digits = static_cast<size_t>(bits / 4);
    values->assign(count, 0);
    std::vector<bool> have(count);
    size_t next = 0;  // (of lines that say no address)
    for (size_t p = 0; p < out.size();) {
        const size_t nl = std::min(out.find('\n', p), out.size());
        std::string_view line = out.substr(p, nl - p);
        p = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        // Its address, if it says one ("0x20000000: ", "20000000 = ").
        u64 from = 0;
        const size_t sep = line.find_first_of(":=");
        const bool addressed = sep != std::string_view::npos;
        if (addressed) {
            std::string_view a = line.substr(0, sep);
            while (!a.empty() && a.front() == ' ') a.remove_prefix(1);
            while (!a.empty() && a.back() == ' ') a.remove_suffix(1);
            if (!hex(a, &from)) continue;
            line.remove_prefix(sep + 1);
        }
        std::vector<u32> got;
        bool other = false;
        for (size_t i = 0; i < line.size();) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            const size_t start = i;
            while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
            if (start == i) break;
            std::string_view t = line.substr(start, i - start);
            u64 v = 0;
            if (const bool x = t.starts_with("0x"); t.size() - (x ? 2 : 0) != digits || !hex(t, &v)) {
                other = true;  // (pyOCD's characters after the values; or a line of a tool's own words)
                break;
            }
            got.push_back(static_cast<u32>(v));
        }
        if (got.empty() || (!addressed && other)) continue;
        for (size_t i = 0; i < got.size(); ++i) {
            size_t k = next++;
            if (addressed) {
                const u64 a = from + i * static_cast<u64>(bits / 8);
                if (a < at || (a - at) % static_cast<u64>(bits / 8)) continue;
                k = static_cast<size_t>((a - at) / static_cast<u64>(bits / 8));
            }
            if (k < count) (*values)[k] = got[i], have[k] = true;
        }
    }
    return std::ranges::all_of(have, [](bool h) { return h; });
}

size_t board_flash_pieces(u64 size) { return static_cast<size_t>((size + kBoardReadMost - 1) / kBoardReadMost); }

BoardMemory board_flash_read(const Board& b, u64 at, u64 size, const std::string& file) {
    BoardMemory all;
    for (size_t i = 0; i < board_flash_pieces(size); ++i) {
        const u64 done = i * u64{kBoardReadMost};
        const BoardMemory m = board_memory_read(b, at + done, static_cast<u32>(std::min<u64>(size - done, kBoardReadMost) / 4), 32);
        if (m.command.empty()) return m;
        const std::string out = sh_word(file + "." + std::to_string(i));
        // (What it printed is shown only when it fails: it is the dump's bytes otherwise.)
        all.command += (i ? " && ( " : "( ") + m.command + " ) >" + out + " || { s=$?; tail -n 30 " + out + "; exit $s; }";
        all.tool = m.tool;
    }
    return all;
}

bool board_flash_bytes(const std::vector<std::string>& texts, u64 at, u64 size, std::string* bytes) {
    bytes->clear();
    if (texts.size() != board_flash_pieces(size)) return false;
    for (size_t i = 0; i < texts.size(); ++i) {
        const u64 done = i * u64{kBoardReadMost};
        std::vector<u32> values;
        if (!board_memory_values(texts[i], at + done, static_cast<u32>(std::min<u64>(size - done, kBoardReadMost) / 4), 32, &values)) return false;
        for (const u32 v : values)
            for (int k = 0; k < 4; ++k) *bytes += static_cast<char>(v >> (8 * k));
    }
    return true;
}

}  // namespace blit
