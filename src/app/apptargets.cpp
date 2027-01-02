// Targets and the Inspector, in the Pro Studio frame.
//
// - Targets, a tool window on the left strip (the side panel's tab 7, its
//   block at the end of this file): a
//   card for each target the project's code runs on, found in its folder (a
//   CMake program on this Mac, an STM32, an ESP32, an FPGA's bitstream, GPU
//   kernels, the machines it is run on). Each card says how the target
//   stands (a lamp: green is good, amber is "look", red is wrong, grey is
//   off), its facts (the probe, the port, the image and when it was made),
//   and has its actions on buttons; its menu has the rest (an FPGA's
//   synthesis, programming, timing, pins, ILA, waves and Tcl console). The
//   toolbar's target chooser and the cards pick from the same targets.
// - The Inspector, a tool window on the right strip: what the cursor is on.
//   A symbol (what the language server says of it), an FPGA's pin (the
//   board's own name for it), an HDL module's ports and the pins they are
//   on, a microcontroller's peripheral or register; then the target the
//   file belongs to, and the file.
// - What the window does as things happen: a build that fails brings
//   Problems forward and says so in the toolbar's activity field; the
//   debugger stopping brings Debug forward, and the layout there was comes
//   back when the session ends.
//
// Everything is drawn by UiPaint (uipaint.hpp) in the UI face.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <span>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "addrsrc.hpp"
#include "amount.hpp"
#include "armtools.hpp"
#include "asicflow.hpp"
#include "appstudio.hpp"
#include "boardsvd.hpp"
#include "fnv.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "app.hpp"
#include "appremote.hpp"
#include "appleader.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "appprofile.hpp"
#include "appasm.hpp"
#include "apptest.hpp"
#include "appclang.hpp"
#include "appinstall.hpp"
#include "appbinary.hpp"
#include "apppyimports.hpp"
#include "appstack.hpp"
#include "apphdl.hpp"
#include "apphls.hpp"
#include "constraints.hpp"
#include "hdlindex.hpp"
#include "hlsschedule.hpp"
#include "archmodel.hpp"
#include "asmtab.hpp"
#include "builds.hpp"
#include "binfile.hpp"
#include "buildscan.hpp"
#include "cmakeproj.hpp"
#include "cxxtext.hpp"
#include "debugger.hpp"
#include "destination.hpp"
#include "elf.hpp"
#include "flash.hpp"
#include "engine.hpp"
#include "probes.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "gitpanel.hpp"
#include "vcs.hpp"
#include "isa.hpp"
#include "look.hpp"
#include "libraries.hpp"
#include "lsp.hpp"
#include "pins.hpp"
#include "profile.hpp"
#include "profnames.hpp"
#include "project.hpp"
#include "pyimports.hpp"
#include "remarks.hpp"
#include "svd.hpp"
#include "appspeed.hpp"
#include "paintnote.hpp"
#include "remote.hpp"
#include "stackdepth.hpp"
#include "tests.hpp"
#include "todos.hpp"
#include "treehost.hpp"
#include "uipaint.hpp"
#include "usb.hpp"
#include "utf8.hpp"

namespace blit {

std::string compile_database_path(const std::string& file, const std::string& root);  // (appfilecompile.cpp)

namespace {

// An Intel HEX file's image: the bytes its data records hold (what is
// written to the board), not the text's size, about 2.8 times that.
u64 hex_data_bytes(const std::filesystem::path& path, u64 text_bytes) {
    if (text_bytes > (64u << 20)) return text_bytes;
    std::ifstream in(path);
    std::string line;
    u64 n = 0;
    while (std::getline(in, line)) {
        if (line.size() < 11 || line[0] != ':' || line[7] != '0' || line[8] != '0') continue;  // (type 00: data)
        n += static_cast<u64>(std::strtoul(line.substr(1, 2).c_str(), nullptr, 16));
    }
    return n ? n : text_bytes;
}

namespace fs = std::filesystem;

// A target found in the project's folder.
struct LabTarget {
    enum Kind : u8 { kHost, kStm32, kEsp32, kFpga, kGpu, kRemote, kAdd };
    Kind kind = kHost;
    std::string name, sub;  // "STM32H743", "Nucleo-H743ZI · Cortex-M7 · 480 MHz"
    std::string dir;        // its folder, from the project's ("" the project's own)
    std::string file;       // its main source, whole path ("" none)
    std::vector<std::pair<std::string, std::string>> facts;  // found in its files: what, and its value
    std::string image;      // what its build makes, whole path ("" not made yet)
    i64 image_time = 0;     // when that was made (seconds since 1970)
    u64 image_bytes = 0;
    std::string host;       // another machine's name
    // An FPGA's pins: each port's package pin (from the constraints).
    std::map<std::string, std::string> pins;
    const FpgaBoard* board = nullptr;  // (the one its constraints are for, where they say it)
    // An HDL target's constraints file, and a GPU target's kernels.
    std::vector<std::string> names;
    // Whether what it needs is on this machine (or one connected): the
    // toolchain, the programmer, ROCm. Not: its card says so ("Not set up")
    // and offers to set it up, and its flash, program and debug are not offered.
    bool tool = true;
    std::string missing;  // what was not found ("arm-none-eabi-gcc")
    bool found = true;    // something in the folder is for it (this machine is a target always)
};

#if defined(__APPLE__)
constexpr const char* kThisMachine = "this Mac";
#else
constexpr const char* kThisMachine = "this machine";
#endif

// A board's short name for what a package pin is wired to ("led[0]"), "" for none.
std::string pin_name(const FpgaBoard* board, const std::string& pin) {
    if (!board) return {};
    const auto& names = fpga_pin_names(*board);
    const auto it = names.find(pin);
    return it == names.end() ? std::string() : it->second.substr(0, it->second.find(" \xC2\xB7"));
}

// An STM32H7's peripherals: base address and bus (RM0433); and a GPIO
// port's, RCC's and SysTick's registers by offset.
struct Periph {
    const char* name;
    u32 base;
    const char* bus;
    const char* what;
};
constexpr Periph kH7Periphs[] = {
    {"GPIOA", 0x58020000, "AHB4", "general-purpose I/O port A"}, {"GPIOB", 0x58020400, "AHB4", "general-purpose I/O port B"},
    {"GPIOC", 0x58020800, "AHB4", "general-purpose I/O port C"}, {"GPIOD", 0x58020C00, "AHB4", "general-purpose I/O port D"},
    {"GPIOE", 0x58021000, "AHB4", "general-purpose I/O port E"}, {"GPIOF", 0x58021400, "AHB4", "general-purpose I/O port F"},
    {"GPIOG", 0x58021800, "AHB4", "general-purpose I/O port G"}, {"GPIOH", 0x58021C00, "AHB4", "general-purpose I/O port H"},
    {"RCC", 0x58024400, "AHB4", "reset and clock control"}, {"PWR", 0x58024800, "AHB4", "power control"},
    {"EXTI", 0x58000000, "APB4", "external interrupts"}, {"SYSCFG", 0x58000400, "APB4", "system configuration"},
    {"USART1", 0x40011000, "APB2", "USART 1"}, {"USART2", 0x40004400, "APB1", "USART 2"}, {"USART3", 0x40004800, "APB1", "USART 3 (ST-LINK VCP on Nucleo)"},
    {"TIM1", 0x40010000, "APB2", "advanced timer 1"}, {"TIM2", 0x40000000, "APB1", "general timer 2"}, {"TIM3", 0x40000400, "APB1", "general timer 3"},
    {"SPI1", 0x40013000, "APB2", "SPI 1"}, {"I2C1", 0x40005400, "APB1", "I2C 1"}, {"ADC1", 0x40022000, "AHB1", "ADC 1"},
    {"DMA1", 0x40020000, "AHB1", "DMA 1"}, {"SysTick", 0xE000E010, "PPB", "the core's system timer"}, {"NVIC", 0xE000E100, "PPB", "interrupt controller"},
    {"SCB", 0xE000ED00, "PPB", "system control block"},
};
struct Reg {
    const char* periph;  // "GPIO": any port
    const char* name;
    u32 offset;
    const char* what;
};
constexpr Reg kH7Regs[] = {
    {"GPIO", "MODER", 0x00, "mode: input, output, alternate, analog (2 bits a pin)"}, {"GPIO", "OTYPER", 0x04, "output type: push-pull or open drain"},
    {"GPIO", "OSPEEDR", 0x08, "output speed (2 bits a pin)"}, {"GPIO", "PUPDR", 0x0C, "pull-up or pull-down (2 bits a pin)"},
    {"GPIO", "IDR", 0x10, "input data (read only)"}, {"GPIO", "ODR", 0x14, "output data"}, {"GPIO", "BSRR", 0x18, "bit set (low half) and reset (high half)"},
    {"GPIO", "LCKR", 0x1C, "configuration lock"}, {"GPIO", "AFR", 0x20, "alternate function low and high (AFR[0], AFR[1])"},
    {"RCC", "CR", 0x000, "clock control"}, {"RCC", "CFGR", 0x010, "clock configuration"}, {"RCC", "AHB1ENR", 0x0D8, "AHB1 clock enable"},
    {"RCC", "AHB2ENR", 0x0DC, "AHB2 clock enable"}, {"RCC", "AHB4ENR", 0x0E0, "AHB4 clock enable: GPIO ports A to K"},
    {"RCC", "APB1LENR", 0x0E8, "APB1 clock enable (low)"}, {"RCC", "APB2ENR", 0x0F0, "APB2 clock enable"},
    {"SysTick", "CTRL", 0x0, "control and status"}, {"SysTick", "LOAD", 0x4, "reload value"}, {"SysTick", "VAL", 0x8, "current value"},
};

// Where a chip's peripheral is, and a register of it.
struct ChipPlace {
    bool found = false, reg = false;  // (reg: the register asked for is known)
    u32 base = 0, offset = 0;
    std::string bus, what, reg_what;
    std::vector<std::pair<std::string, u32>> registers;  // (a peripheral's own, by address: the first of them)
};

// (`svd`: the project's, null for none. The tables above are an STM32H7's:
// for another chip they give only what every Cortex-M has at one place.)
ChipPlace chip_place(const Svd* svd, const std::string& chip, const std::string& periph, const std::string& reg) {
    ChipPlace out;
    if (const SvdPeripheral* p = svd ? svd->peripheral(periph) : nullptr) {
        out.found = true;
        out.base = static_cast<u32>(p->base), out.what = p->description;
        for (const SvdRegister& r : p->registers) {
            if (out.registers.size() < 16) out.registers.emplace_back(r.name, static_cast<u32>(r.address));
            if (r.name == reg) out.reg = true, out.offset = static_cast<u32>(r.address - p->base), out.reg_what = r.description;
        }
        return out;
    }
    for (const Periph& p : kH7Periphs) {
        if (periph != p.name || !(chip.starts_with("STM32H7") || std::string_view(p.bus) == "PPB")) continue;
        out.found = true;
        out.base = p.base, out.bus = p.bus, out.what = p.what;
        const std::string family = periph.starts_with("GPIO") ? "GPIO" : periph;
        for (const Reg& x : kH7Regs) {
            if (family != x.periph) continue;
            if (family == "GPIO") out.registers.emplace_back(x.name, p.base + x.offset);
            if (reg == x.name) out.reg = true, out.offset = x.offset, out.reg_what = x.what;
        }
        break;
    }
    return out;
}

std::string hex32(u32 v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", v);
    return b;
}

std::string clock_text(i64 t) {
    if (!t) return {};
    const std::time_t tt = static_cast<std::time_t>(t);
    std::tm tm{};
    localtime_r(&tt, &tm);
    const std::time_t now = std::time(nullptr);
    char b[32];
    if (now - tt < 20 * 3600) std::strftime(b, sizeof b, "%H:%M", &tm);
    else std::strftime(b, sizeof b, "%d %b %H:%M", &tm);
    return b;
}

std::string read_head(const fs::path& p, size_t most = 16384) {
    std::string t;
    if (FILE* f = std::fopen(p.c_str(), "rb")) {
        t.resize(most);
        t.resize(std::fread(t.data(), 1, most, f));
        std::fclose(f);
    }
    return t;
}

// What a value after "KEY:TYPE=" in a CMakeCache.txt is.
std::string cache_value(const std::string& cache, const std::string& key) {
    const size_t at = cache.find("\n" + key + ":");
    if (at == std::string::npos) return {};
    const size_t eq = cache.find('=', at);
    const size_t end = cache.find('\n', eq);
    return eq == std::string::npos ? std::string() : cache.substr(eq + 1, end == std::string::npos ? std::string::npos : end - eq - 1);
}

constexpr i64 kSecondNs = 1'000'000'000;  // (file_stamp's)

std::string rel_of(const fs::path& p, const fs::path& root) {
    std::error_code ec;
    const fs::path r = fs::relative(p, root, ec);
    return ec ? p.string() : r.string() == "." ? std::string() : r.string();
}

// A program on this machine: on the PATH, or in one of the folders its
// installers put it in (each "dir/prefix*" + rest: the first match's).
bool program_here(const std::string& name, std::span<const std::string_view> also = {}) {
    if (!Engine::which("", name).empty()) return true;
    for (const std::string_view pattern : also) {
        std::string pat = from_tilde(std::string(pattern));
        if (pat.starts_with("$")) {  // ("$VAR/rest")
            const size_t slash = pat.find('/');
            const char* v = std::getenv(pat.substr(1, slash - 1).c_str());
            if (!v || !*v) continue;
            pat = v + (slash == std::string::npos ? std::string() : pat.substr(slash));
        }
        const size_t star = pat.find('*');
        if (star == std::string::npos) {
            std::error_code ec;
            if (fs::exists(fs::path(pat) / name, ec)) return true;
            continue;
        }
        const fs::path parent = fs::path(pat.substr(0, star)).parent_path();
        const std::string prefix = fs::path(pat.substr(0, star)).filename().string(), rest = pat.substr(star + 1);
        std::error_code ec;
        for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename().string().starts_with(prefix) && fs::exists(fs::path(it->path().string() + rest) / name, ec)) return true;
    }
    return false;
}

// A folder under the project's whose files are not the project's targets:
// its tests' fixtures (blit's own tests/ has an STM32's, a Basys 3's and
// HIP's), code it vendors, and scratch. (The folder opened is looked
// through whatever its name.)
bool not_targets(const std::string& name) {
    static const char* const kNot[] = {"node_modules", "__pycache__", "venv", "test", "tests", "testdata", "testing", "fixtures",
                                       "third_party", "thirdparty", "3rdparty", "vendor", "external", "extern", "deps", "tmp", "temp"};
    for (const char* n : kNot)
        if (name == n) return true;
    return name.starts_with("tmp-") || name.starts_with("tmp_");
}

// The targets in a project folder on this machine (on a worker).
// What else the folder has, beyond its targets: what commands need (App::lab_have).
struct LabSeen {
    bool hdl = false;     // HDL sources
    bool mcu = false;     // a microcontroller's sources blit has no target card for: an RP2040's, an nRF's, a Cortex-M's
    bool matlab = false;  // MATLAB code
    bool hls = false;     // a Vitis HLS project (hls_config.cfg, hls.app): its C++ is an FPGA's
    bool triton = false;  // Python that uses Triton: GPU kernels of its own
    bool hls_run = false;  // a run of an HLS tool that left its schedule (hlsschedule.hpp), Vitis HLS's or another's
    bool chip = false;     // a chip flow's settings (asicflow.hpp)
    // Which commands it is offered for them (App::CommandNeed).
    u32 needs() const {
        return (hdl ? App::kNeedHdl : 0u) | (mcu ? App::kNeedMcu : 0u) | (matlab ? App::kNeedMatlab : 0u) | (hls ? App::kNeedHls | App::kNeedHlsRun : 0u) | (triton ? App::kNeedGpu | App::kNeedGpuCode : 0u) |
               (hls_run ? App::kNeedHlsRun : 0u) | (chip ? App::kNeedChip : 0u);
    }
};

std::vector<LabTarget> lab_scan(const std::string& root_s, LabSeen* seen, const std::vector<std::string>& hosts, const std::stop_token& stop) {
    bool* hdl = &seen->hdl;
    bool* hls = &seen->hls;
    std::vector<LabTarget> out;
    const fs::path root(root_s);
    std::vector<fs::path> files;
    std::vector<fs::path> builds;  // folders a build writes into (looked in for what was made)
    {
        std::error_code ec;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
        size_t n = 0;
        for (; !ec && it != end && n < 20000 && !stop.stop_requested(); it.increment(ec), ++n) {
            const fs::path& p = it->path();
            const std::string name = p.filename().string();
            if (it->is_directory(ec)) {
                for (const HlsScheduleTool& h : hls_schedule_tools())  // (its folder: "/HLS_output/dot")
                    if (h.folder.substr(1, h.folder.find('/', 1) - 1) == name) seen->hls_run = true;
                const bool build = name == "build" || name.starts_with("build-") || name.starts_with("cmake-build") || name == "out";
                if (build) builds.push_back(p);
                if (it.depth() >= 4 || (name.starts_with(".") && name != ".") || build || not_targets(name)) it.disable_recursion_pending();
                continue;
            }
            files.push_back(p);
        }
    }
    if (stop.stop_requested()) return out;  // (blit is closing)
    auto ext = [](const fs::path& p) { return str_lower(p.extension().string()); };
    for (const fs::path& f : files)
        if (const std::string e = ext(f); e == ".sv" || e == ".v" || e == ".vhd" || e == ".vhdl" || e == ".veryl") *hdl = true;  // (an HDL design: its waves, its signals)
    // Triton's kernels, in Python (its imports are at its top).
    size_t pythons = 0;
    for (const fs::path& f : files)
        if (!seen->triton && ext(f) == ".py" && pythons++ < 2000) if (const std::string head = read_head(f, 4096); head.find("import triton") != std::string::npos || head.find("from triton") != std::string::npos) seen->triton = true;
    // MATLAB code (an .m that is not Objective-C's), and a microcontroller's
    // sources of a kind with no card of its own: an RP2040's (the Pico SDK),
    // an nRF's (nrfx, the nRF Connect SDK), a Cortex-M's (CMSIS's core header).
    {
        size_t looked = 0;
        for (const fs::path& f : files) {
            const std::string e = ext(f), name = f.filename().string();
            if (e == ".mlx" || e == ".slx" || e == ".mdl") seen->matlab = true;
            if (name == "platformio.ini" || e == ".ino") seen->mcu = true;  // (a PlatformIO or an Arduino sketch's board)
            if (name == "CMakeLists.txt" || name == "prj.conf") {
                const std::string head = read_head(f, 16384);
                if (head.find("pico_sdk_init") != std::string::npos || head.find("pico_sdk_import") != std::string::npos || head.find("CONFIG_SOC_NRF") != std::string::npos ||
                    head.find("nrfx") != std::string::npos || head.find("BOARD nrf") != std::string::npos)
                    seen->mcu = true;
                continue;
            }
            const bool m = e == ".m";
            if ((!m && e != ".c" && e != ".h" && e != ".cpp") || looked >= 400 || (seen->mcu && (seen->matlab || !m))) continue;
            ++looked;
            const std::string head = read_head(f, 4096);
            if (m) {
                if (head.find("#import") == std::string::npos && head.find("@interface") == std::string::npos && head.find("@implementation") == std::string::npos) seen->matlab = true;
                continue;
            }
            for (const char* sign : {"pico/stdlib.h", "hardware/pio.h", "nrf.h", "nrfx", "core_cm0.h", "core_cm0plus.h", "core_cm3.h", "core_cm4.h", "core_cm7.h", "core_cm33.h", "cmsis_gcc.h"})
                if (head.find(sign) != std::string::npos) seen->mcu = true;
        }
    }
    // (A Vitis HLS project: its C++ is an FPGA's, so the HLS commands are
    // offered with fir.cpp in front, which has no .xdc or HDL beside it.)
    for (const fs::path& f : files) {
        const std::string name = f.filename().string(), e = ext(f);
        if (name == "hls_config.cfg" || name == "hls.app" || e == ".aps" || (e == ".cfg" && read_head(f, 1 << 16).find("[hls]") != std::string::npos)) {
            *hls = true;
            break;
        }
    }
    size_t scripts = 0;
    for (const fs::path& f : files) {
        const std::string name = f.filename().string();
        seen->chip = seen->chip || std::ranges::any_of(asic_flows(), [&](const AsicFlow& a) { return asic_config_name(a, name) && (!name.ends_with(".py") || ++scripts <= 400) && a.settings(read_head(f, 1 << 16)); });
    }
    // What a build made under a folder, newest first: files with these endings.
    auto made = [&](const fs::path& under, std::initializer_list<std::string_view> ends, LabTarget& t) {
        i64 best = 0;
        std::vector<fs::path> look = {under};
        for (const fs::path& b : builds)
            if (b.parent_path() == under || b.string().starts_with(under.string() + "/")) look.push_back(b);
        for (const fs::path& dir : look) {
            std::error_code ec;
            fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
            for (size_t n = 0; !ec && it != end && n < 4000 && !stop.stop_requested(); it.increment(ec), ++n) {
                if (it.depth() > 3) it.disable_recursion_pending();
                if (!it->is_regular_file(ec)) continue;
                const std::string e = ext(it->path());
                for (const std::string_view want : ends)
                    if (e == want) {
                        const i64 t2 = file_stamp(it->path().string());
                        const u64 bytes = it->file_size(ec);
                        if (t2 > best) best = t2, t.image = it->path().string(), t.image_time = t2 / kSecondNs, t.image_bytes = e == ".hex" ? hex_data_bytes(it->path(), bytes) : bytes;
                    }
            }
        }
    };

    // A program built here by CMake.
    if (fs_kind((root / "CMakeLists.txt").string())) {
        const std::string cm = read_head(root / "CMakeLists.txt");
        if (cm.find("project.cmake") == std::string::npos) {  // (not an ESP-IDF project at the top)
            LabTarget t;
            t.kind = LabTarget::kHost;
            std::smatch m;
            std::string project = root.filename().string();
            const std::string exe = cmake_program(cm, &project);
            t.name = project;
            std::string langs = "C++";
            if (std::regex_search(cm, m, std::regex(R"(LANGUAGES\s+([A-Z ]+)\))"))) {
                langs.clear();
                std::string l = m[1];
                for (const char* word : {"CXX", "C", "HIP", "CUDA", "ASM"})
                    if ((" " + l + " ").find(std::string(" ") + word + " ") != std::string::npos)
                        langs += (langs.empty() ? "" : ", ") + std::string(std::string(word) == "CXX" ? "C++" : word);
            }
            t.file = (root / "src" / "main.cpp").string();
            if (!fs_kind(t.file)) t.file = (root / "CMakeLists.txt").string();
            std::string build_type = "\xE2\x80\x94", generator, compiler;
            // (The folder its build uses: the CMake configuration chosen, else
            // the one whose program was built last, else build/, else the
            // first; not whichever the folder listing gave first.)
            std::vector<fs::path> configured;
            for (const fs::path& b : builds)
                if (b.parent_path() == root && fs_kind((b / "CMakeCache.txt").string())) configured.push_back(b);
            const std::string active = cmake_active_build(root_s);
            auto rank = [&](const fs::path& b) -> std::pair<int, i64> {
                if (!active.empty() && fs::path(active).lexically_normal() == b.lexically_normal()) return {3, 0};
                if (!exe.empty() && fs_kind((b / exe).string())) return {2, file_stamp((b / exe).string())};
                return {b.filename() == "build" ? 1 : 0, 0};
            };
            std::ranges::stable_sort(configured, [&](const fs::path& a, const fs::path& b) { return rank(a) > rank(b); });
            for (const fs::path& b : configured) {
                const std::string cache = "\n" + read_head(b / "CMakeCache.txt", 1 << 20);
                build_type = cache_value(cache, "CMAKE_BUILD_TYPE");
                if (build_type.empty()) build_type = "default";
                generator = cache_value(cache, "CMAKE_GENERATOR");
                compiler = fs::path(cache_value(cache, "CMAKE_CXX_COMPILER")).filename().string();
                t.facts.push_back({"folder", rel_of(b, root) + "/"});
                if (!exe.empty() && fs_kind((b / exe).string())) {
                    t.image = (b / exe).string();
                    t.image_time = file_stamp(t.image) / kSecondNs;
                    std::error_code ec;
                    t.image_bytes = fs::file_size(b / exe, ec);
                }
                break;
            }
            t.sub = std::string(kThisMachine) + " \xC2\xB7 CMake" + (generator.empty() ? std::string() : " \xC2\xB7 " + generator) + " \xC2\xB7 " + build_type;
            if (!exe.empty()) t.facts.insert(t.facts.begin(), {"program", exe});
            if (!compiler.empty()) t.facts.push_back({"compiler", compiler + " \xC2\xB7 " + langs});
            out.push_back(std::move(t));
        }
    }

    // Microcontrollers: an STM32 (by its device header, or a CubeMX .ioc),
    // an ESP32 (by an ESP-IDF sdkconfig).
    std::map<std::string, LabTarget> stm;
    for (const fs::path& f : files) {
        const std::string e = ext(f);
        if (e != ".c" && e != ".h" && e != ".ioc" && e != ".cpp") continue;
        if (path_inside(f.string(), root_s).find("/esp") != std::string_view::npos) continue;  // (a folder of the project's, not one it is in)
        const std::string head = read_head(f, 8192);
        std::smatch m;
        std::string family;
        if (e == ".ioc" && std::regex_search(head, m, std::regex(R"(Mcu\.UserName=(STM32\w+))"))) family = m[1];
        else if (std::regex_search(head, m, std::regex(R"(#include\s*[<"]stm32(\w\w)xx\.h)"))) family = "STM32" + std::string(m[1]);
        if (family.empty()) continue;
        const std::string dir = rel_of(f.parent_path(), root);
        if (stm.contains(dir)) continue;
        LabTarget t;
        t.kind = LabTarget::kStm32;
        for (char& c : family) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        std::string chip = family, board;
        if (std::regex_search(head, m, std::regex(R"((Nucleo|NUCLEO|Discovery|DISCO)-([A-Za-z0-9]+))"))) board = std::string(m[1]) + "-" + std::string(m[2]);
        if (std::regex_search(head, m, std::regex(R"(\b[HFLGU][0-9][0-9][0-9]\b)"))) chip = "STM32" + std::string(m[0]);
        else if (std::regex_search(board, m, std::regex(R"([HFLGU][0-9][0-9][0-9])"))) chip = "STM32" + std::string(m[0]);
        if (chip.size() > 9) chip = chip.substr(0, 9);
        t.name = chip;
        const char core = chip.size() > 5 ? chip[5] : 'F';
        const std::string cpu = core == 'H' ? "Cortex-M7 \xC2\xB7 480 MHz" : core == 'G' ? "Cortex-M4 \xC2\xB7 170 MHz" : core == 'L' ? "Cortex-M4 \xC2\xB7 80 MHz" : "Cortex-M4 \xC2\xB7 168 MHz";
        t.sub = (board.empty() ? std::string() : board + " \xC2\xB7 ") + cpu;
        t.dir = dir;
        t.file = f.string();
        if (chip == "STM32H743") t.facts.push_back({"memory", "2 MB flash \xC2\xB7 1 MB RAM"});
        t.facts.push_back({"source", (dir.empty() ? std::string() : dir + "/") + f.filename().string()});
        made(f.parent_path(), {".elf", ".hex"}, t);
        t.tool = program_here("arm-none-eabi-gcc", arm_gcc_folders());
        if (!t.tool) t.missing = "arm-none-eabi-gcc";
        stm.emplace(dir, std::move(t));
    }
    // (No source said which: a chip the project's run configurations name, .blit/run.json's "chip".)
    if (const std::string run = stm.empty() ? read_head(root / ".blit" / "run.json", 1 << 16) : std::string(); !run.empty()) {
        std::smatch m;
        if (std::regex_search(run, m, std::regex(R"re("chip"\s*:\s*"(STM32[A-Za-z0-9]+)")re", std::regex::icase))) {
            LabTarget t;
            t.kind = LabTarget::kStm32;
            std::string chip = m[1];
            for (char& c : chip) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (chip.size() > 9) chip = chip.substr(0, 9);
            t.name = chip;
            const char core = chip.size() > 5 ? chip[5] : 'F';
            t.sub = core == 'H' ? "Cortex-M7 \xC2\xB7 480 MHz" : core == 'G' ? "Cortex-M4 \xC2\xB7 170 MHz" : core == 'L' ? "Cortex-M4 \xC2\xB7 80 MHz" : "Cortex-M4 \xC2\xB7 168 MHz";
            t.file = (root / ".blit" / "run.json").string();
            if (chip == "STM32H743") t.facts.push_back({"memory", "2 MB flash \xC2\xB7 1 MB RAM"});
            t.facts.push_back({"source", ".blit/run.json"});
            made(root, {".elf", ".hex"}, t);
            t.tool = program_here("arm-none-eabi-gcc", arm_gcc_folders());
            if (!t.tool) t.missing = "arm-none-eabi-gcc";
            stm.emplace("", std::move(t));
        }
    }
    for (auto& [dir, t] : stm) out.push_back(std::move(t));
    for (const fs::path& f : files) {
        if (f.filename() != "sdkconfig") continue;
        const std::string cfg = "\n" + read_head(f, 1 << 18);
        std::string target = cache_value(cfg, "CONFIG_IDF_TARGET");
        {
            const size_t at = cfg.find("\nCONFIG_IDF_TARGET=\"");
            if (at != std::string::npos) target = cfg.substr(at + 20, cfg.find('"', at + 20) - at - 20);
        }
        if (target.empty()) continue;
        LabTarget t;
        t.kind = LabTarget::kEsp32;
        std::string name = target;
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (name.size() > 5 && name.starts_with("ESP32")) name.insert(5, "-");
        t.name = name;
        std::string flash;
        const std::regex size(R"(CONFIG_ESPTOOLPY_FLASHSIZE_(\d+)MB=y)");
        std::smatch m;
        if (std::regex_search(cfg, m, size)) flash = std::string(m[1]) + " MB flash";
        const bool s3 = target == "esp32s3";
        t.sub = std::string(s3 ? "Xtensa LX7 \xC3\x97" "2 \xC2\xB7 240 MHz" : "ESP-IDF") + (flash.empty() ? "" : " \xC2\xB7 " + flash);
        t.dir = rel_of(f.parent_path(), root);
        const fs::path main_c = f.parent_path() / "main" / "main.c";
        t.file = fs_kind(main_c.string()) ? main_c.string() : f.string();
        t.facts.push_back({"source", t.dir + " \xC2\xB7 ESP-IDF"});
        if (cfg.find("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y") != std::string::npos) t.facts.push_back({"console", "USB-Serial/JTAG"});
        made(f.parent_path(), {".bin"}, t);
        t.tool = std::getenv("IDF_PATH") != nullptr || program_here("idf.py", std::array<std::string_view, 1>{"~/esp/esp-idf/tools"});
        if (!t.tool) t.missing = "ESP-IDF";
        out.push_back(std::move(t));
    }

    // An FPGA: its constraints (a .xdc: Vivado, a .pcf: yosys and nextpnr...), the HDL beside them.
    for (const fs::path& f : files) {
        const FpgaKind* const kind = fpga_kind(ext(f));
        if (!kind) continue;
        LabTarget t;
        t.kind = LabTarget::kFpga;
        const std::string xdc = read_head(f, 1 << 18);
        t.board = fpga_board_in(f.stem().string(), xdc);
        const std::string part = t.board ? t.board->part : "";
        t.name = t.board ? t.board->name : f.stem().string();
        if (const size_t size = t.name.rfind('-'); t.board && size != std::string::npos && std::ranges::count(fpga_boards(), t.board->file, &FpgaBoard::file) > 1) t.name.resize(size);  // ("Arty A7-35T": the constraints are the same for each size)
        // (openXC7's flow, which builds a .xdc's design with the others' tools, writes what it routed beside the bitstream.)
        std::string make;
        const bool open = kind->ext == ".xdc" ? fs_read((fs::path(root) / "Makefile").string(), &make, 1u << 18) && make.find("nextpnr-xilinx") != std::string::npos : kind->ext != ".qsf";
        const std::string family = kind->ext != ".xdc" ? std::string(kind->family) : t.board && t.board->zynq() ? "Zynq-7000" : part.starts_with("xc7s") ? "Spartan-7" : "Artix-7";
        t.sub = family + (part.empty() ? std::string() : " \xC2\xB7 " + part) + " \xC2\xB7 " + (open ? std::string("yosys, nextpnr") : std::string(kind->tools));
        for (const PinSetting& s : pins_read(f.string(), xdc))
            if (s.prop == "pin") t.pins[s.name] = s.value;
        std::string clocks;
        for (const PinClock& k : pins_clocks(xdc)) {
            char mhz[48] = "";
            if (k.period > 0) std::snprintf(mhz, sizeof mhz, " %.1f MHz", 1000.0 / k.period);
            clocks += (clocks.empty() ? "" : ", ") + k.name + mhz;
        }
        // The design's top: the module (not a test bench's) whose ports the constraints name.
        std::string top, top_file;
        std::set<std::string> ports;
        for (const auto& [port, _] : t.pins) ports.insert(port.substr(0, port.find('[')));
        std::vector<std::pair<std::string, std::string>> naming;  // (the sources that have one of those names)
        int sources = 0;
        for (const fs::path& h : files) {
            const std::string e = ext(h);
            if (stop.stop_requested()) return out;
            if (e != ".sv" && e != ".v" && e != ".vhd" && e != ".vhdl") continue;
            ++sources;
            const std::string name = h.filename().string();
            if (name.find("_tb") != std::string::npos || name.starts_with("tb_") || h.parent_path().filename() == "tb") continue;
            std::string text = read_head(h, 1 << 16);
            const std::string low = e.starts_with(".vh") ? str_lower(text) : std::string();
            if (std::ranges::any_of(ports, [&](const std::string& p) { return low.empty() ? text.find(p) != std::string::npos : low.find(str_lower(p)) != std::string::npos; })) naming.emplace_back(h.string(), text);
            static const std::regex kUnit(R"(\b(?:module|entity)\s+(\w+))", std::regex::icase);
            std::smatch m;
            if (top.empty() && std::regex_search(text, m, kUnit)) top = m[1], top_file = h.string();  // (the first of all, where the constraints name none's ports)
        }
        const HdlIndex design = hdl_index(naming);
        if (const HdlModule* most = hdl_module_with_ports(design, ports)) top = most->name, top_file = most->at.file;
        t.file = top_file.empty() ? f.string() : top_file;
        t.names = {f.string()};
        t.facts.push_back({"top", (top.empty() ? std::string("\xE2\x80\x94") : top) + " \xC2\xB7 " + std::to_string(t.pins.size()) + " pins placed"});
        if (!clocks.empty()) t.facts.push_back({"clock", clocks});
        t.facts.push_back({"sources", std::to_string(sources) + " HDL files"});
        made(root, {kind->bitstream}, t);
        // (The maker's tool, or yosys, builds; openFPGALoader loads a bitstream made elsewhere.)
        const std::string maker = open ? "yosys" : std::string(kind->tools);
        const bool can_build = open ? program_here("yosys") : kind->ext == ".qsf" ? program_here("quartus_sh") : program_here("vivado") || !vivado_installed("").empty();
        const bool loader = program_here("openFPGALoader");
        t.tool = can_build || loader;
        t.facts.push_back({"tools", can_build ? maker + (loader ? " \xC2\xB7 openFPGALoader" : "") : loader ? "openFPGALoader \xC2\xB7 no " + maker + " here" : "none here"});
        if (!t.tool) t.missing = maker;
        out.push_back(std::move(t));
        break;
    }

    // GPU kernels (HIP, CUDA).
    {
        LabTarget t;
        t.kind = LabTarget::kGpu;
        int hip = 0, cuda = 0;
        const std::regex kernel(R"(__global__\s+(?:void\s+)?(?:(?:__launch_bounds__\s*\([^)]*\)|__attribute__\s*\(\([^)]*\)\))\s*)*(?:void\s+)?(?!__attribute__\b)(\w+)\s*\()");
        for (const fs::path& f : files) {
            const std::string e = ext(f);
            if (e != ".hip" && e != ".cu") continue;
            (e == ".hip" ? hip : cuda)++;
            if (t.file.empty()) t.file = f.string(), t.dir = rel_of(f.parent_path(), root);
            const std::string text = read_head(f, 1 << 16);
            for (auto it = std::sregex_iterator(text.begin(), text.end(), kernel); it != std::sregex_iterator(); ++it) t.names.push_back((*it)[1]);
        }
        if (hip + cuda > 0) {
            t.name = hip ? "HIP kernels" : "CUDA kernels";
            const bool rocm = hip ? !rocm_root("").empty() || program_here("hipcc") : program_here("nvcc");
            std::string there;  // (a machine connected that has it)
            if (!rocm)
                for (const std::string& h : hosts)
                    if (!Engine::which(h, hip ? "hipcc" : "nvcc").empty()) {
                        there = h;
                        break;
                    }
            t.sub = std::string(hip ? "AMD ROCm" : "NVIDIA CUDA") + " \xC2\xB7 " + std::to_string(t.names.size()) + (t.names.size() == 1 ? " kernel" : " kernels");
            std::string list;
            for (const std::string& n : t.names) list += (list.empty() ? "" : ", ") + n;
            t.facts.push_back({"kernels", list.empty() ? std::string("\xE2\x80\x94") : list});
            t.facts.push_back({"device", rocm ? std::string(hip ? "ROCm on this machine" : "CUDA on this machine") : !there.empty() ? "on " + there : std::string(hip ? "no ROCm here or on a machine connected" : "no CUDA here or on a machine connected")});
            t.host = rocm ? "here" : there;
            t.tool = !t.host.empty();
            if (!t.tool) t.missing = hip ? "ROCm" : "CUDA";
            out.push_back(std::move(t));
        }
    }
    return out;
}


// What a target's button does: its words, and the command it runs.
struct LabAction {
    const char* label;
    char key;
    std::string command;
};

// A USB device a target is reached through: its vendor's id, its product's
// (0: any) and what its product's or maker's name says ("": nothing asked).
struct UsbMatch {
    u16 vid, pid;
    std::string_view says;
};

// A kind of target, each once, here: a new one is a row, and lab_scan finds it.
struct TargetKind {
    LabTarget::Kind kind;
    UiIcon icon;
    u32 needs;  // which commands a project that has one is offered (App::CommandNeed)
    std::vector<std::string_view> files;  // a file of these open says the project has one
    bool owns = false;                    // (and they are its own, in whatever folder)
    std::vector<UsbMatch> usb;            // the devices it is reached through (none: it is on no USB)
    std::vector<LabAction> actions;       // the buttons on its card: the most used, a key each
    std::vector<std::pair<const char*, const char*>> menu;  // its card's menu: everything that can be done with it
    LabAction setup = {"Look for targets again", 's', "Look for targets again"};  // the one action of one not set up ("\x04" + a program: blit offers to install it; else a command)
    bool tool = false;  // it is used with a program of its own (LabTarget::tool)
};

const TargetKind& kind_of(LabTarget::Kind k) {
    static const std::vector<TargetKind> kKinds = {
        {.kind = LabTarget::kHost,
         .icon = UiIcon::kMonitor,
         .needs = 0,
         .files = {},
         .owns = false,
         .usb = {},
         .actions = {{"Build", 'b', "Build the project"}, {"Debug", 'd', "Start or continue debugging"}, {"Test", 't', "Run the tests"}, {"Profile", 'p', "Show Profile"}},
         .menu = {{"Build", "Build the project"}, {"Stop the build", "Stop the build"}, {"Debug", "Start or continue debugging"}, {"Run the tests", "Run the tests"},
                {"Profile", "Record a profile of the Profile tab's program"}, {"Count events (perf stat)", "Count the Profile tab's program's events (perf stat)"},
                {"Choose the CMake configuration\xE2\x80\xA6", "Choose the CMake configuration\xE2\x80\xA6"}, {"Edit the run configurations", "Edit the run configurations"}},
         .tool = false},
        {.kind = LabTarget::kStm32,
         .icon = UiIcon::kChip,
         .needs = App::kNeedStm | App::kNeedMcu,
         .files = {".ioc", ".elf", ".hex"},
         .owns = false,
         .usb = {{0x0483, 0, ""}, {0x1366, 0, ""}, {0, 0, "cmsis-dap"}},
         .actions = {{"Build", 'b', "Build the project"}, {"Flash", 'f', "Flash the board"}, {"Debug", 'd', "Start or continue debugging"}, {"Monitor", 'm', "Open the board's serial monitor"}},
         .menu = {{"Build", "Build the project"}, {"Flash", "Flash the board"}, {"Flash anyway", "Flash anyway"}, {"Debug", "Start or continue debugging"},
                {"Attach to the running board", "Attach to the running board"}, {"Serial monitor", "Open the board's serial monitor"}, {"RTT", "Open the board's RTT"},
                {"Peripherals", "Show the peripherals"}, {"Fault report", "Show the fault report"}, {"Where the bytes are", "Show where the bytes are"},
                {"Choose the probe\xE2\x80\xA6", "Choose the probe\xE2\x80\xA6"}},
         .setup = {"Install the Arm toolchain", 's', "\x04" "arm-none-eabi-gcc"},
         .tool = true},
        {.kind = LabTarget::kEsp32,
         .icon = UiIcon::kChip,
         .needs = App::kNeedEsp | App::kNeedMcu,
         .files = {},
         .owns = false,
         .usb = {{0x303a, 0, ""}, {0x10c4, 0, ""}, {0x1a86, 0, ""}},
         .actions = {{"Build", 'b', "Build the project"}, {"Flash", 'f', "Flash the board"}, {"Monitor", 'm', "Open the board's serial monitor"}, {"Config", 'c', "Configure the project (Kconfig)"}},
         .menu = {{"Build", "Build the project"}, {"Flash", "Flash the board"}, {"Serial monitor", "Open the board's serial monitor"}, {"Configure (Kconfig)", "Configure the project (Kconfig)"},
                {"Where the bytes are", "Show where the bytes are"}, {"Choose the probe\xE2\x80\xA6", "Choose the probe\xE2\x80\xA6"}},
         .setup = {"Use a machine with ESP-IDF\xE2\x80\xA6", 's', "Connect to a server\xE2\x80\xA6"},
         .tool = true},
        {.kind = LabTarget::kFpga,
         .icon = UiIcon::kCube,
         .needs = App::kNeedFpga | App::kNeedHdl | App::kNeedHls | App::kNeedHlsRun | App::kNeedChip,
         .files = {".xdc", ".pcf", ".lpf", ".cst", ".qsf", ".sv", ".v", ".vhd", ".vhdl", ".bit", ".fs", ".sof"},
         .owns = true,
         .usb = {{0x0403, 0, "digilent"}, {0x0403, 0x6010, ""}},
         .actions = {{"Build", 'b', "Build the project"}, {"Program", 'p', "Program the FPGA (SRAM)"}, {"Timing", 't', "Show the timing paths"}, {"Pins", 'i', "Show the pins"}},
         .menu = {{"Synthesize & implement", "Build the project"}, {"Program (SRAM)", "Program the FPGA (SRAM)"}, {"Program the flash", "Program the FPGA's flash"},
                {"Timing paths", "Show the timing paths"}, {"Pins", "Show the pins"}, {"ILA", "Show the ILA"}, {"Last run's waves", "Open the last run's waves"},
                {"Run results", "Show the run's results"}, {"Tcl console\xE2\x80\xA6", "Open the Tcl console\xE2\x80\xA6"}},
         .setup = {"Install openFPGALoader", 's', "\x04" "openFPGALoader"},
         .tool = true},
        {.kind = LabTarget::kGpu,
         .icon = UiIcon::kGpu,
         .needs = App::kNeedGpu | App::kNeedGpuCode,
         .files = {".hip", ".cu"},
         .owns = false,
         .usb = {},
         .actions = {{"ISA", 'i', "Show a program's GPU code (ISA)\xE2\x80\xA6"}, {"Profile", 'p', "Show Profile"}, {"Remote", 'r', "Connect to a server\xE2\x80\xA6"}},
         .menu = {{"Kernel ISA\xE2\x80\xA6", "Show a program's GPU code (ISA)\xE2\x80\xA6"}, {"Profile", "Show Profile"}, {"Connect to a server\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6"}},
         .setup = {"Use a machine with ROCm\xE2\x80\xA6", 's', "Connect to a server\xE2\x80\xA6"},
         .tool = true},
        {.kind = LabTarget::kRemote,
         .icon = UiIcon::kServer,
         .needs = 0,
         .files = {},
         .owns = false,
         .usb = {},
         .actions = {{"Connect", 'c', "Connect to a server\xE2\x80\xA6"}, {"Machine", 'm', "Show the machine"}, {"Terminal", 't', "New terminal"}},
         .menu = {{"Connect", "Connect to a server\xE2\x80\xA6"}, {"Machine", "Show the machine"}, {"New terminal", "New terminal"}, {"Remote log", "Show the remote log"}},
         .tool = false},
        {.kind = LabTarget::kAdd,
         .icon = UiIcon::kServer,
         .needs = 0,
         .files = {},
         .owns = false,
         .usb = {},
         .actions = {{"Connect a machine\xE2\x80\xA6", 'c', "Connect to a server\xE2\x80\xA6"}},
         .menu = {{"Connect a machine\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6"}},
         .tool = false},
    };
    return *std::ranges::find(kKinds, k, &TargetKind::kind);
}

// Whether a kind is a board's, reached over USB.
bool on_usb(LabTarget::Kind k) { return !kind_of(k).usb.empty(); }

// A USB device a target of this kind is reached through.
const UsbDevice* probe_for(const std::vector<UsbDevice>& usb, LabTarget::Kind k) {
    for (const UsbDevice& d : usb) {
        const std::string says = str_lower(d.product + " " + d.manufacturer);
        for (const UsbMatch& m : kind_of(k).usb)
            if ((!m.vid || d.vid == m.vid) && (!m.pid || d.pid == m.pid) && says.find(m.says) != std::string::npos) return &d;
    }
    return nullptr;
}

// Whether a probe is a chip's boot ROM: nothing to debug through.
bool boot_rom(const UsbDevice* d) {
    const ProbeKind* k = d ? probe_kind(*d) : nullptr;
    return k && k->role == ProbeRole::kBoot;
}

std::string probe_name(const UsbDevice& d) {
    std::string n = d.product.empty() ? d.manufacturer : d.product;
    if (const ProbeKind* k = probe_kind(d); k && d.vid == 0x0483) n = k->name;  // (ST's own names for them: "STM32 STLink")
    if (!d.serial.empty()) n += " \xC2\xB7 SN " + d.serial.substr(0, std::min<size_t>(8, d.serial.size()));
    return n;
}

// Whether a target can be used here: what it needs is on this machine (or
// one connected), or its board is plugged in.
bool usable(const LabTarget& t, const std::vector<UsbDevice>& usb) { return t.tool || !kind_of(t.kind).tool || probe_for(usb, t.kind); }

// The one action of a target that is not set up.
LabAction setup_of(const LabTarget& t) {
    LabAction a = kind_of(t.kind).setup;
    if (t.missing == "CUDA") a.label = "Use a machine with CUDA\xE2\x80\xA6";
    return a;
}

// What a card's action runs: a machine's Connect goes to that machine
// ("\x07" and its host: App::lab_run), not to the list of them.
std::string command_on(const LabTarget& t, const std::string& command) {
    return t.kind == LabTarget::kRemote && command == "Connect to a server\xE2\x80\xA6" ? "\x07" + t.host : command;
}

// A card's buttons: its kind's, or, not set up, the one that sets it up.
std::vector<LabAction> card_actions(const std::vector<LabTarget>& targets, const std::vector<UsbDevice>& usb, size_t i) {
    if (i >= targets.size()) return {};
    const LabTarget& t = targets[i];
    if (!usable(t, usb)) return {setup_of(t)};
    std::vector<LabAction> out = kind_of(t.kind).actions;
    for (LabAction& a : out) a.command = command_on(t, a.command);
    // (Its board plugged in, its toolchain not here: setting that up comes
    // first, in Build's place; a board reached through its boot ROM alone
    // has no debugger, so no Debug.)
    if (!t.tool && !out.empty() && out.front().key == 'b') out.front() = setup_of(t);
    if (boot_rom(probe_for(usb, t.kind)))
        std::erase_if(out, [](const LabAction& a) { return a.key == 'd'; });
    return out;
}

// The colours the Inspector's and the cards' words are in.
enum Tint : u8 { kTText, kTMuted, kTAccent, kTGreen, kTRed, kTAmber, kTFaint };

// One line of the Inspector: a heading (a, and c at its right), a fact (a
// the key, b its value), words (a), or an HDL port (a its direction's
// arrow, b its name, d its width, c the pin at the right); a symbol's
// title (a its name, c its kind as a badge), a line of code (a, in the
// code font, on a well; c "first", "last" or "only" where the well's
// corners round), a fact whose value is a place (a the key, b the place
// as shown, d the path and line to go to), a fact in the code font (kKvCode).
struct ILine {
    // (kItem: a place in a list (a caller, a base class), its name in the
    // code font in a, where it is in b, the file to go to in d.)
    // (kLayRow: a row of a record's layout, its offset in a, field in b,
    // type in c, size in d; kBar: the record's bytes, each field's share in segs.)
    // (kMeter: a share as a bar, its label in a, the words at its right in b,
    // its colour tb; segs[0] the lighter share behind, segs[1] the share.)
    enum Kind : u8 { kHead, kKv, kText, kPort, kTitle, kCode, kLink, kKvCode, kItem, kLayRow, kBar, kMeter } kind = kText;
    std::string a, b, c, d;
    Tint ta = kTText, tb = kTText, tc = kTMuted;
    bool bold = false;
    u64 line = 0, col = 0;  // (kLink, kItem: where in d to go, from 1)
    bool utf16 = false;     // (col as a language server that counts UTF-16 units gave it)
    // (kCode, kKvCode: its code's colours as the editor has them, each run's end in bytes; none: one colour.)
    std::vector<std::pair<u32, std::array<float, 4>>> runs = {};
    // (kBar: each stretch's start and end, as shares of the record, and what
    // it is: 0 or 1 a field (taking turns), 2 padding, 3 the one at the cursor.)
    std::vector<std::array<float, 3>> segs = {};
};

// A program's symbols, read for the Inspector (App::inspector_bin_ask).
struct BinSym {
    std::string raw, nice;  // as the table has it, and demangled
    u64 value = 0, size = 0;
    u8 type = 0, bind = 0;  // (ElfSymbol's)
    std::string section, file;
};
struct BinTable {
    std::string path, machine, why;
    std::vector<BinSym> syms;
    std::unordered_map<std::string, std::vector<u32>> by_last;  // the last part of each one's name (symbol_last_name): which they are
};

// The compiler's remarks by what the Inspector looks for in them: which are
// of each function (its name's last part), in each file (its name without
// its folder), and of a call to each function that was or was not inlined;
// and each one's problem's code, "pass/name".
struct RemarkIndex {
    std::unordered_map<std::string, std::vector<u32>> function, file, callee;
    std::set<std::string> codes;
    static const std::vector<u32>& of(const std::unordered_map<std::string, std::vector<u32>>& by, const std::string& name) {
        static const std::vector<u32> none;
        const auto it = by.find(name);
        return it == by.end() ? none : it->second;
    }
};
RemarkIndex remarks_index(const std::vector<std::pair<std::string, Remark>>& all) {
    RemarkIndex ix;
    std::unordered_map<std::string, std::string> last;  // (many remarks are of one function)
    auto last_of = [&](const std::string& name) -> const std::string& {
        const auto [it, fresh] = last.try_emplace(name);
        if (fresh) it->second = symbol_last_name(name);
        return it->second;
    };
    for (u32 k = 0; k < all.size(); ++k) {
        const Remark& r = all[k].second;
        if (!r.function.empty()) ix.function[last_of(r.function)].push_back(k);
        if (!r.file.empty()) ix.file[std::string(path_base(r.file))].push_back(k);
        ix.codes.insert(r.pass + "/" + r.name);
        // ("'Body::step(double)' inlined into 'main' ...", "'step()' will not be inlined into ...";
        // some of Clang's versions write no quotes.)
        const std::string_view said = r.message;
        const size_t into = r.pass == "inline" ? said.find("inlined into") : std::string_view::npos;
        if (into == std::string_view::npos) continue;
        std::string_view name = said.substr(0, into);
        if (name.starts_with('\'')) name = name.substr(1, name.find('\'', 1) - 1);
        else name = name.substr(0, std::min(name.find(" will not be "), name.find(" not ")));
        ix.callee[last_of(std::string(str_trim(name)))].push_back(k);
    }
    return ix;
}

}  // namespace

// What a folder looked through has.
struct App::LabFound {
    std::string root;
    LabSeen seen;
    std::vector<LabTarget> targets;
};

struct App::LabUi {
    bool looking = false;  // (a folder is being looked through)
    std::string root = "\x01";  // the folder the targets were looked for in (another machine's too, though it is not looked through)
    bool scanning = false, scanned = false;
    LabSeen seen;          // what else the folder has
    std::string hls_told;  // the HLS project told clangd cannot read ap_int.h without a .clangd (once)
    std::vector<LabTarget> targets;
    u64 gen = 1;  // counts up when the targets or what they show change
    // The USB devices: looked at every few seconds while a board target is known.
    std::vector<UsbDevice> usb;
    bool usb_busy = false, usb_known = false;
    u64 usb_ns = 0;
    // The last build: whether it went, and when it ended.
    bool was_live = false;
    u64 seen_overs = 0;
    i64 built_at = 0;
    bool built_failed = false;
    u32 failed_errors = 0;
    size_t sel = 0;  // the card picked (and the toolbar's target)
    bool board_looked = false;  // (whether the run configuration's board has been picked for it, once its configurations are read)
    // The cards' and the Inspector's places that a click does something at.
    struct Spot {
        int x0, y0, x1, y1;
        size_t card;
        std::string command;  // "" the card itself; "\x01" its menu; "\x02" the Inspector's hide
        std::string says;     // (the tests': the words drawn there)
    };
    std::vector<Spot> spots;
    // One of a list that scrolls, cut to the rows on show (`top` to
    // `bottom`): what is scrolled under a heading takes no click there.
    void spot(Spot s, int top, int bottom) {
        s.y0 = std::max(s.y0, top), s.y1 = std::min(s.y1, bottom);
        if (s.y0 < s.y1) spots.push_back(std::move(s));
    }
    int hover = -1;
    int scroll = 0, content = 0, room = 0;  // (the cards: scrolled by, their height, the room for them, px)
    bool reveal = false;                    // (the card picked is to be brought into view)
    // The Inspector.
    bool inspector = false;
    u64 insp_key = 0;
    std::vector<ILine> lines;
    u64 word_doc = 0, word_off = ~0ull, word_ns = 0, asked_off = ~0ull;
    u64 text_pane = 0;  // (the split with text last in front)
    std::string word;
    Lsp::Inspected insp;  // what the language servers said of the word at the cursor (insp.offset: where; ~0 nothing yet)
    // The symbol's layout in memory (Clang's, App::struct_layout_ask): asked
    // once for each text and name, and what came back.
    int insp_scroll = 0, insp_content = 0, insp_room = 0;
    u64 insp_key_shown = ~0ull;  // (the Inspector's text: scrolled by, its height, the room for it, px)
    std::string layout_key, layout_why;
    bool layout_busy = false;
    // (The one to ask for next: not before layout_due, a while after the
    // last edit, so that typing does not run Clang at each letter.)
    std::string layout_want;
    u64 layout_due = 0, layout_doc = 0, layout_rev = 0;
    bool layout_waits() const { return inspector && !layout_busy && !layout_want.empty() && layout_want != layout_key; }
    std::vector<RecordLayout> layouts;
    u64 hover_gen = 0;
    // The Inspector's other sections' (App::inspector_symbol_more): what
    // came back from the debugger, the program, the project; more_gen
    // counts up as each does.
    u64 more_gen = 0;
    std::string live_key, live_value, live_type, live_addr, live_size, live_why;  // (the word and the stop it was asked at; why it could not be)
    bool live_retry = false;
    struct Seen {
        u64 gen = ~0ull;
        std::string value, before;  // (at the latest stop it was asked at, and at the one before)
        bool known = false;
    };
    std::map<std::string, Seen> live_seen;
    std::string periph_key;
    std::vector<std::string> periph_lines;
    // (The SVD the run configuration names, read while no board is debugged: App::inspector_svd.)
    BoardSvd svd_of;
    u64 svd_packs = 0;
    std::string svd_path;  // (the file it was, "" for none found)
    i64 svd_time = 0;
    bool svd_busy = false;
    std::shared_ptr<const Svd> svd;
    App::CompileFacts ctx;
    std::string ctx_db;  // (the compile_commands.json it is from, "" none there, and when that was written)
    i64 ctx_time = 0;
    std::string bin_path;
    i64 bin_time = 0;
    bool bin_busy = false;
    std::shared_ptr<const BinTable> bin;
    std::string deps_root;
    u64 deps_git = ~0ull, deps_ns = 0;  // (deps_ns 0: to be read again)
    u64 deps_doc = 0, deps_rev = 0;     // (the file in front as last seen on disk: saved since, its imports are read again)
    bool deps_busy = false;
    std::shared_ptr<const std::vector<ArchDep>> deps;
    std::string eco_path, eco_title;
    // (The constraint file in front, read as it stands: its pins, and the board it is for.)
    u64 xdc_doc = 0, xdc_rev = ~0ull;
    const FpgaBoard* xdc_board = nullptr;
    std::map<std::string, std::string> xdc_pins;
    std::vector<PinSetting> xdc_set;
    std::vector<std::pair<std::string, std::string>> eco_rows;
    // (The optimiser's remarks, as last loaded: App::remarks_kept_, indexed once.)
    std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> remarks;
    RemarkIndex remark_index;
    // What happens: a build's end, the debugger's stop.
    u64 ev_overs = 0;
    bool ev_stopped = false, by_stop = false;
    bool saved_open = false;
    u32 saved_tab = 0;
};

namespace {
// A kind of target's colour, one of the theme's hues (as the toolbar's chooser has them).
template <class C>
const float* kind_ink(const C& c, LabTarget::Kind k) {
    switch (k) {
        case LabTarget::kHost: return c.blue;
        case LabTarget::kStm32: return c.amber;
        case LabTarget::kEsp32: return c.green;
        case LabTarget::kFpga: return c.purple;
        case LabTarget::kGpu: return c.red;
        default: return c.key;
    }
}

template <class C>
const float* tint(const C& c, Tint t) {
    switch (t) {
        case kTMuted: return c.muted;
        case kTAccent: return c.accent;
        case kTGreen: return c.green;
        case kTRed: return c.red;
        case kTAmber: return c.amber;
        case kTFaint: return c.faint;
        default: return c.text;
    }
}
}  // namespace

// ---------------------------------------------------------------- the model

void App::lab_ensure() {
    if (!lab_) lab_ = std::make_shared<LabUi>();
}

void App::lab_rescan() {
    lab_ensure();
    if (lab_->scanning) return;  // (one already under way finds it)
    lab_->root = "\x01";
    dirty_ = true;
}

// Each frame: the targets looked for again when the folder worked in
// changes, the last build watched.
void App::lab_follow() {
    lab_ensure();
    LabUi& u = *lab_;
    // (A run configuration that flashes and debugs a board: that board's
    // card picked, not this machine's, once the configurations are read;
    // once, so that picking this machine after stays.)
    if (u.scanned && !u.board_looked && u.sel == 0)
        if (const BuildTask* rc = run_config()) {
            u.board_looked = true;
            if (rc->board.set)
                for (size_t i = 0; i < u.targets.size(); ++i)
                    if (kind_of(u.targets[i].kind).needs & kNeedMcu) {
                        u.sel = i, u.reveal = true, ++u.gen, dirty_ = true;
                        break;
                    }
        }
    // (The folder worked in; with none chosen yet, the project of the file in
    // front, as the toolbar names it; with no file, none. A new file with no
    // name yet in front keeps the project there was: nothing looked for again.)
    const std::string* root = panel_root();
    const bool unnamed = pane_ && pane_->doc && pane_->doc->ed.path.empty();
    std::string want = root ? *root : pane_ && pane_->doc && !unnamed ? default_workdir() : unnamed && u.root != "\x01" ? u.root : std::string();
    if (want != u.root) {
        const bool same = u.root == "\x01";
        u.root = want;
        if (!same) u.sel = 0, u.scroll = 0, u.targets.clear(), u.scanned = false, u.built_at = 0, u.built_failed = false, u.failed_errors = 0;  // (another folder: nothing known of it yet, nor built)
        ++u.gen;
        u.scanning = true;
        if (!u.looking) lab_look();  // (else once that one is done: lab_looked)
    }
    const bool live = build_live();
    if (const u64 overs = builds().build_overs(); std::exchange(u.seen_overs, overs) != overs && !live) {  // a run ended (also one too quick to be seen going): when, and how
        u.built_at = static_cast<i64>(std::time(nullptr));
        u.built_failed = builds().build_failed() != 0 || build_counts_.errors > 0;
        ++u.gen;
    }
    if (live != u.was_live) ++u.gen;
    u.was_live = live;
}

// The Targets tab's folder looked through on a worker, one at a time: a
// folder changed again meanwhile waits its turn, and one changed past before
// its turn is never looked through.
void App::lab_look() {
    LabUi& u = *lab_;
    u.looking = true;
    std::vector<std::string> hosts;  // (the machines connected: a GPU target's kernels may run there)
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->state() == Remote::kReady) hosts.push_back(r->host());
    cpp_job([root = u.root, hosts = std::move(hosts)](const std::stop_token& stop) -> std::function<void(App&)> {
        const auto found = std::make_shared<LabFound>();
        found->root = root;
        if (!root.empty() && !is_remote(root)) found->targets = lab_scan(root, &found->seen, hosts, stop);
        return [found](App& app) { app.lab_looked(*found); };
    });
}

void App::lab_looked(LabFound& found) {
    LabUi& u = *lab_;
    u.looking = false;
    if (found.root != u.root) return lab_look();  // (another folder wanted since: this one's targets are stale)
    const std::string was = u.sel < u.targets.size() ? u.targets[u.sel].name : std::string();
    u.targets = std::move(found.targets);
    u.seen = found.seen;
    // (An HLS project with no .clangd: clangd finds no ap_int.h and
    // marks every HLS type an error. Offered once a folder.)
    if (u.seen.hls && u.hls_told != u.root && !is_remote(u.root) && fs_kind(u.root + "/.clangd") == 0) {
        u.hls_told = u.root;
        notify_act("clangd cannot find Vitis HLS's headers (ap_int.h) here: a .clangd points it at them", 0, "Write .clangd", [this] { hls().clangd(); });
    }
    // This machine is always one, if the project builds nothing for it yet.
    if (std::ranges::none_of(u.targets, [](const LabTarget& t) { return t.kind == LabTarget::kHost; })) {
        LabTarget t;
        t.kind = LabTarget::kHost;
        std::string dir = u.root;
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        t.name = u.root.empty() ? std::string("No project") : dir.substr(dir.find_last_of('/') + 1);
        std::string host, there;
        t.sub = split_remote(u.root, &host, &there) ? host : std::string(kThisMachine);
        t.found = false;
        u.targets.insert(u.targets.begin(), std::move(t));
    }
    // The machines it runs on: those named in the settings, and those connected.
    std::vector<std::string> hosts;
    for (const auto& [name, h] : cfg_.remote_hosts) hosts.push_back(name);
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (std::ranges::find(hosts, r->host()) == hosts.end()) hosts.push_back(r->host());
    for (const std::string& h : hosts) {
        LabTarget t;
        t.kind = LabTarget::kRemote;
        t.name = hop_label(h);
        t.host = h;
        t.sub = std::string(hop_what(h)) + " \xC2\xB7 " + (!hop_host(h) ? "remote machine" : hop_machine(h).empty() ? std::string(kThisMachine) : "on " + hop_label(hop_machine(h)));
        u.targets.push_back(std::move(t));
    }
    u.scanning = false;
    u.scanned = true;
    u.sel = 0;
    u.board_looked = false;
    for (size_t i = 0; i < u.targets.size(); ++i)
        if (u.targets[i].name == was) u.sel = i, u.board_looked = true;
    ++u.gen;
    dirty_ = true;
}

// The USB devices, as just listed: nothing is drawn again for the same as before.
void App::lab_usb(std::vector<UsbDevice> found) {
    LabUi& u = *lab_;
    u.usb_busy = false;
    const auto same = [](const UsbDevice& a, const UsbDevice& b) {
        return a.vid == b.vid && a.pid == b.pid && a.cls == b.cls && a.location == b.location && a.serial == b.serial && a.product == b.product &&
               a.manufacturer == b.manufacturer && a.interfaces == b.interfaces &&
               std::ranges::equal(a.ports, b.ports, [](const UsbPort& x, const UsbPort& y) { return x.path == y.path && x.iface == y.iface && x.name == y.name; });
    };
    if (std::exchange(u.usb_known, true) && std::ranges::equal(u.usb, found, same)) return;
    u.usb = std::move(found);
    ++u.gen;
    dirty_ = true;
}

bool App::lab_hdl() const { return lab_ && (lab_->seen.hdl || lab_->seen.hls); }

bool App::lab_has(int kind) const {
    if (!lab_) return false;
    return std::ranges::any_of(lab_->targets, [&](const LabTarget& t) { return t.kind == kind; });
}

bool App::lab_ready(int kind) const {
    if (!lab_) return false;
    return std::ranges::any_of(lab_->targets, [&](const LabTarget& t) { return t.kind == kind && usable(t, lab_->usb); });
}


bool App::lab_run(const std::string& command) {
    if (command.starts_with("\x04")) {
        installs().offer(command.substr(1), "");
        return true;
    }
    if (command.starts_with("\x07")) {
        remote().machine_go(command.substr(1));
        return true;
    }
    return command_by_title(command);
}

bool App::lab_scanned() const { return lab_ && lab_->scanned; }
bool App::lab_busy() const { return lab_ && lab_->scanning; }

bool App::lab_built_ok() const { return lab_ && lab_->built_at && !lab_->built_failed && !build_live(); }

// Whether the USB devices are worth looking at: a target the project has
// is reached through one.
bool App::lab_watch_usb() const {
    if (!lab_) return false;
    for (const LabTarget& t : lab_->targets)
        if (on_usb(t.kind)) return true;
    return false;
}

// Whether the servers can be asked about the symbol the cursor rests on:
// its document in front, and followed by one that answers such questions.
// lab_wait_ms waits only for what lab_tick would then do.
bool App::lab_can_ask() {
    const LabUi& u = *lab_;
    return u.inspector && u.asked_off == ~0ull && u.word_ns && u.word_off != ~0ull && pane_->doc->id == u.word_doc && lsp_ && lsp().followed() == pane_->doc &&
           (lsp_->can_hover() || lsp_->can_define() || lsp_->can_references());
}

int App::lab_wait_ms() {
    if (!lab_) return -1;
    const LabUi& u = *lab_;
    int ms = -1;
    if (u.layout_waits()) {
        const u64 now = now_ns();
        ms = now >= u.layout_due ? 0 : static_cast<int>((u.layout_due - now) / 1'000'000) + 1;
    }
    if (lab_can_ask()) {
        const u64 due = u.word_ns + 350'000'000ull, now = now_ns();
        const int m = now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
        if (ms < 0 || m < ms) ms = m;
    }
    if (lab_watch_usb() && !u.usb_busy && on_screen()) {  // (not while the window cannot be seen: looked at again as it can)
        const u64 due = u.usb_ns + 5'000'000'000ull, now = now_ns();
        const int m = now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
        if (ms < 0 || m < ms) ms = m;
    }
    return ms;
}

void App::lab_tick() {
    if (!lab_) return;
    LabUi& u = *lab_;
    const u64 now = now_ns();
    if (lab_watch_usb() && !u.usb_busy && on_screen() && now >= u.usb_ns + 5'000'000'000ull) {
        u.usb_busy = true;
        u.usb_ns = now;
        cpp_job([](const std::stop_token&) -> std::function<void(App&)> {
            return [found = usb_list()](App& app) mutable { app.lab_usb(std::move(found)); };
        });
    }
    if (u.layout_waits() && now >= u.layout_due) {  // (a layout is due: asked for as the lines are made)
        ++u.hover_gen;
        dirty_ = true;
    }
    // The symbol at the cursor: the language servers asked about it once it
    // has rested there (on a channel of their own: the mouse's hover and F12
    // do not cancel it, nor it them). Their answers: lab_inspected().
    if (lab_can_ask() && now >= u.word_ns + 350'000'000ull) {
        u.asked_off = u.word_off;
        lsp_->inspect(u.word_off);
        ++u.hover_gen;  // ("asking…")
        dirty_ = true;
    }
}

// An answer to the Inspector's questions (Lsp::kInspect): taken in, if it
// is about where the cursor still is.
void App::lab_inspected() {
    if (!lab_) return;
    LabUi& u = *lab_;
    const Lsp::Inspected& in = lsp_->inspected();
    if (u.asked_off == ~0ull || in.offset != u.asked_off) return;
    u.insp = in;
    ++u.hover_gen;
    dirty_ = true;
}

// The target a file belongs to: the one whose folder holds it (the
// deepest), an HDL file the FPGA's, else the project's own program.
int App::lab_target_of(const std::string& file) const {
    if (!lab_) return -1;
    const LabUi& u = *lab_;
    int best = -1;
    size_t depth = 0;
    for (size_t i = 0; i < u.targets.size(); ++i) {
        const LabTarget& t = u.targets[i];
        if (t.kind == LabTarget::kAdd || t.kind == LabTarget::kRemote) continue;
        const std::string dir = t.dir.empty() ? u.root : u.root + "/" + t.dir;
        if (const TargetKind& k = kind_of(t.kind); k.owns && std::ranges::find(k.files, str_lower(fs::path(file).extension().string())) != k.files.end()) return static_cast<int>(i);
        if (file.starts_with(dir + "/") && (best < 0 || dir.size() > depth)) best = static_cast<int>(i), depth = dir.size();
    }
    return best;
}

// ---------------------------------------------------------------- where a run takes place

namespace {

#if defined(__APPLE__)
constexpr const char* kHereShown = "My Mac";
#else
constexpr const char* kHereShown = "This machine";
#endif

// How a machine's connection is, looked at and never made.
HostNow host_now(const std::string& host, std::string* why) {
    if (host.empty()) return HostNow::kHere;
    for (const std::shared_ptr<Remote>& r : Remote::all()) {
        if (r->host() != host) continue;
        if (r->state() == Remote::kReady) return HostNow::kUp;
        if (r->state() != Remote::kFailed) return HostNow::kConnecting;
        if (why) *why = r->error();
        return HostNow::kDown;
    }
    return HostNow::kConnecting;
}

// A program's source: one that a build for this machine compiles.
bool program_source(const std::string& file) {
    static constexpr std::string_view kExt[] = {".c", ".cc", ".cpp", ".cxx", ".c++", ".h", ".hh", ".hpp", ".hxx", ".m", ".mm", ".rs", ".go", ".zig", ".swift", ".f90", ".cs", ".java", ".kt"};
    return std::ranges::find(kExt, str_lower(fs::path(file).extension().string())) != std::end(kExt);
}

TaskFor task_kind(LabTarget::Kind k) { return k == LabTarget::kFpga ? TaskFor::kFpga : k == LabTarget::kStm32 || k == LabTarget::kEsp32 ? TaskFor::kChip : TaskFor::kMachine; }

}  // namespace

// The file in front, where it belongs to another target than the one chosen
// or is on another machine than the folder. Only said: what is chosen is
// the user's to change (run_place_switch).
App::FileElsewhere App::file_elsewhere() const {
    FileElsewhere out;
    if (!pane_ || !pane_->doc || pane_->doc->term || pane_->doc->ed.path.empty() || !pane_->doc->title.empty() || tree_address(pane_->doc->ed.path)) return out;
    const std::string path = is_remote(pane_->doc->ed.path) ? pane_->doc->ed.path : full_path(pane_->doc->ed.path), root = build_root();
    const std::string name = path.substr(path.rfind('/') + 1);
    std::string on, of, there;
    split_remote(path, &on, &there);
    split_remote(root, &of, &there);
    if (on != of) {
        out.file = name, out.whose = on.empty() ? std::string(kHereShown) : hop_label(on), out.folder = path.substr(0, std::max<size_t>(path.rfind('/'), 1));
        return out;
    }
    if (!lab_ || !lab_->scanned || lab_->root != root || lab_->sel >= lab_->targets.size() || !path.starts_with(root + "/")) return out;
    const int at = lab_target_of(path);
    if (at < 0 || static_cast<size_t>(at) == lab_->sel) return out;
    const LabTarget &to = lab_->targets[static_cast<size_t>(at)], &now = lab_->targets[lab_->sel];
    // (A GPU's kernels are built with the program; a machine chosen that the folder is not on is said by itself.)
    if (to.kind == LabTarget::kGpu || now.kind == LabTarget::kGpu || now.kind == LabTarget::kRemote) return out;
    // (This machine is the target of what it compiles; where nothing found
    // says that the folder builds for it, a board's own source may lie
    // outside its folder, but is no FPGA's.)
    if (to.kind == LabTarget::kHost && (!program_source(path) || (!to.found && now.kind != LabTarget::kFpga))) return out;
    if (kind_of(to.kind).owns) {
        if (to.kind == now.kind) return out;
    } else if (const std::string dir = now.dir.empty() ? root : root + "/" + now.dir; path.starts_with(dir + "/") && now.dir.size() >= to.dir.size() && !(kind_of(now.kind).owns && program_source(path))) {
        return out;  // (the chosen one's folder holds it as well: an FPGA's, often the whole project, not a program's source)
    }
    out.file = name, out.whose = to.kind == LabTarget::kHost ? (of.empty() ? std::string(kHereShown) : hop_label(of)) : to.name, out.target = static_cast<size_t>(at);
    return out;
}

// The switch to where the file in front belongs, asked for: another target
// chosen, and with it the task that is for it where the one chosen is not;
// for a file on another machine, the box to open its folder there.
void App::run_place_switch() {
    const FileElsewhere at = file_elsewhere();
    if (at.whose.empty()) return notify("The open file belongs to what is chosen to run already");
    if (!at.folder.empty()) return find_open(kFindFolder, at.folder);
    lab_select(at.target);
    const LabTarget& t = lab_->targets[at.target];
    const std::vector<BuildTask> tasks = builds().build_tasks();
    int current = -1;
    if (const BuildTask* const c = builds().build_current())
        for (size_t i = 0; i < tasks.size(); ++i)
            if (tasks[i].system == c->system && tasks[i].name == c->name) current = static_cast<int>(i);
    if (const int i = task_suiting(tasks, current, task_kind(t.kind), t.dir); i >= 0) builds().build_choose(tasks[static_cast<size_t>(i)].system + "\t" + tasks[static_cast<size_t>(i)].name);
    const RunPlace p = run_place();
    notify("Switched to " + at.whose + (p.verb.empty() ? std::string() : ": Run does \"" + RunWords{p.verb, p.what}.both() + "\" on " + p.on.name));
}

std::string App::machine_refuses(const std::string& what, const std::string& root, bool down_only) {
    std::string host, there, why;
    if (!split_remote(root, &host, &there) || tree_address(root)) return {};
    const HostNow now = host_now(host, &why);
    return down_only && now != HostNow::kDown ? std::string() : host_refuses(what, hop_label(host), now, why);
}

std::string App::run_elsewhere(const std::string& what) {
    const std::string root = build_root();
    // (blit was asked for a folder on a machine that could not be reached: the one it was started in is not built in its place.)
    if (!panel_root())
        if (const std::string host = remote().unreached(); !host.empty()) {
            std::string why;
            const HostNow now = host_now(host, &why);
            return host_refuses(what, hop_label(host), now == HostNow::kUp ? HostNow::kConnecting : now, why);
        }
    if (!lab_ || lab_->sel >= lab_->targets.size() || lab_->targets[lab_->sel].kind != LabTarget::kRemote) return {};
    std::string of, there;
    split_remote(root, &of, &there);
    const LabTarget& t = lab_->targets[lab_->sel];
    if (t.host == of) return {};
    return t.name + " is chosen to run on, but this folder is on " + (of.empty() ? std::string(kHereShown) : hop_label(of)) + (what.empty() ? std::string() : ": " + what + " did not start") + ". Open a folder on " + t.name + ", or choose another target";
}

RunPlace App::run_place() {
    RunPlace p;
    const auto shown = [&](const std::string& host) {
        MachineShown m;
        m.host = host;
        m.name = host.empty() ? std::string(kHereShown) : host_words(hop_label(host), host_now(host, nullptr));
        m.tinted = remote().host_rgb(host, m.rgb);
        return m;
    };
    const auto host_of = [](const std::string& path) {
        std::string host, there;
        return split_remote(path, &host, &there) ? host : std::string();
    };
    std::string root = build_root();
    std::string host = host_of(root);
    if (const std::string asked = panel_root() ? std::string() : remote().unreached(); !asked.empty()) host = asked;
    while (root.size() > 1 && root.ends_with('/')) root.pop_back();
    if (const BuildTask* const t = builds().build_current(true); t && host == host_of(root)) {
        const RunWords w = run_words(*t, root.substr(root.rfind('/') + 1));
        p.verb = w.verb, p.what = w.what;
    }
    const LabTarget* const sel = lab_ && lab_->sel < lab_->targets.size() ? &lab_->targets[lab_->sel] : nullptr;
    if (sel && sel->kind == LabTarget::kRemote) host = sel->host;  // (chosen, and not where the folder is: `held` says so)
    p.on = shown(host);
    const HostNow now = host_now(host, nullptr);
    p.up = now == HostNow::kHere || now == HostNow::kUp;
    p.held = run_elsewhere("Run");
    if (p.held.empty() && !p.up) p.held = machine_refuses("Run", root, false);
    if (sel && task_kind(sel->kind) != TaskFor::kMachine) {
        p.board = !usable(*sel, lab_->usb) ? sel->name + " (not set up)" : (sel->kind == LabTarget::kFpga ? "Program " : "Flash ") + sel->name;
        p.board_on = shown(host_of(builds().boards_root()));
    }
    const FileElsewhere at = file_elsewhere();
    p.file = at.file, p.whose = at.whose;
    if (const std::string ran = host_of(builds().build_ran_in()); !ran.empty()) p.last = shown(ran);
    if (const std::string dbg_on = dbg().debug_running() ? host_of(dbg().debug_on_host() + "/") : std::string(); !dbg_on.empty()) p.debug = shown(dbg_on);
    return p;
}

std::vector<App::TargetChoice> App::lab_choices() const {
    std::vector<TargetChoice> out;
    const auto host = [&](const std::string& detail) {
        // (A remote project's host is the machine it runs on, not this one.)
        std::string name, there;
        if (!lab_ || !split_remote(lab_->root, &name, &there)) name = kHereShown;
        out.push_back({static_cast<u8>(LabTarget::kHost), name, detail});
    };
    if (!lab_ || !lab_->scanned) return host("looking\xE2\x80\xA6"), out;  // (the machine is one whatever is found)
    for (const LabTarget& t : lab_->targets) {
        if (t.kind == LabTarget::kAdd) continue;
        if (t.kind == LabTarget::kHost) {
            host(t.name);
        } else {
            out.push_back({static_cast<u8>(t.kind), t.name, usable(t, lab_->usb) ? t.sub : "not set up \xC2\xB7 no " + t.missing + " here"});
        }
    }
    return out;
}

size_t App::lab_selected() const { return lab_ ? lab_->sel : 0; }

void App::lab_select(size_t i) {
    lab_ensure();
    if (i < lab_->targets.size()) lab_->sel = i, lab_->reveal = true;
    ++lab_->gen;
    dirty_ = true;
}

std::vector<std::pair<std::string, std::string>> App::lab_menu(size_t i) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (!lab_ || i >= lab_->targets.size()) return out;
    const LabTarget& t = lab_->targets[i];
    if (!usable(t, lab_->usb)) {  // (not set up: setting it up, and looking again)
        const LabAction a = setup_of(t);
        out.emplace_back(a.label, a.command);
        out.emplace_back("Look for targets again", "Look for targets again");
        return out;
    }
    if (!t.tool) {  // (its board plugged in, its toolchain not here)
        const LabAction a = setup_of(t);
        out.emplace_back(a.label, a.command);
    }
    const bool rom = boot_rom(probe_for(lab_->usb, t.kind));
    for (const auto& [label, command] : kind_of(t.kind).menu) {
        const std::string_view c = command;
        if (c == "Stop the build" && !build_live()) continue;  // (nothing to stop)
#if defined(__APPLE__)
        if (c.find("perf stat") != std::string_view::npos && !is_remote(build_root())) continue;  // (Linux's perf: none on a Mac)
#endif
        if (rom && (c == "Start or continue debugging" || c == "Attach to the running board" || c == "Show the peripherals" || c == "Open the board's RTT")) continue;  // (a boot ROM: no debugger)
        out.emplace_back(label, command_on(t, command));
    }
    return out;
}

std::string App::lab_failed_note() const {
    if (!lab_ || !lab_->built_failed || build_live()) return {};
    const u32 n = lab_->failed_errors;
    return n ? std::to_string(n) + (n == 1 ? " error" : " errors") : std::string("see Build");
}

std::string App::lab_dump() {
    lab_ensure();
    std::string out;
    for (size_t i = 0; i < lab_->targets.size(); ++i) {
        const LabTarget& t = lab_->targets[i];
        out += (i == lab_->sel ? "* " : "  ") + t.name + " | " + t.sub + (usable(t, lab_->usb) ? "" : " | not set up: " + t.missing);
        for (const auto& [k, v] : t.facts) out += " | " + k + ": " + v;
        out += "\n";
    }
    return out;
}

std::string App::inspector_dump() {
    if (!lab_ || !lab_->inspector) return "no Inspector\n";
    frame();
    settle_until([&] { return !lab_->bin_busy && !lab_->svd_busy && !lab_->layout_busy && !lab_->layout_waits() && !lab_->deps_busy; }, 20'000);
    frame();
    std::string out;
    for (const ILine& l : lab_->lines) out += l.a + (l.a.empty() || l.b.empty() ? "" : " | ") + l.b + (l.kind == ILine::kPort && !l.a.empty() && !l.c.empty() ? " | " + l.c : "") + "\n";
    return out;
}

std::string App::lab_spot(std::string_view says) {
    frame();
    if (lab_)
        for (const LabUi::Spot& s : lab_->spots)
            if (!s.says.empty() && std::string_view(s.says).starts_with(says))
                return std::to_string(static_cast<int>(static_cast<float>(s.x0 + s.x1) / 2 / density_)) + "," + std::to_string(static_cast<int>(static_cast<float>(s.y0 + s.y1) / 2 / density_));
    return "none on show";
}

// ---------------------------------------------------------------- what the project has

// The family beyond the daily work a command is of (init.lua's
// commands.<family>), or null.
namespace {
std::string Config::* command_family_of(std::string_view title) {
    struct Family {
        std::string Config::* mode;
        std::initializer_list<std::string_view> has;
    };
    static const Family kFamilies[] = {
        {&Config::cmd_verification, {"UVM", "uvm_config_db", "regression", "functional coverage", "register map", "constraints of the class", "Fuzz the design"}},
        {&Config::cmd_instruments, {"(SCPI)", "oscilloscope's", "supply rail", "to the instrument", "PPK2", "battery", "a current recording", "CAN bus", "CAN log", "CAN frame", "BLE devices", "USB device's descriptors", "MCUboot", "TrustZone", "Wokwi", "board script", "Renode board", "Device images", "Update the device", "the device's running image", "Roll the device"}},
        {&Config::cmd_share, {"Share this session", "shared session"}},
        {&Config::cmd_architecture, {"architecture against its sketch", "dependency structure matrix", "files that change together", "hotspot map", "decision record", "cites this decision", "docs' code references"}},
        {&Config::cmd_eda, {"(KiCad)", "SPICE", "Simulink"}},
        {&Config::cmd_analysis, {"mutation", "Coz", "(RAPL)", "Triton", "projection boxes", "variant", "VUID", "(GitLab)", "Query this database in a buffer"}},
    };
    for (const Family& f : kFamilies)
        for (const std::string_view s : f.has)
            if (title.find(s) != std::string_view::npos) return f.mode;
    return nullptr;
}
}  // namespace

// What the project has that commands need (App::CommandNeed's project
// bits): an FPGA, HDL, a microcontroller (an STM32, an ESP32, or another:
// an RP2040, an nRF, a Cortex-M with CMSIS), a GPU's kernels, MATLAB code.
// With `ready`, only the kinds whose tools are here (to flash, program, run
// on the GPU). Until the folder has been looked through, and with no
// folder, everything (with guess; else nothing, for who asks what it surely
// has): nothing is taken away before it is known. The files
// open count too (an .xdc or HDL file open is an FPGA's).
u32 App::lab_have(bool ready, bool guess) const {
    // (init.lua's commands.*: a kind's commands always, or never, whatever the project has.)
    static constexpr struct {
        std::string Config::* mode;
        u32 bits;
    } kForced[] = {{&Config::cmd_fpga, kNeedFpga | kNeedHls | kNeedHlsRun | kNeedChip},
                   {&Config::cmd_hdl, kNeedHdl},
                   {&Config::cmd_mcu, kNeedMcu},
                   {&Config::cmd_esp, kNeedEsp},
                   {&Config::cmd_stm, kNeedStm},
                   {&Config::cmd_gpu, kNeedGpu | kNeedGpuCode},
                   {&Config::cmd_matlab, kNeedMatlab}};
    auto force = [&](u32 have) {
        for (const auto& [mode, bits] : kForced) have = cfg_.*mode == "on" ? have | bits : cfg_.*mode == "off" ? have & ~bits : have;
        return have;
    };
    if (!lab_ || !lab_scanned() || (lab_->scanning && lab_->targets.empty())) return force(guess ? u32{kNeedProject} : 0u);
    // (Another machine's folder is not looked through for targets: what it
    // has is not known here, so nothing is taken away. An HLS project over
    // ssh had every HLS command hidden with its fir.cpp in front.)
    if (const std::string* r = panel_root(); r ? is_remote(*r) : pane_ && pane_->doc && is_remote(pane_->doc->ed.path)) return force(guess ? u32{kNeedProject} : 0u);
    u32 have = lab_->seen.needs();
    std::set<std::string> open;  // the kinds of file open
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const auto& d : p->docs) {
            const std::string e = str_lower(fs::path(d->ed.path).extension().string());
            if (e == ".m" || e == ".mlx" || e == ".slx" || e == ".mdl") have |= kNeedMatlab;
            if (gpu_vendor_of({}, e)) have |= kNeedGpuCode;
            if (hdl_original(*d) || d->wave) have |= kNeedHdl;  // (Veryl's, Amaranth's, SpinalHDL's: a design's sources; a dump open: its waves)
            open.insert(e);
        }
    // (Doing something with the target: only once it can be, here. An
    // RP2040's, an nRF's, a PlatformIO or Arduino board's: no card of its own
    // says whether its tools are here, so flashing it is offered, and says
    // what it lacks, offering to install it, when it is tried.)
    for (const LabTarget::Kind k : {LabTarget::kStm32, LabTarget::kEsp32, LabTarget::kFpga, LabTarget::kGpu})
        if ((lab_has(k) || std::ranges::any_of(kind_of(k).files, [&](std::string_view e) { return open.contains(std::string(e)); })) && (!ready || lab_ready(k))) have |= kind_of(k).needs;
    return force(have);
}

// Whether a command's kind of target or code is the project's (or an open
// file's): what it needs, by command_needs (said where its area adds it,
// BLIT_COMMANDS: never words in its title).
bool App::lab_allows(std::string_view title) const {
    // (The Notes window has no building, debugging, profiling nor boards:
    // the command menu's groups of those, and the Inspector that shows them.)
    if (opt_.notes) {
        static const std::set<std::string, std::less<>> not_here = [] {
            std::set<std::string, std::less<>> out;
            const std::vector<LeaderFeature::CommandLeaf> tree = LeaderFeature::command_tree();
            auto theirs = [](const LeaderFeature::CommandLeaf& l) { return LeaderFeature::kNotInNotes.contains(l.keys.front()); };
            for (const LeaderFeature::CommandLeaf& l : tree)
                if (!l.group && theirs(l)) out.insert(l.command);
            for (const LeaderFeature::CommandLeaf& l : tree)  // (one in another group too: a notebook's cell run)
                if (!l.group && !theirs(l)) out.erase(l.command);
            out.insert("Show or hide the Inspector");
            return out;
        }();
        if (not_here.contains(title)) return false;
    }
    // (A family beyond the daily work: init.lua's commands.<family> "off"
    // hides it, "on" offers it whatever the project has.)
    if (std::string Config::* family = command_family_of(title)) {
        const std::string& mode = cfg_.*family;
        if (mode == "off") return false;
        if (mode == "on") return true;
    }
    const u32 needs = command_needs(title);
    const u32 project = needs & kNeedProject;
    if (!project) return true;
    const u32 have = lab_have((needs & kNeedReady) != 0);
    // (Any one of the kinds it names will do: a board's command with an STM32 or an ESP32.)
    return (project & have) != 0;
}

// ---------------------------------------------------------------- what happens

void App::events_tick() {
    // (The frame's own doing: without its toolbar no tool window comes forward by itself.)
    static constexpr const char* kNoFrame = "blit.opt.editor.toolbar = false (no toolbar either)";
    lab_ensure();
    if (commands_) menu_filter();  // (the menu bar's hardware items, as the project's targets are found)
    LabUi& u = *lab_;
    // A build that ends with errors: Problems brought forward (not over the
    // Build tab, which lists them under its run), and the toolbar says so.
    // (Counted, not seen going and then not: a build can fail between two frames.)
    if (const u64 overs = builds().build_overs(); std::exchange(u.ev_overs, overs) != overs && !build_live()) {
        const u32 errors = build_counts_.errors;
        u.failed_errors = errors;
        if ((errors || builds().build_failed()) && studio_on() && !(panel_px() > 0 && (panel_tab() == 1 || panel_tab() == 5))) {
            const OpenScope why(*this, OpenBy::kBuild, "the build ended with errors, and Problems lists them", kNoFrame);
            panel_show_tab(1);
        }
    }
    // The debugger stopping: Debug brought forward; the layout there was back when the session ends.
    const bool stopped = debug().stopped(), running = dbg().debug_running();
    if (stopped && !u.ev_stopped && !u.by_stop && studio_on()) {
        u.saved_open = panel_px() > 0;
        u.saved_tab = panel_tab();
        u.by_stop = true;
        const OpenScope why(*this, OpenBy::kDebug, "the program being debugged stopped", kNoFrame);
        if (!(panel_px() > 0 && panel_tab() == 4)) panel_show_tab(4);
    }
    if (u.by_stop && !running) {
        u.by_stop = false;
        const OpenScope why(*this, OpenBy::kDebug, "the debug session ended, and what was there before it came back", kNoFrame);
        if (!u.saved_open) {
            if (panel_px() > 0) panel_toggle();
        } else {
            panel_show_tab(u.saved_tab);
        }
    }
    u.ev_stopped = stopped;
}

// ---------------------------------------------------------------- the cards

void App::lab_targets_paint(int x, int y, int w, int h, bool focused) {
    lab_ensure();
    if (!ui_ || !ui_->ok()) return;
    LabUi& u = *lab_;
    UiPaint& ui = *ui_;
    const Chrome c = chrome();
    u.spots.erase(std::remove_if(u.spots.begin(), u.spots.end(), [](const LabUi::Spot& s) { return s.command != "\x02"; }), u.spots.end());
    ui.over_popups();
    ui.clip(x, y, x + w, y + h);
    const int cx = x + pt(10), cwid = w - pt(20);
    if (cwid < pt(120)) return ui.unclip();
    if (u.targets.empty()) {
        ui.text(cx + pt(4), y + pt(10), pt(20), u.scanning ? "Looking for targets\xE2\x80\xA6" : panel_root() ? "No targets found" : "Open a folder to see its targets", 12.5f, c.muted);
        return ui.unclip();
    }
    float card[4], tile[4];
    if (c.dark) {
        for (int i = 0; i < 3; ++i) card[i] = c.chrome[i] + (c.text[i] - c.chrome[i]) * 0.04f;
    } else {
        for (int i = 0; i < 3; ++i) card[i] = c.bg[i];
    }
    card[3] = 1;
    const std::vector<BuildGroup>& groups = builds().build_groups();
    (void)groups;
    // What each card says, and so how tall it is.
    enum Lamp { kGood, kLook, kBad, kOff, kBusy };
    struct Fact {
        std::string k, v;
        Tint in;
    };
    struct Card {
        Lamp lamp = kOff;
        std::string state;
        std::vector<Fact> facts;
        std::vector<LabAction> acts;
        size_t shown = 0;  // (its first facts, all of them on the card picked)
        int h = 0;
    };
    const int fh = pt(19), top = pt(12), head = pt(36), bh = pt(26);
    std::vector<Card> cards(u.targets.size());
    for (size_t ti = 0; ti < u.targets.size(); ++ti) {
        const LabTarget& t = u.targets[ti];
        auto& [lamp, state, facts, acts, shown, card_h] = cards[ti];
        auto fact = [&](std::string k, std::string v, Tint in = kTText) { facts.push_back({std::move(k), std::move(v), in}); };
        const UsbDevice* probe = probe_for(u.usb, t.kind);
        switch (t.kind) {
            case LabTarget::kHost: {
                if (build_live()) lamp = kBusy, state = "Building";
                else if (u.built_at && u.built_failed) lamp = kBad, state = "Failed";
                else if (u.built_at || t.image_time) lamp = kGood, state = "Built";
                else lamp = kOff, state = "Not built";
                const i64 when = u.built_at ? u.built_at : t.image_time;
                std::string built = when ? (u.built_at && u.built_failed ? "failed " : "") + clock_text(when) : std::string("not built yet");
                if (build_counts_.errors || build_counts_.warnings)
                    built += " \xC2\xB7 " + std::to_string(build_counts_.errors) + " errors, " + std::to_string(build_counts_.warnings) + " warnings";
                else if (when && t.image_bytes) built += " \xC2\xB7 " + size_text(t.image_bytes);
                fact("last build", built, lamp == kBad ? kTRed : when ? kTText : kTMuted);
                for (const auto& [k, v] : t.facts) fact(k, v);
                break;
            }
            case LabTarget::kStm32:
            case LabTarget::kEsp32:
            case LabTarget::kFpga: {
                const bool fpga = t.kind == LabTarget::kFpga;
                if (probe) lamp = kGood, state = "Connected";
                else if (!t.tool) lamp = kOff, state = "Not set up";
                else if (!u.usb_known) lamp = kOff, state = "Looking";
                else lamp = kLook, state = "No board";
                std::string where = probe ? probe_name(*probe) : u.usb_known ? std::string("none plugged in") : std::string("looking\xE2\x80\xA6");
                if (probe && !probe->ports.empty()) where += " \xC2\xB7 " + probe->ports.front().path;
                fact(fpga ? "jtag" : t.kind == LabTarget::kEsp32 ? "port" : "probe", where, probe ? kTText : kTMuted);
                const std::string img = t.image.empty() ? std::string() : fs::path(t.image).filename().string();
                fact(fpga ? "bitstream" : "image", img.empty() ? std::string("not built yet") : img + " \xC2\xB7 " + size_text(t.image_bytes) + " \xC2\xB7 " + clock_text(t.image_time),
                     img.empty() ? kTMuted : kTText);
                for (const auto& [k, v] : t.facts) fact(k, v);
                if (!t.tool) facts.insert(facts.begin(), {"needs", t.missing + " \xC2\xB7 not found here", kTAmber});
                break;
            }
            case LabTarget::kGpu:
                lamp = t.host.empty() ? kOff : kGood;
                state = t.host.empty() ? "Not set up" : "Ready";
                for (const auto& [k, v] : t.facts) fact(k, v, k == "device" && t.host.empty() ? kTMuted : kTText);
                break;
            case LabTarget::kRemote: {
                std::shared_ptr<Remote> r;
                for (const std::shared_ptr<Remote>& rc : Remote::all())
                    if (rc->host() == t.host) r = rc;
                const Remote::State st = r ? r->state() : Remote::kFailed;
                if (r && st == Remote::kReady) lamp = kGood, state = "Connected";
                else if (r && st == Remote::kConnecting) lamp = kBusy, state = "Connecting";
                else if (r) lamp = kBad, state = "Dropped";
                else lamp = kOff, state = "Offline";
                fact("system", r && !r->system().empty() ? r->system() : std::string("\xE2\x80\x94"), kTMuted);
                break;
            }
            case LabTarget::kAdd: break;
        }
        shown = ti == u.sel ? facts.size() : std::min<size_t>(facts.size(), 2);
        acts = card_actions(u.targets, u.usb, ti);
        card_h = top + head + pt(6) + static_cast<int>(shown) * fh + pt(10) + bh + pt(12);
    }
    // Scrolled by the wheel when they are taller than the room; the card
    // picked by a key, or elsewhere, brought into view.
    const int first = pt(32);
    u.room = h;
    u.content = first + (focused ? pt(30) : 0);
    for (size_t ti = 0; ti < cards.size(); ++ti) {
        if (ti == u.sel && std::exchange(u.reveal, false)) {
            const int from = u.content - (focused ? pt(30) : 0), to = from + cards[ti].h + pt(10);
            u.scroll = std::max(0, std::min(std::max(u.scroll, to - h), ti == 0 ? 0 : from - pt(10)));
        }
        u.content += cards[ti].h + pt(10);
    }
    u.scroll = std::clamp(u.scroll, 0, std::max(0, u.content - u.room));
    // A heading: how many, and how many boards are plugged in.
    {
        int boards = 0, plugged = 0;
        for (const LabTarget& t : u.targets)
            if (on_usb(t.kind)) ++boards, plugged += probe_for(u.usb, t.kind) != nullptr;
        std::string many = std::to_string(u.targets.size()) + (u.targets.size() == 1 ? " target" : " targets");
        if (boards) many += " \xC2\xB7 " + std::to_string(plugged) + " of " + std::to_string(boards) + (boards == 1 ? " board connected" : " boards connected");
        ui.text(cx + pt(2), y + pt(6) - u.scroll, pt(20), many, 11.5f, c.muted);
    }
    int at = y + first - u.scroll;
    for (size_t ti = 0; ti < u.targets.size(); ++ti) {
        const LabTarget& t = u.targets[ti];
        const bool picked = ti == u.sel;
        const auto& [lamp, state, facts, acts, shown, card_h] = cards[ti];
        const float* lamp_ink = lamp == kGood ? c.green : lamp == kBad ? c.red : lamp == kLook || lamp == kBusy ? c.amber : c.faint;
        if (at + card_h > y && at < y + h) {
            const int line = picked ? std::max(1, pt(1.5f)) : std::max(1, pt(1));
            ui.frame(cx, at, cwid, card_h, picked ? (focused ? c.accent : c.faint) : c.line, card, static_cast<float>(pt(3)), line);
            // Its kind's icon on a tile in its kind's colour (faint when it is not set up), its name, what it is, and how it stands.
            const bool off = t.kind != LabTarget::kHost && t.kind != LabTarget::kRemote && !usable(t, u.usb);
            const float* kink = off ? c.muted : kind_ink(c, t.kind);
            for (int i = 0; i < 3; ++i) tile[i] = card[i] + (kink[i] - card[i]) * (off ? 0.10f : 0.18f);
            tile[3] = 1;
            const int tx = cx + pt(12), ty = at + top, ts = pt(34);
            ui.rect(tx, ty, ts, ts, tile, static_cast<float>(pt(3)));
            ui.icon(kind_of(t.kind).icon, tx + (ts - pt(18)) / 2, ty + (ts - pt(18)) / 2, pt(18), kink);
            const int nx = tx + ts + pt(10);
            int chip_w = 0;
            if (!state.empty()) {
                chip_w = pt(8) + pt(6) + pt(5) + ui.text_w(state, 10.5f, true) + pt(8);
                const int chx = cx + cwid - pt(12) - chip_w, chy = ty + pt(1);
                float chip[4];
                for (int i = 0; i < 3; ++i) chip[i] = card[i] + (lamp_ink[i] - card[i]) * 0.14f;
                chip[3] = 1;
                ui.rect(chx, chy, chip_w, pt(18), chip, static_cast<float>(pt(9)));
                ui.rect(chx + pt(8), chy + (pt(18) - pt(6)) / 2, pt(6), pt(6), lamp_ink, static_cast<float>(pt(3)));
                ui.text(chx + pt(8) + pt(6) + pt(5), chy, pt(18), state, 10.5f, lamp == kOff ? c.muted : lamp_ink, true);
            }
            const int room = cx + cwid - pt(12) - (chip_w ? chip_w + pt(8) : 0) - nx;
            ui.text(nx, ty - pt(1), pt(19), t.name, 13.5f, off ? c.muted : c.text, true, room);
            ui.text(nx, ty + pt(18), pt(17), t.sub, 11.5f, c.muted, false, cx + cwid - pt(12) - nx);
            // Its facts: the first two, all of them on the card picked.
            int fy = ty + head + pt(6);
            int key_w = 0;
            for (size_t i = 0; i < shown; ++i) key_w = std::max(key_w, ui.text_w(facts[i].k, 11.5f));
            for (size_t i = 0; i < shown; ++i, fy += fh) {
                ui.text(tx, fy, fh, facts[i].k, 11.5f, c.muted);
                ui.text(tx + key_w + pt(12), fy, fh, facts[i].v, 11.5f, tint(c, facts[i].in), false, cx + cwid - pt(12) - (tx + key_w + pt(12)));
            }
            // Its buttons, the first the main one on the card picked, and its menu.
            int bx = tx;
            const int by = fy + pt(10), right = cx + cwid - pt(12) - bh - pt(6);
            for (size_t i = 0; i < acts.size(); ++i) {
                const LabAction& a = acts[i];
                const bool main = i == 0 && picked && t.kind != LabTarget::kAdd;
                const int bw = ui.text_w(a.label, 11.5f, main) + pt(22);
                if (bx + bw > right) break;
                const int si = static_cast<int>(u.spots.size());
                const bool hot = u.hover == si;
                if (main) {
                    ui.rect(bx, by, bw, bh, c.accent, static_cast<float>(pt(3)), hot ? 0.85f : 1.0f);
                    ui.text_mid(bx + bw / 2, by, bh, a.label, 11.5f, c.on_accent, true);
                } else {
                    ui.frame(bx, by, bw, bh, c.line, hot ? c.hover : card, static_cast<float>(pt(6)), std::max(1, pt(1)));
                    ui.text_mid(bx + bw / 2, by, bh, a.label, 11.5f, c.text, false);
                }
                u.spot({bx, by, bx + bw, by + bh, ti, a.command, a.label}, y, y + h);
                paint_hit(ui.into(), PaintPart::kPanelCards, {bx, by, bx + bw, by + bh}, "button", a.label, {bx, y, bx + bw, y + h});
                bx += bw + pt(6);
            }
            {
                const int mx = cx + cwid - pt(12) - bh;
                const int si = static_cast<int>(u.spots.size());
                if (u.hover == si) ui.rect(mx, by, bh, bh, c.hover, static_cast<float>(pt(6)));
                ui.icon(UiIcon::kMore, mx + (bh - pt(15)) / 2, by + (bh - pt(15)) / 2, pt(15), c.muted);
                u.spot({mx, by, mx + bh, by + bh, ti, "\x01", {}}, y, y + h);
                paint_hit(ui.into(), PaintPart::kPanelCards, {mx, by, mx + bh, by + bh}, "menu", t.name, {mx, y, mx + bh, y + h});
            }
            u.spot({cx, at, cx + cwid, at + card_h, ti, "", t.name}, y, y + h);
            paint_hit(ui.into(), PaintPart::kPanelCards, {cx, at, cx + cwid, at + card_h}, "card", t.name, {cx, y, cx + cwid, y + h});
        }
        at += card_h + pt(10);
    }
    // The keys, at the foot, while the cards have the keyboard.
    if (focused && at + pt(30) < y + h) ui.text(cx + pt(2), at + pt(2), pt(20), "j k pick \xC2\xB7 Return its first action \xC2\xB7 o open its source \xC2\xB7 m its menu", 11, c.faint);
    ui.unclip();
}

// A click on the cards: a button's command, a card's menu, a card picked (twice: its source opened).
bool App::lab_targets_click(int px, int py, int clicks) {
    lab_ensure();
    LabUi& u = *lab_;
    for (const LabUi::Spot& s : u.spots) {
        if (px < s.x0 || px >= s.x1 || py < s.y0 || py >= s.y1 || s.command == "\x02") continue;
        u.sel = s.card;
        ++u.gen;
        dirty_ = true;
        if (s.command == "\x01") {
            studio().studio_card_menu(s.card, s.x1, s.y1);
        } else if (!s.command.empty()) {
            lab_run(s.command);
        } else if (clicks >= 2 && !u.targets[s.card].file.empty()) {
            panel_focus(false);
            open_place({u.targets[s.card].file, 0, 0});
        }
        return true;
    }
    return false;
}

void App::lab_targets_wheel(float dy) {
    lab_ensure();
    LabUi& u = *lab_;
    u.scroll = std::clamp(u.scroll - static_cast<int>(std::lround(dy * static_cast<float>(pt(19)) * 3)), 0, std::max(0, u.content - u.room));
    dirty_ = true;
}

bool App::lab_targets_key(const SDL_KeyboardEvent& k) {
    lab_ensure();
    LabUi& u = *lab_;
    if (k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT)) return false;
    if (u.targets.empty()) return false;
    const size_t n = u.targets.size();
    auto moved = [&] {
        ++u.gen;
        u.reveal = true;
        dirty_ = true;
        return true;
    };
    switch (k.key) {
        case SDLK_J:
        case SDLK_DOWN: u.sel = (u.sel + 1) % n; return moved();
        case SDLK_K:
        case SDLK_UP: u.sel = (u.sel + n - 1) % n; return moved();
        case SDLK_O:
            if (!u.targets[u.sel].file.empty()) {
                panel_focus(false);
                open_place({u.targets[u.sel].file, 0, 0});
            }
            return true;
        case SDLK_M: {
            for (const LabUi::Spot& s : u.spots)
                if (s.card == u.sel && s.command == "\x01") studio().studio_card_menu(u.sel, s.x1, s.y1);
            return true;
        }
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            const std::vector<LabAction> acts = card_actions(u.targets, u.usb, u.sel);
            if (!acts.empty()) lab_run(acts.front().command);
            return true;
        }
        default: break;
    }
    if (k.key >= SDLK_A && k.key <= SDLK_Z)
        for (const LabAction& a : card_actions(u.targets, u.usb, u.sel))
            if (a.key == static_cast<char>('a' + (k.key - SDLK_A))) {
                lab_run(a.command);
                return true;
            }
    return false;
}

// The mouse over a card's button, or the Inspector's: lit.
bool App::lab_hover(int px, int py) {
    if (!lab_) return false;
    LabUi& u = *lab_;
    int hit = -1;
    for (size_t i = 0; i < u.spots.size(); ++i) {
        const LabUi::Spot& s = u.spots[i];
        if (!s.command.empty() && px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1) hit = static_cast<int>(i);
    }
    if (hit == u.hover) return false;
    u.hover = hit;
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- the Inspector

bool App::lab_inspector_on() const { return lab_ && lab_->inspector; }

void App::lab_toggle_inspector() {
    lab_ensure();
    lab_->inspector = !lab_->inspector;
    lab_->insp_key = 0;
    if (lab_->inspector) right_close();  // (one tool window there at a time)
    dirty_ = true;
}

int App::inspector_px() {
    if (!((lab_ && lab_->inspector) || right_tool()) || !studio_on() || start_shown()) return 0;
    const int want = pt(300);
    // (A narrow window keeps its room for the text.)
    return px_w_ - chrome_left() - rstrip_px() - want < 50 * font_->cell_w() ? 0 : want;
}

int App::right_px() { return chrome_here() ? rstrip_px() + inspector_px() : 0; }

// ---------------------------------------------------------------- the Inspector's other sections

namespace {

// Whether it is `word` (looked for first: of thousands of names, few have it).
bool last_is(std::string_view q, const std::string& word) { return q.find(word) != std::string_view::npos && symbol_last_name(q) == word; }
// A server's kind for a declaration that its hover gives only as code:
// pyright's "(function) def step", TypeScript's "(method) Body.step" or
// "function step", gopls's "func step", rust-analyzer's "pub fn step".
std::string kind_from_code(std::string& line) {
    std::string t = line;
    while (!t.empty() && t[0] == ' ') t.erase(0, 1);
    if (t.starts_with("(")) {
        const size_t close = t.find(')');
        if (close != std::string::npos && close < 24) {
            const std::string k = t.substr(1, close - 1);
            line = t.substr(close + 1);
            while (!line.empty() && line[0] == ' ') line.erase(0, 1);
            if (k == "function" || k == "method" || k == "class" || k == "variable" || k == "property" || k == "parameter" || k == "module" || k == "constant" ||
                k == "type" || k == "enum" || k == "alias" || k == "field" || k == "type alias" || k == "local var" || k == "constructor")
                return k == "local var" ? "variable" : k == "type alias" ? "alias" : k;
        }
    }
    static const std::pair<const char*, const char*> kWords[] = {
        {"fn", "function"},       {"func", "function"}, {"function", "function"}, {"def", "function"},  {"sub", "function"},     {"proc", "function"},
        {"subroutine", "function"}, {"method", "method"}, {"class", "class"},     {"struct", "struct"}, {"enum", "enum"},         {"union", "union"},
        {"interface", "interface"}, {"trait", "trait"},   {"type", "type"},       {"var", "variable"},  {"let", "variable"},      {"const", "variable"},
        {"val", "variable"},      {"static", "variable"}, {"module", "module"},   {"mod", "module"},    {"macro_rules!", "macro"}, {"package", "package"},
        {"impl", "impl"},         {"object", "class"},  {"record", "class"},     {"typedef", "alias"}};
    std::string w;
    std::istringstream in(t);
    for (int k = 0; k < 4 && in >> w; ++k) {
        if (w == "pub" || w == "export" || w == "async" || w == "public" || w == "private" || w == "protected" || w == "unsafe" || w == "default" || w == "abstract" ||
            w == "final" || w == "extern" || w == "inline" || w == "declare" || w.starts_with("pub("))
            continue;
        for (const auto& [kw, kind] : kWords)
            if (w == kw) return kind;
        break;
    }
    return {};
}
// A hover line's memory facts as rust-analyzer and gopls write them, added
// as rows ("size", "align", "offset", "niches"). False: none in it.
bool layout_facts(const std::string& text, std::vector<std::array<std::string, 2>>* facts) {
    static const std::regex fact(R"(\b(size|align|offset|niches|class)\s*=\s*(0x[0-9a-fA-F]+|\d+)(\s*\(0x[0-9a-fA-F]+\))?)");
    std::string t = text;
    while (!t.empty() && (t[0] == ' ' || t[0] == '/')) t.erase(0, 1);
    if (!(t.starts_with("size") || t.starts_with("align") || t.starts_with("offset"))) return false;
    bool any = false;
    for (std::sregex_iterator it(t.begin(), t.end(), fact), end; it != end; ++it) {
        const std::string key = (*it)[1], v = (*it)[2];
        const u64 n = std::strtoull(v.c_str(), nullptr, v.starts_with("0x") ? 16 : 10);
        const std::string label = key == "class" ? "allocated" : key;
        facts->push_back({label, key == "niches" ? v : std::to_string(n) + (n == 1 ? " byte" : " bytes")});
        any = true;
    }
    return any;
}
bool callable_kind(const std::string& k) {
    return k == "function" || k == "method" || k == "constructor" || k == "destructor" || k == "operator" || k == "fn" || k == "func" || k == "def" || k == "subroutine" ||
           k == "procedure" || k == "lambda";
}
std::string leaf_of(const std::string& p) { return std::string(path_base(p)); }
std::string percent_text(double share) {
    char b[32];
    if (share > 0 && share < 0.001) return "<0.1%";
    std::snprintf(b, sizeof b, share >= 0.1 ? "%.0f%%" : "%.1f%%", share * 100);
    return b;
}
std::string committed_text(i64 t) { return t > 0 ? ago_text(static_cast<i64>(std::time(nullptr)) - t) : "not committed yet"; }
// Line numbers as runs: "12, 15–18, 40".
std::string runs_text(const std::vector<u32>& lines, size_t most = 6) {
    std::string out;
    size_t n = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        size_t j = i;
        while (j + 1 < lines.size() && lines[j + 1] == lines[j] + 1) ++j;
        if (n == most) {
            out += ", \xE2\x80\xA6";
            break;
        }
        if (!out.empty()) out += ", ";
        out += std::to_string(lines[i]) + (j > i ? "\xE2\x80\x93" + std::to_string(lines[j]) : std::string());
        ++n;
        i = j;
    }
    return out;
}

// The lines (from 1) that a definition on line `def` (from 0) spans: the
// tree's scope named there, else its braces (comments and strings passed
// over) or, in Python, its indented block. {0, 0}: not known.
std::pair<u32, u32> body_lines(const Doc& d, u64 def, const std::string& lang) {
    static const std::set<std::string> kIndented = {"python", "nim", "haskell", "fsharp", "coffeescript", "elm", "starlark", "gdscript", "mojo"};
    static const std::set<std::string> kEnded = {"ruby", "lua", "julia", "elixir", "crystal", "fortran", "matlab", "vhdl", "verilog", "systemverilog", "ada", "pascal", "vb", "bash"};
    const bool python = kIndented.contains(lang), ended = kEnded.contains(lang);
    const Buffer& buf = d.ed.buf;
    if (def >= buf.line_count()) return {0, 0};
    std::pair<u32, u32> best{0, 0};
    u32 depth = 0;
    for (const SyntaxScope& s : d.syntax.structure().scopes)
        if (s.end <= buf.size() && buf.line_of(s.name_at) == def && (best.first == 0 || s.depth >= depth))
            best = {static_cast<u32>(buf.line_of(s.start) + 1), static_cast<u32>(buf.line_of(s.end) + 1)}, depth = s.depth;
    if (best.first) return best;
    const u64 a = buf.line_start(def);
    const std::string t = buf.text(a, std::min<u64>(buf.size() - a, 1u << 20));
    if (python) {
        auto indent = [&](size_t at) {
            size_t k = at;
            while (k < t.size() && (t[k] == ' ' || t[k] == '\t')) ++k;
            return std::pair<size_t, bool>{k - at, k >= t.size() || t[k] == '\n' || t[k] == '#'};
        };
        const size_t base = indent(0).first;
        size_t at = t.find('\n');
        u32 last = static_cast<u32>(def + 1), ln = static_cast<u32>(def + 1);
        while (at != std::string::npos && at + 1 < t.size()) {
            ++ln;
            const auto [ind, blank] = indent(at + 1);
            if (!blank && ind <= base) break;
            if (!blank) last = ln;
            at = t.find('\n', at + 1);
        }
        return {static_cast<u32>(def + 1), last};
    }
    if (ended) {  // (its "end", "endfunction", "end subroutine", "fi" or "done" at its own indentation or less)
        auto indent_of = [&](size_t at) {
            size_t k = at;
            while (k < t.size() && (t[k] == ' ' || t[k] == '\t')) ++k;
            return k - at;
        };
        const size_t base = indent_of(0);
        u32 ln = static_cast<u32>(def + 1);
        for (size_t at = t.find('\n'); at != std::string::npos && at + 1 < t.size() && ln - def < 20000; at = t.find('\n', at + 1)) {
            ++ln;
            const size_t ind = indent_of(at + 1);
            const std::string_view rest = std::string_view(t).substr(at + 1 + ind, 16);
            if (ind <= base && (rest.starts_with("end") || rest.starts_with("fi") || rest.starts_with("done") || rest.starts_with("}"))) return {static_cast<u32>(def + 1), ln};
        }
        return {0, 0};
    }
    int open = 0;
    bool opened = false;
    for (size_t i = 0; i < t.size(); ++i) {
        const char ch = t[i];
        const char nx = i + 1 < t.size() ? t[i + 1] : 0;
        if (ch == '/' && nx == '/') {
            i = t.find('\n', i);
            if (i == std::string::npos) break;
            continue;
        }
        if (ch == '/' && nx == '*') {
            i = t.find("*/", i + 2);
            if (i == std::string::npos) break;
            ++i;
            continue;
        }
        if (ch == '"' || ch == '\'') {
            size_t k = i + 1;
            while (k < t.size() && t[k] != ch && t[k] != '\n') k += t[k] == '\\' ? 2 : 1;
            i = k;
            continue;
        }
        if (ch == ';' && !opened) return {static_cast<u32>(def + 1), static_cast<u32>(buf.line_of(a + i) + 1)};  // (a declaration)
        if (ch == '{') ++open, opened = true;
        else if (ch == '}' && opened && --open == 0) return {static_cast<u32>(def + 1), static_cast<u32>(buf.line_of(a + i) + 1)};
    }
    return {0, 0};
}

// A remark's numbers as people write them: "1.250000e+00" as "1.25".
std::string short_numbers(const std::string& t) {
    static const std::regex sci(R"(\b(\d+\.\d+)e([+-]\d+)\b)");
    std::string out;
    auto at = t.cbegin();
    for (std::sregex_iterator it(t.begin(), t.end(), sci), end; it != end; ++it) {
        out.append(at, (*it)[0].first);
        char b[32];
        std::snprintf(b, sizeof b, "%.3g", std::strtod(it->str().c_str(), nullptr));
        out += b;
        at = (*it)[0].second;
    }
    out.append(at, t.cend());
    return out;
}
bool is_header(const std::string& p) {
    for (const char* e : {".h", ".hh", ".hpp", ".hxx", ".inl", ".cuh"})
        if (p.ends_with(e)) return true;
    return false;
}
// The languages compiled to a program's machine code, whose symbols it has.
bool native_lang(const std::string& lang) {
    static const std::set<std::string> k = {"c", "cpp", "cuda", "objc", "hip", "rust", "zig", "go", "fortran", "swift", "d", "nim", "odin", "haskell", "ada", "crystal", "pascal", "objcpp", "v"};
    return k.contains(lang);
}
// What the Inspector asks the debugger of a name while stopped, in the
// language it is debugging: where it is (or, where there are no
// addresses, its type), and its size in bytes or its length.
struct LiveAsk {
    std::string where, size;
    bool where_is_type = false, bytes = false;
};
LiveAsk live_asks(const std::string& lang, const std::string& w) {
    if (lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "objcpp" || lang == "hip" || lang == "zig" || lang == "d") return {"&(" + w + ")", "sizeof(" + w + ")", false, true};
    if (lang == "fortran") return {"loc(" + w + ")", "sizeof(" + w + ")", false, true};
    if (lang == "rust" || lang == "swift" || lang == "odin" || lang == "nim") return {"&" + w, "", false, false};
    if (lang == "go") return {"&" + w, "len(" + w + ")", false, false};
    if (lang == "python") return {"type(" + w + ").__module__ + '.' + type(" + w + ").__qualname__", "len(" + w + ")", true, false};
    if (lang == "javascript" || lang == "typescript" || lang == "tsx" || lang == "jsx") return {"(" + w + ")?.constructor?.name ?? typeof " + w, w + ".length", true, false};
    if (lang == "java" || lang == "kotlin" || lang == "scala") return {w + ".getClass().getName()", "", true, false};
    if (lang == "csharp") return {w + ".GetType().FullName", "", true, false};
    if (lang == "ruby") return {w + ".class.name", w + ".size", true, false};
    if (lang == "lua") return {"type(" + w + ")", "#" + w, true, false};
    if (lang == "julia") return {"typeof(" + w + ")", "sizeof(" + w + ")", true, true};
    if (lang == "r") return {"class(" + w + ")", "length(" + w + ")", true, false};
    if (lang == "php") return {"gettype($" + w + ")", "", true, false};
    if (lang == "elixir" || lang == "erlang") return {"", "", true, false};
    return {};
}
// Whether arch_deps reads a file's imports (arch_files' every_language).
bool imports_read(const std::string& p) {
    const std::string e = p.substr(std::min(p.size(), p.find_last_of('.') + 1));
    static const std::set<std::string> k = {"py", "m", "v", "sv", "svh", "vh", "rs", "go", "js", "jsx", "mjs", "cjs", "ts", "tsx", "mts", "cts", "vue", "svelte",
                                            "java", "kt", "kts", "scala", "rb", "lua", "zig", "hs", "jl", "dart", "php"};
    return p.find_last_of('.') != std::string::npos && k.contains(e);
}
// How a file of a language with a project file of its own is built: the
// nearest such file above it (to the project's folder), what it names (its
// package, the language's version, its edition or target), and what it is.
void ecosystem_facts(const std::string& path, const std::string& root, std::string* title, std::vector<std::pair<std::string, std::string>>* rows) {
    auto first = [](const std::string& text, const char* pattern) -> std::string {
        // (Each pattern made once, not at each file looked at: std::regex's
        // construction costs more than its search of a project file.)
        thread_local std::unordered_map<const char*, std::regex> made;
        auto it = made.find(pattern);
        if (it == made.end()) it = made.emplace(pattern, std::regex(pattern)).first;
        std::smatch m;
        return std::regex_search(text, m, it->second) ? m[1].str() : std::string();
    };
    auto add = [&](const char* k, const std::string& v) {
        if (!v.empty()) rows->push_back({k, v});
    };
    std::string dir = path.substr(0, path.find_last_of('/'));
    for (int up = 0; up < 12 && !dir.empty(); ++up) {
        std::string text;
        auto has = [&](const char* name) { return fs_read(dir + "/" + name, &text, 1u << 20); };
        if (has("Cargo.toml")) {
            *title = "Cargo";
            add("crate", first(text, R"x(\[package\][^\[]*?\bname\s*=\s*"([^"]+)")x"));
            add("edition", first(text, R"x(\bedition\s*=\s*"([^"]+)")x"));
            add("rust", first(text, R"x(\brust-version\s*=\s*"([^"]+)")x"));
            if (const std::string lvl = first(text, R"x(\[profile\.release\][^\[]*?\bopt-level\s*=\s*"?([^"\n]+)"?)x"); !lvl.empty()) add("release", "opt-level " + lvl);
            if (text.find("[workspace]") != std::string::npos) add("workspace", "yes");
            return;
        }
        if (has("go.mod")) {
            *title = "Go modules";
            add("module", first(text, R"x(^module\s+(\S+))x"));
            add("go", first(text, R"x(\ngo\s+(\S+))x"));
            add("toolchain", first(text, R"x(\ntoolchain\s+(\S+))x"));
            return;
        }
        if (has("pyproject.toml")) {
            *title = "pyproject";
            add("project", first(text, R"x(\[project\][^\[]*?\bname\s*=\s*"([^"]+)")x"));
            add("python", first(text, R"x(\brequires-python\s*=\s*"([^"]+)")x"));
            add("build", first(text, R"x(\bbuild-backend\s*=\s*"([^"]+)")x"));
            std::string tools;
            static const std::regex tool(R"x(\[tool\.([\w-]+)\])x");
            for (std::sregex_iterator it(text.begin(), text.end(), tool), end; it != end; ++it)
                if (tools.find((*it)[1].str()) == std::string::npos) tools += (tools.empty() ? "" : ", ") + (*it)[1].str();
            add("tools", tools);
            return;
        }
        if (has("package.json")) {
            std::string ts;
            const bool typed = fs_read(dir + "/tsconfig.json", &ts, 1u << 20);
            *title = typed ? "npm \xC2\xB7 TypeScript" : "npm";
            add("package", first(text, R"x("name"\s*:\s*"([^"]+)")x"));
            add("modules", first(text, R"x("type"\s*:\s*"([^"]+)")x"));
            add("node", first(text, R"x("node"\s*:\s*"([^"]+)")x"));
            if (typed) {
                add("target", first(ts, R"x("target"\s*:\s*"([^"]+)")x"));
                add("module", first(ts, R"x("module"\s*:\s*"([^"]+)")x"));
                add("strict", first(ts, R"x("strict"\s*:\s*(true|false))x"));
            }
            return;
        }
        if (has("pom.xml")) {
            *title = "Maven";
            add("artifact", first(text, R"x(<artifactId>([^<]+)</artifactId>)x"));
            std::string java = first(text, R"x(<maven\.compiler\.release>([^<]+)<)x");
            if (java.empty()) java = first(text, R"x(<maven\.compiler\.source>([^<]+)<)x");
            if (java.empty()) java = first(text, R"x(<java\.version>([^<]+)<)x");
            add("java", java);
            return;
        }
        if (has("build.gradle.kts") || has("build.gradle")) {
            *title = "Gradle";
            std::string java = first(text, R"x(jvmToolchain\((\d+)\))x");
            if (java.empty()) java = first(text, R"x(languageVersion\.set\(JavaLanguageVersion\.of\((\d+)\))x");
            if (java.empty()) java = first(text, R"x(sourceCompatibility\s*=\s*['"]?(?:JavaVersion\.VERSION_)?([\d_.]+))x");
            add("java", java);
            if (text.find("kotlin") != std::string::npos) {
                const std::string kv = first(text, R"x(kotlin\(?["']?jvm["']?\)?\s*version\s*["']([^"']+))x");
                add("kotlin", kv.empty() ? std::string("yes") : kv);
            }
            return;
        }
        for (const FsEntry& fe : fs_list(dir))
            if (!fe.dir && fe.name.ends_with(".csproj") && fs_read(dir + "/" + fe.name, &text, 1u << 20)) {
                *title = ".NET \xC2\xB7 " + fe.name;
                add("framework", first(text, R"x(<TargetFrameworks?>([^<]+)<)x"));
                add("C#", first(text, R"x(<LangVersion>([^<]+)<)x"));
                add("nullable", first(text, R"x(<Nullable>([^<]+)<)x"));
                return;
            }
        if (has("Package.swift")) {
            *title = "Swift package";
            add("tools", first(text, R"x(swift-tools-version\s*:\s*([\d.]+))x"));
            add("name", first(text, R"x(name\s*:\s*"([^"]+)")x"));
            return;
        }
        if (has("build.zig.zon")) {
            *title = "Zig build";
            add("name", first(text, R"x(\.name\s*=\s*\.?"?([\w-]+))x"));
            add("zig", first(text, R"x(minimum_zig_version\s*=\s*"([^"]+)")x"));
            return;
        }
        if (has("Project.toml")) {
            *title = "Julia project";
            add("name", first(text, R"x(\bname\s*=\s*"([^"]+)")x"));
            add("julia", first(text, R"x(\bjulia\s*=\s*"([^"]+)")x"));
            return;
        }
        if (has("pubspec.yaml")) {
            *title = "Dart pub";
            add("name", first(text, R"x(^name:\s*(\S+))x"));
            add("sdk", first(text, R"x(sdk:\s*['"]?([^'"\n]+))x"));
            return;
        }
        if (has("composer.json")) {
            *title = "Composer";
            add("package", first(text, R"x("name"\s*:\s*"([^"]+)")x"));
            add("php", first(text, R"x("php"\s*:\s*"([^"]+)")x"));
            return;
        }
        if (has("Gemfile")) {
            *title = "Bundler";
            add("ruby", first(text, R"x(\bruby\s+['"]([^'"]+))x"));
            return;
        }
        if (has("mix.exs")) {
            *title = "Mix";
            add("app", first(text, R"x(app:\s*:(\w+))x"));
            add("elixir", first(text, R"x(elixir:\s*"([^"]+)")x"));
            return;
        }
        if (has("fpm.toml")) {
            *title = "fpm";
            add("name", first(text, R"x(\bname\s*=\s*"([^"]+)")x"));
            return;
        }
        if (has("stack.yaml") || has("cabal.project")) {
            *title = "Haskell";
            add("resolver", first(text, R"x(resolver:\s*(\S+))x"));
            return;
        }
        if (dir == root) break;
        dir = dir.substr(0, dir.find_last_of('/'));
    }
}
bool c_family(const std::string& lang) { return lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "hip"; }

}  // namespace

// What the Inspector's other sections are made from, and the ways to add
// a line of each kind.
struct App::InspectorFacts {
    std::vector<ILine>& L;
    LabUi& u;
    Doc& d;
    UiPaint& ui;
    int inner = 0;
    std::string path;      // the file's whole path
    u64 line = 0;          // the cursor's, from 0
    const Lsp::Inspected* in = nullptr;
    std::string kind, name, scope, lang, word;
    bool callable = false;
    std::vector<std::string> expands;  // a macro's expansion here, as clangd's hover gives it
    std::function<std::vector<std::pair<u32, std::array<float, 4>>>(const std::string&)> coloured;
    const LabTarget* target = nullptr;

    void head(const std::string& t, const std::string& right = {}) { L.push_back({ILine::kHead, t, {}, right, {}}); }
    void kv(const std::string& k, const std::string& v, Tint t = kTText) { L.push_back({ILine::kKv, k, v, {}, {}, kTMuted, t}); }
    void kv_code(const std::string& k, const std::string& v, Tint t = kTAccent) {
        L.push_back({ILine::kKvCode, k, v, {}, {}, kTMuted, t});
        if (coloured) L.back().runs = coloured(v);
    }
    void sub(const std::string& text, Tint t = kTMuted) {
        L.push_back({ILine::kText, "", {}, {}, {}});
        L.push_back({ILine::kText, text, {}, {}, {}, t, kTText, kTMuted, true});
    }
    void note(const std::string& text, Tint t = kTMuted, size_t most = 3) {
        std::string cur;
        size_t n = 0, at = 0;
        while (at <= text.size() && n < most) {
            size_t sp = text.find(' ', at);
            if (sp == std::string::npos) sp = text.size();
            const std::string w = text.substr(at, sp - at);
            const std::string with = cur.empty() ? w : cur + " " + w;
            if (!cur.empty() && ui.text_w(with, 11.5f) > inner) {
                L.push_back({ILine::kText, cur, {}, {}, {}, t});
                ++n;
                cur = w;
            } else {
                cur = with;
            }
            at = sp + 1;
        }
        if (!cur.empty() && n < most) L.push_back({ILine::kText, cur, {}, {}, {}, t});
    }
    // A place to go to (a line of a file), and a thing to do (a command, by its name in lab_mouse_down).
    void go(const std::string& label, const std::string& right, const std::string& file, u64 line1, Tint right_in = kTText) {
        ILine l{ILine::kItem, label, right, "file", file, kTText, right_in};
        l.line = line1, l.col = 1;
        L.push_back(std::move(l));
    }
    void cmd(const std::string& label, const std::string& right, const std::string& command, Tint right_in = kTText) {
        L.push_back({ILine::kItem, label, right, "command", command, kTText, right_in});
    }
    // A share as a bar: its label, the bar (back, a lighter share behind
    // front), the words at its right.
    void meter(const std::string& label, float back, float front, const std::string& right, Tint hue = kTAccent) {
        ILine l{ILine::kMeter, label, right, {}, {}, kTMuted, hue};
        l.segs.push_back({0, std::clamp(back, 0.0f, 1.0f), 0});
        l.segs.push_back({0, std::clamp(front, 0.0f, 1.0f), 1});
        L.push_back(std::move(l));
    }
    void code(const std::vector<std::string>& rows) {
        const int cw = std::max(1, ui.code_w("M", 11));
        const size_t per = static_cast<size_t>(std::max(12, (inner - 16) / cw));
        std::vector<std::string> out;
        for (const std::string& r : rows) {
            std::string rest = r;
            while (rest.size() > per && out.size() < 16) {
                size_t cut = rest.find_last_of(" ,(", per);
                cut = cut == std::string::npos || cut < per / 3 ? per : cut + 1;
                out.push_back(rest.substr(0, cut));
                rest = "    " + rest.substr(cut);
            }
            if (out.size() < 16) out.push_back(rest);
        }
        for (size_t k = 0; k < out.size(); ++k) {
            L.push_back({ILine::kCode, out[k], {}, out.size() == 1 ? "only" : k == 0 ? "first" : k + 1 == out.size() ? "last" : "", {}});
            if (coloured) L.back().runs = coloured(out[k]);
        }
    }
};

void App::lab_inspector_layout(int w, int h, FrameDesc& fd) {
    if (!lab_ || !lab_->inspector) return;  // (another of the right strip's: appright.cpp)
    const int width = inspector_px();
    if (!width || !ui_ || !ui_->ok() || fd.popup_count + 1 >= std::size(fd.popups)) return;
    LabUi& u = *lab_;
    UiPaint& ui = *ui_;
    const Chrome c = chrome();
    const int x0 = w - rstrip_px() - width, y0 = toolbar_px(), y1 = h - status_px();
    const int inner = width - pt(28);
    // What it inspects: the split in front, or (a terminal, a picture in
    // front) the split with text last in front.
    auto texty = [](const Doc& x) { return x.has_own_text() || x.md; };  // (a Markdown preview's: its file's)
    Pane* src = pane_;
    if (!texty(*pane_->doc)) {
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->id == u.text_pane && p->doc && texty(*p->doc)) src = p.get();
    } else {
        u.text_pane = pane_->id;
    }
    Doc& d = *src->doc;
    const Editor& ed = d.ed;
    u64 w0 = ed.cursor(), w1 = w0;
    {
        char ch;
        while (w0 > 0 && ed.cursor() - w0 < 120 && ed.buf.read(w0 - 1, &ch, 1) == 1 && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')) --w0;
        while (w1 < ed.buf.size() && w1 - ed.cursor() < 120 && ed.buf.read(w1, &ch, 1) == 1 && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')) ++w1;
    }
    if (std::string word = w1 > w0 ? ed.buf.text(w0, w1 - w0) : std::string(); d.id != u.word_doc || (w1 > w0 ? w0 : ~0ull) != u.word_off || word != u.word) {
        u.word_doc = d.id;
        u.word_off = w1 > w0 ? w0 : ~0ull;
        u.word_ns = now_ns();
        u.asked_off = ~0ull;
        u.word = std::move(word);
        if (u.insp.offset != ~0ull) u.insp = {}, ++u.hover_gen;
    }
    const u64 line = src->cur_line;
    u64 key = kFnvStart;
    auto mixk = [&](u64 v) { key = fnv1a_step(key, v); };
    for (u64 v : {d.id, ed.revision(), u64{ed.modified()}, line, u.word_off, u.hover_gen, u.gen + u.usb.size() * 7919, static_cast<u64>(width), static_cast<u64>(theme_gen_), git().gen(),
                  build_counts_.prob_gen, lsp_->diagnostics_generation()})
        mixk(v);
    // (What the other sections are made from: the profile, the stack depths, the
    // remarks, blame, the debugger, the tests, the lenses, the assembly, what came back.)
    {
        const Doc* asm_doc = assembly().asm_tab_of(&d);
        for (u64 v : {u.more_gen, static_cast<u64>(reinterpret_cast<uintptr_t>(profiling().prof_shown())), prof_gen_, static_cast<u64>(reinterpret_cast<uintptr_t>(stack_depth().graph().get())),
                      static_cast<u64>(reinterpret_cast<uintptr_t>(remarks_kept_.get())), static_cast<u64>(reinterpret_cast<uintptr_t>(d.blame.get())), d.blame_gen,
                      debug().stopped() ? debug().stops() + 1 + (u.live_retry ? debug_gen_ << 20 : 0) : 0, testing().gen(), lsp_->lenses_generation(d.id), asm_doc ? asm_doc->ed.revision() + 1 : 0})
            mixk(v);
    }
    if (key != u.insp_key) {
        u.insp_key = key;
        std::vector<ILine>& L = u.lines;
        L.clear();
        const std::string layout_wanted = std::exchange(u.layout_want, {});  // (what it was for the lines before)
        const std::string path = ed.path.empty() ? std::string() : full_path(ed.path);
        const std::string e = str_lower(fs::path(path).extension().string());
        auto heading = [&](const std::string& title, const std::string& right = {}) { L.push_back({ILine::kHead, title, {}, right, {}}); };
        auto kv = [&](const std::string& k, const std::string& v, Tint in = kTText) { L.push_back({ILine::kKv, k, v, {}, {}, kTMuted, in}); };
        auto title_line = [&](const std::string& s) { L.push_back({ILine::kTitle, s, {}, {}, {}}); };
        auto prose = [&](const std::string& text, Tint in = kTText, size_t most = 6, bool bold = false) {
            // Wrapped at the column's width, in pixels.
            std::string cur;
            size_t n = 0;
            size_t at = 0;
            while (at <= text.size() && n < most) {
                size_t sp = text.find(' ', at);
                if (sp == std::string::npos) sp = text.size();
                const std::string word = text.substr(at, sp - at);
                const std::string with = cur.empty() ? word : cur + " " + word;
                if (!cur.empty() && ui.text_w(with, 11.5f, bold) > inner) {
                    L.push_back({ILine::kText, cur, {}, {}, {}, in, kTText, kTMuted, bold});
                    ++n;
                    cur = word;
                } else {
                    cur = with;
                }
                at = sp + 1;
            }
            if (!cur.empty() && n < most) L.push_back({ILine::kText, cur, {}, {}, {}, in, kTText, kTMuted, bold});
        };
        const std::string text_line = ed.buf.text(ed.buf.line_start(line), std::min<u64>(ed.line_end(line) - ed.buf.line_start(line), 1000));
        const int ti = path.empty() ? -1 : lab_target_of(path);
        const LabTarget* target = ti >= 0 ? &u.targets[static_cast<size_t>(ti)] : nullptr;
        const LabTarget* fpga = nullptr;
        for (const LabTarget& t : u.targets)
            if (t.kind == LabTarget::kFpga) fpga = &t;
        bool said = false;
        std::smatch m;
        // An FPGA's constraint: the pin, and what the board wires it to.
        // (The patterns made once, not at each cursor move: std::regex's
        // making costs more than its search of a line.)
        if (fpga_kind(e)) {
            static const std::regex kPackagePin(R"(PACKAGE_PIN\s+(\w+))"), kIoStandard(R"(IOSTANDARD\s+(\w+))"),
                kGetPorts(R"(get_ports\s+\{?\s*(\w+(?:\[\d+\])?))"), kCreateClock(R"(create_clock\s+-period\s+([0-9.]+)\s+-name\s+(\w+))"),
                kMegahertz(R"re((?:FREQUENCY\s+PORT|set_frequency)\s+"?(\w+)"?\s+([0-9.]+))re");  // (an .lpf's, a .pcf's)
            if (u.xdc_doc != d.id || u.xdc_rev != ed.revision()) {  // (this file's own, as it is being edited)
                const std::string all = ed.buf.text(0, std::min<u64>(ed.buf.size(), 1 << 20));
                u.xdc_doc = d.id, u.xdc_rev = ed.revision();
                u.xdc_board = fpga_board_in(fs::path(path).stem().string(), all);
                u.xdc_pins.clear();
                u.xdc_set = pins_read(path, all);
                for (const PinSetting& s : u.xdc_set)
                    if (s.prop == "pin") u.xdc_pins[s.name] = s.value;
            }
            std::string pin, port, iostd;
            if (e == ".xdc") {
                if (std::regex_search(text_line, m, kPackagePin)) pin = m[1];
                if (std::regex_search(text_line, m, kIoStandard)) iostd = m[1];
                if (std::regex_search(text_line, m, kGetPorts)) port = m[1];
            } else {  // (the other makers': the line's port, its pin and standard on whichever lines they are)
                for (const PinSetting& s : u.xdc_set)
                    if (s.line == line + 1) port = s.name;
                for (const PinSetting& s : u.xdc_set)
                    if (!port.empty() && s.name == port) {
                        if (s.prop == "pin") pin = s.value;
                        if (s.prop == "iostd") iostd = s.value;
                    }
            }
            if (!pin.empty()) {
                heading("Pin", pin);
                title_line(port.empty() ? pin : port);
                kv("package", pin);
                if (!iostd.empty()) kv("standard", iostd + (iostd == "LVCMOS33" ? " \xC2\xB7 3.3 V" : ""));
                if (u.xdc_board && fpga_pin_names(*u.xdc_board).contains(pin)) kv("board", fpga_pin_names(*u.xdc_board).at(pin), kTAccent);
                said = true;
            } else if (std::regex_search(text_line, m, kCreateClock)) {
                heading("Clock", std::string(m[2]));
                char f[32];
                std::snprintf(f, sizeof f, "%.2f MHz", 1000.0 / std::atof(std::string(m[1]).c_str()));
                kv("period", std::string(m[1]) + " ns");
                kv("frequency", f, kTAccent);
                said = true;
            } else if (std::regex_search(text_line, m, kMegahertz)) {
                heading("Clock", std::string(m[1]));
                kv("frequency", std::string(m[2]) + " MHz", kTAccent);
                said = true;
            }
            if (!u.xdc_pins.empty()) {
                heading("Pins in this file", std::to_string(u.xdc_pins.size()));
                for (const auto& [p, pk] : u.xdc_pins) {
                    ILine l{ILine::kPort, "", p, pin_name(u.xdc_board, pk), pk};
                    l.bold = p == port;
                    l.tb = p == port ? kTAccent : kTText;
                    l.tc = kTMuted;
                    L.push_back(std::move(l));
                }
            }
        }
        // An HDL module: its ports, and where the constraints put each.
        if (!said && (e == ".sv" || e == ".v")) {
            // (The module's head found by hand: std::regex's search of 64 KB
            // for it, at each keystroke, took milliseconds when it came late.
            // Its ports and parameters are looked for in the head alone, by
            // patterns made once.)
            const std::string all = ed.buf.text(0, std::min<u64>(ed.buf.size(), 1 << 16));
            auto word_char = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
            size_t at = std::string::npos;
            std::string mod;
            for (size_t k = all.find("module"); k != std::string::npos && mod.empty(); k = all.find("module", k + 1)) {
                if (k > 0 && word_char(all[k - 1])) continue;
                size_t q = k + 6;
                if (q >= all.size() || !std::isspace(static_cast<unsigned char>(all[q]))) continue;
                while (q < all.size() && std::isspace(static_cast<unsigned char>(all[q]))) ++q;
                size_t r = q;
                while (r < all.size() && word_char(all[r])) ++r;
                if (r > q) at = k, mod = all.substr(q, r - q);
            }
            if (!mod.empty()) {
                const size_t end = all.find(");", at);
                const std::string header = all.substr(at, end == std::string::npos ? 4000 : end - at);
                heading("Module", fpga ? fpga->name : std::string());
                title_line(mod);
                std::vector<std::array<std::string, 3>> ports;  // direction, width, name
                static const std::regex port(R"((input|output|inout)\s+(?:wire|logic|reg)?\s*(\[[^\]]+\])?\s*(\w+))");
                for (auto it = std::sregex_iterator(header.begin(), header.end(), port); it != std::sregex_iterator(); ++it) ports.push_back({(*it)[1], (*it)[2], (*it)[3]});
                static const std::regex param(R"(parameter\s+(?:int\s+)?(\w+)\s*=\s*([^,\)\n]+))");
                for (auto it = std::sregex_iterator(header.begin(), header.end(), param); it != std::sregex_iterator(); ++it)
                    kv("parameter", std::string((*it)[1]) + " = " + std::string((*it)[2]), kTMuted);
                // (Where the constraints put each: a bus by its bits, which they name one by one.)
                HdlIndex head;
                std::vector<PinSetting> placed;
                if (fpga) {
                    head = hdl_index({{path, header + ");\nendmodule\n"}});
                    for (const auto& [name, pin] : fpga->pins) placed.push_back({name, "pin", pin, {}, 0});
                }
                const auto top = head.modules.find(mod);
                heading("Ports", std::to_string(ports.size()));
                for (const auto& p : ports) {
                    const bool here = p[2] == u.word;
                    ILine l{ILine::kPort, p[0] == "input" ? "\xE2\x86\x92" : p[0] == "output" ? "\xE2\x86\x90" : "\xE2\x86\x94", p[2], {}, p[1]};
                    l.ta = p[0] == "input" ? kTGreen : kTAmber;
                    l.tb = here ? kTAccent : kTText;
                    l.bold = here;
                    if (fpga) {
                        HdlPort whole;  // (as declared; by its name alone where the index has not read it)
                        whole.name = p[2], whole.range = p[1];
                        if (top != head.modules.end())
                            if (const auto q = std::ranges::find(top->second.ports, p[2], &HdlPort::name); q != top->second.ports.end()) whole = *q;
                        bool known = false;
                        std::vector<PinRow> bits = pins_rows(pins_of_port(top != head.modules.end() ? top->second : HdlModule{}, whole, placed, &known), placed, {});
                        const size_t of = bits.size();
                        std::erase_if(bits, [](const PinRow& r) { return r.pin.empty(); });
                        if (bits.empty()) {
                            l.c = "unplaced";
                            l.tc = kTFaint;
                        } else if (bits.size() < of || (!known && p[2] != bits[0].port.name)) {  // (some of its bits, or of how many is not known)
                            l.c = std::to_string(bits.size()) + (known ? " of " + std::to_string(of) : std::string()) + " placed";
                            l.tc = known ? kTAmber : kTAccent;
                        } else {
                            const std::string &a = bits.front().pin, &z = bits.back().pin;
                            const std::string from = pin_name(fpga->board, a), to = pin_name(fpga->board, z);
                            if (bits.size() == 1) {
                                l.c = a + (from.empty() ? "" : " " + from);
                            } else {  // (a bus's first and last: "L1…U16 led[7]…led[0]")
                                auto brief = [](const std::string& n) { return n.substr(0, n.find(" \xC2\xB7 ")); };
                                l.c = a + "\xE2\x80\xA6" + z + (from.empty() || to.empty() ? "" : " " + brief(from) + "\xE2\x80\xA6" + brief(to));
                            }
                            l.tc = kTAccent;
                        }
                    }
                    L.push_back(std::move(l));
                }
                said = true;
            }
        }
        // A microcontroller's peripheral or register.
        if (!said && target && target->kind == LabTarget::kStm32 && !u.word.empty()) {
            const size_t col = static_cast<size_t>(ed.cursor() - ed.buf.line_start(line));
            std::string periph, reg;
            const std::regex arrow(R"((\w+)->(\w+))");
            for (auto it = std::sregex_iterator(text_line.begin(), text_line.end(), arrow); it != std::sregex_iterator(); ++it) {
                const size_t a = static_cast<size_t>(it->position(0)), z = a + static_cast<size_t>(it->length(0));
                if (col >= a && col <= z) periph = (*it)[1], reg = (*it)[2];
            }
            if (periph.empty()) periph = u.word;
            // What the project's SVD says of it, else blit's own table where the
            // chip is one it is of (another family's are at other addresses).
            const ChipPlace p = chip_place(inspector_svd(), target->name, periph, reg);
            if (p.found) {
                heading(reg.empty() ? "Peripheral" : "Register", target->name);
                title_line(reg.empty() ? periph : periph + "->" + reg);
                if (p.reg) {
                    kv("address", hex32(p.base + p.offset), kTAccent);
                    kv("offset", "+" + hex32(p.offset).substr(6));
                    if (!p.reg_what.empty()) prose(p.reg_what, kTMuted, 3);
                }
                // (Its value now, while the board is stopped, and each of its fields', by the SVD.)
                if (!reg.empty() && debug().stopped()) {
                    const std::string pkey = periph + "->" + reg + "\x1f" + std::to_string(debug().stops());
                    if (u.periph_key != pkey) {
                        u.periph_key = pkey;
                        u.periph_lines.clear();
                        dbg().debug_periph_hover(periph, reg, [this, pkey](std::vector<std::string> lines) {
                            if (!lab_ || lab_->periph_key != pkey) return;
                            lab_->periph_lines = std::move(lines);
                            ++lab_->more_gen;
                            dirty_ = true;
                        });
                    }
                    heading("Now", "stopped");
                    bool fields = false;
                    for (const std::string& pl : u.periph_lines) {
                        if (pl.starts_with("= ")) {
                            kv("value", pl.substr(2), kTAccent);
                        } else if (pl.starts_with("  ")) {
                            const size_t eq = pl.find(" = ");
                            if (eq == std::string::npos) continue;
                            if (!fields) L.push_back({ILine::kText, "fields", {}, {}, {}, kTMuted, kTText, kTMuted, true}), fields = true;
                            std::string v = pl.substr(eq + 3);
                            if (const size_t two = v.find("  "); two != std::string::npos) v.resize(two);  // (its description left out)
                            L.push_back({ILine::kKvCode, pl.substr(2, eq - 2), v, "param", {}, kTMuted, kTText});
                        } else if (pl.starts_with("Not read") || pl.starts_with("Its value")) {
                            prose(pl, kTAmber, 2);
                        }
                    }
                    if (u.periph_lines.empty()) prose("Reading it\xE2\x80\xA6", kTMuted, 1);
                }
                kv("base", hex32(p.base), p.reg ? kTText : kTAccent);
                if (!p.bus.empty()) kv("bus", p.bus);
                if (!p.what.empty()) kv("what", p.what, kTMuted);
                if (!p.reg && !p.registers.empty()) {
                    heading("Registers");
                    for (const auto& [name, at] : p.registers) kv(name, hex32(at), kTMuted);
                }
                said = true;
            }
        }
        // A symbol: what the language servers say of it. Hover's words
        // taken apart: its kind and name for the title, the declaration in
        // the code font, the facts clangd (and others) write as "Type: …",
        // "→ …", "Size: …" as rows, the parameters each a row, the
        // comment; then where it is defined, declared and its type is
        // (each a place to click), how many references and
        // implementations it has, and the problem at it.
        if (!said && !u.word.empty() && !std::isdigit(static_cast<unsigned char>(u.word[0]))) {
            std::string server;
            bool ready = false;
            if (const std::string* s = lsp_->server_of(d.id, &ready)) server = *s;
            const Lsp::Inspected& in = u.insp;
            const bool answered = in.offset != ~0ull && in.offset == u.word_off;
            heading("Symbol", server);
            // (Code in the file's language, in the editor's colours.)
            const std::string lang = d.syntax.language();
            const ThemeColors tc = cfg_.theme(dark());
            auto coloured = [&](const std::string& code) {
                std::vector<std::pair<u32, std::array<float, 4>>> runs;
                for (const auto& [end, cap] : code_captures(lang, code)) {
                    const Rgb rgb = cap.empty() ? tc.foreground : tc.syntax_color(cap);
                    runs.push_back({end, {rgb.r, rgb.g, rgb.b, 1}});
                }
                return runs;
            };
            std::string kind, name = u.word, scope;
            std::vector<std::string> code, docs, expands;
            std::vector<std::array<std::string, 2>> facts, params;
            bool in_params = false, expanding = false;
            auto strip = [](std::string t) {
                while (!t.empty() && (t.back() == ' ' || t.back() == ':')) t.pop_back();
                size_t a = 0;
                while (a < t.size() && t[a] == ' ') ++a;
                return t.substr(a);
            };
            for (const InfoLine& l : in.hover) {
                std::string t = strip(l.text);
                if (l.kind == InfoLine::kRule) {
                    in_params = false;
                    continue;
                }
                if (l.kind == InfoLine::kHeading && kind.empty() && !t.empty()) {  // ("function step", "field position", "class Body")
                    const size_t sp = t.find(' ');
                    if (sp != std::string::npos && sp < 24) kind = t.substr(0, sp), name = strip(t.substr(sp + 1));
                    else name = t;
                    continue;
                }
                // (rust-analyzer's and gopls's memory facts: "size = 24 (0x18), align = 0x8, niches = 1",
                // "// size=24 (0x18), class=32 (0x20)", "offset = 8 (0x8)".)
                if (layout_facts(l.text, &facts)) continue;
                if (l.kind == InfoLine::kCode) {
                    if (l.text.starts_with("// Expands to")) expanding = true;  // (clangd's: a macro's expansion at this use, after its definition)
                    else if (expanding) {
                        if (!strip(l.text).empty() && expands.size() < 24) expands.push_back(l.text);
                    } else if (l.text.starts_with("// In ")) scope = l.text.substr(6);
                    else if (!strip(l.text).empty() && code.size() < 40) code.push_back(l.text);
                    continue;
                }
                expanding = false;
                if (t.empty()) {
                    in_params = false;
                    continue;
                }
                auto after = [&](std::string_view lead, const char* label) {
                    if (!t.starts_with(lead)) return false;
                    facts.push_back({label, strip(t.substr(lead.size()))});
                    return true;
                };
                if (after("\xE2\x86\x92 ", "returns") || after("Type: ", "type") || after("Value = ", "value") || after("Value: ", "value") || after("Offset: ", "offset") ||
                    after("Size: ", "size") || after("Provided by ", "from") || after("provided by ", "from") || after("Passed ", "passed"))
                    continue;
                if (t == "Parameters" || t == "Template parameters") {
                    in_params = true;
                    continue;
                }
                if (in_params && t.starts_with("- ")) {  // ("- double dt", "- int n = 3")
                    std::string p = strip(t.substr(2)), def;
                    if (const size_t eq = p.find(" = "); eq != std::string::npos) def = p.substr(eq), p = p.substr(0, eq);
                    size_t sp = p.find_last_of(" &*");
                    if (sp == std::string::npos || sp + 1 >= p.size()) params.push_back({"", p + def});
                    else params.push_back({p.substr(sp + 1), strip(p.substr(0, sp + 1)) + def});
                    continue;
                }
                if (docs.size() < 24) docs.push_back(t);
            }
            // (A server whose hover says the kind only in its code: the kind from the code's first line.)
            if (kind.empty() && !code.empty()) {
                kind = kind_from_code(code.front());
                if (code.front().empty()) code.erase(code.begin());
            }
            for (char& ch : kind) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (!in.expansion.empty()) {  // (rust-analyzer's own: the macro call here, expanded)
                expands.clear();
                std::istringstream lines(in.expansion);
                for (std::string x; std::getline(lines, x) && expands.size() < 24;)
                    if (!strip(x).empty()) expands.push_back(x);
            }
            L.push_back({ILine::kTitle, name, {}, kind, {}});
            // The declaration, wrapped at the column's width in the code font's characters.
            if (!code.empty()) {
                const int cw = std::max(1, ui.code_w("M", 11));
                const size_t per = static_cast<size_t>(std::max(12, (inner - pt(16)) / cw));
                // (Each row with its colours, cut from those of its whole line,
                // which the highlighter reads better than a piece of it.)
                std::vector<std::string> rows;
                std::vector<std::vector<std::pair<u32, std::array<float, 4>>>> row_runs;
                const Rgb fg = tc.foreground;
                for (const std::string& c0 : code) {
                    const auto whole = coloured(c0);
                    auto cut_runs = [&](size_t pre, size_t from, size_t len) {
                        std::vector<std::pair<u32, std::array<float, 4>>> out;
                        if (whole.empty()) return out;
                        if (pre) out.push_back({static_cast<u32>(pre), {fg.r, fg.g, fg.b, 1}});
                        u32 at = 0;
                        for (const auto& [end, rgb] : whole) {
                            const size_t a = std::max<size_t>(at, from), b = std::min<size_t>(end, from + len);
                            if (b > a) out.push_back({static_cast<u32>(pre + b - from), rgb});
                            at = end;
                        }
                        return out;
                    };
                    std::string c1 = c0;
                    size_t pre = 0, from = 0;
                    while (c1.size() > per && rows.size() < 12) {
                        size_t cut = c1.find_last_of(" ,(", per);
                        if (cut == std::string::npos || cut < per / 3) cut = per;
                        else ++cut;
                        rows.push_back(c1.substr(0, cut));
                        row_runs.push_back(cut_runs(pre, from, cut - pre));
                        std::string rest = c1.substr(cut);
                        size_t lead = 0;
                        while (lead < rest.size() && rest[lead] == ' ') ++lead;
                        from += cut - pre + lead;
                        pre = 4;
                        c1 = "    " + strip(rest);
                    }
                    if (rows.size() < 12) rows.push_back(c1), row_runs.push_back(cut_runs(pre, from, c1.size() - pre));
                }
                for (size_t k = 0; k < rows.size(); ++k) {
                    L.push_back({ILine::kCode, rows[k], {}, rows.size() == 1 ? "only" : k == 0 ? "first" : k + 1 == rows.size() ? "last" : "", {}});
                    L.back().runs = std::move(row_runs[k]);
                }
            }
            if (!scope.empty()) kv("in", scope, kTMuted);
            const size_t facts_at = L.size();  // (clangd's size and offset rows: dropped below for the layout's, which say more)
            for (const auto& f : facts) {
                const bool codey = f[0] == "type" || f[0] == "returns" || f[0] == "value";
                L.push_back({codey ? ILine::kKvCode : ILine::kKv, f[0], f[1], {}, {}, kTMuted, codey ? kTAccent : kTText});
                if (codey) L.back().runs = coloured(f[1]);
            }
            if (!params.empty()) {
                L.push_back({ILine::kText, "parameters", {}, {}, {}, kTMuted, kTText, kTMuted, true});
                for (const auto& p : params) {
                    L.push_back({ILine::kKvCode, p[0], p[1], "param", {}, kTMuted, kTText});
                    L.back().runs = coloured(p[1]);
                }
            }
            // What the editor's colours say of the name (the server's kind of
            // token and its modifiers there): static, const, virtual, a member, ...
            {
                std::vector<std::string> traits;
                const std::vector<SemanticToken>* toks = lsp_->tokens(d.id);
                const std::vector<std::string>* mods = lsp_->token_modifiers(d.id);
                if (toks && mods)
                    for (const SemanticToken& tk : *toks) {
                        if (tk.start > u.word_off || tk.end <= u.word_off) continue;
                        static const std::pair<std::string_view, std::string_view> kWords[] = {
                            {"static", "static"}, {"readonly", "const"}, {"virtual", "virtual"}, {"abstract", "abstract"}, {"deprecated", "deprecated"},
                            {"async", "async"}, {"defaultLibrary", "standard library"}, {"classScope", "a member"}, {"functionScope", "local"},
                            {"fileScope", "this file only"}, {"globalScope", "global"}, {"usedAsMutableReference", "passed to change"},
                            {"usedAsMutablePointer", "passed to change"}, {"constructorOrDestructor", "constructor or destructor"}, {"dependentName", "dependent name"}};
                        for (size_t b = 0; b < mods->size() && b < 32; ++b) {
                            if (!((tk.mods >> b) & 1)) continue;
                            for (const auto& [mod, word] : kWords)
                                if ((*mods)[b] == mod && std::ranges::find(traits, word) == traits.end()) traits.emplace_back(word);
                        }
                        break;
                    }
                if (!traits.empty()) {
                    std::string t;
                    for (const std::string& word : traits) t += (t.empty() ? "" : " \xC2\xB7 ") + word;
                    kv("is", t);
                }
            }
            // Where it is in memory (C and C++, from Clang's layout of its
            // record): a type's size, alignment and padding; a field's offset,
            // size and bits; a variable's size; and below, the record's
            // fields, each byte accounted for.
            const RecordLayout* lay = nullptr;  // (the record to lay out)
            const LayoutRow* mine = nullptr;     // (the field at the cursor in it, or the variable's own)
            u64 lay_size = 0;
            {
                const bool cxx = c_family(lang);
                const bool record = kind == "struct" || kind == "class" || kind == "union";
                const bool field = kind == "field";
                const bool var = kind == "variable" || kind == "param" || kind == "parameter";
                std::string type;
                for (const auto& f : facts)
                    if (f[0] == "type") type = f[1];
                if (const size_t aka = type.find(" (aka "); aka != std::string::npos) type.resize(aka);
                const bool refers = !type.empty() && type.find('&') != std::string::npos && type.find('(') == std::string::npos;  // (a reference: its type's size, not the reference's)
                while (!type.empty() && (type.back() == '&' || type.back() == ' ')) type.pop_back();
                std::string container = scope;
                if (const size_t lt = container.find('<'); lt != std::string::npos) container.clear();  // (a template's member: no one record)
                std::vector<std::string> names, types;
                if (record && !name.empty() && name.find('<') == std::string::npos) names.push_back(name);
                if (field && !container.empty()) names.push_back(container);
                if ((field || var) && !type.empty() && type.find("auto") == std::string::npos) types.push_back("__typeof__(" + type + ")");
                if (cxx && answered && (!names.empty() || !types.empty())) {
                    std::string lk = std::to_string(d.id) + "\x1f" + std::to_string(ed.revision()) + "\x1f";
                    for (const std::string& n : names) lk += n + "\x1f";
                    for (const std::string& t : types) lk += t + "\x1f";
                    if (lk != layout_wanted) {
                        const bool typed = u.layout_doc == d.id && u.layout_rev != ed.revision();
                        u.layout_doc = d.id, u.layout_rev = ed.revision();
                        u.layout_due = typed ? now_ns() + 350'000'000ull : 0;
                    }
                    u.layout_want = lk;
                    if (lk != u.layout_key && !u.layout_busy && now_ns() >= u.layout_due) {
                        u.layout_key = lk;
                        u.layouts.clear();
                        u.layout_why.clear();
                        std::string why;
                        u.layout_busy = clang_tools().struct_layout_ask(d, names, types, "-inspector", [this, lk](std::vector<RecordLayout> all, std::string first) {
                            if (!lab_) return;
                            LabUi& v = *lab_;
                            v.layout_busy = false;
                            if (v.layout_key != lk) return;
                            v.layouts = std::move(all);
                            v.layout_why = first;
                            ++v.hover_gen;
                            dirty_ = true;
                        }, &why);
                        if (!u.layout_busy) u.layout_why = why;
                    }
                    if (lk == u.layout_key) {
                        auto named = [&](const std::string& n) -> const RecordLayout* {
                            for (const RecordLayout& x : u.layouts)
                                if (x.name == n || x.name.ends_with("::" + n) || x.name == "struct " + n) return &x;
                            return nullptr;
                        };
                        const RecordLayout* probe = nullptr;
                        for (const RecordLayout& x : u.layouts)
                            if (x.name == "__blit_layout_of0") probe = &x;
                        if (record) lay = named(name);
                        if (field && !container.empty() && (lay = named(container)))
                            for (const LayoutRow& r : lay->rows)
                                if (r.depth == 0 && !r.padding && r.name == name) mine = &r;
                        const LayoutRow* own = nullptr;  // (the variable's or field's own type, from the probe)
                        if (probe)
                            for (const LayoutRow& r : probe->rows)
                                if (r.depth == 0 && r.name == "__blit_v") own = &r;
                        if (lay) {
                            lay_size = lay->size;
                        } else if (probe && own) {
                            // (A variable: its type's layout is the probe's, a level down.)
                            lay_size = own->bit_from >= 0 ? 0 : own->size;
                        }
                        auto bytes = [](u64 n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); };
                        auto bits_of = [&](const LayoutRow& r) {
                            if (r.bit_from >= 0) return std::to_string(r.bit_to - r.bit_from + 1) + " bits";
                            return bytes(r.size) + " \xC2\xB7 " + std::to_string(r.size * 8) + " bits";
                        };
                        if ((record && lay) || (field && mine) || (own && (field || var))) {
                            const auto from = L.begin() + static_cast<std::ptrdiff_t>(std::min(facts_at, L.size()));
                            L.erase(std::remove_if(from, L.end(), [](const ILine& x) { return x.kind == ILine::kKv && (x.a == "size" || x.a == "offset"); }), L.end());
                        }
                        if (record && lay) {
                            kv("size", bytes(lay->size) + " \xC2\xB7 align " + std::to_string(lay->align));
                            if (const u64 l = speed().cache_line(); lay->size > l) kv("cache lines", std::to_string((lay->size + l - 1) / l) + " (" + std::to_string(l) + " bytes each)");
                            if (const u64 pad = lay->padding(); pad) kv("padding", bytes(pad) + " (" + std::to_string(pad * 100 / std::max<u64>(1, lay->size)) + "%)", kTAmber);
                            else kv("padding", "none", kTMuted);
                        }
                        if (field && mine) {
                            kv("offset", mine->bit_from >= 0 ? "byte " + std::to_string(mine->offset) + ", bits " + std::to_string(mine->bit_from) + "\xE2\x80\x93" + std::to_string(mine->bit_to)
                                                             : "byte " + std::to_string(mine->offset));
                            kv("size", bits_of(*mine));
                        } else if (own && (field || var)) {
                            kv(refers ? "refers to" : "size", bits_of(*own));  // (a reference: what it refers to)
                        }
                        // (A variable or field of a record's type: that record's layout, from the probe.)
                        if (!lay && probe && own && own->bit_from < 0) {
                            static RecordLayout of_type;  // (only for this build of the lines: copied into L below)
                            of_type = {};
                            of_type.kind = "type";
                            of_type.name = own->type;
                            of_type.size = own->size;
                            of_type.align = probe->align;
                            for (const LayoutRow& r : probe->rows)
                                if (r.depth >= 1) {
                                    LayoutRow c2 = r;
                                    c2.depth -= 1;
                                    of_type.rows.push_back(std::move(c2));
                                }
                            if (!of_type.rows.empty()) lay = &of_type;
                        }
                    }
                }
            }
            if (!docs.empty()) {
                L.push_back({ILine::kText, "", {}, {}, {}});
                for (const std::string& t : docs) prose(t, kTText, 6);
            }
            // Where it is, each a place to go to.
            const std::string here_path = path;
            auto place = [&](const char* label, const LspLocation& at) {
                if (!at.valid()) return;
                const bool here = at.path == here_path && at.line == line;
                std::string shown = fs::path(at.path).filename().string() + ":" + std::to_string(at.line + 1);
                if (here) shown += "  (here)";
                ILine l{ILine::kLink, label, shown, {}, at.path, kTMuted, here ? kTMuted : kTAccent};
                l.line = at.line + 1, l.col = at.character + 1, l.utf16 = lsp_->counts_utf16();
                L.push_back(std::move(l));
            };
            if (in.def.valid() || in.decl.valid() || in.type.valid() || in.refs >= 0 || in.impls > 0) {
                L.push_back({ILine::kText, "", {}, {}, {}});
                place("defined", in.def);
                if (in.decl.valid() && (in.decl.path != in.def.path || in.decl.line != in.def.line)) place("declared", in.decl);
                if (in.type.valid() && (in.type.path != in.def.path || in.type.line != in.def.line)) place("its type", in.type);
                if (in.refs >= 0) kv("references", in.refs == 0 ? std::string("none") : std::to_string(in.refs), in.refs ? kTText : kTMuted);
                // (Where they are: each file, with how many, its first a place to go to.)
                {
                    std::vector<std::pair<std::string, std::vector<const LspLocation*>>> by_file;
                    for (const LspLocation& r : in.ref_at) {
                        auto it = std::ranges::find(by_file, r.path, &std::pair<std::string, std::vector<const LspLocation*>>::first);
                        if (it == by_file.end()) by_file.push_back({r.path, {}}), it = by_file.end() - 1;
                        it->second.push_back(&r);
                    }
                    std::ranges::stable_sort(by_file, [&](const auto& x, const auto& y) { return (x.first == here_path) > (y.first == here_path) || ((x.first == here_path) == (y.first == here_path) && x.second.size() > y.second.size()); });
                    for (size_t k = 0; k < by_file.size() && k < 8; ++k) {
                        const LspLocation& first = *by_file[k].second.front();
                        ILine l{ILine::kItem, fs::path(first.path).filename().string(), by_file[k].second.size() == 1 ? "line " + std::to_string(first.line + 1) : std::to_string(by_file[k].second.size()) + " here, first at " + std::to_string(first.line + 1), "file", first.path};
                        l.line = first.line + 1, l.col = first.character + 1, l.utf16 = lsp_->counts_utf16();
                        L.push_back(std::move(l));
                    }
                    if (by_file.size() > 8) prose("and in " + std::to_string(by_file.size() - 8) + " more files", kTMuted, 1);
                }
                // (This file's: every place it is named, and of those the ones the server says read or write it.)
                if (const i32 all = std::max(0, in.mentions) + std::max(0, in.reads) + std::max(0, in.writes); all > 0) {
                    std::string t = std::to_string(all) + (all == 1 ? " mention" : " mentions");
                    if (in.writes > 0) t += " \xC2\xB7 " + std::to_string(in.writes) + (in.writes == 1 ? " writes it" : " write it");
                    if (in.reads > 0) t += " \xC2\xB7 " + std::to_string(in.reads) + (in.reads == 1 ? " reads it" : " read it");
                    kv("in this file", t);
                }
                if (in.impls > 1 || (in.impls == 1 && kind == "method")) kv("overrides", std::to_string(in.impls));
            }
            // Its calls and its types: each a place to go to.
            auto items = [&](const char* title, const std::vector<LspHierItem>& list) {
                if (list.empty()) return;
                L.push_back({ILine::kText, "", {}, {}, {}});
                L.push_back({ILine::kText, title + std::string(" (") + std::to_string(list.size()) + ")", {}, {}, {}, kTMuted, kTText, kTMuted, true});
                for (size_t k = 0; k < list.size() && k < 12; ++k) {
                    const LspHierItem& item = list[k];
                    ILine l{ILine::kItem, item.name, fs::path(item.at.path).filename().string() + ":" + std::to_string(item.at.line + 1), {}, item.at.path};
                    l.line = item.at.line + 1, l.col = item.at.character + 1, l.utf16 = lsp_->counts_utf16();
                    L.push_back(std::move(l));
                }
                if (list.size() > 12) prose("and " + std::to_string(list.size() - 12) + " more", kTMuted, 1);
            };
            const bool callable = kind == "function" || kind == "method" || kind == "constructor" || kind == "destructor" || kind == "operator";
            items(callable ? "called by" : "used in", in.callers);
            items("calls", in.callees);
            items("derives from", in.supertypes);
            items("derived by", in.subtypes);
            // The record's layout: a bar of its bytes, then each field's offset,
            // name, type and size, and each hole among them.
            if (lay && !lay->rows.empty() && lay_size) {
                std::string shown_name = lay->name;
                if (shown_name.size() > 28) shown_name = shown_name.substr(0, 27) + "\xE2\x80\xA6";
                heading("Layout", shown_name);
                ILine bar{ILine::kBar, {}, {}, {}, {}};
                bool odd = false;
                const float total = static_cast<float>(lay_size);
                for (const LayoutRow& r : lay->rows) {
                    if (r.depth != 0) continue;
                    const u64 sz = r.bit_from >= 0 ? 0 : r.size;
                    const float a0 = static_cast<float>(r.offset) / total + (r.bit_from >= 0 ? static_cast<float>(r.bit_from) / 8.0f / total : 0.0f);
                    const float a1 = r.bit_from >= 0 ? a0 + static_cast<float>(r.bit_to - r.bit_from + 1) / 8.0f / total : static_cast<float>(r.offset + sz) / total;
                    const float what = r.padding ? 2.0f : &r == mine ? 3.0f : (odd = !odd) ? 0.0f : 1.0f;
                    if (a1 > a0) bar.segs.push_back({a0, std::min(1.0f, a1), what});
                }
                // (Where each cache line starts, when there are few enough to tell apart.)
                if (const u64 one = speed().cache_line(); lay_size > one && lay_size <= one * 32)
                    for (u64 b = one; b < lay_size; b += one) bar.segs.push_back({static_cast<float>(b) / total, static_cast<float>(b) / total, 4.0f});
                L.push_back(std::move(bar));
                // (A member's own fields under it, one level down, unless they
                // are a library's insides: std::'s, or one with no name.)
                std::vector<const LayoutRow*> listed;
                bool inside_library = false;
                for (const LayoutRow& r : lay->rows) {
                    if (r.depth == 0) inside_library = r.type.find("std::") != std::string::npos || r.type.find("__") != std::string::npos;
                    if (r.depth > 1 || (r.depth == 1 && (inside_library || r.name.find('/') != std::string::npos || (!r.padding && !r.size && r.bit_from < 0)))) continue;
                    listed.push_back(&r);
                }
                std::map<const LayoutRow*, std::string> hole_after;
                auto lay_row = [&](const LayoutRow& r, bool flat) {
                    std::string off = std::to_string(r.offset);
                    if (r.bit_from >= 0) off += ":" + std::to_string(r.bit_from) + "\xE2\x80\x93" + std::to_string(r.bit_to);
                    const std::string size = r.bit_from >= 0 ? std::to_string(r.bit_to - r.bit_from + 1) + " bits" : std::to_string(r.size) + " B";
                    std::string type = r.type;
                    for (const char* q : {"class ", "struct ", "union ", "enum "})
                        if (type.starts_with(q)) type.erase(0, std::strlen(q));
                    const auto af = flat && r.padding ? hole_after.find(&r) : hole_after.end();
                    ILine row{ILine::kLayRow, off, std::string(flat ? 0 : r.depth * 2, ' ') + (r.padding ? std::string("padding") : r.base ? type : r.name),
                              r.padding ? (af != hole_after.end() && !af->second.empty() ? "after " + af->second : std::string()) : r.base ? std::string() : type, size};
                    row.ta = r.padding ? kTAmber : &r == mine ? kTAccent : r.base || r.depth ? kTMuted : kTText;
                    row.bold = &r == mine;
                    L.push_back(std::move(row));
                };
                // A big record: first what matters in it (its largest fields,
                // its holes, largest first), then its first rows, and the rest
                // in a table a click away.
                constexpr size_t kMost = 30, kFirst = 16, kTop = 5;
                if (listed.size() > kMost) {
                    std::vector<const LayoutRow*> fields, holes;
                    u64 hole_bytes = 0;
                    std::map<const LayoutRow*, std::string> after;  // (a hole: the field it comes after)
                    std::string last;
                    for (const LayoutRow& r : lay->rows) {
                        if (r.depth != 0) continue;
                        if (r.padding) holes.push_back(&r), hole_bytes += r.size, after[&r] = last;
                        else if (r.bit_from < 0) fields.push_back(&r);
                        if (!r.padding) last = r.name;
                    }
                    hole_after = std::move(after);
                    auto by_size = [](const LayoutRow* x, const LayoutRow* y) { return x->size > y->size; };
                    std::ranges::stable_sort(fields, by_size);
                    std::ranges::stable_sort(holes, by_size);
                    L.push_back({ILine::kText, "largest fields", {}, {}, {}, kTMuted, kTText, kTMuted, true});
                    for (size_t k = 0; k < fields.size() && k < kTop; ++k) lay_row(*fields[k], true);
                    if (!holes.empty()) {
                        L.push_back({ILine::kText, std::to_string(holes.size()) + (holes.size() == 1 ? " hole, " : " holes, ") + std::to_string(hole_bytes) + " bytes", {}, {}, {}, kTAmber, kTText, kTMuted, true});
                        for (size_t k = 0; k < holes.size() && k < kTop; ++k) lay_row(*holes[k], true);
                    }
                    L.push_back({ILine::kText, "in order", {}, {}, {}, kTMuted, kTText, kTMuted, true});
                }
                const size_t first = listed.size() > kMost ? kFirst : listed.size();
                for (size_t k = 0; k < first; ++k) lay_row(*listed[k], false);
                if (listed.size() > first) {
                    // (The rest, and every row deeper down: the command's table.)
                    ILine all{ILine::kItem, "All " + std::to_string(listed.size()) + " rows, in a table", "", "command", "layout"};
                    L.push_back(std::move(all));
                }
            } else if (u.layout_busy && !u.layout_key.empty()) {
                prose("Laying it out with Clang\xE2\x80\xA6", kTMuted, 1);
            }
            // The problem at the name, if any.
            if (const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id))
                for (const Diagnostic& x : *diags) {
                    if (x.start > u.word_off + u.word.size() || std::max(x.end, x.start + 1) <= u.word_off) continue;
                    prose((x.severity == 1 ? "error: " : x.severity == 2 ? "warning: " : "") + x.message, x.severity == 1 ? kTRed : x.severity == 2 ? kTAmber : kTMuted, 4);
                    break;
                }
            if (!answered) {
                if (server.empty()) prose("No language server for this file.", kTMuted);
                else if (!ready) prose(server + " is starting\xE2\x80\xA6", kTMuted);
                else if (u.asked_off != ~0ull) prose("Asking " + server + "\xE2\x80\xA6", kTMuted);
            } else if (in.hover.empty() && !in.def.valid() && !in.decl.valid() && in.refs <= 0 && in.waiting == 0) {
                prose(server + " knows nothing of " + u.word + " here.", kTMuted, 2);
            }
            {
                InspectorFacts more{L, u, d, ui, inner, path, line, &in, kind, name, scope, lang, u.word, callable, expands, coloured, target};
                inspector_symbol_more(more);
            }
            said = true;
        }
        // The target the file builds for.
        if (target) {
            heading("Target");
            title_line(target->name);
            prose(target->sub, kTMuted, 2);
            const UsbDevice* probe = probe_for(u.usb, target->kind);
            if (on_usb(target->kind))
                kv(target->kind == LabTarget::kFpga ? "jtag" : "probe", probe ? probe_name(*probe) : std::string("none plugged in"), probe ? kTGreen : kTMuted);
            if (!target->image.empty())
                kv("image", fs::path(target->image).filename().string() + " \xC2\xB7 " + clock_text(target->kind == LabTarget::kHost && u.built_at && !u.built_failed ? u.built_at : target->image_time));
        }
        // The file.
        if (!path.empty()) {
            heading("File");
            kv("lines", std::to_string(ed.buf.line_count()) + (ed.modified() ? " \xC2\xB7 unsaved" : ""));
            u64 added = 0, changed = 0, removed = 0;
            for (const GitHunk& k : d.hunks) {
                if (k.kind == GitHunk::kAdded) added += k.count;
                else if (k.kind == GitHunk::kModified) changed += k.count;
                else removed += k.removed;
            }
            if (added || changed || removed) {
                std::string g;
                if (added) g += "+" + std::to_string(added) + " ";
                if (changed) g += "~" + std::to_string(changed) + " ";
                if (removed) g += "-" + std::to_string(removed);
                kv("git", g, kTAmber);
            } else {
                kv("git", "as committed", kTMuted);
            }
            u32 errs = 0, warns = 0;
            if (const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id))
                for (const Diagnostic& x : *diags) errs += x.severity == 1, warns += x.severity == 2;
            if (errs || warns) kv("problems", std::to_string(errs) + " errors \xC2\xB7 " + std::to_string(warns) + " warnings", errs ? kTRed : kTAmber);
            else kv("problems", "none", kTMuted);
            const ThemeColors tc = cfg_.theme(dark());
            const std::string lang = d.syntax.language();
            InspectorFacts more{L, u, d, ui, inner, path, line, nullptr, {}, {}, {}, lang, u.word, false, {}, [&](const std::string& code) {
                                    std::vector<std::pair<u32, std::array<float, 4>>> runs;
                                    for (const auto& [end, cap] : code_captures(lang, code)) {
                                        const Rgb rgb = cap.empty() ? tc.foreground : tc.syntax_color(cap);
                                        runs.push_back({end, {rgb.r, rgb.g, rgb.b, 1}});
                                    }
                                    return runs;
                                },
                                target};
            inspector_file_more(more);
        }
        if (L.empty()) L.push_back({ILine::kText, "Nothing at the cursor.", {}, {}, {}, kTMuted});
    }

    // The window: a docked panel, its header, then the lines.
    static constexpr u32 kNone = 0;
    Popup& p = fd.popups[fd.popup_count++];
    p = Popup{};
    p.x = x0, p.y = y0, p.w = width, p.h = y1 - y0;
    p.cols = p.rows = 1;
    p.cells = &kNone;
    p.pad_x = p.w;
    p.border_px = 0;
    ui.over_popups();
    ui.unclip();
    ui.rect(x0, y0, width, y1 - y0, c.chrome);
    ui.rect(x0, y0, std::max(1, pt(1)), y1 - y0, c.line);
    paint_ground(fd, PaintPart::kInspector, {x0, y0, x0 + width, y1}, "Inspector");
    const int hh = head_px();
    ui.text(x0 + pt(14), y0, hh, "Inspector", 12.5f, c.text, true);
    {
        const int b = pt(22), bx = x0 + width - pt(8) - b, by = y0 + (hh - b) / 2;
        u.spots.erase(std::remove_if(u.spots.begin(), u.spots.end(), [](const LabUi::Spot& s) { return s.command == "\x02"; }), u.spots.end());
        const bool hot = u.hover >= 0 && static_cast<size_t>(u.hover) < u.spots.size() && u.spots[static_cast<size_t>(u.hover)].command == "\x02";
        if (hot) ui.rect(bx, by, b, b, c.hover, static_cast<float>(pt(5)));
        ui.icon(UiIcon::kMinus, bx + (b - pt(14)) / 2, by + (b - pt(14)) / 2, pt(14), c.muted);
        u.spots.push_back({bx, by, bx + b, by + b, 0, "\x02", {}});
        paint_hit(fd, PaintPart::kInspector, {bx, by, bx + b, by + b}, "button", "Hide");
    }
    ui.rect(x0, y0 + hh - 1, width, 1, c.line);
    ui.clip(x0 + pt(1), y0 + hh, x0 + width, y1);
    const int lx = x0 + pt(14), lr = x0 + width - pt(14);
    // (Scrolled by the wheel when it is taller than the room: lab_wheel. A
    // symbol of another place starts at the top.)
    if (u.insp_key_shown != u.word_off) u.insp_key_shown = u.word_off, u.insp_scroll = 0;
    u.insp_room = y1 - (y0 + hh);
    u.insp_scroll = std::clamp(u.insp_scroll, 0, std::max(0, u.insp_content - u.insp_room + pt(16)));
    const int y_top = y0 + hh + pt(8) - u.insp_scroll;
    int y = y_top;
    const int lh = pt(19);
    // (The places to go to, as last drawn: a click on one opens it.)
    u.spots.erase(std::remove_if(u.spots.begin(), u.spots.end(), [](const LabUi::Spot& s) { return s.command.starts_with("\x05") || s.command.starts_with("\x06"); }), u.spots.end());
    auto place_of = [](const ILine& l) { return "\x05" + std::to_string(l.line) + (l.utf16 ? ":u" : ":") + std::to_string(l.col) + ":" + l.d; };
    // A code well's colour: a little of the way from the panel to the text.
    float well[4];
    for (int k = 0; k < 3; ++k) well[k] = c.chrome[k] + (c.text[k] - c.chrome[k]) * (c.dark ? 0.06f : 0.045f);
    well[3] = 1;
    // A line of code in its colours (one, with none known), cut at `most` pixels.
    auto code_runs = [&](int x, int y_, int h_, const ILine& l, const float* plain, int most, bool value = false) {
        const std::string& text = value ? l.b : l.a;
        if (l.runs.empty() || ui.code_w(text, 11) > most) {
            ui.code(x, y_, h_, text, 11, plain, most);
            return;
        }
        u32 at = 0;
        int px = x;
        for (const auto& [end, rgb] : l.runs) {
            if (end <= at || end > text.size()) continue;
            const std::string_view part = std::string_view(text).substr(at, end - at);
            ui.code(px, y_, h_, part, 11, rgb.data());
            px += ui.code_w(part, 11);
            at = end;
        }
        if (at < text.size()) ui.code(px, y_, h_, std::string_view(text).substr(at), 11, plain);
    };
    for (size_t i = 0; i < u.lines.size(); ++i) {
        const ILine& l = u.lines[i];
        if (y > y1 + pt(40)) {  // (below the room: only how tall it is counted)
            y += l.kind == ILine::kHead ? pt(36) : l.kind == ILine::kTitle ? pt(26) : l.kind == ILine::kBar ? pt(27) : lh;
            continue;
        }
        switch (l.kind) {
            case ILine::kHead: {
                if (i > 0) {
                    y += pt(8);
                    ui.rect(lx, y, lr - lx, std::max(1, pt(1)), c.line);
                    y += pt(8);
                }
                std::string up = l.a;
                for (char& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                const int tw = ui.text(lx, y, pt(18), up, 10, c.accent, true);
                if (!l.c.empty()) ui.text_end(lr, y, pt(18), l.c, 10.5f, c.faint);
                (void)tw;
                y += pt(20);
                break;
            }
            case ILine::kTitle: {
                // Its kind as a small badge before the name ("function", "field").
                int at = lx;
                if (!l.c.empty()) {
                    const int bw = ui.text_w(l.c, 9.5f, true) + pt(10), bh = pt(16), by = y + (pt(22) - bh) / 2;
                    const float* hue = l.c == "function" || l.c == "method" || l.c == "constructor" ? c.blue
                                       : l.c == "class" || l.c == "struct" || l.c == "type" || l.c == "enum" || l.c == "union" || l.c == "alias" ? c.purple
                                       : l.c == "macro" ? c.amber
                                                        : c.green;
                    ui.rect(at, by, bw, bh, hue, static_cast<float>(pt(4)), 0.16f);
                    ui.text(at + pt(5), by, bh, l.c, 9.5f, hue, true);
                    at += bw + pt(7);
                }
                ui.text(at, y, pt(22), l.a, 14, c.text, true, lr - at);
                y += pt(26);
                break;
            }
            case ILine::kCode: {
                // A row of the declaration, on a well that rounds at its first and last rows.
                const int ch2 = pt(17), pad = pt(8);
                const bool first = l.c == "first" || l.c == "only", last = l.c == "last" || l.c == "only";
                const int top = y - (first ? pt(5) : 0), bottom = y + ch2 + (last ? pt(5) : 0);
                const int r4 = pt(4);  // (a row that does not end the well reaches into the next, which covers its rounding)
                ui.rect(lx, top, lr - lx, bottom - top + (last ? 0 : r4), well, first || last ? static_cast<float>(r4) : 0);
                code_runs(lx + pad, y, ch2, l, c.text, lr - lx - 2 * pad);
                y = bottom + (last ? pt(6) : 0);
                break;
            }
            case ILine::kKv:
                ui.text(lx, y, lh, l.a, 11.5f, c.muted, false, pt(78));
                ui.text(lx + pt(84), y, lh, l.b, 11.5f, tint(c, l.tb), false, lr - lx - pt(84));
                y += lh;
                break;
            case ILine::kKvCode:
                ui.text(lx + (l.c == "param" ? pt(8) : 0), y, lh, l.a, 11.5f, c.muted, false, pt(72));  // (a parameter: under its heading)
                code_runs(lx + pt(84), y, lh, l, tint(c, l.tb), lr - lx - pt(84), true);
                y += lh;
                break;
            case ILine::kMeter: {
                // A share: its label, a bar (the lighter share behind, the share
                // in front, in its colour), the words at its right.
                ui.text(lx, y, lh, l.a, 11.5f, c.muted, false, pt(78));
                const int rw = ui.text_w(l.b, 11.5f), bx = lx + pt(84), bw = std::max(pt(20), lr - bx - rw - pt(10));
                const int bh = pt(8), by = y + (lh - bh) / 2;
                const float* hue = tint(c, l.tb);
                ui.rect(bx, by, bw, bh, c.faint, static_cast<float>(bh / 2), 0.22f);
                if (l.segs.size() >= 2) {
                    const int back = static_cast<int>(std::lround(static_cast<float>(bw) * l.segs[0][1])), front = static_cast<int>(std::lround(static_cast<float>(bw) * l.segs[1][1]));
                    if (back > front) ui.rect(bx, by, std::max(back, pt(2)), bh, hue, static_cast<float>(bh / 2), 0.32f);
                    if (l.segs[1][1] > 0) ui.rect(bx, by, std::max(front, pt(2)), bh, hue, static_cast<float>(bh / 2));
                }
                ui.text_end(lr, y, lh, l.b, 11.5f, c.text);
                y += lh;
                break;
            }
            case ILine::kBar: {
                // The record's bytes as a bar: its fields taking turns in two
                // tones, holes amber and hatched, the one at the cursor lit.
                // Each stretch at least a few pixels (a big array does not hide
                // the small fields), the rest shared by their sizes; the cache
                // lines' starts cut across it.
                const int bh = pt(14), by = y + pt(3), bw = lr - lx, least = std::max(2, pt(3));
                ui.rect(lx, by, bw, bh, c.faint, static_cast<float>(pt(3)), 0.25f);
                std::vector<const std::array<float, 3>*> parts;
                float sum = 0;
                for (const auto& sg : l.segs)
                    if (sg[2] < 4.0f) parts.push_back(&sg), sum += sg[1] - sg[0];
                const int n = static_cast<int>(parts.size());
                const bool room = n * least < bw;
                std::vector<int> xs(parts.size() + 1, lx);
                for (int k = 0; k < n; ++k) {
                    const float share = sum > 0 ? ((*parts[static_cast<size_t>(k)])[1] - (*parts[static_cast<size_t>(k)])[0]) / sum : 0;
                    const float wk = room ? static_cast<float>(least) + static_cast<float>(bw - n * least) * share : static_cast<float>(bw) * share;
                    xs[static_cast<size_t>(k) + 1] = lx + static_cast<int>(std::lround(static_cast<float>(xs[static_cast<size_t>(k)] - lx) + wk));
                }
                if (n) xs.back() = lx + bw;
                auto px_of = [&](float f) {  // (a share of the record, where it falls on the bar)
                    for (int k = 0; k < n; ++k) {
                        const auto& sg = *parts[static_cast<size_t>(k)];
                        if (f >= sg[0] && f <= sg[1] && sg[1] > sg[0]) return xs[static_cast<size_t>(k)] + static_cast<int>(std::lround((f - sg[0]) / (sg[1] - sg[0]) * static_cast<float>(xs[static_cast<size_t>(k) + 1] - xs[static_cast<size_t>(k)])));
                        if (f < sg[0]) return xs[static_cast<size_t>(k)];
                    }
                    return lx + bw;
                };
                for (int k = 0; k < n; ++k) {
                    const auto& sg = *parts[static_cast<size_t>(k)];
                    const int a = xs[static_cast<size_t>(k)], b = xs[static_cast<size_t>(k) + 1];
                    const int sw = std::max(1, b - a - (b - a > pt(3) ? std::max(1, pt(1)) : 0));
                    if (sg[2] == 2.0f) {
                        ui.rect(a, by, sw, bh, c.amber, static_cast<float>(pt(2)), 0.22f);
                        for (int hx = a - bh; hx < a + sw; hx += pt(5))  // (hatched)
                            for (int q = 0; q < bh; q += std::max(1, pt(1))) {
                                const int px2 = hx + q;
                                if (px2 >= a && px2 < a + sw) ui.rect(px2, by + bh - 1 - q, std::max(1, pt(1)), std::max(1, pt(1)), c.amber, 0, 0.55f);
                            }
                    } else {
                        ui.rect(a, by, sw, bh, sg[2] == 3.0f ? c.accent : c.blue, static_cast<float>(pt(2)), sg[2] == 3.0f ? 1.0f : sg[2] == 0.0f ? 0.55f : 0.32f);
                    }
                }
                for (const auto& sg : l.segs)
                    if (sg[2] == 4.0f) {
                        const int tx = px_of(sg[0]);
                        ui.rect(tx, by - pt(2), std::max(1, pt(1)), bh + pt(4), c.text, 0, 0.7f);
                    }
                y += bh + pt(10);
                break;
            }
            case ILine::kLayRow: {
                // Offset | field (and its type, quiet) | size.
                const int ow = pt(46), sw = pt(52);
                ui.code(lx, y, lh, l.a, 10.5f, c.muted, ow - pt(6));
                const int nx = lx + ow;
                const int nw = ui.code(nx, y, lh, l.b, 11, tint(c, l.ta), lr - sw - nx - pt(6));
                if (!l.c.empty() && nx + nw + pt(10) < lr - sw - pt(20)) ui.code(nx + nw + pt(8), y, lh, l.c, 10.5f, c.faint, lr - sw - (nx + nw + pt(8)) - pt(6));
                ui.text_end(lr, y, lh, l.d, 10.5f, l.ta == kTAmber ? c.amber : c.muted);
                y += lh;
                break;
            }
            case ILine::kItem: {
                // A place in a list: its name in the code font, where it is at the right; a click goes there.
                const int loc_w = l.b.empty() ? 0 : ui.text_w(l.b, 10.5f);
                const size_t me = u.spots.size();
                const bool hot = u.hover >= 0 && static_cast<size_t>(u.hover) == me;
                if (hot) ui.rect(lx - pt(4), y, lr - lx + pt(8), lh, c.hover, static_cast<float>(pt(4)));
                if (l.c == "file" || l.c == "command") ui.text(lx + pt(8), y, lh, l.a, 11.5f, c.accent, false, lr - lx - pt(16) - loc_w);
                else ui.code(lx + pt(8), y, lh, l.a, 11, c.accent, lr - lx - pt(16) - loc_w);
                if (!l.b.empty()) ui.text_end(lr, y, lh, l.b, 10.5f, l.tb == kTText ? c.muted : tint(c, l.tb));
                u.spot({lx - pt(4), y, lr + pt(4), y + lh, 0, l.c == "command" ? "\x06" + l.d : place_of(l), l.a}, y0 + hh, y1);
                paint_hit(fd, PaintPart::kInspector, {lx - pt(4), y, lr + pt(4), y + lh}, "row", l.a, {lx - pt(4), y0 + hh, lr + pt(4), y1});
                y += lh;
                break;
            }
            case ILine::kLink: {
                ui.text(lx, y, lh, l.a, 11.5f, c.muted, false, pt(78));
                const bool go = l.tb == kTAccent;
                const int tw = ui.text(lx + pt(84), y, lh, l.b, 11.5f, tint(c, l.tb), false, lr - lx - pt(84));
                if (go) {
                    const size_t me = u.spots.size();
                    const bool hot = u.hover >= 0 && static_cast<size_t>(u.hover) == me;
                    if (hot) ui.rect(lx + pt(84), y + lh - pt(3), tw, std::max(1, pt(1)), c.accent);
                    u.spot({lx + pt(84) - pt(2), y, lx + pt(84) + tw + pt(2), y + lh, 0, place_of(l), l.a}, y0 + hh, y1);
                    paint_hit(fd, PaintPart::kInspector, {lx + pt(82), y, lx + pt(86) + tw, y + lh}, "link", l.b, {x0, y0 + hh, lr + pt(10), y1});
                }
                y += lh;
                break;
            }
            case ILine::kText:
                ui.text(lx, y, lh, l.a, 11.5f, tint(c, l.ta), l.bold, lr - lx);
                y += lh;
                break;
            case ILine::kPort: {
                int at = lx;
                if (!l.a.empty()) {
                    ui.text(at, y, lh, l.a, 12, tint(c, l.ta), true);
                    at += pt(18);
                }
                const int nw = ui.text(at, y, lh, l.b, 11.5f, tint(c, l.tb), l.bold, pt(120));
                if (!l.d.empty()) ui.text(at + nw + pt(6), y, lh, l.d, 11, c.muted, false, pt(60));
                if (!l.c.empty()) ui.text_end(lr, y, lh, l.c, 11, tint(c, l.tc));
                y += lh;
                break;
            }
        }
    }
    u.insp_content = y + u.insp_scroll - (y0 + hh + pt(8));
    ui.unclip();
}

// The wheel over the Inspector scrolls its text.
bool App::lab_wheel(const SDL_MouseWheelEvent& w) {
    if (!lab_ || !lab_->inspector) return false;
    LabUi& u = *lab_;
    const int iw = inspector_px();
    const int px = static_cast<int>(mouse_x_ * density_), py = static_cast<int>(mouse_y_ * density_);
    const int x0 = px_w_ - rstrip_px() - iw;
    if (!iw || px < x0 || px >= px_w_ - rstrip_px() || py < toolbar_px() || py >= px_h_ - status_px()) return false;
    u.insp_scroll = std::clamp(u.insp_scroll - static_cast<int>(w.y * static_cast<float>(pt(19)) * 3), 0, std::max(0, u.insp_content - u.insp_room + pt(16)));
    dirty_ = true;
    return true;
}

// A click on the Inspector: its hide button; the rest of it is its own.
bool App::lab_mouse_down(int px, int py) {
    if (!lab_ || !lab_->inspector) return false;
    LabUi& u = *lab_;
    const int iw = inspector_px();
    if (!iw) return false;
    const int x0 = px_w_ - rstrip_px() - iw;
    if (px < x0 || px >= px_w_ - rstrip_px() || py < toolbar_px() || py >= px_h_ - status_px()) return false;
    for (const LabUi::Spot& s : u.spots) {
        if (px < s.x0 || px >= s.x1 || py < s.y0 || py >= s.y1) continue;
        if (s.command == "\x02") {
            lab_toggle_inspector();
            break;
        }
        if (s.command == "\x06layout") {  // the record's every row: the command's table
            clang_tools().struct_layout_show();
            break;
        }
        if (s.command.starts_with("\x06")) {  // the other sections' things to do: "\x06NAME[:ARG]"
            const std::string all = s.command.substr(1);
            const size_t colon = all.find(':');
            const std::string what = all.substr(0, colon), arg = colon == std::string::npos ? std::string() : all.substr(colon + 1);
            Doc* of = find_doc(u.word_doc);
            if (what == "prof") profiling().prof_show_func(static_cast<u32>(std::strtoul(arg.c_str(), nullptr, 10)));
            else if (what == "stack") stack_depth().show();
            else if (what == "asm") assembly().asm_open();
            else if (what == "watch") dbg().debug_watch_add(arg);
            else if (what == "live") dbg().debug_live_add_many({arg});
            else if (what == "lens") lsp().lens_do(u.word_doc, std::strtoul(arg.c_str(), nullptr, 10));
            else if (what == "actions") lsp().lsp_actions();
            else if (what == "include") lsp().lsp_actions_only(2);
            else if (what == "test") testing().run({std::strtoul(arg.c_str(), nullptr, 10)});
            else if (what == "commit") git().open_view(git().vcs().show(arg), arg.substr(0, 10), gitui::kViewOther, {});
            else if (what == "hist" && of) git().history_of(*of, std::strtoull(arg.c_str(), nullptr, 10), std::strtoull(arg.c_str() + arg.find(':') + 1, nullptr, 10));
            else if (what == "includers") clang_tools().includers_show();
            else if (what == "compile") clang_tools().compile_command_show();
            else if (what == "imports") py_imports().show();
            break;
        }
        if (s.command.starts_with("\x05")) {  // a place the symbol is: "\x05LINE:COL:PATH" (COL "u5": in UTF-16 units)
            const size_t a = s.command.find(':'), b = s.command.find(':', a + 1);
            if (a != std::string::npos && b != std::string::npos && s.command[a + 1] == 'u') {
                const std::string place = s.command;  // (going there may draw the Inspector again, and its rows)
                jump_record();
                lsp().lsp_go_place(place.substr(b + 1), static_cast<u32>(std::strtoul(place.c_str() + 1, nullptr, 10) - 1), static_cast<u32>(std::strtoul(place.c_str() + a + 2, nullptr, 10) - 1), true);
            } else if (a != std::string::npos && b != std::string::npos) {
                const OpenAsk at{s.command.substr(b + 1), std::strtoull(s.command.c_str() + 1, nullptr, 10), std::strtoull(s.command.c_str() + a + 1, nullptr, 10)};
                jump_record();  // (Ctrl+- comes back here)
                open_place(at);
            }
            break;
        }
    }
    dirty_ = true;
    return true;
}


// The program a file builds into: its target's image, else the target chosen.
static std::string image_for(const std::vector<LabTarget>& targets, const LabTarget* t, size_t sel) {
    if (t && !t->image.empty()) return t->image;
    if (sel < targets.size() && !targets[sel].image.empty()) return targets[sel].image;
    return {};
}

void App::inspector_bin_ask(const std::string& image) {
    LabUi& u = *lab_;
    const i64 t = file_stamp(image);
    if (u.bin_busy || (u.bin_path == image && u.bin_time == t)) return;
    u.bin_busy = true;
    u.bin_path = image, u.bin_time = t;
    cpp_job([image](std::stop_token stop) -> std::function<void(App&)> {
        auto tab = std::make_shared<BinTable>();
        tab->path = image;
        std::string why;
        if (const std::shared_ptr<const Elf> elf = Elf::read_file(image, &why)) {
            tab->machine = elf->machine_name();
            for (const ElfSymbol& s : elf->symbols()) {
                if (s.type != 1 && s.type != 2) continue;
                BinSym b;
                b.raw = std::string(s.name);
                b.nice = demangled(s.name);
                b.value = s.value, b.size = s.size, b.type = s.type, b.bind = s.bind;
                if (s.shndx < elf->sections().size()) b.section = std::string(elf->sections()[s.shndx].name);
                b.file = std::string(s.file);
                tab->by_last[symbol_last_name(b.nice)].push_back(static_cast<u32>(tab->syms.size()));
                tab->syms.push_back(std::move(b));
            }
        } else {
            // (A Mac's program, or another format blit reads the symbols of.)
            BinInput in;
            in.path = image;
            std::string bytes;
            std::shared_ptr<const BinFile> file;
            if (why.clear(); fs_read_whole(image, &bytes, &why, u64{4} << 30, stop)) in.bytes = std::make_shared<const std::string>(std::move(bytes)), file = bin_read(std::move(in), &why);
            // (A universal one: the first processor's that has symbols.)
            if (file && file->symbols.empty() && !file->parts.empty()) {
                const BinFile& all = *file;
                for (size_t i = 0; i < all.parts.size(); ++i)
                    if (const auto part = all.parts[i].opens ? bin_part(all, i, &why) : nullptr; part && !part->symbols.empty()) {
                        file = part;
                        break;
                    }
            }
            for (size_t i = 0; file && i < file->symbols.size(); ++i) {
                const BinSymbol& s = file->symbols[i];
                if (s.needed || s.kind == BinSymbol::kLabel) continue;
                BinSym b;
                b.raw = std::string(s.name);
                b.nice = std::string(file->name_of(i));
                b.value = s.addr, b.size = s.size;
                b.type = s.kind == BinSymbol::kFunction ? 2 : 1, b.bind = s.bind == BinSymbol::kLocal ? 0 : s.bind == BinSymbol::kWeak ? 2 : 1;
                if (s.section < file->sections.size()) b.section = file->sections[s.section].name;
                b.file = file->places[s.source ? s.source : s.from];
                tab->by_last[symbol_last_name(b.nice)].push_back(static_cast<u32>(tab->syms.size()));
                tab->syms.push_back(std::move(b));
            }
            if (file) tab->machine = file->machine;
            else tab->why = why.empty() ? "it could not be read" : why;
        }
        if (tab->why.empty() && tab->syms.empty()) tab->why = "it has no symbols (stripped, or of a kind that keeps none)";
        return [tab](App& a) {
            if (!a.lab_) return;
            a.lab_->bin_busy = false;
            a.lab_->bin = tab;
            ++a.lab_->more_gen;
            a.dirty_ = true;
        };
    });
}

// The project's SVD: the board's being debugged, else its run
// configuration's (board.svd, or its chip's pack's: read on a worker, null until it has been).
const Svd* App::inspector_svd() {
    if (const Svd* s = dbg().debug_svd()) return s;
    LabUi& u = *lab_;
    const BuildTask* rc = run_config();
    if (!rc || !rc->board.set) rc = builds().board_config();
    const BoardSvd of = rc ? board_svd_of(build_root(), rc->board) : BoardSvd();
    if (of.none() || is_remote(of.file)) return nullptr;
    const u64 packs = dbg().debug_packs_gen();
    const bool same = u.svd_of == of && u.svd_packs == packs;
    if (!u.svd_busy && (!same || u.svd_time != (u.svd_path.empty() ? 0 : file_stamp(u.svd_path)))) {
        u.svd_busy = true;
        u.svd_of = of, u.svd_packs = packs;
        u.svd = nullptr;
        cpp_job([of](std::stop_token stop) -> std::function<void(App&)> {
            auto svd = std::make_shared<Svd>();
            const std::string path = board_svd_file(of);
            const i64 time = path.empty() ? 0 : file_stamp(path);
            std::string why;
            if (path.empty() || !board_svd_read(path, of.no_read, svd.get(), &why, stop)) svd = nullptr;
            return [svd, path, time](App& a) {
                if (!a.lab_) return;
                a.lab_->svd_busy = false;
                a.lab_->svd = svd, a.lab_->svd_path = path, a.lab_->svd_time = time;
                ++a.lab_->more_gen;
                a.dirty_ = true;
            };
        });
    }
    return u.svd_of == of ? u.svd.get() : nullptr;
}

void App::inspector_deps_ask(const std::string& root) {
    LabUi& u = *lab_;
    if (root.empty() || is_remote(root) || u.deps_busy) return;
    if (u.deps_root == root && u.deps_git == git().gen() && u.deps_ns && now_ns() - u.deps_ns < 30'000'000'000ull) return;
    u.deps_busy = true;
    u.deps_root = root, u.deps_git = git().gen(), u.deps_ns = now_ns();
    cpp_job([root](std::stop_token stop) -> std::function<void(App&)> {
        if (stop.stop_requested()) return {};
        auto deps = std::make_shared<std::vector<ArchDep>>(arch_deps(arch_files(root, 20000, true)));
        return [deps](App& a) {
            if (!a.lab_) return;
            a.lab_->deps_busy = false;
            a.lab_->deps = deps;
            ++a.lab_->more_gen;
            a.dirty_ = true;
        };
    });
}

// How the file is compiled (its compile_commands.json's command), worked
// out once for each file, and again once there is another database or it
// has changed (the project configured).
const App::CompileFacts* App::compile_facts(const std::string& path) {
    CompileFacts& kept = lab_->ctx;
    const std::string db = compile_database_path(path, build_root());
    const i64 written = db.empty() ? 0 : file_stamp(db);
    if (kept.path == path && lab_->ctx_db == db && lab_->ctx_time == written) return kept.ok ? &kept : nullptr;
    lab_->ctx_db = db, lab_->ctx_time = written;
    kept = {};
    kept.path = path;
    ClangFeature::CppCommand c;
    std::string why;
    if (!clang_tools().cpp_command(path, &c, &why, false)) {
        kept.why = why;
        return nullptr;
    }
    kept.ok = true;
    kept.source = c.source, kept.header = c.header;
    if (!c.words.empty()) kept.compiler = c.words[0];
    for (size_t i = 1; i < c.words.size(); ++i) {
        const std::string& w = c.words[i];
        auto next = [&]() { return i + 1 < c.words.size() ? c.words[++i] : std::string(); };
        if (w.starts_with("-std=") || w.starts_with("/std:")) kept.standard = w.substr(5);
        else if (w.starts_with("-O") || w.starts_with("/O")) kept.opt = w;
        else if (w == "-g" || (w.starts_with("-g") && w.size() <= 4)) kept.debug = true;
        else if (w.starts_with("--target=")) kept.target = w.substr(9);
        else if (w == "-target") kept.target = next();
        else if (w.starts_with("-march=") || w.starts_with("-mcpu=") || w.starts_with("--offload-arch=")) kept.arch += (kept.arch.empty() ? "" : " ") + w.substr(w.find('=') + 1);
        else if (w == "-D") kept.defines.push_back(next());
        else if (w.starts_with("-D")) kept.defines.push_back(w.substr(2));
        else if (w.starts_with("-fsanitize=")) kept.sanitize = w.substr(11);
        else if (w == "-I" || w == "-isystem") ++kept.includes, (void)next();
        else if (w.starts_with("-I") || w.starts_with("-isystem")) ++kept.includes;
    }
    return &kept;
}

// The symbol's sections below what the servers say of it.
void App::inspector_symbol_more(InspectorFacts& f) {
    LabUi& u = f.u;
    const Lsp::Inspected& in = *f.in;
    const bool python = f.lang == "python";
    f.callable = f.callable || callable_kind(f.kind);
    const bool typeish = f.kind == "class" || f.kind == "struct" || f.kind == "union" || f.kind == "enum" || f.kind == "interface" || f.kind == "trait" || f.kind == "type" ||
                         f.kind == "alias" || f.kind == "module" || f.kind == "namespace" || f.kind == "package" || f.kind == "impl" || f.kind == "macro";
    // (Where it is defined in this file: the server's definition, else the
    // tree's scope of that name on the cursor's line (clangd's definition of
    // a definition is its declaration, in the header).)
    bool def_here = in.def.valid() && in.def.path == f.path;
    u64 def_line = def_here ? in.def.line : f.line;
    if (!def_here)
        for (const SyntaxScope& sc : f.d.syntax.structure().scopes)
            if (sc.name_at <= f.d.ed.buf.size() && f.d.ed.buf.line_of(sc.name_at) == f.line && last_is(sc.name, f.word)) def_here = true, def_line = f.line;
    const std::pair<u32, u32> ext = def_here ? body_lines(f.d, def_line, f.lang) : std::pair<u32, u32>{0, 0};
    const bool body = ext.first && ext.second > ext.first;  // (a function's, or a type's, of more than its line)
    const std::string scope_last = [&] {
        std::string s = f.scope;
        for (const char* lead : {"namespace ", "class ", "struct ", "union "})
            if (s.starts_with(lead)) s.erase(0, std::strlen(lead));
        while (!s.empty() && (s.back() == ':' || s.back() == ' ')) s.pop_back();
        const size_t c = s.rfind("::");
        return c == std::string::npos ? s : s.substr(c + 2);
    }();
    // (How well a name somewhere else fits the symbol: its last part must
    // be the word; its file and scope make it likelier.)
    auto fit = [&](const std::string& qualified, const std::string& file) {
        const std::string ln = symbol_last_name(qualified);
        if (ln != f.word && ln != f.word + "_") return -1;  // (Fortran's: "step_")
        int score = 1;
        if (!file.empty() && leaf_of(file) == leaf_of(f.path)) score += 4;
        if (!scope_last.empty() && symbol_scoped_name(qualified).find(scope_last + "::" + f.word) != std::string::npos) score += 2;
        return score;
    };

    // (What the compiler's remarks count of the function: its instructions, its stack frame.)
    i64 remark_insns = -1, remark_frame = -1;
    if (u.remarks != remarks_kept_) {
        u.remarks = remarks_kept_;
        u.remark_index = remarks_kept_ ? remarks_index(*remarks_kept_) : RemarkIndex();
    }
    const RemarkIndex& remarks = u.remark_index;
    if (remarks_kept_ && f.callable)
        for (const u32 k : RemarkIndex::of(remarks.function, f.word)) {
            const Remark& r = (*remarks_kept_)[k].second;
            if (!r.file.empty() && leaf_of(r.file) != leaf_of(f.path)) continue;
            const char* digits = r.message.c_str();
            if (!std::isdigit(static_cast<unsigned char>(*digits))) continue;
            const i64 n = std::strtoll(digits, nullptr, 10);
            if (r.pass == "asm-printer" && r.message.find("instructions in function") != std::string::npos) remark_insns = n;
            if (r.pass == "prologepilog" && r.message.find("stack bytes in function") != std::string::npos) remark_frame = n;
        }

    // A macro: what it expands to here, and whether the command line sets it.
    if (f.kind == "macro" || !f.expands.empty()) {
        if (!f.expands.empty()) {
            f.sub("expands to, here");
            f.code(f.expands);
        }
        if (c_family(f.lang))
            if (const CompileFacts* cf = compile_facts(f.path))
                for (const std::string& def : cf->defines)
                    if (def == f.word || def.starts_with(f.word + "=")) f.kv_code("set by", "-D" + def, kTText);
    }

    // Its value while the program is stopped: the debugger's, its type,
    // where it is and how big, and whether it changed since the stop before.
    if (debug().stopped() && !f.word.empty() && !f.callable && !typeish) {
        const std::string key = f.word + "\x1f" + std::to_string(debug().stops());
        if (u.live_key != key) {
            u.live_value.clear(), u.live_type.clear(), u.live_addr.clear(), u.live_size.clear(), u.live_why.clear();
            const u64 gen = debug().stops();
            const std::string word = f.word;
            auto set = [this, key](std::string LabUi::*field) {
                return [this, key, field](bool ok, std::string value, std::string) {
                    if (!ok || !lab_ || lab_->live_key != key) return;
                    (*lab_).*field = std::move(value);
                    ++lab_->more_gen;
                    dirty_ = true;
                };
            };
            // (Asked again at the next change when the debugger cannot be asked yet: its frames not in.)
            if (dbg().debug_inspect_value(word, [this, key, word, gen](bool ok, std::string value, std::string type) {
                if (!lab_ || lab_->live_key != key) return;
                LabUi& v = *lab_;
                if (!ok) {
                    v.live_why = value.empty() ? std::string("not known to the debugger here") : value;
                } else {
                    v.live_value = value, v.live_type = type;
                    LabUi::Seen& s = v.live_seen[word];
                    if (s.gen != gen) s.before = s.value, s.known = !s.value.empty(), s.gen = gen, s.value = value;
                }
                ++v.more_gen;
                dirty_ = true;
            }))
                u.live_key = key;
            u.live_retry = u.live_key != key;  // (its frames not in yet: asked again as the debugger changes)
            // (Its address, or its type where the language has no addresses, and its size or length:
            // each in the debugger's own language. One a value cannot answer is not said.)
            const LiveAsk ask = live_asks(f.lang, word);
            if (u.live_key == key) {
                if (!ask.where.empty()) dbg().debug_inspect_value(ask.where, set(&LabUi::live_addr));
                if (!ask.size.empty()) dbg().debug_inspect_value(ask.size, set(&LabUi::live_size));
            }
        }
        f.head("Live", "stopped");
        const LiveAsk ask = live_asks(f.lang, f.word);
        if (!u.live_why.empty()) {
            f.note(u.live_why, kTMuted, 2);
        } else if (u.live_value.empty()) {
            f.note("Asking the debugger\xE2\x80\xA6");
        } else {
            f.kv_code(python ? "repr" : "value", u.live_value);
            auto unquoted = [](std::string v) { return v.size() > 2 && (v.front() == '\'' || v.front() == '"') && v.back() == v.front() ? v.substr(1, v.size() - 2) : v; };
            if (!ask.where_is_type && !u.live_type.empty()) f.kv_code("type", u.live_type);
            else if (ask.where_is_type && !u.live_addr.empty()) f.kv_code("type", unquoted(u.live_addr));
            else if (!u.live_type.empty()) f.kv_code("type", u.live_type);
            if (!ask.where_is_type && !u.live_addr.empty()) {
                std::string a = u.live_addr;
                if (const size_t sp = a.find(") 0x"); sp != std::string::npos) a = a.substr(sp + 2);  // ("(int *) 0x7ffe…": the address)
                f.kv_code("address", a, kTText);
            }
            if (!u.live_size.empty() && std::isdigit(static_cast<unsigned char>(u.live_size[0]))) f.kv(ask.bytes ? "size" : "length", u.live_size + (ask.bytes ? " bytes" : ""));
            const auto s = u.live_seen.find(f.word);
            if (s != u.live_seen.end() && s->second.known) {
                if (s->second.before != s->second.value) f.kv_code("was", s->second.before, kTAmber);
                else f.kv("since last stop", "unchanged", kTMuted);
            }
        }
        if (u.live_why.empty()) f.cmd("Watch it", "in the Debug tab", "watch:" + f.word);
        if (dbg().debug_board_stopped()) f.cmd("Watch it live", "while it runs", "live:" + f.word);
    }

    // Its cost in the profile whose times are in the code.
    if (const Profile* p = profiling().prof_shown(); p && p->weight && (f.callable || f.kind.empty())) {
        u32 best = ~0u;
        int best_fit = 0;
        for (u32 k = 0; k < p->funcs.size(); ++k) {
            const ProfileFunc& pf = p->funcs[k];
            const int s = fit(pf.name, pf.file) + (pf.own ? 1 : 0);
            if (s > best_fit || (s == best_fit && s > 0 && pf.total > p->funcs[best].total)) best = k, best_fit = s;
        }
        if (best != ~0u) {
            const ProfileFunc& pf = p->funcs[best];
            const double w = static_cast<double>(p->weight);
            f.head("Cost", p->kind == "time" ? "in the profile" : p->kind);
            f.meter("by itself", static_cast<float>(pf.total / w), static_cast<float>(pf.self / w), percent_text(pf.self / w));
            f.meter("with calls", static_cast<float>(pf.total / w), static_cast<float>(pf.total / w), percent_text(pf.total / w));
            // (Its hottest line: in its body, where that is known, else from its first sampled line to the next function's.)
            const std::string file = !pf.file.empty() && p->lines.contains(pf.file) ? pf.file : f.path;
            if (const auto lf = p->lines.find(file); lf != p->lines.end()) {
                u32 from = ext.first ? ext.first : pf.line, to = ext.first ? ext.second : pf.line + 400;
                if (!ext.first)
                    for (const ProfileFunc& o : p->funcs)
                        if (&o != &pf && o.file == pf.file && o.line > from && o.line < to) to = o.line - 1;
                u32 hot = 0;
                u64 hot_w = 0;
                for (auto it = lf->second.lower_bound(from); it != lf->second.end() && it->first <= to; ++it)
                    if (it->second.self > hot_w) hot = it->first, hot_w = it->second.self;
                if (hot) f.go("hottest line " + std::to_string(hot), percent_text(static_cast<double>(hot_w) / w) + " of all", file, hot);
            }
            f.cmd("Show it in the profile", "", "prof:" + std::to_string(best));
        }
    }

    // Its stack: its own frame and the deepest it goes from here.
    if (const std::shared_ptr<const StackGraph> g = stack_depth().graph(); g && (f.callable || f.kind.empty())) {
        const std::vector<StackFn>& fns = g->fns();
        u32 best = ~0u;
        int best_fit = 0;
        for (u32 k = 0; k < fns.size(); ++k) {
            const int s = last_is(fns[k].name, f.word) || fns[k].name == f.word ? 1 + (leaf_of(fns[k].file) == leaf_of(f.path) ? 4 : 0) : -1;
            if (s > best_fit) best = k, best_fit = s;
        }
        if (best != ~0u) {
            const StackFn& fn = fns[best];
            f.head("Stack", "worst case");
            f.kv("own frame", fn.known ? std::to_string(fn.frame) + " bytes" + (fn.dynamic ? (fn.bounded ? " + bounded dynamic" : " + dynamic") : "") : "not known", fn.dynamic && !fn.bounded ? kTAmber : kTText);
            f.kv("deepest", std::to_string(fn.depth) + " bytes from here", fn.flags ? kTAmber : kTText);
            auto shown = [](const std::string& n) { return symbol_last_name(demangled(n)); };  // ("void step(std::vector<Body>&, double)", "_Znwm": "step", "operator new")
            std::string chain = shown(fn.name);
            u32 at = fn.worst;
            for (int k = 0; at != ~0u && at < fns.size() && k < 8; ++k, at = fns[at].worst) chain += " \xE2\x86\x92 " + shown(fns[at].name);
            if (fn.worst != ~0u) f.note("by " + chain, kTMuted, 3);
            if (fn.flags) f.kv("but", g->flag_words(fn.flags), kTAmber);
            f.cmd("Show the stack depths", "", "stack");
        } else if (remark_frame >= 0) {
            f.head("Stack");
            f.kv("own frame", std::to_string(remark_frame) + " bytes", kTText);
            f.cmd("Work out the deepest it goes", "", "stack");
        }
    } else if (remark_frame >= 0) {
        f.head("Stack");
        f.kv("own frame", std::to_string(remark_frame) + " bytes", kTText);
        f.cmd("Work out the deepest it goes", "", "stack");
    }

    // The code the compiler made of it: instructions (from the file's
    // assembly tab), the GPU's registers and occupancy (a kernel's).
    if (f.callable && (c_family(f.lang) || (native_lang(f.lang) && remark_insns >= 0) || assembly().isa_resources_of(f.path))) {
        u32 insns = 0;
        const Doc* at = assembly().asm_tab_of(&f.d);
        const bool made = at && at->asmv->kind == AsmKind::kAssembly;
        if (made && body) {
            const AsmTab& a = *at->asmv;
            for (size_t k = 0; k < a.line.size(); ++k) {
                if (a.line[k] < ext.first || a.line[k] > ext.second) continue;
                const u64 s0 = at->ed.buf.line_start(k);
                std::string t = at->ed.buf.text(s0, std::min<u64>(at->ed.line_end(k) - s0, 200));
                size_t lead = 0;
                while (lead < t.size() && (t[lead] == ' ' || t[lead] == '\t')) ++lead;
                t.erase(0, lead);
                if (!t.empty() && t.back() != ':' && t[0] != '.' && t[0] != '#' && t[0] != ';') ++insns;
            }
        }
        const KernelResources* kr = nullptr;
        if (const std::vector<KernelResources>* res = assembly().isa_resources_of(f.path))
            for (const KernelResources& r : *res)
                if (symbol_last_name(demangled(r.name)) == f.word) kr = &r;
        f.head("Generated code", insns ? "from the assembly tab" : remark_insns >= 0 ? "from the remarks" : "");
        if (insns) f.kv("instructions", std::to_string(insns));
        else if (remark_insns >= 0) f.kv("instructions", std::to_string(remark_insns));
        if (kr) {
            for (const ResourceSaid& s : resources_said(*kr)) f.kv(s.name, s.value, s.warn ? kTAmber : kTText);
        }
        if (c_family(f.lang)) f.cmd(made ? "Go to the assembly" : "Open the assembly", "", "asm");
    }

    // Its bytes in the program: where the linker put it, how big it is,
    // its name there and how it links; the link errors that name it.
    std::string image = image_for(u.targets, f.target, u.sel);
    if (image.empty())  // (else the run configuration's program)
        if (const BuildTask* rc = run_config(); rc && !rc->program.empty()) image = path_in(build_root(), rc->program);
    if (!image.empty() && native_lang(f.lang) && fs_kind(image) == 1) {
        inspector_bin_ask(image);
        const BinSym* hit = nullptr;
        int hit_fit = 0;
        if (u.bin && u.bin->path == image)
            for (const std::string& name : {f.word, f.word + "_"})
                if (const auto at = u.bin->by_last.find(name); at != u.bin->by_last.end())
                    for (const u32 k : at->second) {
                        const BinSym& b = u.bin->syms[k];
                        const int s = fit(b.nice, b.file);
                        if (s > hit_fit || (s == hit_fit && hit && &b < hit)) hit = &b, hit_fit = s;  // (the first in the table, of those that fit as well)
                    }
        if (u.bin && u.bin->path == image && (hit || f.callable)) {
            f.head("In the program", leaf_of(image));
            if (hit) {
                char addr[32];
                std::snprintf(addr, sizeof addr, "0x%llx", static_cast<unsigned long long>(hit->value));
                f.kv("size", hit->size ? std::to_string(hit->size) + " bytes" : std::string("not said"), kTText);
                f.kv("section", hit->section + " at " + addr);
                std::string place, why, region;
                double full = 0;
                if (binary().symbol(hit->raw, hit->nice, &place, &why, &region, &full)) {
                    if (!region.empty()) f.kv("region", region, full >= 0.9 ? kTAmber : kTText);
                    if (!place.empty()) f.note(place, kTMuted, 2);
                    if (!why.empty()) f.kv("pulled in by", why);
                }
                if (hit->raw != hit->nice) f.kv_code("symbol", hit->raw, kTText);
                f.kv("links as", std::string(hit->bind == 0 ? "local, this file's own" : hit->bind == 2 ? "weak, can be replaced" : "global") + (hit->type == 2 ? " function" : " object"),
                     hit->bind == 2 ? kTAmber : kTText);
            } else if (!u.bin->why.empty()) {
                f.note("Whether it is in it is not known: " + u.bin->why, kTAmber, 3);
            } else {
                f.note("Not in it: inlined everywhere, dropped as unused, or not built since it was written.", kTMuted, 3);
            }
        }
    }
    {
        size_t shown = 0;
        const std::vector<BuildProblem>& probs = builds().build_problems();
        for (const BuildProblem& bp : probs) {
            if (shown >= 4 || f.word.size() < 2) break;
            const bool linky = bp.message.find("undefined reference") != std::string::npos || bp.message.find("multiple definition") != std::string::npos ||
                               bp.message.find("undefined symbol") != std::string::npos || bp.message.find("duplicate symbol") != std::string::npos;
            if (!linky || bp.message.find(f.word) == std::string::npos) continue;
            if (!shown) f.sub("link errors that name it", kTRed);
            f.go(bp.message, leaf_of(bp.path) + ":" + std::to_string(bp.line), bp.path, bp.line, kTRed);
            ++shown;
        }
    }

    // What the optimiser did: with calls to it (inlined or not), and in it.
    if (remarks_kept_ && !remarks_kept_->empty()) {
        std::vector<const Remark*> here, inside;
        u32 inlined = 0, kept_call = 0;
        for (const u32 k : RemarkIndex::of(remarks.file, leaf_of(f.path))) {
            const Remark& r = (*remarks_kept_)[k].second;
            if (r.file != f.path && !f.path.ends_with(r.file)) continue;
            if (r.line == f.line + 1) here.push_back(&r);
            else if (body && r.line >= ext.first && r.line <= ext.second) inside.push_back(&r);
        }
        if (f.callable)
            for (const u32 k : RemarkIndex::of(remarks.callee, f.word)) ((*remarks_kept_)[k].second.kind == "Passed" ? inlined : kept_call) += 1;
        if (!here.empty() || !inside.empty() || inlined || kept_call) {
            f.head("Optimiser", std::to_string(here.size() + inside.size()) + (here.size() + inside.size() == 1 ? " remark" : " remarks"));
            if (inlined || kept_call)
                f.kv("calls to it", std::to_string(inlined) + " inlined" + (kept_call ? " \xC2\xB7 " + std::to_string(kept_call) + " not" : ""), kept_call ? kTAmber : kTGreen);
            // (Those at the cursor's line each in full; those in its lines by pass, done and missed counted, a click going to the first.)
            for (size_t k = 0; k < here.size() && k < 4; ++k) {
                const Remark* r = here[k];
                if (r->pass == "asm-printer" || r->pass == "prologepilog") continue;  // (said above: its instructions, its frame)
                const Tint t = r->kind == "Passed" ? kTGreen : r->kind == "Missed" || r->kind == "Failure" ? kTAmber : kTMuted;
                f.go(r->pass + (r->kind == "Missed" ? " missed" : r->kind == "Passed" ? " done" : ""), "this line", r->file, r->line, t);
                f.note(short_numbers(r->message), kTMuted, 2);
            }
            struct Pass {
                std::string name;
                u32 done = 0, missed = 0, line = 0;
                std::string file;
            };
            std::vector<Pass> passes;
            for (const Remark* r : inside) {
                auto it = std::ranges::find(passes, r->pass, &Pass::name);
                if (it == passes.end()) passes.push_back({r->pass, 0, 0, r->line, r->file}), it = passes.end() - 1;
                (r->kind == "Passed" ? it->done : it->missed) += 1;
                if (r->kind != "Passed" && it->missed == 1) it->line = r->line;  // (a click: the first missed)
            }
            std::ranges::stable_sort(passes, [](const Pass& a, const Pass& b) { return a.missed > b.missed || (a.missed == b.missed && a.done > b.done); });
            if (!passes.empty()) f.sub("in its lines");
            for (size_t k = 0; k < passes.size() && k < 8; ++k) {
                const Pass& p = passes[k];
                std::string said;
                if (p.done) said = std::to_string(p.done) + " done";
                if (p.missed) said += (said.empty() ? "" : " \xC2\xB7 ") + std::to_string(p.missed) + " missed";
                f.go(p.name, said, p.file, p.line, p.missed ? kTAmber : kTGreen);
            }
        }
    }

    // Its tests: how much of it the last run with coverage ran, the most
    // suspect line a located fault found in it, the tests about it.
    {
        const FileCoverage* cov = body ? testing().coverage_file(f.path) : nullptr;
        std::vector<u32> hit, missed;
        if (cov) {
            for (const u32 l : cov->hit)
                if (l >= ext.first && l <= ext.second) hit.push_back(l);
            for (const u32 l : cov->missed)
                if (l >= ext.first && l <= ext.second) missed.push_back(l);
        }
        u32 suspect_line = 0;
        const double suspect = body ? testing().suspect_in(f.path, ext.first, ext.second, &suspect_line) : 0;
        const auto tests = testing().tests_about(f.word, f.path, 6);
        if (!hit.empty() || !missed.empty() || suspect > 0 || !tests.empty()) {
            f.head("Tests", tests.empty() ? std::string() : std::to_string(tests.size()) + " about it");
            if (!hit.empty() || !missed.empty()) {
                const float share = static_cast<float>(hit.size()) / static_cast<float>(hit.size() + missed.size());
                f.meter("covered", share, share, std::to_string(hit.size()) + " of " + std::to_string(hit.size() + missed.size()) + " lines", missed.empty() ? kTGreen : kTAmber);
                if (!missed.empty()) f.go("not run: " + runs_text(missed), "", f.path, missed.front(), kTAmber);
            }
            if (suspect > 0) {
                char b[48];
                std::snprintf(b, sizeof b, "%.2f, line %u", suspect, suspect_line);
                f.go("fault score " + std::string(b), "most suspect here", f.path, suspect_line, suspect >= 0.5 ? kTRed : kTAmber);
            }
            for (const auto& [i, tname, result] : tests) {
                const char* said = result == TestCase::kPassed ? "passed" : result == TestCase::kFailed ? "failed" : result == TestCase::kSkipped ? "skipped" : "not run";
                f.cmd(tname, said, "test:" + std::to_string(i), result == TestCase::kPassed ? kTGreen : result == TestCase::kFailed ? kTRed : kTMuted);
            }
        }
    }

    // What is wrong or left to do inside it: the problems in its lines (the
    // servers', the build's, the linters', the mutants that lived), its notes.
    if (body) {
        struct Found {
            u32 line;
            u8 severity;  // 1 error, 2 warning, 3 a note left (TODO)
            std::string text, from;
        };
        std::vector<Found> found;
        if (const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(f.d.id))
            for (const Diagnostic& x : *diags) {
                const u32 l = static_cast<u32>(f.d.ed.buf.line_of(std::min<u64>(x.start, f.d.ed.buf.size())) + 1);
                if (l >= ext.first && l <= ext.second && x.severity <= 2) found.push_back({l, x.severity, x.message, x.source});
            }
        // (Not the optimiser's remarks, which have their section: their problems' codes are "pass/name".)
        for (const BuildProblem& bp : builds().build_problems())
            if (bp.path == f.path && bp.line >= ext.first && bp.line <= ext.second && !remarks.codes.contains(bp.code) &&
                std::ranges::none_of(found, [&](const Found& x) { return x.line == bp.line && x.text == bp.message; }))
                found.push_back({bp.line, bp.severity, bp.message, bp.code});
        for (u32 l = ext.first; l <= ext.second && l - ext.first < 4000; ++l) {
            const u64 s0 = f.d.ed.buf.line_start(l - 1);
            const std::string t = f.d.ed.buf.text(s0, std::min<u64>(f.d.ed.line_end(l - 1) - s0, 400));
            if (const std::optional<TodoItem> todo = todo_on(t)) {
                std::string rest = t.substr(todo->col);
                while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\r' || rest.back() == '/' || rest.back() == '*')) rest.pop_back();
                found.push_back({l, 3, rest, {}});
            }
        }
        if (!found.empty()) {
            std::ranges::stable_sort(found, [](const Found& a, const Found& b) { return a.severity < b.severity || (a.severity == b.severity && a.line < b.line); });
            u32 errs = 0, warns = 0, notes = 0;
            for (const Found& x : found) (x.severity == 1 ? errs : x.severity == 2 ? warns : notes) += 1;
            std::string count;
            for (const auto& [n, word] : {std::pair{errs, "error"}, std::pair{warns, "warning"}, std::pair{notes, "note"}})
                if (n) count += (count.empty() ? "" : " \xC2\xB7 ") + std::to_string(n) + " " + word + (n == 1 ? "" : "s");
            f.head("Inside it", count);
            for (size_t k = 0; k < found.size() && k < 10; ++k) {
                const Found& x = found[k];
                f.go(x.text, "line " + std::to_string(x.line), f.path, x.line, x.severity == 1 ? kTRed : x.severity == 2 ? kTAmber : kTMuted);
            }
            if (found.size() > 10) f.note("and " + std::to_string(found.size() - 10) + " more", kTMuted, 1);
        }
    }

    // What the servers offer to do here: their lenses on its line, the fixes and refactorings.
    {
        std::string server;
        if (const std::string* s = lsp_->server_of(f.d.id)) server = *s;
        std::vector<std::pair<size_t, std::string>> lenses;
        if (const std::vector<CodeLens>* list = lsp_->lenses(f.d.id))
            for (size_t k = 0; k < list->size(); ++k) {
                const CodeLens& l = (*list)[k];
                if (!l.title.empty() && l.off <= f.d.ed.buf.size() && f.d.ed.buf.line_of(l.off) == def_line) lenses.push_back({k, l.title});
            }
        bool fixable = false, unknown = false;
        if (const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(f.d.id))
            for (const Diagnostic& x : *diags)
                if (x.start <= u.word_off + f.word.size() && std::max(x.end, x.start + 1) > u.word_off) {
                    fixable = fixable || x.fixes;
                    unknown = unknown || x.message.find("undeclared") != std::string::npos || x.message.find("Unknown type") != std::string::npos ||
                              x.message.find("unknown type") != std::string::npos || x.message.find("was not declared") != std::string::npos || x.message.find("No member named") != std::string::npos;
                }
        if (!server.empty() || !lenses.empty()) {
            f.head("Actions");
            for (const auto& [k, title] : lenses) f.cmd(title, "lens", "lens:" + std::to_string(k));
            if (!server.empty()) {
                f.cmd(fixable ? "Fix it\xE2\x80\xA6" : "Fixes and refactorings\xE2\x80\xA6", fixable ? "a fix is offered" : "", "actions", fixable ? kTGreen : kTText);
                if (c_family(f.lang) && unknown) f.cmd("Add the #include it needs\xE2\x80\xA6", "", "include", kTGreen);
            }
        }
    }

    // Who changed it last, and its history.
    if (f.d.blame && def_line < f.d.blame->lines.size()) {
        const GitBlame& b = *f.d.blame;
        const u32 first = body ? ext.first - 1 : static_cast<u32>(def_line), last = body ? ext.second - 1 : static_cast<u32>(def_line);
        u32 newest = b.lines[def_line];
        std::set<std::string> authors;
        for (u32 l = first; l <= last && l < b.lines.size(); ++l) {
            const u32 c = b.lines[l];
            if (c >= b.commits.size()) continue;
            authors.insert(b.commits[c].author);
            if (newest >= b.commits.size() || b.commits[c].time > b.commits[newest].time || b.commits[c].time == 0) newest = c;
        }
        if (newest < b.commits.size()) {
            const GitBlame::Commit& c = b.commits[newest];
            f.head("History", authors.size() > 1 ? std::to_string(authors.size()) + " authors" : std::string());
            if (c.time == 0) {
                f.kv("last changed", "here, not committed yet", kTAmber);
            } else {
                f.kv("last changed", c.author + ", " + committed_text(c.time));
                f.cmd(c.hash.substr(0, 8) + "  " + c.summary, "", "commit:" + c.hash);
            }
            if (b.lines[def_line] < b.commits.size() && b.lines[def_line] != newest && b.commits[b.lines[def_line]].time)
                f.kv("its line", b.commits[b.lines[def_line]].author + ", " + committed_text(b.commits[b.lines[def_line]].time), kTMuted);
            f.cmd(body ? "History of its lines" : "History of this line", "git log -L", "hist:" + std::to_string(first) + ":" + std::to_string(last));
        }
    } else if (cfg_.git && !f.d.ed.path.empty() && !git().root().empty() && f.path.starts_with(git().root() + "/")) {
        f.head("History");
        f.note("Asking git who changed it\xE2\x80\xA6");
    }
}

// The file's sections: how it is compiled; what it includes, imports, or is included by.
void App::inspector_file_more(InspectorFacts& f) {
    LabUi& u = f.u;
    const std::string* rootp = panel_root();
    const std::string root = rootp ? *rootp : std::string();
    const std::string rel = !root.empty() && f.path.starts_with(root + "/") ? f.path.substr(root.size() + 1) : std::string();
    if (!f.d.ed.modified()) {
        if (std::exchange(u.deps_rev, f.d.ed.revision()) != f.d.ed.revision() && u.deps_doc == f.d.id) u.deps_ns = 0;
        u.deps_doc = f.d.id;
    }
    if (c_family(f.lang)) {
        const CompileFacts* cf = compile_facts(f.path);
        f.head("Compiled", cf ? leaf_of(cf->compiler) : std::string());
        if (!cf) {
            f.note(u.ctx.why, kTMuted, 3);
        } else {
            if (cf->header) f.go("read through " + leaf_of(cf->source), "its context", cf->source, 1);
            if (!cf->standard.empty()) f.kv("standard", cf->standard);
            f.kv("optimised", cf->opt.empty() ? std::string("no (-O0)") : cf->opt + (cf->debug ? " \xC2\xB7 with -g" : ""), cf->opt.empty() || cf->opt == "-O0" ? kTMuted : kTText);
            if (!cf->target.empty() || !cf->arch.empty()) f.kv("for", cf->target + (cf->target.empty() || cf->arch.empty() ? "" : " \xC2\xB7 ") + cf->arch);
            if (!cf->sanitize.empty()) f.kv("sanitizers", cf->sanitize, kTAmber);
            if (!cf->defines.empty()) {
                std::string ds;
                for (size_t k = 0; k < cf->defines.size() && k < 4; ++k) ds += (k ? " " : "") + cf->defines[k];
                if (cf->defines.size() > 4) ds += " +" + std::to_string(cf->defines.size() - 4);
                f.kv_code("defines", ds, kTText);
            }
            if (cf->includes) f.kv("include dirs", std::to_string(cf->includes));
            // (How long it takes to parse, by the build's times open in a tab.)
            if (const Profile* bt = profiling().prof_build_times()) {
                u64 total = 0;
                u32 units = 0;
                for (const ProfileFunc& pf : bt->funcs)
                    if (pf.name == "Source: " + f.path || (pf.name.starts_with("Source: ") && pf.name.ends_with("/" + rel) && !rel.empty())) total += pf.total, ++units;
                if (total) f.kv("parse time", time_text(static_cast<double>(total)) + (units > 1 ? " across " + std::to_string(units) + " units" : ""), total > 500'000'000ull ? kTAmber : kTText);
            }
        }
        // (What includes it: the project's own files that name it.)
        if (!rel.empty()) {
            inspector_deps_ask(root);
            if (u.deps && u.deps_root == root) {
                u32 by = 0, of = 0;
                for (const ArchDep& dep : *u.deps) by += dep.to == rel, of += dep.from == rel;
                if (by) f.cmd("Included by " + std::to_string(by) + (by == 1 ? " file" : " files"), "", "includers");
                else if (is_header(f.path)) f.kv("included by", "none of the project's files", kTMuted);
                if (of) f.kv("includes", std::to_string(of) + " of the project's files", kTMuted);
            }
        }
        f.cmd("Show the compile command", "", "compile");
    } else {
        // (Another language's: how its project builds it, from the nearest of its ecosystem's files.)
        if (u.eco_path != f.path) {
            u.eco_path = f.path;
            u.eco_title.clear(), u.eco_rows.clear();
            ecosystem_facts(f.path, root, &u.eco_title, &u.eco_rows);
        }
        if (!u.eco_rows.empty()) {
            f.head("Built with", u.eco_title);
            for (const auto& [k, v] : u.eco_rows) f.kv(k, v);
        }
    }
    // What it imports of the project's files, and what imports it (each a place to go to).
    if (!rel.empty() && !c_family(f.lang) && imports_read(f.path)) {
        inspector_deps_ask(root);
        const bool py = f.lang == "python";
        auto named = [&](const std::string& r) { return py ? python_module_name(root, root + "/" + r) : r; };
        f.head("Imports", py ? python_module_name(root, f.path) : std::string());
        if (!u.deps || u.deps_root != root) {
            f.note("Reading the project's imports\xE2\x80\xA6");
        } else {
            std::vector<const ArchDep*> of, by;
            for (const ArchDep& dep : *u.deps) {
                if (dep.from == rel) of.push_back(&dep);
                if (dep.to == rel) by.push_back(&dep);
            }
            if (!of.empty()) {
                f.sub("imports (" + std::to_string(of.size()) + ")");
                for (size_t k = 0; k < of.size() && k < 8; ++k) f.go(named(of[k]->to), "line " + std::to_string(of[k]->line), f.path, of[k]->line);
            }
            if (!by.empty()) {
                f.sub("imported by (" + std::to_string(by.size()) + ")");
                for (size_t k = 0; k < by.size() && k < 8; ++k) f.go(named(by[k]->from), "line " + std::to_string(by[k]->line), root + "/" + by[k]->from, by[k]->line);
            }
            if (of.empty() && by.empty()) f.note("It imports none of the project's files, and none imports it.");
            if (by.size() > 8 || of.size() > 8) f.note(py ? "and more in the import graph" : "and more", kTMuted, 1);
        }
        if (py) f.cmd("Show the import graph", "", "imports");
    }
}

BLIT_COMMANDS(Targets, 1250) {
    cmds.own("Show Targets", {key(SDLK_G, kP | kA)}, [this] { panel_show_tab(7); });
    cmds.own("Show or hide the Inspector", {key(SDLK_I, kP | kA)}, [this] { lab_toggle_inspector(); }).state = [this] { return lab_inspector_on() ? 1 : 0; };
    cmds.own("Look for targets again", {}, [this] { lab_rescan(); });
    cmds.own("Switch to the open file's target", {}, [this] { run_place_switch(); });
}

// The side panel's Targets tab: the cards, drawn in the UI face over the panel.
BLIT_PANEL(Targets, 800) {
    tab.icon = 0xF2DB;  // (a chip)
    tab.mark = "H";
    tab.key = [this](const SDL_KeyboardEvent& k) { return lab_targets_key(k); };
    tab.click = [this](int, int, const SDL_MouseButtonEvent& b) {
        if (b.button == SDL_BUTTON_LEFT) lab_targets_click(static_cast<int>(b.x * density_), static_cast<int>(b.y * density_), b.clicks);
        return true;
    };
    tab.wheel = [this](float dy) { lab_targets_wheel(dy); };
    tab.paint = [this](int x, int y, int w, int h, bool focus) { lab_targets_paint(x, y, w, h, focus); };
}

}  // namespace blit
