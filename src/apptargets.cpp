// Targets and the Inspector, in the Pro Studio frame.
//
// - Targets, a tool window on the left strip (the side panel's tab 7): a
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
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app.hpp"
#include "cmakeproj.hpp"
#include "cxxtext.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "uipaint.hpp"
#include "usb.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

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
    // An HDL target's constraints file, and a GPU target's kernels.
    std::vector<std::string> names;
    // Whether what it needs is on this machine (or one connected): the
    // toolchain, the programmer, ROCm. Not: its card says so ("Not set up")
    // and offers to set it up, and its flash, program and debug are not offered.
    bool tool = true;
    std::string missing;  // what was not found ("arm-none-eabi-gcc")
};

#if defined(__APPLE__)
constexpr const char* kThisMachine = "this Mac";
#else
constexpr const char* kThisMachine = "this machine";
#endif

// The Basys 3's pins as Digilent's master constraints name them: what each
// package pin is wired to on the board.
const std::map<std::string, std::string>& basys3_pins() {
    static const std::map<std::string, std::string> m = [] {
        std::map<std::string, std::string> p = {
            {"W5", "CLK100MHZ \xC2\xB7 100 MHz oscillator"},
            {"U18", "btnC \xC2\xB7 centre push button"}, {"T18", "btnU \xC2\xB7 up push button"}, {"W19", "btnL \xC2\xB7 left push button"},
            {"T17", "btnR \xC2\xB7 right push button"}, {"U17", "btnD \xC2\xB7 down push button"},
            {"B18", "RsRx \xC2\xB7 USB-UART, to the FPGA"}, {"A18", "RsTx \xC2\xB7 USB-UART, from the FPGA"},
            {"W7", "seg[0] \xC2\xB7 7-segment CA"}, {"W6", "seg[1] \xC2\xB7 7-segment CB"}, {"U8", "seg[2] \xC2\xB7 7-segment CC"},
            {"V8", "seg[3] \xC2\xB7 7-segment CD"}, {"U5", "seg[4] \xC2\xB7 7-segment CE"}, {"V5", "seg[5] \xC2\xB7 7-segment CF"},
            {"U7", "seg[6] \xC2\xB7 7-segment CG"}, {"V7", "dp \xC2\xB7 7-segment point"},
            {"U2", "an[0] \xC2\xB7 digit 0 anode"}, {"U4", "an[1] \xC2\xB7 digit 1 anode"}, {"V4", "an[2] \xC2\xB7 digit 2 anode"}, {"W4", "an[3] \xC2\xB7 digit 3 anode"},
        };
        const char* sw[] = {"V17", "V16", "W16", "W17", "W15", "V15", "W14", "W13", "V2", "T3", "T2", "R3", "W2", "U1", "T1", "R2"};
        const char* led[] = {"U16", "E19", "U19", "V19", "W18", "U15", "U14", "V14", "V13", "V3", "W3", "U3", "P3", "N3", "P1", "L1"};
        for (int i = 0; i < 16; ++i) {
            p[sw[i]] = "sw[" + std::to_string(i) + "] \xC2\xB7 slide switch";
            p[led[i]] = "led[" + std::to_string(i) + "] \xC2\xB7 user LED";
        }
        return p;
    }();
    return m;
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
    {"DMA1", 0x40020000, "AHB1", "DMA 1"}, {"SysTick", 0xE000E010, "PPB", "Cortex-M7 system timer"}, {"NVIC", 0xE000E100, "PPB", "interrupt controller"},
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

std::string bytes_text(u64 n) {
    char b[32];
    if (n >= 1u << 20) std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / (1u << 20));
    else if (n >= 1024) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(n) / 1024);
    else std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(n));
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

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// What a value after "KEY:TYPE=" in a CMakeCache.txt is.
std::string cache_value(const std::string& cache, const std::string& key) {
    const size_t at = cache.find("\n" + key + ":");
    if (at == std::string::npos) return {};
    const size_t eq = cache.find('=', at);
    const size_t end = cache.find('\n', eq);
    return eq == std::string::npos ? std::string() : cache.substr(eq + 1, end == std::string::npos ? std::string::npos : end - eq - 1);
}

i64 mtime_of(const fs::path& p, u64* bytes = nullptr) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return 0;
    if (bytes) *bytes = static_cast<u64>(fs::file_size(p, ec));
    const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(t);
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

std::string rel_of(const fs::path& p, const fs::path& root) {
    std::error_code ec;
    const fs::path r = fs::relative(p, root, ec);
    return ec ? p.string() : r.string() == "." ? std::string() : r.string();
}

// A program on this machine: on the PATH, or in one of the folders its
// installers put it in (each "dir/prefix*" + rest: the first match's).
bool program_here(const std::string& name, std::initializer_list<const char*> also = {}) {
    if (!Engine::which("", name).empty()) return true;
    const char* home = std::getenv("HOME");
    for (const char* pattern : also) {
        std::string pat = pattern;
        if (pat.starts_with("~/")) {
            if (!home) continue;
            pat = std::string(home) + pat.substr(1);
        } else if (pat.starts_with("$")) {  // ("$VAR/rest")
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
std::vector<LabTarget> lab_scan(const std::string& root_s, bool* hdl, const std::vector<std::string>& hosts) {
    std::vector<LabTarget> out;
    const fs::path root(root_s);
    std::vector<fs::path> files;
    std::vector<fs::path> builds;  // folders a build writes into (looked in for what was made)
    {
        std::error_code ec;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
        size_t n = 0;
        for (; !ec && it != end && n < 20000; it.increment(ec), ++n) {
            const fs::path& p = it->path();
            const std::string name = p.filename().string();
            if (it->is_directory(ec)) {
                const bool build = name == "build" || name.starts_with("build-") || name.starts_with("cmake-build") || name == "out";
                if (build) builds.push_back(p);
                if (it.depth() >= 4 || (name.starts_with(".") && name != ".") || build || not_targets(name)) it.disable_recursion_pending();
                continue;
            }
            files.push_back(p);
        }
    }
    auto ext = [](const fs::path& p) { return lower(p.extension().string()); };
    for (const fs::path& f : files)
        if (const std::string e = ext(f); e == ".sv" || e == ".v" || e == ".vhd" || e == ".vhdl") *hdl = true;  // (an HDL design: its waves, its signals)
    // What a build made under a folder, newest first: files with these endings.
    auto made = [&](const fs::path& under, std::initializer_list<const char*> ends, LabTarget& t) {
        i64 best = 0;
        std::vector<fs::path> look = {under};
        for (const fs::path& b : builds)
            if (b.parent_path() == under || b.string().starts_with(under.string() + "/")) look.push_back(b);
        for (const fs::path& dir : look) {
            std::error_code ec;
            fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
            for (size_t n = 0; !ec && it != end && n < 4000; it.increment(ec), ++n) {
                if (it.depth() > 3) it.disable_recursion_pending();
                if (!it->is_regular_file(ec)) continue;
                const std::string e = ext(it->path());
                for (const char* want : ends)
                    if (e == want) {
                        u64 bytes = 0;
                        const i64 t2 = mtime_of(it->path(), &bytes);
                        if (t2 > best) best = t2, t.image = it->path().string(), t.image_time = t2, t.image_bytes = e == ".hex" ? hex_data_bytes(it->path(), bytes) : bytes;
                    }
            }
        }
    };

    // A program built here by CMake.
    if (fs::exists(root / "CMakeLists.txt")) {
        const std::string cm = read_head(root / "CMakeLists.txt");
        if (cm.find("project.cmake") == std::string::npos) {  // (not an ESP-IDF project at the top)
            LabTarget t;
            t.kind = LabTarget::kHost;
            std::smatch m;
            std::string project = root.filename().string(), exe;
            if (std::regex_search(cm, m, std::regex(R"(project\s*\(\s*([A-Za-z0-9_\-]+))"))) project = m[1];
            if (std::regex_search(cm, m, std::regex(R"(add_executable\s*\(\s*([A-Za-z0-9_\-]+))"))) exe = m[1];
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
            if (!fs::exists(t.file)) t.file = (root / "CMakeLists.txt").string();
            std::string build_type = "\xE2\x80\x94", generator, compiler;
            // (The folder its build uses: the CMake configuration chosen, else
            // the one whose program was built last, else build/, else the
            // first; not whichever the folder listing gave first.)
            std::vector<fs::path> configured;
            for (const fs::path& b : builds)
                if (b.parent_path() == root && fs::exists(b / "CMakeCache.txt")) configured.push_back(b);
            const std::string active = cmake_active_build(root_s);
            auto rank = [&](const fs::path& b) -> std::pair<int, i64> {
                if (!active.empty() && fs::path(active).lexically_normal() == b.lexically_normal()) return {3, 0};
                if (!exe.empty() && fs::exists(b / exe)) return {2, mtime_of(b / exe)};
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
                if (!exe.empty() && fs::exists(b / exe)) {
                    u64 bytes = 0;
                    t.image_time = mtime_of(b / exe, &bytes);
                    t.image = (b / exe).string();
                    t.image_bytes = bytes;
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
        if (f.string().find("/esp") != std::string::npos) continue;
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
        t.tool = program_here("arm-none-eabi-gcc", {"$ARM_TOOLCHAIN/bin", "~/.local/opt/arm-gnu-toolchain*/bin", "/Applications/ArmGNUToolchain/*/arm-none-eabi/bin", "/opt/arm-gnu-toolchain*/bin"});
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
            t.tool = program_here("arm-none-eabi-gcc", {"$ARM_TOOLCHAIN/bin", "~/.local/opt/arm-gnu-toolchain*/bin", "/Applications/ArmGNUToolchain/*/arm-none-eabi/bin", "/opt/arm-gnu-toolchain*/bin"});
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
        t.file = fs::exists(main_c) ? main_c.string() : f.string();
        t.facts.push_back({"source", t.dir + " \xC2\xB7 ESP-IDF"});
        if (cfg.find("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y") != std::string::npos) t.facts.push_back({"console", "USB-Serial/JTAG"});
        made(f.parent_path(), {".bin"}, t);
        t.tool = std::getenv("IDF_PATH") != nullptr || program_here("idf.py", {"~/esp/esp-idf/tools"});
        if (!t.tool) t.missing = "ESP-IDF";
        out.push_back(std::move(t));
    }

    // An FPGA: its constraints (a .xdc: Vivado), the HDL beside them.
    for (const fs::path& f : files) {
        if (ext(f) != ".xdc") continue;
        LabTarget t;
        t.kind = LabTarget::kFpga;
        const std::string stem = lower(f.stem().string());
        std::string part;
        if (stem.find("basys") != std::string::npos) t.name = "Basys 3", part = "xc7a35tcpg236-1";
        else if (stem.find("arty") != std::string::npos) t.name = "Arty A7", part = "xc7a35ticsg324-1L";
        else if (stem.find("nexys") != std::string::npos) t.name = "Nexys A7", part = "xc7a100tcsg324-1";
        else t.name = f.stem().string();
        t.sub = "Artix-7" + (part.empty() ? std::string() : " \xC2\xB7 " + part) + " \xC2\xB7 Vivado";
        const std::string xdc = read_head(f, 1 << 18);
        const std::regex pin(R"(PACKAGE_PIN\s+(\w+)[^\[]*\[get_ports\s+\{?\s*(\w+(?:\[\d+\])?))");
        for (auto it = std::sregex_iterator(xdc.begin(), xdc.end(), pin); it != std::sregex_iterator(); ++it) t.pins[(*it)[2]] = (*it)[1];
        std::string clocks;
        const std::regex clk(R"(create_clock\s+-period\s+([0-9.]+)\s+-name\s+(\w+))");
        for (auto it = std::sregex_iterator(xdc.begin(), xdc.end(), clk); it != std::sregex_iterator(); ++it) {
            char b[64];
            std::snprintf(b, sizeof b, "%s %.1f MHz", std::string((*it)[2]).c_str(), 1000.0 / std::atof(std::string((*it)[1]).c_str()));
            clocks += (clocks.empty() ? "" : ", ") + std::string(b);
        }
        // The design's top: the module (not a test bench's) whose ports the constraints name.
        std::string top, top_file;
        int sources = 0;
        for (const fs::path& h : files) {
            const std::string e = ext(h);
            if (e != ".sv" && e != ".v" && e != ".vhd") continue;
            ++sources;
            const std::string name = h.filename().string();
            if (name.find("_tb") != std::string::npos || name.starts_with("tb_") || h.parent_path().filename() == "tb") continue;
            std::smatch m;
            const std::string text = read_head(h, 1 << 16);
            if (top.empty() && std::regex_search(text, m, std::regex(R"(\bmodule\s+(\w+))"))) top = m[1], top_file = h.string();
        }
        t.file = top_file.empty() ? f.string() : top_file;
        t.names = {f.string()};
        t.facts.push_back({"top", (top.empty() ? std::string("\xE2\x80\x94") : top) + " \xC2\xB7 " + std::to_string(t.pins.size()) + " pins placed"});
        if (!clocks.empty()) t.facts.push_back({"clock", clocks});
        t.facts.push_back({"sources", std::to_string(sources) + " HDL files"});
        made(root, {".bit"}, t);
        // (Vivado builds and programs; openFPGALoader programs a bitstream made elsewhere.)
        const bool vivado = program_here("vivado", {"/tools/Xilinx/Vivado/*/bin", "/opt/Xilinx/Vivado/*/bin", "~/Xilinx/Vivado/*/bin"});
        const bool loader = program_here("openFPGALoader");
        t.tool = vivado || loader;
        t.facts.push_back({"tools", vivado ? std::string("Vivado") + (loader ? " \xC2\xB7 openFPGALoader" : "") : loader ? "openFPGALoader \xC2\xB7 no Vivado here" : "none here"});
        if (!t.tool) t.missing = "Vivado";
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
            const bool rocm = hip ? fs::exists("/opt/rocm") || program_here("hipcc") : program_here("nvcc");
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


struct LabShared {
    std::mutex mu;
    bool scanned = false;
    std::string root;
    std::vector<LabTarget> targets;
    bool hdl = false;
    bool usb_done = false;
    std::vector<UsbDevice> usb;
};

// What a target's button does: its words, and the command it runs.
struct LabAction {
    const char* label;
    char key;
    const char* command;
};

// The buttons on a card: the most used, a key each.
std::vector<LabAction> actions_of(LabTarget::Kind k) {
    switch (k) {
        case LabTarget::kHost:
            return {{"Build", 'b', "Run the build task"}, {"Debug", 'd', "Start or continue debugging"}, {"Test", 't', "Run the tests"}, {"Profile", 'p', "Show Profile"}};
        case LabTarget::kStm32:
            return {{"Build", 'b', "Run the build task"}, {"Flash", 'f', "Flash the board"}, {"Debug", 'd', "Start or continue debugging"}, {"Monitor", 'm', "Open the board's serial monitor"}};
        case LabTarget::kEsp32:
            return {{"Build", 'b', "Run the build task"}, {"Flash", 'f', "Flash the board"}, {"Monitor", 'm', "Open the board's serial monitor"}, {"Config", 'c', "Configure the project (Kconfig)"}};
        case LabTarget::kFpga:
            return {{"Build", 'b', "Run the build task"}, {"Program", 'p', "Program the FPGA (SRAM)"}, {"Timing", 't', "Show the timing paths"}, {"Pins", 'i', "Show the pins"}};
        case LabTarget::kGpu:
            return {{"ISA", 'i', "Show a program's GPU code (ISA)\xE2\x80\xA6"}, {"Profile", 'p', "Show Profile"}, {"Remote", 'r', "Connect to a server\xE2\x80\xA6"}};
        case LabTarget::kRemote: return {{"Connect", 'c', "Connect to a server\xE2\x80\xA6"}, {"Machine", 'm', "Show the machine"}, {"Terminal", 't', "New terminal"}};
        case LabTarget::kAdd: return {{"Connect a machine\xE2\x80\xA6", 'c', "Connect to a server\xE2\x80\xA6"}};
    }
    return {};
}

// A card's menu: everything that can be done with that kind of target.
std::vector<std::pair<const char*, const char*>> menu_of(LabTarget::Kind k) {
    switch (k) {
        case LabTarget::kHost:
            return {{"Build", "Run the build task"}, {"Stop the build", "Stop the build"}, {"Debug", "Start or continue debugging"}, {"Run the tests", "Run the tests"},
                    {"Profile", "Record a profile of the Profile tab's program"}, {"Count events (perf stat)", "Count the Profile tab's program's events (perf stat)"},
                    {"Choose the CMake configuration\xE2\x80\xA6", "Choose the CMake configuration\xE2\x80\xA6"}, {"Edit the run configurations", "Edit the run configurations"}};
        case LabTarget::kStm32:
            return {{"Build", "Run the build task"}, {"Flash", "Flash the board"}, {"Flash anyway", "Flash anyway"}, {"Debug", "Start or continue debugging"},
                    {"Attach to the running board", "Attach to the running board"}, {"Serial monitor", "Open the board's serial monitor"}, {"RTT", "Open the board's RTT"},
                    {"Peripherals", "Show the peripherals"}, {"Fault report", "Show the fault report"}, {"Where the bytes are", "Show where the bytes are"},
                    {"Choose the probe\xE2\x80\xA6", "Choose the probe\xE2\x80\xA6"}};
        case LabTarget::kEsp32:
            return {{"Build", "Run the build task"}, {"Flash", "Flash the board"}, {"Serial monitor", "Open the board's serial monitor"}, {"Configure (Kconfig)", "Configure the project (Kconfig)"},
                    {"Where the bytes are", "Show where the bytes are"}, {"Choose the probe\xE2\x80\xA6", "Choose the probe\xE2\x80\xA6"}};
        case LabTarget::kFpga:
            return {{"Synthesize & implement", "Run the build task"}, {"Program (SRAM)", "Program the FPGA (SRAM)"}, {"Program the flash", "Program the FPGA's flash"},
                    {"Timing paths", "Show the timing paths"}, {"Pins", "Show the pins"}, {"ILA", "Show the ILA"}, {"Last run's waves", "Open the last run's waves"},
                    {"Run results", "Show the run's results"}, {"Tcl console\xE2\x80\xA6", "Open the Tcl console\xE2\x80\xA6"}};
        case LabTarget::kGpu:
            return {{"Kernel ISA\xE2\x80\xA6", "Show a program's GPU code (ISA)\xE2\x80\xA6"}, {"Profile", "Show Profile"}, {"Connect to a server\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6"}};
        case LabTarget::kRemote:
            return {{"Connect", "Connect to a server\xE2\x80\xA6"}, {"Machine", "Show the machine"}, {"New terminal", "New terminal"}, {"Remote log", "Show the remote log"}};
        case LabTarget::kAdd: return {{"Connect a machine\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6"}};
    }
    return {};
}

UiIcon icon_of(LabTarget::Kind k) {
    switch (k) {
        case LabTarget::kHost: return UiIcon::kMonitor;
        case LabTarget::kStm32:
        case LabTarget::kEsp32: return UiIcon::kChip;
        case LabTarget::kFpga: return UiIcon::kCube;
        case LabTarget::kGpu: return UiIcon::kGpu;
        case LabTarget::kRemote:
        case LabTarget::kAdd: return UiIcon::kServer;
    }
    return UiIcon::kFile;
}

// A USB device a target of this kind is reached through.
const UsbDevice* probe_for(const std::vector<UsbDevice>& usb, LabTarget::Kind k) {
    for (const UsbDevice& d : usb) {
        const std::string prod = lower(d.product + " " + d.manufacturer);
        if (k == LabTarget::kStm32 && (d.vid == 0x0483 || d.vid == 0x1366 || prod.find("cmsis-dap") != std::string::npos)) return &d;
        if (k == LabTarget::kEsp32 && (d.vid == 0x303a || d.vid == 0x10c4 || d.vid == 0x1a86)) return &d;
        if (k == LabTarget::kFpga && d.vid == 0x0403 && (prod.find("digilent") != std::string::npos || d.pid == 0x6010)) return &d;
    }
    return nullptr;
}

std::string probe_name(const UsbDevice& d) {
    std::string n = d.product.empty() ? d.manufacturer : d.product;
    if (d.vid == 0x0483 && d.pid == 0xdf11) n = "STM32 DFU boot ROM";  // (the chip's own loader: no ST-LINK)
    else if (d.vid == 0x0483) n = "ST-LINK" + std::string(d.pid == 0x374e || d.pid == 0x374f || d.pid == 0x3753 || d.pid == 0x3754 ? "/V3" : "/V2");
    if (!d.serial.empty()) n += " \xC2\xB7 SN " + d.serial.substr(0, std::min<size_t>(8, d.serial.size()));
    return n;
}

// Whether a target can be used here: what it needs is on this machine (or
// one connected), or its board is plugged in.
bool usable(const LabTarget& t, const std::vector<UsbDevice>& usb) {
    if (t.kind == LabTarget::kGpu) return t.tool;
    if (t.kind == LabTarget::kStm32 || t.kind == LabTarget::kEsp32 || t.kind == LabTarget::kFpga) return t.tool || probe_for(usb, t.kind);
    return true;
}

// The one action of a target that is not set up. ("\x04" + a program: blit
// offers to install it; else a command.)
LabAction setup_of(const LabTarget& t) {
    switch (t.kind) {
        case LabTarget::kStm32: return {"Install the Arm toolchain", 's', "\x04" "arm-none-eabi-gcc"};
        case LabTarget::kFpga: return {"Install openFPGALoader", 's', "\x04" "openFPGALoader"};
        case LabTarget::kEsp32: return {"Use a machine with ESP-IDF\xE2\x80\xA6", 's', "Connect to a server\xE2\x80\xA6"};
        case LabTarget::kGpu: return {t.missing == "CUDA" ? "Use a machine with CUDA\xE2\x80\xA6" : "Use a machine with ROCm\xE2\x80\xA6", 's', "Connect to a server\xE2\x80\xA6"};
        default: return {"Look for targets again", 's', "Look for targets again"};
    }
}

// A card's buttons: its kind's, or, not set up, the one that sets it up.
std::vector<LabAction> card_actions(const std::vector<LabTarget>& targets, const std::vector<UsbDevice>& usb, size_t i) {
    if (i >= targets.size()) return {};
    const LabTarget& t = targets[i];
    if (!usable(t, usb)) return {setup_of(t)};
    std::vector<LabAction> out = actions_of(t.kind);
    // (Its board plugged in, its toolchain not here: setting that up comes
    // first, in Build's place; a board reached through its boot ROM alone
    // has no debugger, so no Debug.)
    if (!t.tool && !out.empty() && out.front().key == 'b') out.front() = setup_of(t);
    if (const UsbDevice* d = t.kind == LabTarget::kStm32 ? probe_for(usb, t.kind) : nullptr; d && d->vid == 0x0483 && d->pid == 0xdf11)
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
    enum Kind : u8 { kHead, kKv, kText, kPort, kTitle, kCode, kLink, kKvCode, kItem, kLayRow, kBar } kind = kText;
    std::string a, b, c, d;
    Tint ta = kTText, tb = kTText, tc = kTMuted;
    bool bold = false;
    u64 line = 0, col = 0;  // (kLink, kItem: where in d to go, from 1)
    // (kCode, kKvCode: its code's colours as the editor has them, each run's end in bytes; none: one colour.)
    std::vector<std::pair<u32, std::array<float, 4>>> runs = {};
    // (kBar: each stretch's start and end, as shares of the record, and what
    // it is: 0 or 1 a field (taking turns), 2 padding, 3 the one at the cursor.)
    std::vector<std::array<float, 3>> segs = {};
};

}  // namespace

struct App::LabUi {
    std::shared_ptr<LabShared> shared = std::make_shared<LabShared>();
    std::string root = "\x01";  // the folder the targets were looked for in
    bool scanning = false, scanned = false;
    bool hdl = false;  // the folder has HDL sources
    std::vector<LabTarget> targets;
    u64 gen = 1;  // counts up when the targets or what they show change
    // The USB devices: looked at every few seconds while a board target is known.
    std::vector<UsbDevice> usb;
    bool usb_busy = false, usb_known = false;
    u64 usb_ns = 0;
    // The last build: whether it went, and when it ended.
    bool was_live = false;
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
    };
    std::vector<Spot> spots;
    int hover = -1;
    int scroll = 0;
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
    std::vector<RecordLayout> layouts;
    u64 hover_gen = 0;
    // What happens: a build's end, the debugger's stop.
    bool ev_live = false, ev_stopped = false, by_stop = false;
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
                    if (u.targets[i].kind == LabTarget::kStm32 || u.targets[i].kind == LabTarget::kEsp32) {
                        u.sel = i, ++u.gen, dirty_ = true;
                        break;
                    }
        }
    // (The folder worked in; with none chosen yet, the project of the file in
    // front, as the toolbar names it; with no file, none. A new file with no
    // name yet in front keeps the project there was: nothing looked for again.)
    const std::string* root = panel_root();
    const bool unnamed = pane_ && pane_->doc && pane_->doc->ed.path.empty();
    std::string want = root ? *root : pane_ && pane_->doc && !unnamed ? default_workdir() : unnamed && u.root != "\x01" ? u.root : std::string();
    if (is_remote(want)) want.clear();
    if (want != u.root) {
        const bool same = u.root == "\x01";
        u.root = want;
        if (!same) u.sel = 0, u.targets.clear(), u.scanned = false, u.built_at = 0, u.built_failed = false, u.failed_errors = 0;  // (another folder: nothing known of it yet, nor built)
        ++u.gen;
        u.scanning = true;
        std::shared_ptr<LabShared> sh = u.shared;
        std::vector<std::string> hosts;  // (the machines connected: a GPU target's kernels may run there)
        for (const std::shared_ptr<Remote>& r : Remote::all())
            if (r->state() == Remote::kReady) hosts.push_back(r->host());
        std::thread([sh, want, hosts = std::move(hosts)] {
            bool hdl = false;
            std::vector<LabTarget> t = want.empty() ? std::vector<LabTarget>() : lab_scan(want, &hdl, hosts);
            {
                std::lock_guard<std::mutex> g(sh->mu);
                sh->hdl = hdl;
                sh->scanned = true;
                sh->root = want;
                sh->targets = std::move(t);
            }
            post_wake(Wake::kLab);
        }).detach();
    }
    const bool live = build_live();
    if (u.was_live && !live) {  // a run ended: when, and how
        u.built_at = static_cast<i64>(std::time(nullptr));
        u.built_failed = build_failed() != 0 || build_counts_.errors > 0;
        ++u.gen;
    }
    if (live != u.was_live) ++u.gen;
    u.was_live = live;
}

void App::lab_sync() {
    lab_ensure();
    LabUi& u = *lab_;
    LabShared& sh = *u.shared;
    {
        std::lock_guard<std::mutex> g(sh.mu);
        if (sh.scanned) {
            sh.scanned = false;
            if (sh.root == u.root) {
                const std::string was = u.sel < u.targets.size() ? u.targets[u.sel].name : std::string();
                u.targets = std::move(sh.targets);
                u.hdl = sh.hdl;
                // This machine is always one, if the project builds nothing for it yet.
                if (std::ranges::none_of(u.targets, [](const LabTarget& t) { return t.kind == LabTarget::kHost; })) {
                    LabTarget t;
                    t.kind = LabTarget::kHost;
                    std::string dir = u.root;
                    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
                    t.name = u.root.empty() ? std::string("No project") : dir.substr(dir.find_last_of('/') + 1);
                    t.sub = kThisMachine;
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
                    t.name = h;
                    t.host = h;
                    t.sub = "ssh \xC2\xB7 remote machine";
                    u.targets.push_back(std::move(t));
                }
                u.scanning = false;
                u.scanned = true;
                u.sel = 0;
                u.board_looked = false;
                for (size_t i = 0; i < u.targets.size(); ++i)
                    if (u.targets[i].name == was) u.sel = i, u.board_looked = true;
            }
        }
        if (sh.usb_done) {
            sh.usb_done = false;
            u.usb = std::move(sh.usb);
            u.usb_known = true;
            u.usb_busy = false;
        }
    }
    ++u.gen;
    dirty_ = true;
}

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
        install_offer(command.substr(1), "");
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
        if (t.kind == LabTarget::kStm32 || t.kind == LabTarget::kEsp32 || t.kind == LabTarget::kFpga) return true;
    return false;
}

int App::lab_wait_ms() const {
    if (!lab_) return -1;
    const LabUi& u = *lab_;
    int ms = -1;
    if (u.inspector && u.asked_off == ~0ull && u.word_ns && u.word_off != ~0ull) {
        const u64 due = u.word_ns + 350'000'000ull, now = now_ns();
        ms = now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
    }
    if (lab_watch_usb() && !u.usb_busy) {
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
    if (lab_watch_usb() && !u.usb_busy && now >= u.usb_ns + 5'000'000'000ull) {
        u.usb_busy = true;
        u.usb_ns = now;
        std::shared_ptr<LabShared> sh = u.shared;
        std::thread([sh] {
            std::vector<UsbDevice> d = usb_list();
            {
                std::lock_guard<std::mutex> g(sh->mu);
                sh->usb = std::move(d);
                sh->usb_done = true;
            }
            post_wake(Wake::kLab);
        }).detach();
    }
    // The symbol at the cursor: the language servers asked about it once it
    // has rested there (on a channel of their own: the mouse's hover and F12
    // do not cancel it, nor it them). Their answers: lab_inspected().
    if (u.inspector && u.asked_off == ~0ull && u.word_ns && u.word_off != ~0ull && now >= u.word_ns + 350'000'000ull && pane_->doc->id == u.word_doc &&
        lsp_doc_ == pane_->doc && (lsp_.can_hover() || lsp_.can_define() || lsp_.can_references())) {
        u.asked_off = u.word_off;
        lsp_.inspect(u.word_off);
        ++u.hover_gen;  // ("asking…")
        dirty_ = true;
    }
}

// An answer to the Inspector's questions (Lsp::kInspect): taken in, if it
// is about where the cursor still is.
void App::lab_inspected() {
    if (!lab_) return;
    LabUi& u = *lab_;
    const Lsp::Inspected& in = lsp_.inspected();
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
        if (t.kind == LabTarget::kFpga) {
            const std::string e = lower(fs::path(file).extension().string());
            if (e == ".sv" || e == ".v" || e == ".vhd" || e == ".xdc") return static_cast<int>(i);
        }
        if (file.starts_with(dir + "/") && (best < 0 || dir.size() > depth)) best = static_cast<int>(i), depth = dir.size();
    }
    return best;
}

std::vector<App::TargetChoice> App::lab_choices() const {
    std::vector<TargetChoice> out;
    if (!lab_) return out;
    for (const LabTarget& t : lab_->targets) {
        if (t.kind == LabTarget::kAdd) continue;
        if (t.kind == LabTarget::kHost) {
#if defined(__APPLE__)
            out.push_back({static_cast<u8>(t.kind), "My Mac", t.name});
#else
            out.push_back({static_cast<u8>(t.kind), "This machine", t.name});
#endif
        } else {
            out.push_back({static_cast<u8>(t.kind), t.name, usable(t, lab_->usb) ? t.sub : "not set up \xC2\xB7 no " + t.missing + " here"});
        }
    }
    return out;
}

size_t App::lab_selected() const { return lab_ ? lab_->sel : 0; }

void App::lab_select(size_t i) {
    lab_ensure();
    if (i < lab_->targets.size()) lab_->sel = i;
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
    const UsbDevice* rom = t.kind == LabTarget::kStm32 ? probe_for(lab_->usb, t.kind) : nullptr;
    if (rom && !(rom->vid == 0x0483 && rom->pid == 0xdf11)) rom = nullptr;
    for (const auto& [label, command] : menu_of(t.kind)) {
        const std::string_view c = command;
        if (c == "Stop the build" && !build_live()) continue;  // (nothing to stop)
#if defined(__APPLE__)
        if (c.find("perf stat") != std::string_view::npos && !is_remote(build_root())) continue;  // (Linux's perf: none on a Mac)
#endif
        if (rom && (c == "Start or continue debugging" || c == "Attach to the running board" || c == "Show the peripherals" || c == "Open the board's RTT")) continue;  // (a boot ROM: no debugger)
        out.emplace_back(label, command);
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

// ---------------------------------------------------------------- what the project has

// Whether a command belongs to a kind of target the project (or a file
// open) has: an FPGA's only with an FPGA project, a board's only with a
// microcontroller's sources, a GPU's only with kernels. Until the folder
// has been looked through, and with no folder, what the open files are.
bool App::lab_allows(std::string_view title) const {
    auto has = [&](std::string_view s) { return title.find(s) != std::string_view::npos; };
    enum { kAny, kFpgaOnly, kHdl, kMcu, kEspOnly, kStmOnly, kGpuOnly } need = kAny;
    if (has("FPGA") || has("Vivado") || has("timing paths") || has("Show the pins") || has("the ILA") || has("Tcl console") || has("send the lines to the Tcl") ||
        has("Send the lines to the Tcl") || has("schematic") || has("placed design") || has("routed design") || has("design hierarchy") || has("state machines") || has("block diagram") || has("clock domains") ||
        has("run's results") || has("bitstream") || has("Synthesize") || has("(MMCM)") || has("the IP (.xci)") || has("an ILA") || has("signal for debug") || has("Tcl session") ||
        has("VIO") || has("HLS") || has("block design"))
        need = kFpgaOnly;
    else if (has("GPU") || has("HIP") || has("(ISA)"))
        need = kGpuOnly;
    else if (has("waves") || has("signal at the cursor") || has("drivers and loads") || has("testbench") || has("Verilog") || has("simulation") || has("regression") ||
             has("UVM") || has("uvm_config_db") || has("assertions") || has("functional coverage") || has("register map") || has("constraints of the class") ||
             has("instance of a module") || has("the instance's") || has("declaration in the RTL") || has("WaveDrom") || has("report's tables"))
        need = kHdl;
    else if (has("Kconfig") || has("eFuse") || has("ESP-IDF") || has("NVS") || has("espsecure"))
        need = kEspOnly;
    else if (has("CubeMX") || has("SWO") || has("option bytes") || has("(STM32H7)"))
        need = kStmOnly;
    else if (has("Flash the board") || has("Flash anyway") || has("the probe") || has("board's serial monitor") || has("board's RTT") || has("peripherals") ||
             has("fault report") || has("Attach to the running board") || has("Board actions") || has("Read the flash back") || has("PPK2") || has("RTOS") ||
             has("stack depth") || has("where the bytes are") || has("(DWT)") || has("clock tree") || has("GPIO pins") ||
             has("interrupts and tasks") || has("while the board runs") || has("Remove the probes") || has("MCUboot") || has("TrustZone") || has("Wokwi") ||
             has("filesystem image"))
        need = kMcu;
    else if (has("GPU") || has("HIP") || has("(ISA)"))
        need = kGpuOnly;
    if (need == kAny) return true;
    if (!lab_scanned() || (lab_->scanning && lab_->targets.empty())) return true;  // (not looked through yet: nothing taken away before it is known)
    // The files open count too: an .xdc or HDL file open is an FPGA's.
    bool fpga = lab_has(LabTarget::kFpga), stm = lab_has(LabTarget::kStm32), esp = lab_has(LabTarget::kEsp32), gpu = lab_has(LabTarget::kGpu);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const auto& d : p->docs) {
            const std::string e = lower(fs::path(d->ed.path).extension().string());
            if (e == ".xdc" || e == ".sv" || e == ".v" || e == ".vhd" || e == ".bit") fpga = true;
            else if (e == ".ioc" || e == ".elf" || e == ".hex") stm = true;
            else if (e == ".hip" || e == ".cu") gpu = true;
        }
    // Doing something with the target (programming it, flashing, a GPU's
    // code): only once it can be, here. (Its views stay: its pins, its waves.)
    const bool act = has("Flash") || has("Program the FPGA") || has("Synthesize") || has("bitstream") || has("Attach to the running board") ||
                     has("Read the flash back") || has("board's serial monitor") || has("board's RTT") || has("the probe") || has("(ISA)") || has("eFuse") || has("option bytes");
    if (act) {
        fpga = fpga && lab_ready(LabTarget::kFpga), stm = stm && lab_ready(LabTarget::kStm32), esp = esp && lab_ready(LabTarget::kEsp32), gpu = gpu && lab_ready(LabTarget::kGpu);
    }
    switch (need) {
        case kFpgaOnly: return fpga;
        case kHdl: return fpga || lab_->hdl || [&] {
            for (const std::unique_ptr<Pane>& p : panes_)
                if (p->doc && p->doc->wave) return true;  // (a dump open: its waves)
            return false;
        }();
        case kEspOnly: return esp;
        case kStmOnly: return stm;
        case kMcu: return stm || esp;
        case kGpuOnly: return gpu;
        default: return true;
    }
}

// ---------------------------------------------------------------- what happens

void App::events_tick() {
    lab_ensure();
    if (commands_) menu_filter();  // (the menu bar's hardware items, as the project's targets are found)
    LabUi& u = *lab_;
    // A build that ends with errors: Problems brought forward (not over the
    // Build tab, which lists them under its run), and the toolbar says so.
    const bool live = build_live();
    if (u.ev_live && !live) {
        const u32 errors = build_counts_.errors;
        u.failed_errors = errors;
        if ((errors || build_failed()) && studio_on() && !(panel_px() > 0 && (panel_tab() == 1 || panel_tab() == 5))) panel_show_tab(1);
    }
    u.ev_live = live;
    // The debugger stopping: Debug brought forward; the layout there was back when the session ends.
    const bool stopped = debug_stopped(), running = debug_running();
    if (stopped && !u.ev_stopped && !u.by_stop && studio_on()) {
        u.saved_open = panel_px() > 0;
        u.saved_tab = panel_tab();
        u.by_stop = true;
        if (!(panel_px() > 0 && panel_tab() == 4)) panel_show_tab(4);
    }
    if (u.by_stop && !running) {
        u.by_stop = false;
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
    const std::vector<BuildGroup>& groups = build_groups();
    (void)groups;
    // A heading: how many, and how many boards are plugged in.
    {
        int boards = 0, plugged = 0;
        for (const LabTarget& t : u.targets)
            if (t.kind == LabTarget::kStm32 || t.kind == LabTarget::kEsp32 || t.kind == LabTarget::kFpga) ++boards, plugged += probe_for(u.usb, t.kind) != nullptr;
        std::string head = std::to_string(u.targets.size()) + (u.targets.size() == 1 ? " target" : " targets");
        if (boards) head += " \xC2\xB7 " + std::to_string(plugged) + " of " + std::to_string(boards) + (boards == 1 ? " board connected" : " boards connected");
        ui.text(cx + pt(2), y + pt(6), pt(20), head, 11.5f, c.muted);
    }
    // The picked card kept in view.
    int at = y + pt(32) - u.scroll;
    for (size_t ti = 0; ti < u.targets.size(); ++ti) {
        const LabTarget& t = u.targets[ti];
        const bool picked = ti == u.sel;
        enum Lamp { kGood, kLook, kBad, kOff, kBusy } lamp = kOff;
        std::string state;
        struct Fact {
            std::string k, v;
            Tint in;
        };
        std::vector<Fact> facts;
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
                else if (when && t.image_bytes) built += " \xC2\xB7 " + bytes_text(t.image_bytes);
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
                fact(fpga ? "bitstream" : "image", img.empty() ? std::string("not built yet") : img + " \xC2\xB7 " + bytes_text(t.image_bytes) + " \xC2\xB7 " + clock_text(t.image_time),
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
        const float* lamp_ink = lamp == kGood ? c.green : lamp == kBad ? c.red : lamp == kLook || lamp == kBusy ? c.amber : c.faint;
        const size_t shown = picked ? facts.size() : std::min<size_t>(facts.size(), 2);
        const std::vector<LabAction> acts = card_actions(u.targets, u.usb, ti);
        const int fh = pt(19), top = pt(12), head = pt(36), bh = pt(26);
        const int card_h = top + head + pt(6) + static_cast<int>(shown) * fh + pt(10) + bh + pt(12);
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
            ui.icon(icon_of(t.kind), tx + (ts - pt(18)) / 2, ty + (ts - pt(18)) / 2, pt(18), kink);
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
                u.spots.push_back({bx, by, bx + bw, by + bh, ti, a.command});
                bx += bw + pt(6);
            }
            {
                const int mx = cx + cwid - pt(12) - bh;
                const int si = static_cast<int>(u.spots.size());
                if (u.hover == si) ui.rect(mx, by, bh, bh, c.hover, static_cast<float>(pt(6)));
                ui.icon(UiIcon::kMore, mx + (bh - pt(15)) / 2, by + (bh - pt(15)) / 2, pt(15), c.muted);
                u.spots.push_back({mx, by, mx + bh, by + bh, ti, "\x01"});
            }
            u.spots.push_back({cx, at, cx + cwid, at + card_h, ti, ""});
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
            studio_card_menu(s.card, s.x1, s.y1);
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

bool App::lab_targets_key(const SDL_KeyboardEvent& k) {
    lab_ensure();
    LabUi& u = *lab_;
    if (k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT)) return false;
    if (u.targets.empty()) return false;
    const size_t n = u.targets.size();
    auto moved = [&] {
        ++u.gen;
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
                if (s.card == u.sel && s.command == "\x01") studio_card_menu(u.sel, s.x1, s.y1);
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
    auto texty = [](const Doc& x) { return !x.term && !x.prof && !x.trace && !x.image && !x.pdf && !x.table && !x.wave; };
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
    if (d.id != u.word_doc || (w1 > w0 ? w0 : ~0ull) != u.word_off) {
        u.word_doc = d.id;
        u.word_off = w1 > w0 ? w0 : ~0ull;
        u.word_ns = now_ns();
        u.asked_off = ~0ull;
        u.word = w1 > w0 ? ed.buf.text(w0, w1 - w0) : std::string();
        if (u.insp.offset != ~0ull) u.insp = {}, ++u.hover_gen;
    }
    const u64 line = src->cur_line;
    u64 key = 1469598103934665603ull;
    auto mixk = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    for (u64 v : {d.id, ed.revision(), line, u.word_off, u.hover_gen, u.gen + u.usb.size() * 7919, static_cast<u64>(width), static_cast<u64>(theme_gen_), git_gen_,
                  build_counts_.prob_gen, lsp_.diagnostics_generation()})
        mixk(v);
    if (key != u.insp_key) {
        u.insp_key = key;
        std::vector<ILine>& L = u.lines;
        L.clear();
        const std::string path = ed.path.empty() ? std::string() : full_path(ed.path);
        const std::string e = lower(fs::path(path).extension().string());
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
        if (e == ".xdc") {
            std::string pin, port, iostd;
            if (std::regex_search(text_line, m, std::regex(R"(PACKAGE_PIN\s+(\w+))"))) pin = m[1];
            if (std::regex_search(text_line, m, std::regex(R"(IOSTANDARD\s+(\w+))"))) iostd = m[1];
            if (std::regex_search(text_line, m, std::regex(R"(get_ports\s+\{?\s*(\w+(?:\[\d+\])?))"))) port = m[1];
            if (!pin.empty()) {
                heading("Pin", pin);
                const auto& board = basys3_pins();
                const auto it = board.find(pin);
                title_line(port.empty() ? pin : port);
                kv("package", pin);
                if (!iostd.empty()) kv("standard", iostd + (iostd == "LVCMOS33" ? " \xC2\xB7 3.3 V" : ""));
                if (it != board.end()) kv("board", it->second, kTAccent);
                said = true;
            } else if (std::regex_search(text_line, m, std::regex(R"(create_clock\s+-period\s+([0-9.]+)\s+-name\s+(\w+))"))) {
                heading("Clock", std::string(m[2]));
                char f[32];
                std::snprintf(f, sizeof f, "%.2f MHz", 1000.0 / std::atof(std::string(m[1]).c_str()));
                kv("period", std::string(m[1]) + " ns");
                kv("frequency", f, kTAccent);
                said = true;
            }
            if (fpga && !fpga->pins.empty()) {
                heading("Pins in this file", std::to_string(fpga->pins.size()));
                for (const auto& [p, pk] : fpga->pins) {
                    const auto it = basys3_pins().find(pk);
                    ILine l{ILine::kPort, "", p, it != basys3_pins().end() ? it->second.substr(0, it->second.find(" \xC2\xB7")) : std::string(), pk};
                    l.bold = p == port;
                    l.tb = p == port ? kTAccent : kTText;
                    l.tc = kTMuted;
                    L.push_back(std::move(l));
                }
            }
        }
        // An HDL module: its ports, and where the constraints put each.
        if (!said && (e == ".sv" || e == ".v")) {
            const std::string all = ed.buf.text(0, std::min<u64>(ed.buf.size(), 1 << 16));
            if (std::regex_search(all, m, std::regex(R"(\bmodule\s+(\w+))"))) {
                const std::string mod = m[1];
                const size_t at = static_cast<size_t>(m.position(0));
                const size_t end = all.find(");", at);
                const std::string header = all.substr(at, end == std::string::npos ? 4000 : end - at);
                heading("Module", fpga ? fpga->name : std::string());
                title_line(mod);
                std::vector<std::array<std::string, 3>> ports;  // direction, width, name
                const std::regex port(R"((input|output|inout)\s+(?:wire|logic|reg)?\s*(\[[^\]]+\])?\s*(\w+))");
                for (auto it = std::sregex_iterator(header.begin(), header.end(), port); it != std::sregex_iterator(); ++it) ports.push_back({(*it)[1], (*it)[2], (*it)[3]});
                const std::regex param(R"(parameter\s+(?:int\s+)?(\w+)\s*=\s*([^,\)\n]+))");
                for (auto it = std::sregex_iterator(header.begin(), header.end(), param); it != std::sregex_iterator(); ++it)
                    kv("parameter", std::string((*it)[1]) + " = " + std::string((*it)[2]), kTMuted);
                heading("Ports", std::to_string(ports.size()));
                for (const auto& p : ports) {
                    const bool here = p[2] == u.word;
                    ILine l{ILine::kPort, p[0] == "input" ? "\xE2\x86\x92" : p[0] == "output" ? "\xE2\x86\x90" : "\xE2\x86\x94", p[2], {}, p[1]};
                    l.ta = p[0] == "input" ? kTGreen : kTAmber;
                    l.tb = here ? kTAccent : kTText;
                    l.bold = here;
                    if (fpga) {
                        const auto pk = fpga->pins.find(p[2]);
                        if (pk != fpga->pins.end()) {
                            const auto bp = basys3_pins().find(pk->second);
                            l.c = pk->second + (bp != basys3_pins().end() ? " " + bp->second.substr(0, bp->second.find(" \xC2\xB7")) : std::string());
                            l.tc = kTAccent;
                        } else {
                            l.c = "unplaced";
                            l.tc = kTFaint;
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
            for (const Periph& p : kH7Periphs) {
                if (periph != p.name) continue;
                heading(reg.empty() ? "Peripheral" : "Register", target->name);
                const std::string family = std::string(p.name).starts_with("GPIO") ? "GPIO" : p.name;
                const Reg* rr = nullptr;
                for (const Reg& x : kH7Regs)
                    if (!reg.empty() && family == x.periph && reg == x.name) rr = &x;
                title_line(reg.empty() ? std::string(p.name) : std::string(p.name) + "->" + reg);
                if (rr) {
                    kv("address", hex32(p.base + rr->offset), kTAccent);
                    kv("offset", "+" + hex32(rr->offset).substr(6));
                    prose(rr->what, kTMuted, 3);
                }
                kv("base", hex32(p.base), rr ? kTText : kTAccent);
                kv("bus", p.bus);
                kv("what", p.what, kTMuted);
                if (!rr && family == "GPIO") {
                    heading("Registers");
                    for (const Reg& x : kH7Regs)
                        if (std::string(x.periph) == "GPIO") kv(x.name, hex32(p.base + x.offset), kTMuted);
                }
                said = true;
                break;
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
            if (const std::string* s = lsp_.server_of(d.id, &ready)) server = *s;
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
            std::vector<std::string> code, docs;
            std::vector<std::array<std::string, 2>> facts, params;
            bool in_params = false;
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
                if (l.kind == InfoLine::kCode) {
                    if (l.text.starts_with("// In ")) scope = l.text.substr(6);
                    else if (!strip(l.text).empty() && code.size() < 40) code.push_back(l.text);
                    continue;
                }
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
            for (char& ch : kind) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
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
                const std::vector<SemanticToken>* toks = lsp_.tokens(d.id);
                const std::vector<std::string>* mods = lsp_.token_modifiers(d.id);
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
                const bool cxx = lang == "cpp" || lang == "c" || lang == "cuda" || lang == "objc";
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
                    if (lk != u.layout_key && !u.layout_busy) {
                        u.layout_key = lk;
                        u.layouts.clear();
                        u.layout_why.clear();
                        std::string why;
                        u.layout_busy = struct_layout_ask(d, names, types, "-inspector", [this, lk](std::vector<RecordLayout> all, std::string first) {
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
                            if (lay->size > 64) kv("cache lines", std::to_string((lay->size + 63) / 64) + " (64 bytes each)");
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
                l.line = at.line + 1, l.col = at.character + 1;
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
                        l.line = first.line + 1, l.col = first.character + 1;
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
                    l.line = item.at.line + 1, l.col = item.at.character + 1;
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
                // (Where each cache line of 64 bytes starts, when there are few enough to tell apart.)
                if (lay_size > 64 && lay_size <= 64 * 32)
                    for (u64 b = 64; b < lay_size; b += 64) bar.segs.push_back({static_cast<float>(b) / total, static_cast<float>(b) / total, 4.0f});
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
            if (const std::vector<Diagnostic>* diags = lsp_.diagnostics_of(d.id))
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
            said = true;
        }
        // The target the file builds for.
        if (target) {
            heading("Target");
            title_line(target->name);
            prose(target->sub, kTMuted, 2);
            const UsbDevice* probe = probe_for(u.usb, target->kind);
            if (target->kind == LabTarget::kStm32 || target->kind == LabTarget::kEsp32 || target->kind == LabTarget::kFpga)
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
            if (const std::vector<Diagnostic>* diags = lsp_.diagnostics_of(d.id))
                for (const Diagnostic& x : *diags) errs += x.severity == 1, warns += x.severity == 2;
            if (errs || warns) kv("problems", std::to_string(errs) + " errors \xC2\xB7 " + std::to_string(warns) + " warnings", errs ? kTRed : kTAmber);
            else kv("problems", "none", kTMuted);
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
    const int hh = head_px();
    ui.text(x0 + pt(14), y0, hh, "Inspector", 12.5f, c.text, true);
    {
        const int b = pt(22), bx = x0 + width - pt(8) - b, by = y0 + (hh - b) / 2;
        u.spots.erase(std::remove_if(u.spots.begin(), u.spots.end(), [](const LabUi::Spot& s) { return s.command == "\x02"; }), u.spots.end());
        const bool hot = u.hover >= 0 && static_cast<size_t>(u.hover) < u.spots.size() && u.spots[static_cast<size_t>(u.hover)].command == "\x02";
        if (hot) ui.rect(bx, by, b, b, c.hover, static_cast<float>(pt(5)));
        ui.icon(UiIcon::kMinus, bx + (b - pt(14)) / 2, by + (b - pt(14)) / 2, pt(14), c.muted);
        u.spots.push_back({bx, by, bx + b, by + b, 0, "\x02"});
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
                if (!l.b.empty()) ui.text_end(lr, y, lh, l.b, 10.5f, c.muted);
                u.spots.push_back({lx - pt(4), y, lr + pt(4), y + lh, 0, l.c == "command" ? "\x06" + l.d : "\x05" + std::to_string(l.line) + ":" + std::to_string(l.col) + ":" + l.d});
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
                    u.spots.push_back({lx + pt(84) - pt(2), y, lx + pt(84) + tw + pt(2), y + lh, 0, "\x05" + std::to_string(l.line) + ":" + std::to_string(l.col) + ":" + l.d});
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
            struct_layout_show();
            break;
        }
        if (s.command.starts_with("\x05")) {  // a place the symbol is: "\x05LINE:COL:PATH"
            const size_t a = s.command.find(':'), b = s.command.find(':', a + 1);
            if (a != std::string::npos && b != std::string::npos) {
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

}  // namespace blit
