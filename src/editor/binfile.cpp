#include "binfile.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "addrsrc.hpp"
#include "fwimage.hpp"
#include "sizemap.hpp"

namespace blit {

const std::vector<BinFormat>& bin_formats() {
    static const std::vector<BinFormat> kFormats = {
        {"ELF", elf_is, elf_read},
        {"Mach-O", macho_is, macho_read},
        {"universal Mach-O", universal_is, universal_read},
        {"archive", ar_is, ar_read},
        {"filesystem or disk image", nested_is, nested_read},
        {"packed file", packed_is, nested_read, false},
        {"firmware image", image_is, image_read},
        {"linker map", map_is, map_read, false},
    };
    return kFormats;
}

const BinFormat* bin_format(std::string_view name, std::string_view head) {
    for (const BinFormat& f : bin_formats())
        if (f.is(name, head)) return &f;
    return nullptr;
}

u32 BinFile::place(std::string name) {
    if (name.empty()) return 0;
    const auto [it, added] = place_index_.try_emplace(name, static_cast<u32>(places.size()));
    if (added) places.push_back(std::move(name));
    return it->second;
}

const BinSymbol* BinFile::symbol_at(u64 addr) const {
    // (The defined ones are first, by address: the nearest at or below it
    // that takes it in, one with a size over a label.)
    const auto end = std::ranges::partition_point(symbols, [](const BinSymbol& s) { return !s.needed; });
    auto it = std::upper_bound(symbols.begin(), end, addr, [](u64 a, const BinSymbol& s) { return a < s.addr; });
    const BinSymbol* label = nullptr;
    for (int back = 0; it != symbols.begin() && back < 64; ++back) {
        --it;
        if (it->section == ~0u) continue;
        if (addr - it->addr < it->size) return &*it;
        if (!label && !it->size && addr == it->addr) label = &*it;
    }
    return label;
}

u64 BinFile::loaded() const {
    u64 n = 0;
    for (const BinSection& s : sections)
        if (s.loaded) n += s.size;
    return n;
}

std::string bin_section_name(const BinFile& f, const BinSection& s) { return s.part < f.parts.size() ? f.parts[s.part].name + " " + s.name : s.name; }

float bin_entropy(std::string_view bytes) {
    if (bytes.empty()) return 0;
    std::array<u64, 256> count{};
    for (const char c : bytes) ++count[static_cast<u8>(c)];
    double bits = 0;
    const double n = static_cast<double>(bytes.size());
    for (const u64 c : count)
        if (c) bits -= static_cast<double>(c) / n * std::log2(static_cast<double>(c) / n);
    return static_cast<float>(std::max(bits, 0.0));
}

std::vector<u8> bin_heat(std::string_view bytes, size_t blocks) {
    std::vector<u8> out;
    if (bytes.empty()) return out;
    blocks = std::clamp<size_t>(blocks, 1, bytes.size());
    out.reserve(blocks);
    for (size_t i = 0; i < blocks; ++i) {
        const size_t from = bytes.size() * i / blocks, to = bytes.size() * (i + 1) / blocks;
        out.push_back(static_cast<u8>(std::lround(bin_entropy(bytes.substr(from, to - from)) * 255 / 8)));
    }
    return out;
}

std::shared_ptr<const BinFile> bin_read(BinInput in, std::string* why) {
    if (!in.bytes) return *why = "it could not be read", nullptr;
    if (in.name.empty()) in.name = in.path.substr(in.path.rfind('/') + 1);
    const BinFormat* const format = bin_format(in.name, std::string_view(*in.bytes).substr(0, 4096));
    if (!format && !in.any) return *why = "not a program, library, object file, archive, firmware image or linker map blit reads", nullptr;
    auto f = std::make_shared<BinFile>();
    f->bytes = in.bytes;
    if (!format) {
        BinSection s;
        s.name = "the file", s.type = "bytes", s.bytes = *in.bytes, s.size = s.bytes.size();
        f->format = "bytes", f->kind = "a file of no format blit reads", f->ranges = true;
        f->sections.push_back(std::move(s));
    } else if (!format->read(in, f.get(), why)) {
        return nullptr;
    }
    // Defined ones by address, those needed after them by name.
    std::ranges::stable_sort(f->symbols, [](const BinSymbol& a, const BinSymbol& b) {
        if (a.needed != b.needed) return b.needed;
        return a.needed ? a.name < b.name : a.addr < b.addr;
    });
    f->shown.resize(f->symbols.size());
    for (size_t i = 0; i < f->symbols.size(); ++i) {
        std::string_view n = f->symbols[i].name;
        if (f->prefix && n.starts_with(f->prefix)) n.remove_prefix(1);
        if (std::string d = demangled(n); d != f->symbols[i].name) f->shown[i] = std::move(d);
    }
    for (BinSection& s : f->sections) {
        if (s.bytes.empty() || !s.heat.empty()) continue;
        s.entropy = bin_entropy(s.bytes);
        s.heat = bin_heat(s.bytes, std::clamp<size_t>(s.bytes.size() / 1024, 1, 256));  // (blocks of a kilobyte or more: a smaller one cannot look random)
    }
    return f;
}

std::shared_ptr<const BinFile> bin_part(const BinFile& f, size_t part, std::string* why) {
    if (part >= f.parts.size() || !f.bytes) return *why = "no such part", nullptr;
    const BinPart& p = f.parts[part];
    if (p.offset > f.bytes->size() || p.size > f.bytes->size() - p.offset) return *why = p.name + " runs past the end of the file", nullptr;
    BinInput in;
    in.name = p.name;
    in.bytes = std::make_shared<const std::string>(f.bytes->substr(static_cast<size_t>(p.offset), static_cast<size_t>(p.size)));
    return bin_read(std::move(in), why);
}

std::vector<std::string> bin_map_objects(const BinFile& f, const SizeTree& map) {
    // Each input section's place in memory (or symbol's, where the map lists those), and the object it is of.
    struct Span {
        u64 from, to;
        const std::string* object;
    };
    std::vector<Span> spans;
    for (const SizeNode& n : map.nodes) {
        if ((n.kind != SizeNode::kInput && n.kind != SizeNode::kSymbol) || !n.size || n.parent >= map.nodes.size()) continue;
        const SizeNode& o = map.nodes[n.parent];
        if (o.kind != SizeNode::kObject) continue;
        bool kept = true;
        for (u32 up = n.parent; up; up = map.nodes[up].parent) kept = kept && map.nodes[up].kind != SizeNode::kDiscarded;
        if (kept) spans.push_back({n.addr, n.addr + n.size, &o.name});
    }
    std::ranges::stable_sort(spans, {}, &Span::from);
    std::vector<std::string> out(f.symbols.size());
    for (size_t i = 0; i < f.symbols.size(); ++i) {
        const BinSymbol& s = f.symbols[i];
        if (s.needed || s.section >= f.sections.size() || !f.sections[s.section].loaded) continue;
        const auto it = std::ranges::upper_bound(spans, s.addr, {}, &Span::from);
        if (it != spans.begin() && s.addr < (it - 1)->to) out[i] = *(it - 1)->object;
    }
    return out;
}

u64 BinBytes::at(u64 off, u32 n) {
    if (off > b.size() || n > b.size() - off) return ok = false, 0;
    u64 v = 0;
    for (u32 i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[static_cast<size_t>(off + (little ? i : n - 1 - i))])) << (8 * i);
    return v;
}

std::string_view BinBytes::text(u64 off, u64 most) const {
    if (off >= b.size()) return {};
    const std::string_view r = b.substr(static_cast<size_t>(off), static_cast<size_t>(std::min<u64>(most, b.size() - off)));
    return r.substr(0, std::min(r.find('\0'), r.size()));
}

std::string_view BinBytes::cut(u64 off, u64 n) const {
    if (off > b.size() || n > b.size() - off) return {};
    return b.substr(static_cast<size_t>(off), static_cast<size_t>(n));
}

}  // namespace blit
