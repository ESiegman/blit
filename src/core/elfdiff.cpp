#include "elfdiff.hpp"

#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <vector>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kShtNobits = 8;
constexpr u64 kShfAlloc = 2;

std::string type_name(u16 t) {
    switch (t) {
    case 1: return "REL";
    case 2: return "EXEC";
    case 3: return "DYN";
    case 4: return "CORE";
    default: return "type " + std::to_string(t);
    }
}

std::string sym_type(u8 t) {
    switch (t) {
    case 1: return "OBJECT";
    case 2: return "FUNC";
    case 10: return "IFUNC";
    default: return "NOTYPE";
    }
}

std::string delta(u64 was, u64 now) {
    const i64 d = static_cast<i64>(now) - static_cast<i64>(was);
    return d > 0 ? "+" + std::to_string(d) : std::to_string(d);
}

std::string describe(const Elf& e) {
    return std::string(e.wide() ? "ELF64" : "ELF32") + " " + (e.little() ? "LSB" : "MSB") + " " + type_name(e.type()) + ", " + e.machine_name();
}

// Sections by name (the same name more than once, as an object file's
// .group or .rela.text can be: their sizes summed, their bytes taken
// together).
struct Sect {
    u32 count = 0;
    u64 size = 0;
    bool alloc = false;
    std::vector<std::string_view> bytes;
};

std::map<std::string, Sect> sections_of(const Elf& e) {
    std::map<std::string, Sect> m;
    const std::string_view all = e.bytes();
    for (const ElfSection& s : e.sections()) {
        if (s.name.empty() && s.type == 0) continue;  // (the null section)
        Sect& t = m[std::string(s.name)];
        ++t.count;
        t.size += s.size;
        t.alloc = t.alloc || (s.flags & kShfAlloc);
        if (s.type != kShtNobits && s.offset <= all.size() && s.size <= all.size() - s.offset)
            t.bytes.push_back(all.substr(static_cast<size_t>(s.offset), static_cast<size_t>(s.size)));
    }
    return m;
}

[[gnu::format(printf, 2, 3)]] void line(std::string* out, const char* fmt, ...) {
    // (Twice: once for its length. A symbol's name has none: a C++ template's
    // is often over a thousand bytes, and the sizes come after it.)
    va_list ap, again;
    va_start(ap, fmt);
    va_copy(again, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        const size_t at = out->size();
        out->resize(at + static_cast<size_t>(n) + 1);  // (its zero too, then the line's end in its place)
        std::vsnprintf(out->data() + at, static_cast<size_t>(n) + 1, fmt, again);
        out->pop_back();
    }
    va_end(again);
    *out += '\n';
}

}  // namespace

std::string symbol_key(std::string_view name, std::string_view file) {
    std::string key(name);
    if (!file.empty()) key.append(" (").append(file).append(")");
    return key;
}

std::map<std::string, ElfSymbolSize> elf_symbol_sizes(const Elf& e) {
    std::map<std::string, ElfSymbolSize> m;
    for (const ElfSymbol& y : e.symbols()) {
        ElfSymbolSize& t = m[symbol_key(y.name, y.bind == 0 ? y.file : std::string_view())];
        if (t.count++ == 0) t.type = y.type;
        t.size += y.size;
    }
    return m;
}

int elf_diff(const Elf& a, const Elf& b, const std::string& name_a, const std::string& name_b, std::string* out) {
    out->clear();
    if (a.bytes() == b.bytes()) {
        line(out, "%s and %s are identical (%s, %zu bytes)", name_a.c_str(), name_b.c_str(), describe(a).c_str(), a.bytes().size());
        return 0;
    }
    line(out, "--- %s  (%s, %zu bytes)", name_a.c_str(), describe(a).c_str(), a.bytes().size());
    line(out, "+++ %s  (%s, %zu bytes)", name_b.c_str(), describe(b).c_str(), b.bytes().size());

    // The header.
    std::string head;
    if (describe(a) != describe(b)) line(&head, "  ~ format       %s -> %s", describe(a).c_str(), describe(b).c_str());
    if (a.entry() != b.entry()) line(&head, "  ~ entry        %s -> %s", hex_u64(a.entry()).c_str(), hex_u64(b.entry()).c_str());
    if (a.build_id() != b.build_id())
        line(&head, "  ~ build id     %s -> %s", a.build_id().empty() ? "(none)" : a.build_id().c_str(), b.build_id().empty() ? "(none)" : b.build_id().c_str());
    if (!head.empty()) *out += "\nheader:\n" + head;

    // Sections.
    const std::map<std::string, Sect> sa = sections_of(a), sb = sections_of(b);
    u32 s_add = 0, s_del = 0, s_chg = 0;
    u64 alloc_a = 0, alloc_b = 0;
    std::string sect;
    for (const auto& [name, s] : sa) {
        if (s.alloc) alloc_a += s.size;
        if (!sb.contains(name)) ++s_del, line(&sect, "  - %-28s %12" PRIu64, name.c_str(), s.size);
    }
    for (const auto& [name, s] : sb) {
        if (s.alloc) alloc_b += s.size;
        const auto was = sa.find(name);
        if (was == sa.end()) {
            ++s_add, line(&sect, "  + %-28s %12" PRIu64, name.c_str(), s.size);
        } else if (was->second.size != s.size) {
            ++s_chg, line(&sect, "  ~ %-28s %12" PRIu64 " -> %" PRIu64 "  (%s)", name.c_str(), was->second.size, s.size, delta(was->second.size, s.size).c_str());
        } else if (was->second.bytes != s.bytes) {
            ++s_chg, line(&sect, "  ~ %-28s %12" PRIu64 "  (same size, bytes differ)", name.c_str(), s.size);
        }
    }
    if (!sect.empty()) *out += "\nsections:\n" + sect;

    // Symbols.
    const std::map<std::string, ElfSymbolSize> ya = elf_symbol_sizes(a), yb = elf_symbol_sizes(b);
    u32 y_add = 0, y_del = 0, y_chg = 0;
    u64 ysize_a = 0, ysize_b = 0;
    std::string sym;
    for (const auto& [name, y] : ya) {
        ysize_a += y.size;
        if (!yb.contains(name)) ++y_del, line(&sym, "  - %-40s %-6s %10" PRIu64, name.c_str(), sym_type(y.type).c_str(), y.size);
    }
    for (const auto& [name, y] : yb) {
        ysize_b += y.size;
        const auto was = ya.find(name);
        if (was == ya.end()) {
            ++y_add, line(&sym, "  + %-40s %-6s %10" PRIu64, name.c_str(), sym_type(y.type).c_str(), y.size);
        } else if (was->second.size != y.size || was->second.count != y.count) {
            ++y_chg, line(&sym, "  ~ %-40s %-6s %10" PRIu64 " -> %" PRIu64 "  (%s)", name.c_str(), sym_type(y.type).c_str(), was->second.size, y.size,
                          delta(was->second.size, y.size).c_str());
        }
    }
    if (!sym.empty()) *out += "\nsymbols:\n" + sym;

    *out += "\ntotals:\n";
    line(out, "  sections       %zu -> %zu  (%u added, %u removed, %u changed)", sa.size(), sb.size(), s_add, s_del, s_chg);
    line(out, "  loaded bytes   %" PRIu64 " -> %" PRIu64 "  (%s)", alloc_a, alloc_b, delta(alloc_a, alloc_b).c_str());
    line(out, "  symbols        %zu -> %zu  (%u added, %u removed, %u changed)", ya.size(), yb.size(), y_add, y_del, y_chg);
    line(out, "  symbol bytes   %" PRIu64 " -> %" PRIu64 "  (%s)", ysize_a, ysize_b, delta(ysize_a, ysize_b).c_str());
    line(out, "  file bytes     %zu -> %zu  (%s)", a.bytes().size(), b.bytes().size(), delta(a.bytes().size(), b.bytes().size()).c_str());
    return 1;
}

int elf_diff_files(const std::string& a, const std::string& b, std::string* out) {
    std::string why;
    const std::shared_ptr<const Elf> ea = Elf::read_file(a, &why);
    auto said = [&](const std::string& path) { return why.starts_with(path) ? why : path + ": " + why; };
    if (!ea) return *out = said(a), 2;
    const std::shared_ptr<const Elf> eb = Elf::read_file(b, &why);
    if (!eb) return *out = said(b), 2;
    return elf_diff(*ea, *eb, a, b, out);
}

bool file_is_elf(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char head[4] = {};
    const size_t n = std::fread(head, 1, sizeof head, f);
    std::fclose(f);
    return is_elf(std::string_view(head, n));
}

}  // namespace blit
