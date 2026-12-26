#include "softproj.hpp"
#include "amdtools.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>
#include <map>
#include <set>

#include "entities.hpp"
#include "fnv.hpp"
#include "history.hpp"
#include "json.hpp"
#include "memmap.hpp"
#include "psinit.hpp"
#include "softcore.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 k4G = 1ull << 32;

std::string put_in(std::string text, std::string_view what, std::string_view with) {
    for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += with.size()) text.replace(at, what.size(), with);
    return text;
}

bool has_word(std::string_view list, std::string_view w) {
    for (size_t at = 0; at < list.size();) {
        const size_t end = std::min(list.find(' ', at), list.size());
        if (list.substr(at, end - at) == w) return true;
        at = end + 1;
    }
    return false;
}
std::vector<std::string_view> split(std::string_view list) { return str_words(list, " "); }

std::string quoted(std::string_view s) {
    std::string out;
    json::quote(out, s);
    return out;
}

std::string address(u64 v) { return std::format("0x{:08x}{}", v, v >= k4G ? "ull" : "u"); }

// ---------------------------------------------------------------- platform.h

// "0x0001", "16", "8.000": a whole number, as C has it ("": it is not one).
std::string whole(const std::string& v) {
    if (v.empty()) return {};
    char* end = nullptr;
    const u64 n = std::strtoull(v.c_str(), &end, 0);
    if (*end == '.' && std::string_view(end + 1).find_first_not_of('0') == std::string_view::npos) end += std::string_view(end).size();
    if (*end || !std::isdigit(static_cast<unsigned char>(v[0]))) return {};
    return v.starts_with("0x") || v.starts_with("0X") ? address(n) : n >= k4G ? std::to_string(n) + "ull" : n > 0x7fffffff ? std::to_string(n) + "u" : std::to_string(n);
}

std::string platform_h(const Handoff& h, const HandoffCore& c, const SoftCore& k, std::string_view from) {
    std::string out = std::format("#ifndef PLATFORM_H\n#define PLATFORM_H\n/* The hardware as {} in {} has it. blit wrote this from {},\n   and writes it again for a new one. */\n\n", c.name,
                                  h.design.empty() ? "the design" : h.design, from);
    std::set<std::string> had;
    const auto define = [&](const std::string& name, const std::string& value) {
        if (had.insert(name).second) out += "#define " + name + " " + value + "\n";
    };
    define("CPU_NAME", quoted(k.label));
    define("CPU_HZ", std::to_string(c.hz ? c.hz : 100'000'000) + "u" + (c.hz ? "" : " /* (the handoff does not say: a guess) */"));
    out += "\n/* Memories */\n";
    for (const HandoffMemory& m : c.memories) {
        define(soft_macro(m.name) + "_BASE", address(m.base));
        define(soft_macro(m.name) + "_SIZE", address(m.size));
    }
    for (const HandoffPeripheral& p : c.peripherals) {
        const std::string n = soft_macro(p.name);
        out += "\n/* " + p.name + (p.type.empty() || p.type == p.name ? "" : ": " + p.type) + (p.version.empty() ? "" : " " + p.version) + " */\n";
        define(n + "_BASE", address(p.base));
        if (p.size) define(n + "_SIZE", address(p.size));
        if (p.hz) define(n + "_HZ", std::to_string(p.hz) + "u");
        if (p.irq >= 0) define(n + "_IRQ", std::to_string(p.irq));
        for (const auto& [name, value] : p.params) {
            if (!name.starts_with("C_") || name.ends_with("ADDR") || name.find("_AXI_") != std::string::npos) continue;
            if (const std::string v = whole(value); !v.empty()) define(n + "_" + soft_macro(name.substr(2)), v);
        }
        for (const SvdRegister& r : p.registers) {
            const std::string reg = n + "_" + soft_macro(r.name);
            define(reg + "_ADDR", address(r.address));
            for (const SvdField& f : r.fields) {
                if (f.width >= r.size) continue;  // (the whole register)
                const u64 mask = f.mask();
                define(reg + "_" + soft_macro(f.name) + "_MASK", address(mask));
                define(reg + "_" + soft_macro(f.name) + "_LSB", std::to_string(f.lsb));
            }
        }
    }
    return out + "\n#endif\n";
}

// ---------------------------------------------------------------- the board's calls over the drivers

struct Wired {
    const SoftDriver* driver = nullptr;
    const HandoffPeripheral* p = nullptr;  // (null: the processor's own)
};

int rather(const SoftDriver& d, const HandoffPeripheral& p) {
    std::string all = p.name;
    for (const auto& [k, v] : p.params)
        if (k.find("BOARD_INTERFACE") != std::string::npos) all += " " + v;
    for (char& ch : all) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return std::ranges::any_of(split(d.rather), [&](std::string_view w) { return all.find(w) != std::string::npos; }) ? 1 : 0;
}

Wired wired(SoftRole role, const HandoffCore& c, const SoftCore& k) {
    Wired best;
    int score = -1;
    for (const SoftDriver& d : soft_drivers()) {
        if (d.role != role) continue;
        if (d.types.empty()) {
            if (score < 0 && has_word(k.own, d.file)) return {&d, nullptr};
            continue;
        }
        for (const HandoffPeripheral& p : c.peripherals) {
            if (!has_word(d.types, p.type) || (d.fits && !d.fits(p))) continue;
            // (The first row that fits, unless a later one is the kind that is rather had.)
            if (const int s = rather(d, p); s > score) best = {&d, &p}, score = s;
        }
        if (score >= 0 && d.rather.empty()) break;
    }
    return best;
}

std::string call(std::string_view text, const Wired& w, const HandoffCore& c) {
    std::string out = put_in(std::string(text), "${N}", w.p ? soft_macro(w.p->name) : "");
    for (size_t at; (at = out.find("${")) != std::string::npos;) {
        const size_t end = out.find('}', at);
        const std::string type = out.substr(at + 2, end - at - 2);
        const auto it = std::ranges::find(c.peripherals, type, &HandoffPeripheral::type);
        out.replace(at, end + 1 - at, it == c.peripherals.end() ? "0" : soft_macro(it->name));
    }
    return out;
}

// wiring.h, the drivers it takes (their files), and what its calls are over.
std::string wiring_h(const HandoffCore& c, const SoftCore& k, std::set<std::string>* files, std::vector<const HandoffPeripheral*>* over, std::vector<std::string>* notes) {
    std::string defines, start, includes;
    const auto take = [&](SoftRole role) {
        const Wired w = wired(role, c, k);
        if (!w.driver) return w;
        if (!w.driver->file.empty() && files->insert(std::string(w.driver->file)).second) includes += "#include \"drivers/" + std::string(w.driver->file) + ".h\"\n";
        if (!w.driver->start.empty()) start += " \\\n        " + call(w.driver->start, w, c) + ";";
        if (w.p) over->push_back(w.p);
        defines += "\n/* " + (w.p ? w.p->name : std::string("the processor's own")) + " */\n";
        return w;
    };
    // (The interrupts first: none is let in while the rest is set up.)
    if (const Wired w = take(SoftRole::kIrq); w.driver)
        defines += "#define WIRING_IRQ_ON(n) " + call(w.driver->a, w, c) + "\n#define WIRING_IRQ(call) " + call(w.driver->b, w, c) + "\n#define WIRING_IRQS " + std::to_string(w.driver->n) + "\n";
    if (const Wired w = take(SoftRole::kConsole); w.driver) defines += "#define WIRING_PUTC(c) " + call(w.driver->a, w, c) + "\n#define WIRING_GETC() " + call(w.driver->b, w, c) + "\n";
    else notes->emplace_back("The design has no UART blit has a driver for: print() has nowhere to go until you write console_putc()");
    if (const Wired w = take(SoftRole::kClock); w.driver)
        defines += "#define WIRING_CLOCK() " + call(w.driver->a, w, c) + "\n#define WIRING_CLOCK_HZ " + call(w.driver->b, w, c) + "\n#define WIRING_CLOCK_BITS " + std::to_string(w.driver->n) + "\n";
    else notes->emplace_back("The design has no timer blit has a driver for: millis() and delay_ms() only guess (add an AXI Timer)");
    if (const Wired w = take(SoftRole::kOut); w.driver) defines += "#define WIRING_OUT(bits) " + call(w.driver->a, w, c) + "\n";
    if (const Wired w = take(SoftRole::kIn); w.driver) defines += "#define WIRING_IN() " + call(w.driver->a, w, c) + "\n";
    return "#ifndef WIRING_H\n#define WIRING_H\n/* What board.c's calls are in this design. */\n#include \"board.h\"\n" + includes + defines + "\n#define WIRING_START() \\\n    do {" + start +
           " \\\n    } while (0)\n\n/* What the numbers board_trap() is given are. */\n#define WIRING_FAULTS " + std::string(k.faults) + "\n\n#endif\n";
}

// ---------------------------------------------------------------- the memory map

// The memory the program goes into: the largest it can write, in the first 4 GB.
const HandoffMemory* program_memory(const HandoffCore& c) {
    const HandoffMemory* best = nullptr;
    for (const HandoffMemory& m : c.memories)
        if (m.writable && m.base < k4G && (!best || m.size > best->size)) best = &m;
    return best;
}

std::string region_line(const HandoffMemory& m) { return "region " + soft_macro(m.name) + (m.writable ? " rwx" : " rx") + " at " + mem_hex(m.base) + " size " + mem_size(m.size); }
std::string device_line(const HandoffPeripheral& p) { return "device " + soft_macro(p.name) + " at " + mem_hex(p.base) + " size " + mem_size(p.size); }

std::string memory_map(const Handoff& h, const HandoffCore& c, const SoftCore& k, const HandoffMemory& in) {
    const std::string r = soft_macro(in.name);
    std::string title = h.design.empty() ? c.name : h.design;
    std::erase(title, '"');
    std::string out = "# Yours: a new handoff changes only the regions and devices the hardware\n# changed. hw/soc.ld is written from this.\nmemmap \"" + title + "\"\ntarget " + std::string(k.target) +
                      "\nlinker hw/soc.ld\nheader hw/memory.h\n\n";
    for (const HandoffMemory& m : c.memories) out += region_line(m) + "\n";
    for (const HandoffPeripheral& p : c.peripherals)
        if (p.size) out += device_line(p) + "\n";
    u64 stack = 8192;
    while (stack > in.size / 8 && stack > 512) stack /= 2;
    out += "\nscript ENTRY(_start)\nstack_size = " + mem_size(stack) + "\n\n";
    if (!k.vectors.empty()) {
        const auto at = std::ranges::find_if(c.memories, [&](const HandoffMemory& m) { return m.base <= k.vectors_at && k.vectors_at < m.base + m.size; });
        out += "section " + std::string(k.vectors) + " in " + (at == c.memories.end() ? r : soft_macro(at->name)) + " at " + mem_hex(k.vectors_at) + " keep\n";
    }
    out += "section .init in " + r + " keep\n";
    for (const char* s : {".text", ".rodata", ".init_array", ".data", ".bss"}) out += std::string("section ") + s + " in " + r + "\n";
    return out + "section .stack in " + r + " at ORIGIN(" + r + ") + LENGTH(" + r + ") - stack_size size stack_size\n";
}

void map_files(const std::string& map, std::vector<SoftFile>* out) {
    const MemMap m = memmap_parse(map);
    out->push_back({m.linker.empty() ? "hw/soc.ld" : m.linker, memmap_ld(m, std::string(kSoftMap)), SoftFile::kMade});
    if (!m.header.empty()) out->push_back({m.header, memmap_header(m, std::string(kSoftMap), m.header.substr(m.header.rfind('/') + 1)), SoftFile::kMade});
}

// ---------------------------------------------------------------- the rest of hw

std::string hw_mk(const HandoffCore& c, const SoftCore& k, const HandoffMemory& in) {
    const std::string flags = k.flags(c);
    const std::string triple = put_in(std::string(k.compiler.triple), "${XLEN}", flags.find("rv64") != std::string::npos ? "64" : "32");
    const std::vector<std::string_view> gccs = split(k.compiler.prefixes);
    std::string out = std::string("# What ") + c.name + " (" + std::string(k.label) + ") is built with. blit writes this from the hardware handoff.\n"
                      "HW_MK := hw/hw.mk\nHW_LD := hw/soc.ld\nHW_SRC := hw/start.S hw/board.c\n"
                      "HW_FLAGS := " + flags + " -ffreestanding\nHW_LDFLAGS := -nostdlib -static -Wl,--build-id=none\nHW_LIBS :=\n\n"
                      "# The compiler: the first there is of these. make CROSS=... names another GCC's prefix";
    out += triple.empty() ? ".\n" : ",\n# and make COMPILER=clang takes clang with lld.\n";
    out += "ifndef CROSS\nCROSS := $(firstword $(foreach p," + std::string(k.compiler.prefixes) + ",$(if $(shell command -v $(p)gcc 2>/dev/null),$(p))))\nendif\n";
    // (AMD's own GCC for its processors comes with Vitis, on no PATH.)
    if (std::ranges::any_of(amd_bins(), [&](std::string_view bin) { return bin.starts_with(gccs.front() == "mb-" ? "gnu/microblaze" : gccs.front() == "riscv64-unknown-elf-" ? "gnu/riscv" : "-"); })) {
        std::string find;
        for (const char ch : amd_function()) find += ch == '$' ? "$$" : std::string(1, ch);
        out += "ifeq ($(CROSS),)\nCROSS := $(patsubst %gcc,%,$(shell " + find + "amd " + std::string(gccs.front()) + "gcc))\nendif\n";
    }
    if (!triple.empty()) out += "ifeq ($(COMPILER)$(CROSS),)\nCOMPILER := $(if $(shell command -v clang 2>/dev/null),clang)\nendif\n";
    out += "ifeq ($(COMPILER),clang)\n";
    if (triple.empty())
        out += "$(error clang has no " + std::string(k.label) + ")\n";
    else
        out += "CC := clang --target=" + triple + "\nOBJCOPY := llvm-objcopy\nSIZE := llvm-size\nHW_LDFLAGS += -fuse-ld=lld\nHW_SRC += hw/compiler.c\n";
    out += "else ifneq ($(CROSS),)\nCC := $(CROSS)gcc\nOBJCOPY := $(CROSS)objcopy\nSIZE := $(CROSS)size\nHW_LIBS += -lgcc\n"
           "HW_LDFLAGS += -no-pie $(if $(shell $(CROSS)ld --help 2>/dev/null | grep warn-rwx),-Wl$(comma)--no-warn-rwx-segments)\nelse\n"
           "CC = $(error No compiler for a " + std::string(k.label) + " here: install " + std::string(gccs.front()) + "gcc" + (triple.empty() ? "" : ", or clang with lld") + ")\nendif\n";
    out = put_in(std::move(out), "HW_LIBS :=\n\n", "HW_LIBS :=\ncomma := ,\n\n");
    if (c.type.starts_with("litex_"))
        out += "\n# The program sent to LiteX's BIOS over the serial port, with no debugger:\n# make load PORT=/dev/ttyUSB1, then reset the board.\nHW_ALL := $(BUILD)/$(NAME).bin\nload: $(BUILD)/$(NAME).bin\n"
               "\tlitex_term --kernel $< --kernel-adr " + mem_hex(in.base) + " $(PORT)\n.PHONY: load\n";
    return out;
}

// The registers the handoff describes, for the Peripherals view.
std::string soc_svd(const Handoff& h, const HandoffCore& c) {
    std::string out;
    for (const HandoffPeripheral& p : c.peripherals) {
        if (p.registers.empty()) continue;
        out += std::format("    <peripheral>\n      <name>{}</name>\n      <description>{}</description>\n      <baseAddress>0x{:x}</baseAddress>\n      <registers>\n", soft_macro(p.name), entities_written(p.type), p.base);
        for (const SvdRegister& r : p.registers) {
            out += std::format("        <register>\n          <name>{}</name>\n          <description>{}</description>\n          <addressOffset>0x{:x}</addressOffset>\n          <size>{}</size>\n", soft_macro(r.name),
                               entities_written(r.description), r.address - p.base, r.size);
            if (!r.access.empty()) out += "          <access>" + entities_written(r.access) + "</access>\n";
            if (r.read_clears) out += "          <readAction>clear</readAction>\n";
            if (!r.fields.empty()) out += "          <fields>\n";
            for (const SvdField& f : r.fields) {
                out += std::format("            <field><name>{}</name><description>{}</description><bitOffset>{}</bitOffset><bitWidth>{}</bitWidth>", soft_macro(f.name), entities_written(f.description), f.lsb, f.width);
                if (!f.access.empty()) out += "<access>" + entities_written(f.access) + "</access>";
                if (!f.modified.empty()) out += "<modifiedWriteValues>" + entities_written(f.modified) + "</modifiedWriteValues>";
                out += "</field>\n";
            }
            if (!r.fields.empty()) out += "          </fields>\n";
            out += "        </register>\n";
        }
        out += "      </registers>\n    </peripheral>\n";
    }
    if (out.empty()) return {};
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<device schemaVersion=\"1.3\">\n  <name>" + entities_written(h.design.empty() ? c.name : h.design) + "</name>\n  <addressUnitBits>8</addressUnitBits>\n  <width>32</width>\n  <peripherals>\n" + out +
           "  </peripherals>\n</device>\n";
}

std::string manifest(const Handoff& h, const HandoffCore& c, const SoftAsk& ask, const std::vector<SoftFile>& files) {
    std::string out = "{\n  \"note\": \"What blit made hw from: it is how a new handoff knows what changed.\",\n  \"source\": " + quoted(ask.source) + ",\n  \"kind\": " + quoted(h.kind) + ",\n  \"name\": " + quoted(ask.name) +
                      ",\n  \"folder\": " + quoted(ask.folder) + ",\n  \"core\": " + quoted(c.name) + ",\n  \"memories\": [";
    const auto list = [&](const auto& all, auto line) {
        bool first = true;
        for (const auto& x : all) {
            const std::string s = line(x);
            if (s.empty()) continue;
            out += (first ? "\n    " : ",\n    ") + s, first = false;
        }
        out += "\n  ]";
    };
    list(c.memories, [](const HandoffMemory& m) { return "{ \"name\": " + quoted(m.name) + ", \"line\": " + quoted(region_line(m)) + " }"; });
    out += ",\n  \"peripherals\": [";
    list(c.peripherals, [](const HandoffPeripheral& p) {
        return "{ \"name\": " + quoted(p.name) + ", \"type\": " + quoted(p.type) + ", \"base\": " + quoted(mem_hex(p.base)) + ", \"irq\": " + std::to_string(p.irq) + (p.size ? ", \"line\": " + quoted(device_line(p)) : "") + " }";
    });
    out += ",\n  \"files\": [";
    list(files, [](const SoftFile& f) { return f.owner != SoftFile::kBlits ? std::string() : std::format("{{ \"path\": {}, \"hash\": \"{:016x}\" }}", quoted(f.path), fnv1a(f.text, kFnvShortStart)); });
    return out + "\n}\n";
}

std::string board_json(const HandoffCore& c, const SoftCore& k, const HandoffMemory& in, const SoftAsk& ask, const SoftReach& r, const SoftProject& p) {
    const std::string at = ask.folder.empty() ? std::string() : ask.folder + "/";
    std::string out = "{ \"elf\": " + quoted(at + "build/" + ask.name + ".elf");
    if (p.file("hw/soc.svd")) out += ",\n      \"svd\": " + quoted(at + "hw/soc.svd");
    const std::string own = r.target.starts_with("hw/") ? at + std::string(r.target) : std::string(r.target);
    const bool openocd = r.preset == "openocd";
    if (!r.fpga.empty()) {
        if (!p.bitstream.empty()) out += ",\n      \"bitstream\": " + quoted(at + p.bitstream);
        out += ",\n      \"flash\": { \"tool\": " + quoted(r.fpga);
        if (r.fpga == "xsdb") out += ", \"script\": " + quoted(at + "hw/program.tcl");
        if (r.fpga == "openfpgaloader") {
            out += ask.board.empty() ? ", \"cable\": \"digilent\"" : ", \"board\": " + quoted(ask.board);
        }
        if (openocd) out += ", \"interface\": " + quoted(at + "cable.cfg") + ", \"target\": " + quoted(own);
        out += " }";
    }
    out += ",\n      \"debug\": { \"preset\": " + quoted(r.preset);
    if (r.preset == "qemu") out += ", \"machine\": " + quoted(r.target) + ", \"memory\": " + quoted(std::to_string((in.base + in.size + 0xfffff) >> 20) + "M");
    else out += ", \"load\": true";
    // (Its 64-bit RISC-V and MicroBlaze are the port after.)
    if (r.preset == "hw_server" && k.gdb_port) out += ", \"port\": " + std::to_string(k.gdb_port + (k.flags(c).find("rv64") != std::string::npos ? 1 : 0));
    if (r.setup) out += ", \"init\": " + quoted(at + "hw/setup.gdb");
    return out + " } }";
}

}  // namespace

std::string soft_macro(std::string_view name) {
    std::string out;
    for (const char ch : name) out += std::isalnum(static_cast<unsigned char>(ch)) ? static_cast<char>(std::toupper(static_cast<unsigned char>(ch))) : '_';
    if (!out.empty() && std::isdigit(static_cast<unsigned char>(out[0]))) out.insert(0, "_");
    return out;
}

const SoftFile* SoftProject::file(std::string_view path) const {
    const auto it = std::ranges::find(files, path, &SoftFile::path);
    return it == files.end() ? nullptr : &*it;
}

bool softproj_make(const Handoff& h, const SoftAsk& ask, SoftProject* out, std::string* why) {
    *out = {};
    const HandoffCore* c = nullptr;
    std::string names;
    for (const HandoffCore& x : h.cores) {
        names += (names.empty() ? "" : ", ") + x.name + " (" + x.type + ")";
        if (!c && (ask.core.empty() ? soft_core(x.type) != nullptr : x.name == ask.core)) c = &x;
    }
    if (h.cores.empty()) return *why = "the design has no processor", false;
    if (!c) return *why = (ask.core.empty() ? std::string("blit has no code for its processor: ") : "the design has no processor " + ask.core + ": it has ") + names, false;
    const SoftCore* k = soft_core(c->type);
    if (!k) return *why = "blit has no code for its processor: " + c->name + " (" + c->type + ")", false;
    const HandoffMemory* in = program_memory(*c);
    if (!in) return *why = c->name + " reaches no memory a program can be in", false;

    out->name = ask.name, out->core = c->name, out->notes = h.notes;
    std::vector<SoftFile>& files = out->files;
    const auto add = [&](std::string path, std::string text, SoftFile::Owner owner = SoftFile::kBlits) { files.push_back({std::move(path), std::move(text), owner}); };
    const std::string source = ask.source.substr(ask.source.rfind('/') + 1);

    add("src/main.c", put_in(std::string(soft_source("main.c")), "${NAME}", ask.name), SoftFile::kYours);
    add("Makefile", put_in(std::string(soft_source("Makefile")), "${NAME}", ask.name), SoftFile::kYours);
    add(".gitignore", "build/\n", SoftFile::kYours);
    const std::string map = memory_map(h, *c, *k, *in);
    add(std::string(kSoftMap), map, SoftFile::kMap);
    map_files(map, &files);

    std::set<std::string> drivers;
    std::vector<const HandoffPeripheral*> over;
    add("hw/platform.h", platform_h(h, *c, *k, source));
    add("hw/wiring.h", wiring_h(*c, *k, &drivers, &over, &out->notes));
    add("hw/board.h", std::string(soft_source("board.h")));
    add("hw/board.c", std::string(soft_source("board.c")));
    add("hw/start.S", std::string(soft_source("start/" + std::string(k->start))));
    if (!k->compiler.triple.empty()) add("hw/compiler.c", std::string(soft_source("compiler.c")));
    add("hw/hw.mk", hw_mk(*c, *k, *in));
    // (The drivers of the other peripherals too: a second timer is the program's to use.)
    for (const SoftDriver& d : soft_drivers())
        if (!d.file.empty() && std::ranges::any_of(c->peripherals, [&](const HandoffPeripheral& p) { return has_word(d.types, p.type); })) drivers.insert(std::string(d.file));
    for (const std::string& d : drivers) add("hw/drivers/" + d + ".h", std::string(soft_source("drivers/" + d + ".h")));
    if (std::string svd = soc_svd(h, *c); !svd.empty()) add("hw/soc.svd", std::move(svd));

    if (const HandoffFile* bit = h.file(HandoffFile::kBitstream)) out->bitstream = "hw/design" + bit->name.substr(std::min(bit->name.rfind('.'), bit->name.size()));
    const HandoffFile* setup = h.file(HandoffFile::kSetup);
    std::string gdb;
    for (const SoftReach& r : k->reach) {
        if (!r.only.empty() && !std::ranges::all_of(over, [&](const HandoffPeripheral* p) { return std::ranges::any_of(split(r.only), [&](std::string_view s) { return p->type.starts_with(s); }); })) continue;
        if (r.setup) {
            if (!setup) {
                out->notes.push_back("The handoff has no ps7_init.tcl: " + std::string(r.label) + " could not set the processor up, so it has no run configuration");
                continue;
            }
            std::string bad;
            if (!psinit_gdb(setup->bytes, &gdb, &bad)) {
                out->notes.push_back(std::string(r.label) + " has no run configuration: " + bad);
                continue;
            }
            add("hw/setup.gdb", gdb);
        }
        if (r.fpga == "xsdb" && !out->file("hw/program.tcl")) {
            add("hw/program.tcl", std::string(soft_source("program.tcl")));
            if (setup) add("hw/" + setup->name, setup->bytes);
        }
        if (r.preset == "openocd") add("cable.cfg", std::string(soft_source("cable.cfg")), SoftFile::kYours);
        if (r.target == "hw/openocd.cfg") add("hw/openocd.cfg", std::string(soft_source("openocd.cfg")));
        const std::string name = ask.name + " (" + std::string(r.label) + ")";
        out->configs.emplace_back(name, "{ \"name\": " + quoted(name) + ", \"program\": " + quoted((ask.folder.empty() ? "" : ask.folder + "/") + "build/" + ask.name + ".elf") + ", \"build\": " + quoted("Build " + ask.name) +
                                            ",\n    \"board\": " + board_json(*c, *k, *in, ask, r, *out) + " }");
    }
    const std::string cwd = ask.folder.empty() ? std::string() : ", \"cwd\": " + quoted(ask.folder);
    for (const auto& [label, command] : {std::pair<std::string, std::string>{"Build " + ask.name, "make"}, {"Clean " + ask.name, "make clean"}})
        out->tasks.emplace_back(label, "{ \"label\": " + quoted(label) + ", \"command\": " + quoted(command) + cwd + " }");
    add(std::string(kSoftManifest), manifest(h, *c, ask, files));
    return true;
}

bool softproj_ask(std::string_view text, SoftAsk* out) {
    json::Doc d;
    if (!d.parse(std::string(text))) return false;
    const json::Value r = d.root();
    out->name = r["name"].str(), out->folder = r["folder"].str(), out->source = r["source"].str(), out->core = r["core"].str();
    return !out->name.empty() && !out->source.empty();
}

// ---------------------------------------------------------------- a newer handoff

namespace {

// The names a header #defines.
std::set<std::string> defines(std::string_view text) {
    std::set<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (!line.starts_with("#define ")) continue;
        line.remove_prefix(8);
        out.emplace(line.substr(0, line.find_first_of(" (")));
    }
    return out;
}

// The user's map with each region and device the hardware moved, added or
// took away changed: `was` and `now` are the handoffs' lines for them, by name.
std::string map_update(std::string text, const std::map<std::string, std::string>& was, const std::map<std::string, std::string>& now, SoftUpdate* out) {
    const auto item_of = [](const std::string& line) {
        const MemMap m = memmap_parse(line);
        return m.items.empty() ? MemItem{} : m.items[0];
    };
    const auto change = [&](int item, const std::string& line, int after) {
        const MemMap m = memmap_parse(text);
        TextChange t;
        std::string why;
        if (item >= 0 ? memmap_change(text, m, item, line, &t, &why) : memmap_add(text, m, after, line, &t, &why)) text.replace(t.at, t.to - t.at, t.with);
        else out->notes.push_back(std::string(kSoftMap) + ": " + line + ": " + why);
    };
    const auto find = [&](const std::string& name) {
        const MemMap m = memmap_parse(text);
        for (size_t k = 0; k < m.items.size(); ++k)
            if ((m.items[k].kind == MemItem::kRegion || m.items[k].kind == MemItem::kDevice) && m.items[k].name == name) return std::pair{static_cast<int>(k), m.items[k]};
        return std::pair{-1, MemItem{}};
    };
    for (const auto& [name, line] : now) {
        const auto old = was.find(name);
        if (old != was.end() && old->second == line) continue;
        const auto [at, item] = find(name);
        if (at < 0) {
            if (old == was.end()) change(-1, line, -1);  // (else the user took it out)
            continue;
        }
        const MemItem before = item_of(old == was.end() ? line : old->second), after = item_of(line);
        if (item.at.v != before.at.v || item.size.v != before.size.v) {
            if (item.at.v != after.at.v || item.size.v != after.size.v)
                out->notes.push_back(std::format("{}: {} is as you changed it ({}, {}), and the hardware now has {}, {}", kSoftMap, name, mem_hex(item.at.v), mem_words(item.size.v), mem_hex(after.at.v), mem_words(after.size.v)));
            continue;
        }
        MemItem with = item;
        with.at = after.at, with.size = after.size;
        std::string l = memmap_line(with);
        while (!l.empty() && l.back() == '\n') l.pop_back();
        change(at, l, -1);
    }
    for (const auto& [name, line] : was) {
        if (now.contains(name)) continue;
        const auto [at, item] = find(name);
        if (at < 0) continue;
        const MemMap m = memmap_parse(text);
        if (std::ranges::any_of(m.items, [&](const MemItem& it) { return it.kind == MemItem::kSection && (it.region == name || it.load == name); })) {
            out->notes.push_back(std::string(kSoftMap) + " still puts sections in " + name + ", which the hardware no longer has: give them another region, and take it out");
            continue;
        }
        change(at, "", -1);
    }
    return text;
}

}  // namespace

SoftUpdate softproj_update(const SoftProject& now, const std::function<bool(const std::string& path, std::string* text)>& read) {
    SoftUpdate u;
    std::string text;
    json::Doc old, next;
    if (read(std::string(kSoftManifest), &text)) (void)old.parse(std::move(text));
    (void)next.parse(now.file(kSoftManifest)->text);

    // What the hardware changed.
    using Lines = std::map<std::string, std::string>;
    struct Unit {
        std::string type, base;
        int irq = -1;
    };
    const auto lines = [](const json::Doc& d) {
        Lines out;
        for (const char* list : {"memories", "peripherals"})
            for (const json::Value x : d.root()[list])
                if (const std::string l(x["line"].str()); !l.empty()) out[soft_macro(x["name"].str())] = l;
        return out;
    };
    const auto units = [](const json::Doc& d) {
        std::map<std::string, Unit> out;
        for (const json::Value x : d.root()["peripherals"]) out[std::string(x["name"].str())] = {std::string(x["type"].str()), std::string(x["base"].str()), static_cast<int>(x["irq"].integer())};
        return out;
    };
    const auto memories = [](const json::Doc& d) {
        Lines out;
        for (const json::Value x : d.root()["memories"]) out[std::string(x["name"].str())] = std::string(x["line"].str());
        return out;
    };
    const std::map<std::string, Unit> had = units(old), has = units(next);
    for (const auto& [name, p] : has) {
        const auto it = had.find(name);
        if (it == had.end()) u.changes.push_back("new: " + name + " (" + p.type + ") at " + p.base);
        else if (it->second.type != p.type) u.changes.push_back(name + " is now " + p.type + " (it was " + it->second.type + ")");
        else if (it->second.base != p.base) u.changes.push_back(name + " moved from " + it->second.base + " to " + p.base);
        if (it != had.end() && it->second.irq != p.irq) u.changes.push_back(name + (p.irq < 0 ? " has no interrupt now" : "'s interrupt is now " + std::to_string(p.irq)));
    }
    for (const auto& [name, p] : had)
        if (!has.contains(name)) u.changes.push_back("gone: " + name + " (" + p.type + ")");
    const Lines memory_was = memories(old), memory_is = memories(next);
    for (const auto& [name, line] : memory_is) {
        const auto it = memory_was.find(name);
        const auto said = [](const std::string& l) { return l.substr(std::min(l.find(" at "), l.size())); };
        if (it == memory_was.end()) u.changes.push_back("new memory: " + name + said(line));
        else if (it->second != line) u.changes.push_back(name + " is now" + said(line));
    }
    for (const auto& [name, line] : memory_was)
        if (!memory_is.contains(name)) u.changes.push_back("memory gone: " + name);

    // The files.
    const auto hash_was = [&](std::string_view path) -> std::string {
        for (const json::Value f : old.root()["files"])
            if (f["path"].str() == path) return std::string(f["hash"].str());
        return {};
    };
    const auto hash = [](std::string_view s) { return std::format("{:016x}", fnv1a(s, kFnvShortStart)); };
    std::string map;
    for (const SoftFile& f : now.files) {
        std::string is;
        const bool there = read(f.path, &is);
        if (f.owner == SoftFile::kMade) continue;
        if (!there) {
            // (One of the user's that they took away stays away.)
            if (f.owner == SoftFile::kYours && old.root()["name"].exists()) continue;
            u.write.emplace_back(f.path, f.text);
            if (f.owner == SoftFile::kMap) map = f.text;
            continue;
        }
        if (f.owner == SoftFile::kYours) continue;
        if (f.owner == SoftFile::kMap) {
            map = map_update(is, lines(old), lines(next), &u);
            if (map != is) u.write.emplace_back(f.path, map);
            continue;
        }
        if (is == f.text) continue;
        const std::string was = hash_was(f.path);
        if (f.path == "hw/platform.h") {
            const std::set<std::string> names = defines(f.text);
            for (const std::string& n : defines(is))
                if (!names.contains(n)) u.gone.push_back(n);
        }
        if (f.path == kSoftManifest || was == hash(is)) {
            u.write.emplace_back(f.path, f.text);
        } else if (was != hash(f.text)) {  // (changed by hand, and by the hardware)
            u.kept.push_back(f.path);
            u.write.emplace_back(f.path + ".new", f.text);
        }
    }
    std::vector<SoftFile> made;
    map_files(map, &made);
    for (const SoftFile& f : made) {
        std::string is;
        if (!read(f.path, &is) || is != f.text) u.write.emplace_back(f.path, f.text);
    }
    for (const MemProblem& p : memmap_plan(memmap_parse(map)).problems) u.notes.push_back(std::string(kSoftMap) + ":" + std::to_string(p.line) + ": " + p.text);
    for (const json::Value f : old.root()["files"]) {
        const std::string path(f["path"].str());
        std::string is;
        if (path == kSoftManifest || now.file(path) || !path.starts_with("hw/") || path.find("..") != std::string::npos || !read(path, &is)) continue;
        if (f["hash"].str() == hash(is)) u.remove.push_back(path);
        else u.notes.push_back(path + " is no longer needed, but you changed it: it is left there");
    }
    return u;
}

std::vector<std::pair<u32, std::string>> softproj_uses(std::string_view s, const std::vector<std::string>& gone) {
    const std::set<std::string, std::less<>> names(gone.begin(), gone.end());
    std::vector<std::pair<u32, std::string>> out;
    u32 line = 1;
    for (size_t i = 0; i < s.size();) {
        if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
            size_t j = i;
            while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
            if (const auto it = names.find(s.substr(i, j - i)); it != names.end()) out.emplace_back(line, *it);
            i = j;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(s[i]))) {  // (0xABC: no name in it)
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
            continue;
        }
        line += s[i] == '\n';
        ++i;
    }
    return out;
}

}  // namespace blit
