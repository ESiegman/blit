// LiteX's hardware handoff (handoff.hpp): the csr.json its builder writes
// (`csr_json`, build/BOARD/csr.json). It names each bank of the design's
// registers with its registers, the memories and the design's constants
// (the processor, the clock, the interrupts), but not what each bank is:
// newer ones have the core's class ("cores"), and otherwise its registers
// say. The bitstream is beside it, in gateware/.
#include <algorithm>
#include <cstdlib>
#include <map>

#include "handoff.hpp"
#include "json.hpp"
#include "regspace.hpp"

namespace blit {

namespace {

bool litex_is(std::string_view head) { return head.find("\"csr_bases\"") != std::string_view::npos; }

// What a bank is, by the registers it must have (each a word), a row each.
struct Bank {
    std::string_view type;
    std::vector<std::string_view> registers;
    size_t most;  // (it has no more than these)
};
const std::vector<Bank>& banks() {
    static const std::vector<Bank> rows = {
        {"litex_uart", {"rxtx", "txfull", "rxempty", "ev_pending"}, 16},
        {"litex_timer", {"load", "reload", "en", "update_value", "value"}, 16},
        {"litex_gpio_out", {"out"}, 1},
        {"litex_gpio_in", {"in"}, 8},
        {"litex_ctrl", {"reset", "scratch", "bus_errors"}, 8},
    };
    return rows;
}

u64 number(json::Value v) { return v.is_string() ? std::strtoull(std::string(v.str()).c_str(), nullptr, 0) : v.is_number() ? static_cast<u64>(v.number()) : 0; }

bool litex_read(std::string bytes, const std::vector<std::string>& near, Handoff* out, std::string* why) {
    RegFile regs;
    if (!reg_file_read("csr.json", bytes, &regs, why)) return false;
    json::Doc d;
    if (!d.parse(std::move(bytes))) return *why = "not JSON at " + d.error_where(), false;
    std::map<std::string, std::string> k;
    for (const json::Value c : d.root()["constants"]) k[std::string(c.key())] = c.is_string() ? std::string(c.str()) : c.is_number() ? std::to_string(static_cast<i64>(c.number())) : "";
    const auto constant = [&](const std::string& name) {
        const auto it = k.find(name);
        return it == k.end() ? std::string() : it->second;
    };
    out->tool = "LiteX", out->board = constant("config_platform_name"), out->design = constant("config_identifier");
    if (out->design.empty()) out->design = out->board;

    HandoffCore c;
    c.name = "cpu", c.params = k;
    // (The processor: CONFIG_CPU_NAME, or, before there was one, CONFIG_CPU_TYPE_VEXRISCV.)
    c.type = constant("config_cpu_name");
    for (const auto& [name, v] : k)
        if (c.type.empty() && name.starts_with("config_cpu_type_")) c.type = name.substr(16);
    if (c.type.empty() || c.type == "none") return *why = "the SoC has no processor", false;
    // (VexRiscv has interrupts of its own kind; any other RISC-V is one of a family.)
    c.type = (c.type != "vexriscv" && constant("config_cpu_family") == "riscv" ? "litex_riscv_" : "litex_") + c.type;
    c.hz = std::strtoull(constant("config_clock_frequency").c_str(), nullptr, 0);
    for (const json::Value m : d.root()["memories"]) {
        const std::string name(m.key()), type(m["type"].str());
        const u64 base = number(m["base"]), size = number(m["size"]);
        if (!size || type.find("linker") != std::string::npos) continue;  // (a region of the linker's alone: no memory of its own)
        if (type.find("io") != std::string::npos) {
            if (name == "csr") continue;  // (the registers below)
            HandoffPeripheral p;
            p.name = name, p.type = name, p.base = base, p.size = size, p.hz = c.hz;
            c.peripherals.push_back(std::move(p));
            continue;
        }
        c.memories.push_back({name, base, size, name != "rom" && name.find("flash") == std::string::npos && constant("config_" + name + "_read_only") != "1", false});
    }
    for (SvdPeripheral& s : regs.svd.peripherals) {
        HandoffPeripheral p;
        p.name = s.name, p.base = s.base, p.hz = c.hz;
        const std::string irq = constant(s.name + "_interrupt");
        if (!irq.empty()) p.irq = std::atoi(irq.c_str());
        for (const Bank& b : banks()) {
            if (!p.type.empty() || s.registers.size() > b.most) continue;
            if (std::ranges::all_of(b.registers, [&](std::string_view want) { return std::ranges::any_of(s.registers, [&](const SvdRegister& r) { return r.name == want && r.size == 32; }); })) p.type = b.type;
        }
        if (p.type.empty()) p.type = std::string(d.root()["cores"][s.name].str());
        if (p.type.empty()) p.type = "litex";
        for (const SvdRegister& r : s.registers) p.size = std::max(p.size, r.address + r.size / 8 - s.base);
        p.registers = std::move(s.registers);
        c.peripherals.push_back(std::move(p));
    }
    out->cores.push_back(std::move(c));

    // (The bitstream: gateware/'s, in the format the board's programmer takes, the one with the board's name first.)
    std::string best;
    for (const std::string_view end : {".bit", ".bin", ".svf"})
        for (const std::string& f : near) {
            if (!f.ends_with(end) || f.find("gateware/") == std::string::npos || !best.empty()) continue;
            best = f;
        }
    if (best.empty()) out->notes.emplace_back("There is no bitstream in its gateware folder: build the SoC with --build");
    else out->files.push_back({HandoffFile::kBitstream, best.substr(best.rfind('/') + 1), {}, best});
    return true;
}

}  // namespace

const HandoffKind kHandoffLitex = {"litex", "LiteX's csr.json", ".json", litex_is, litex_read};

}  // namespace blit
