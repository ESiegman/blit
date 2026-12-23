#include "handoff.hpp"

#include <algorithm>
#include <cstdio>

#include "memmap.hpp"
#include "softcore.hpp"

namespace blit {

const HandoffPeripheral* HandoffCore::peripheral(std::string_view n) const {
    const auto it = std::ranges::find(peripherals, n, &HandoffPeripheral::name);
    return it == peripherals.end() ? nullptr : &*it;
}

const HandoffFile* Handoff::file(HandoffFile::Kind k) const {
    const auto it = std::ranges::find(files, k, &HandoffFile::kind);
    return it == files.end() ? nullptr : &*it;
}

const std::vector<HandoffKind>& handoff_kinds() {
    static const std::vector<HandoffKind> rows = {kHandoffXsa, kHandoffLitex};
    return rows;
}

const HandoffKind* handoff_kind(std::string_view path, std::string_view head) {
    for (const HandoffKind& k : handoff_kinds())
        for (std::string_view left = k.ends; !left.empty();) {
            const size_t sp = std::min(left.find(' '), left.size());
            if (path.ends_with(left.substr(0, sp)) && k.is(head.substr(0, 4096))) return &k;
            left.remove_prefix(std::min(sp + 1, left.size()));
        }
    return nullptr;
}

bool handoff_read(std::string_view path, std::string bytes, const std::vector<std::string>& near, Handoff* out, std::string* why) {
    *out = {};
    const HandoffKind* k = handoff_kind(path, std::string_view(bytes).substr(0, 4096));
    if (!k) {
        *why = "not a hardware handoff blit knows:";
        for (const HandoffKind& r : handoff_kinds()) *why += (&r == handoff_kinds().data() ? " " : ", ") + std::string(r.label);
        return false;
    }
    if (!k->read(std::move(bytes), near, out, why)) return false;
    out->kind = k->name;
    for (HandoffCore& c : out->cores) {
        std::ranges::stable_sort(c.memories, {}, &HandoffMemory::base);
        std::ranges::stable_sort(c.peripherals, {}, &HandoffPeripheral::base);
    }
    if (out->cores.empty()) return *why = "there is no processor in the design", false;
    return true;
}

std::string handoff_page(const Handoff& h, const std::string& path) {
    const auto mhz = [](u64 hz) {
        char b[48];
        std::snprintf(b, sizeof b, "%.6g MHz", static_cast<double>(hz) / 1e6);
        return std::string(b);
    };
    std::string out = "# " + (h.design.empty() ? path : h.design) + "\n\n`" + path + "`";
    if (!h.tool.empty()) out += ", written by " + h.tool;
    if (!h.part.empty()) out += ", for " + h.part;
    if (!h.board.empty()) out += " (" + h.board + ")";
    out += "\n";
    for (const HandoffFile& f : h.files) out += std::string("\n- ") + (f.kind == HandoffFile::kBitstream ? "Bitstream" : "Processor setup") + ": `" + (f.beside.empty() ? f.name : f.beside) + "`";
    if (!h.file(HandoffFile::kBitstream)) out += "\n- No bitstream came with it: the FPGA cannot be programmed from it";
    out += "\n";
    for (const std::string& n : h.notes) out += "\n> " + n + "\n";
    for (const HandoffCore& c : h.cores) {
        const SoftCore* s = soft_core(c.type);
        out += "\n## " + c.name + "\n\n" + (s ? std::string(s->label) : c.type + " (blit has no startup code for it)") + (c.hz ? ", " + mhz(c.hz) : "") + "\n";
        out += "\n### Memories\n\n";
        for (const HandoffMemory& m : c.memories)
            out += "- " + m.name + " at `" + mem_hex(m.base) + "`, " + mem_words(m.size) + (!m.writable ? ", read only" : m.set_up ? ", there after the processor setup" : "") + "\n";
        out += "\n### Peripherals\n\n";
        for (const HandoffPeripheral& p : c.peripherals) {
            const std::string_view driver = soft_driver_file(p.type);
            out += "- " + p.name + " at `" + mem_hex(p.base) + "`, " + mem_words(p.size) + ": " + p.type + (p.version.empty() ? "" : " " + p.version) + (p.irq < 0 ? "" : ", interrupt " + std::to_string(p.irq)) +
                   (!driver.empty() ? ", with a driver (`" + std::string(driver) + ".h`)" : p.registers.empty() ? "" : ", its registers known") + "\n";
        }
    }
    return out;
}

}  // namespace blit
