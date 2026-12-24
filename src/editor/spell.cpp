#include "spell.hpp"

#include <unordered_set>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "missing.hpp"

#if !defined(__APPLE__) && !defined(_WIN32)
#include <unistd.h>

#include <hunspell/hunspell.h>
#endif

namespace blit {

std::vector<std::pair<u32, u32>> spell_words(std::string_view t) {
    std::vector<std::pair<u32, u32>> out;
    auto letter = [](unsigned char c) { return std::isalpha(c) || c >= 0x80; };
    size_t i = 0;
    while (i < t.size()) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (!letter(c) && !std::isdigit(c) && c != '_') {
            ++i;
            continue;
        }
        // A run of what names are made of; it counts only if it is a word.
        size_t e = i;
        bool code = false, high = false;
        while (e < t.size()) {
            const unsigned char d = static_cast<unsigned char>(t[e]);
            if (letter(d)) {
                if (d >= 0x80) high = true;
                if (std::isupper(d) && e > i) code = true;
                ++e;
            } else if (std::isdigit(d) || d == '_') {
                code = true;
                ++e;
            } else if (d == '\'' && e + 1 < t.size() && letter(static_cast<unsigned char>(t[e + 1])) && e > i) {
                ++e;
            } else {
                break;
            }
        }
        const bool joined = (i > 0 && (t[i - 1] == '.' || t[i - 1] == '/' || t[i - 1] == '\\' || t[i - 1] == '@' || t[i - 1] == ':' || t[i - 1] == '-' || t[i - 1] == '#' || t[i - 1] == '$')) ||
                            (e < t.size() && (t[e] == '/' || t[e] == '\\' || t[e] == '@' || t[e] == '(' ||
                                              // (a "." or ":" joining it to what follows: "example.com", "http://", "mailto:a"; not "Note: this")
                                              ((t[e] == '.' || t[e] == ':') && e + 1 < t.size() && (std::isalnum(static_cast<unsigned char>(t[e + 1])) || (t[e] == ':' && t[e + 1] == '/')))));
        bool caps = true;
        for (size_t k = i; k < e; ++k) caps = caps && !std::islower(static_cast<unsigned char>(t[k]));
        if (!code && !high && !joined && !caps && e - i >= 3) out.emplace_back(static_cast<u32>(i), static_cast<u32>(e - i));
        i = e;
    }
    return out;
}

#if !defined(__APPLE__) && !defined(_WIN32)

// Hunspell, linked in (third_party/hunspell), its dictionary read the
// first time it is wanted: the system's English one where it has one, else
// blit's own en_US (SCOWL's, installed beside the program in
// share/blit/hunspell, and in a build folder beside it in hunspell/).
namespace {

struct Hun {
    std::mutex mu;
    bool tried = false;
    Hunhandle* h = nullptr;
    std::string words;  // blit's own list
    std::string why;    // what is missing, when nothing can be checked
};

Hun& hun() {
    static Hun x;
    return x;
}

std::string words_file() {
    const char* d = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    return (d && *d ? std::string(d) : std::string(home ? home : "") + "/.local/share") + "/blit/words";
}

// (Under its lock.)
bool open_it(Hun& x) {
    if (x.tried) return x.h != nullptr;
    x.tried = true;
    // (BLIT_HUNSPELL_DIRS, a list split by ':', in place of all of these, for the tests.)
    std::vector<std::string> dirs = {"/usr/share/hunspell", "/usr/share/myspell", "/usr/share/myspell/dicts", "/usr/local/share/hunspell"};
    char self[4096];
    if (const ssize_t n = ::readlink("/proc/self/exe", self, sizeof self - 1); n > 0) {  // (blit's own: installed, or in a build folder)
        std::string dir(self, static_cast<size_t>(n));
        dir.resize(dir.rfind('/'));
        dirs.push_back(dir + "/../share/blit/hunspell");
        dirs.push_back(dir + "/hunspell");
    }
    if (const char* e = std::getenv("BLIT_HUNSPELL_DIRS"); e && *e) {
        dirs.clear();
        for (std::string_view l = e; !l.empty();) {
            const size_t colon = l.find(':');
            dirs.emplace_back(l.substr(0, colon));
            l = colon == std::string_view::npos ? std::string_view{} : l.substr(colon + 1);
        }
    }
    for (const std::string& dir : dirs)
        for (const char* name : {"en_US", "en_GB", "en"}) {
            const std::string aff = dir + "/" + name + ".aff", dic = dir + "/" + name + ".dic";
            if (FILE* f = std::fopen(dic.c_str(), "rb")) {
                std::fclose(f);
                x.h = Hunspell_create(aff.c_str(), dic.c_str());
                if (x.h) break;
            }
        }
    if (!x.h) return x.why = "there is no English dictionary (en_US, en_GB or en) for Hunspell on " + machine_name({}), false;
    if (FILE* f = std::fopen(words_file().c_str(), "rb")) {  // (the words added before)
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            std::string w(line);
            while (!w.empty() && (w.back() == '\n' || w.back() == '\r')) w.pop_back();
            if (!w.empty()) Hunspell_add(x.h, w.c_str());
        }
        std::fclose(f);
    }
    return true;
}

}  // namespace

bool spell_ready() {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    return open_it(x);
}

std::string spell_missing() {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    return x.why;
}

bool spell_ok(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    return !open_it(x) || Hunspell_spell(x.h, std::string(word).c_str()) != 0;
}

std::vector<std::string> spell_suggest(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    std::vector<std::string> out;
    if (!open_it(x)) return out;
    char** list = nullptr;
    const int n = Hunspell_suggest(x.h, &list, std::string(word).c_str());
    for (int i = 0; i < n && i < 12; ++i) out.emplace_back(list[i]);
    if (list) Hunspell_free_list(x.h, &list, n);
    return out;
}

void spell_learn(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    if (!open_it(x)) return;
    const std::string w(word);
    Hunspell_add(x.h, w.c_str());
    if (FILE* f = std::fopen(words_file().c_str(), "ab")) {
        std::fprintf(f, "%s\n", w.c_str());
        std::fclose(f);
    }
}

#elif defined(__APPLE__)

extern "C" {
int blit_spell_ready(void);
int blit_spell_ok(const char* s, size_t n);
int blit_spell_suggest(const char* s, size_t n, char* out, size_t room);
void blit_spell_learn(const char* s, size_t n);
}

bool spell_ready() {
    static const bool ready = blit_spell_ready() != 0;
    return ready;
}
std::string spell_missing() { return spell_ready() ? std::string() : "the system's spell checker has no English on this Mac"; }
bool spell_ok(std::string_view word) { return blit_spell_ok(word.data(), word.size()) != 0; }
std::vector<std::string> spell_suggest(std::string_view word) {
    char buf[2048];
    const int n = blit_spell_suggest(word.data(), word.size(), buf, sizeof buf);
    std::vector<std::string> out;
    for (int i = 0, at = 0; i < n; ++i) {
        out.emplace_back(buf + at);
        at += static_cast<int>(out.back().size()) + 1;
    }
    return out;
}
void spell_learn(std::string_view word) { blit_spell_learn(word.data(), word.size()); }

#else

bool spell_ready() { return false; }
std::string spell_missing() { return "there is no spell checker blit can use here"; }
bool spell_ok(std::string_view) { return true; }
std::vector<std::string> spell_suggest(std::string_view) { return {}; }
void spell_learn(std::string_view) {}

#endif

bool spell_technical(std::string_view word) {
    static const std::unordered_set<std::string_view> kWords = {
        // C, C++ and systems
        "malloc", "calloc", "realloc", "struct", "structs", "enum", "enums", "typedef", "typedefs", "constexpr", "consteval", "noexcept", "nullptr", "sizeof",
        "alignof", "decltype", "const", "inline", "inlined", "namespace", "namespaces", "lambda", "lambdas", "ptr", "ptrs", "args", "argv", "argc", "kwargs",
        "stdin", "stdout", "stderr", "printf", "sprintf", "snprintf", "fprintf", "scanf", "strcpy", "strlen", "memcpy", "memset", "memmove", "mmap", "munmap",
        "mutex", "mutexes", "async", "await", "coroutine", "coroutines", "iterator", "iterators", "iter", "init", "inits", "deinit", "dtor", "ctor", "ctors",
        "dtors", "vtable", "rvalue", "lvalue", "rvalues", "lvalues", "accessor", "accessors", "getter", "getters", "setter", "setters", "bool", "bools",
        "int", "ints", "uint", "float", "floats", "src", "dst", "tmp", "buf", "bufs", "len", "addr", "addrs", "idx", "num", "nums", "func", "funcs", "param",
        "params", "config", "configs", "repo", "repos", "dir", "dirs", "env", "envs", "util", "utils", "impl", "impls", "deps", "lib", "libs", "libc", "glibc",
        "newlib", "toolchain", "toolchains", "linker", "linkers", "cmake", "makefile", "makefiles", "ninja", "clangd", "gdb", "lldb", "valgrind", "sanitizer",
        "sanitizers", "segfault", "segfaults", "syscall", "syscalls", "errno", "endian", "endianness", "dereference", "dereferenced", "dereferencing",
        "refactor", "refactored", "refactoring", "backend", "backends", "frontend", "frontends", "runtime", "runtimes", "codegen", "multithreaded", "threadpool",
        "allocator", "allocators", "deallocate", "deallocated", "deallocation", "unaligned", "bitfield", "bitfields", "bitmask", "bitmasks", "hashmap",
        "hashtable", "dict", "dicts", "tuple", "tuples", "json", "yaml", "toml", "regex", "regexes", "utf", "ascii", "unicode", "http", "https", "url", "urls",
        "uri", "uris", "api", "apis", "cli", "gui", "ui", "ux", "ok", "todo", "fixme", "xxx", "eof", "nul", "nullable", "boolean", "booleans", "bitwise",
        "unsigned", "signedness", "overflowed", "underflow", "underflows", "subnormal", "denormal", "simd", "avx", "sse", "neon", "opcode", "opcodes",
        "mnemonic", "mnemonics", "prologue", "epilogue", "callee", "callees", "inlining", "memoize", "memoized", "precompute", "precomputed", "lookup",
        "lookups", "pointee", "pointees", "aliasing", "struct's", "enum's",
        // Python and data
        "numpy", "scipy", "pandas", "matplotlib", "pytest", "dtype", "dtypes", "ndarray", "ndarrays", "docstring", "docstrings", "stdlib", "venv", "virtualenv",
        "pyproject", "setuptools", "pybind", "ctypes", "cython", "jupyter", "csv", "tsv", "parquet", "hdf", "dataframe", "dataframes", "matlab", "simulink",
        // Hardware, HDL, embedded
        "verilog", "systemverilog", "vhdl", "testbench", "testbenches", "posedge", "negedge", "clk", "rst", "fsm", "fsms", "alu", "fifo", "fifos", "sram",
        "dram", "bram", "lut", "luts", "dsp", "dsps", "fpga", "fpgas", "asic", "asics", "rtl", "synth", "netlist", "netlists", "bitstream", "bitstreams",
        "uart", "uarts", "spi", "gpio", "gpios", "dma", "irq", "irqs", "isr", "isrs", "nvic", "rtos", "mcu", "mcus", "soc", "socs", "baud", "debounce",
        "debounced", "debouncing", "mux", "muxes", "demux", "flops", "flipflop", "latched", "combinational", "combinatorial", "synthesizable", "synthesizes",
        "vivado", "veryl", "amaranth", "scala", "sbt", "verilator", "iverilog", "yosys", "nextpnr", "xdc", "pll", "plls", "mmcm", "ila", "jtag", "swd", "dfu", "stm", "esp", "idf", "freertos",
        "firmware", "bootloader", "bootloaders", "flashed", "flashing", "periph", "peripherals", "systick", "hal", "cmsis", "eeprom", "ecc", "crc", "crcs",
        // GPUs
        "gpu", "gpus", "cpu", "cpus", "hip", "rocm", "cuda", "opencl", "vulkan", "metal", "wavefront", "wavefronts", "warp", "warps", "vgpr", "vgprs", "sgpr",
        "sgprs", "lds", "hbm", "vram", "kernels", "threadblock", "threadblocks", "occupancy", "hipify", "rocprof", "rocgdb", "shader", "shaders", "texel",
        "texels", "rasterize", "rasterizer", "framebuffer", "framebuffers", "swapchain", "dispatch", "dispatches", "dispatched", "subgroup", "subgroups",
        "coalesced", "uncoalesced", "coalescing", "workgroup", "workgroups", "covergroup", "covergroups", "coverpoint", "coverpoints", "loopback", "loopbacks",
    };
    std::string low(word);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (kWords.contains(low)) return true;
    if (low.size() > 3 && low.back() == 's' && kWords.contains(std::string_view(low).substr(0, low.size() - 1))) return true;  // (a plural)
    return false;
}

bool spell_british(std::string_view word) {
    // (Each British ending, and the American one the dictionary has.)
    static constexpr std::pair<std::string_view, std::string_view> kEnds[] = {
        {"isation", "ization"}, {"isations", "izations"}, {"ising", "izing"}, {"ised", "ized"}, {"ise", "ize"}, {"ises", "izes"}, {"yse", "yze"},
        {"ysed", "yzed"}, {"ysing", "yzing"}, {"our", "or"}, {"ours", "ors"}, {"oured", "ored"}, {"ouring", "oring"}, {"ourite", "orite"}, {"tre", "ter"},
        {"tres", "ters"}, {"ogue", "og"}, {"ogues", "ogs"}, {"lled", "led"}, {"lling", "ling"}, {"ence", "ense"}, {"ae", "e"}};
    const std::string w(word);
    for (const auto& [gb, us] : kEnds) {
        if (w.size() <= gb.size() + 1 || !w.ends_with(gb)) continue;
        if (spell_ok(w.substr(0, w.size() - gb.size()) + std::string(us))) return true;
    }
    // ("behaviour" in the middle: "behaviours", "colourful", "favourite".)
    if (const size_t our = w.find("our"); our != std::string::npos && our > 2 && our + 3 < w.size())
        if (spell_ok(w.substr(0, our) + "or" + w.substr(our + 3))) return true;
    return false;
}

}  // namespace blit
