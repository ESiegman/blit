#include "elfdiff.hpp"

#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <memory>

#include "bindiff.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string type_name(u16 t) {
    switch (t) {
    case 1: return "REL";
    case 2: return "EXEC";
    case 3: return "DYN";
    case 4: return "CORE";
    default: return "type " + std::to_string(t);
    }
}

const char* symbol_type(BinSymbol::Kind k) { return k == BinSymbol::kFunction ? "FUNC" : k == BinSymbol::kObject ? "OBJECT" : "NOTYPE"; }

std::string delta(u64 was, u64 now) {
    const i64 d = static_cast<i64>(now) - static_cast<i64>(was);
    return d > 0 ? "+" + std::to_string(d) : std::to_string(d);
}

std::string describe(const Elf& e) {
    return std::string(e.wide() ? "ELF64" : "ELF32") + " " + (e.little() ? "LSB" : "MSB") + " " + type_name(e.type()) + ", " + e.machine_name();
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

int elf_diff(const BinFile& fa, const BinFile& fb, const std::string& name_a, const std::string& name_b, std::string* out) {
    const Elf &a = *fa.elf, &b = *fb.elf;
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

    // What differs: those gone first.
    const BinDiff d = bin_diff(fa, fb);
    for (const BinChange::Of of : {BinChange::kSection, BinChange::kSymbol}) {
        if (!d.count(of)) continue;
        *out += of == BinChange::kSection ? "\nsections:\n" : "\nsymbols:\n";
        for (const bool gone : {true, false})
            for (const BinChange& c : d.changes) {
                if (c.of != of || (c.how == BinChange::kGone) != gone) continue;
                std::string what;
                if (of == BinChange::kSection) line(&what, "%-28s %12" PRIu64, c.name.c_str(), gone ? c.before : c.how == BinChange::kNew ? c.now : c.before);
                else line(&what, "%-40s %-6s %10" PRIu64, c.name.c_str(), symbol_type(c.kind), gone ? c.before : c.how == BinChange::kNew ? c.now : c.before);
                what.pop_back();
                if (c.how == BinChange::kSize) what += " -> " + std::to_string(c.now) + "  (" + delta(c.before, c.now) + ")";
                if (c.how == BinChange::kBytes) what += "  (same size, bytes differ)";
                *out += std::string("  ") + (gone ? "-" : c.how == BinChange::kNew ? "+" : "~") + " " + what + "\n";
            }
    }

    *out += "\ntotals:\n";
    const auto counted = [&](const char* what, BinChange::Of of, size_t was, size_t now) {
        line(out, "  %-14s %zu -> %zu  (%zu added, %zu removed, %zu changed)", what, was, now, d.count(of, BinChange::kNew), d.count(of, BinChange::kGone), d.count(of, BinChange::kSize) + d.count(of, BinChange::kBytes));
    };
    const auto summed = [&](const char* what, u64 was, u64 now) { line(out, "  %-14s %" PRIu64 " -> %" PRIu64 "  (%s)", what, was, now, delta(was, now).c_str()); };
    counted("sections", BinChange::kSection, d.sections_before.count, d.sections_now.count);
    summed("loaded bytes", fa.loaded(), fb.loaded());
    counted("symbols", BinChange::kSymbol, d.symbols_before.count, d.symbols_now.count);
    summed("symbol bytes", d.symbols_before.bytes, d.symbols_now.bytes);
    summed("file bytes", a.bytes().size(), b.bytes().size());
    return 1;
}

int elf_diff_files(const std::string& a, const std::string& b, std::string* out) {
    std::shared_ptr<const BinFile> files[2];
    for (const bool second : {false, true}) {
        const std::string& path = second ? b : a;
        BinInput in;
        in.name = path_base(path);
        std::string bytes, why;
        std::shared_ptr<const BinFile>& f = files[second];
        if (fs_read_whole(path, &bytes, &why, Elf::kMaxFile, {})) {
            if (!is_elf(bytes)) why = "not an ELF file";
            else in.bytes = std::make_shared<const std::string>(std::move(bytes)), f = bin_read(std::move(in), &why);
        }
        if (!f) return *out = why.starts_with(path) ? why : path + ": " + why, 2;
    }
    return elf_diff(*files[0], *files[1], a, b, out);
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
