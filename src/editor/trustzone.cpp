#include "trustzone.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

constexpr std::string_view kEntry = "__acle_se_";

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%08llX", static_cast<unsigned long long>(v));
    return b;
}

// STM32's secure alias as the memory its non-secure address is: the code
// region's by bit 26 (flash 0x0C.. is 0x08.., SRAM's own bus 0x0E.. is
// 0x0A..), SRAM's 0x3... and the peripherals' 0x5... by bit 28.
u64 same_memory(u64 a) {
    const u64 top = a >> 24;
    if (top >= 0x0C && top <= 0x0F) return a & ~(1ull << 26);
    if ((top >= 0x30 && top <= 0x3F) || (top >= 0x50 && top <= 0x5F)) return a & ~(1ull << 28);
    return a;
}

std::vector<TzRange> loads(const Elf& e) {
    std::vector<TzRange> out;
    auto add = [&](u64 lo, u64 n, const char* what) {
        if (!n) return;
        for (const TzRange& r : out)
            if (r.lo == lo && r.hi == lo + n) return;
        out.push_back({lo, lo + n, what});
    };
    for (const ElfSegment& s : e.segments()) {
        if (s.type != 1 || !s.memsz) continue;
        const bool code = s.flags & 1;
        add(s.vaddr, s.memsz, code ? "code" : s.filesz ? "data" : "RAM");
        if (s.paddr != s.vaddr && s.filesz) add(s.paddr, s.filesz, "data's load");
    }
    std::ranges::sort(out, {}, &TzRange::lo);
    return out;
}

// Whether `bytes` at `addr` in the image start with SG.
bool starts_sg(const Elf& e, u64 addr, bool* in_stubs) {
    for (const ElfSection& s : e.sections()) {
        if (s.type != 1 || !s.size || addr < s.addr || addr >= s.addr + s.size) continue;
        *in_stubs = s.name == ".gnu.sgstubs";
        const std::string_view d = e.data(s);
        const u64 at = addr - s.addr;
        if (at + 4 > d.size()) return false;
        return static_cast<u8>(d[at]) == 0x7f && static_cast<u8>(d[at + 1]) == 0xe9 && static_cast<u8>(d[at + 2]) == 0x7f && static_cast<u8>(d[at + 3]) == 0xe9;
    }
    return false;
}

bool number(std::string_view s, u64* out) {
    while (!s.empty() && (s.front() == '(' || s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    std::string t(s.substr(0, s.find_first_of(" \t)/")));
    while (!t.empty() && (t.back() == 'U' || t.back() == 'u' || t.back() == 'L' || t.back() == 'l')) t.pop_back();
    if (t.empty()) return false;
    char* end = nullptr;
    *out = std::strtoull(t.c_str(), &end, 0);
    return end && *end == '\0';
}

}  // namespace

bool tz_is_secure(const Elf& e) {
    return std::ranges::any_of(e.symbols(), [](const ElfSymbol& y) { return y.name.starts_with(kEntry); });
}

bool tz_sau(std::string_view header, TzReport* out) {
    std::map<std::string, u64> defs;
    size_t at = 0;
    while (at < header.size()) {
        size_t nl = header.find('\n', at);
        if (nl == std::string_view::npos) nl = header.size();
        std::string_view line = header.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (!line.starts_with("#define")) continue;
        line.remove_prefix(7);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        const size_t sp = line.find_first_of(" \t");
        if (sp == std::string_view::npos) continue;
        const std::string name(line.substr(0, sp));
        if (!name.starts_with("SAU_INIT_")) continue;
        u64 v = 0;
        if (number(line.substr(sp), &v)) defs[name] = v;
    }
    if (!defs.contains("SAU_INIT_CTRL_ENABLE") && !defs.contains("SAU_INIT_START0")) return false;
    out->sau_known = true;
    out->sau_enable = defs.contains("SAU_INIT_CTRL_ENABLE") && defs["SAU_INIT_CTRL_ENABLE"];
    out->sau_allns = defs.contains("SAU_INIT_CTRL_ALLNS") && defs["SAU_INIT_CTRL_ALLNS"];
    for (int n = 0; n < 8; ++n) {
        const std::string k = std::to_string(n);
        if (!defs.contains("SAU_INIT_START" + k)) continue;
        TzSau r;
        r.n = n;
        r.start = defs["SAU_INIT_START" + k];
        r.end = defs["SAU_INIT_END" + k];
        r.nsc = defs["SAU_INIT_NSC" + k] != 0;
        r.enabled = defs["SAU_INIT_REGION" + k] != 0;
        out->sau.push_back(r);
    }
    return true;
}

bool tz_covered(const TzReport& r, u64 lo, u64 hi, bool nsc) {
    // (On from the end of each region that has `lo`.)
    for (bool on = true; on;) {
        on = false;
        for (const TzSau& s : r.sau)
            if (s.enabled && s.nsc == nsc && lo >= s.start && lo <= s.end) {
                if (s.end >= hi - 1) return true;
                lo = s.end + 1, on = true;
            }
    }
    return false;
}

TzReport tz_check(const Elf& secure, const Elf* ns, std::string_view header) {
    TzReport r;
    std::map<std::string, TzVeneer> by;
    for (const ElfSymbol& y : secure.symbols()) {
        if (!y.name.starts_with(kEntry)) continue;
        TzVeneer& v = by[std::string(y.name.substr(kEntry.size()))];
        v.entry = y.value;
    }
    for (auto& [name, v] : by) {
        v.name = name;
        for (const ElfSymbol& y : secure.symbols())
            if (y.name == name && y.value != v.entry) v.veneer = y.value;
        if (v.veneer) v.sg = starts_sg(secure, v.veneer, &v.in_stubs);
    }
    if (by.empty()) r.problems.push_back("The secure image has no entry functions (no __acle_se_ symbols): was it built with -mcmse, its entry functions marked cmse_nonsecure_entry?");
    for (const auto& [name, v] : by) {
        if (!v.veneer) r.problems.push_back(name + " has no veneer: link the secure image with --cmse-implib (and --out-implib for the non-secure image's import library).");
        else if (!v.sg) r.problems.push_back(name + "'s veneer at " + hex(v.veneer) + " doesn't start with SG: a call to it from the non-secure side faults (INVEP).");
    }
    if (ns) {
        for (const ElfSymbol& y : ns->absolutes()) {
            const std::string name(y.name);
            const u64 at = y.value & ~1ull;
            auto it = by.find(name);
            if (it == by.end()) {
                // (An absolute symbol that is no entry function: a linker script's own, most of them; one in the secure image's veneers' section is one.)
                bool stub = false;
                for (const ElfSection& s : secure.sections())
                    if (s.name == ".gnu.sgstubs" && at >= s.addr && at < s.addr + s.size) stub = true;
                if (stub) r.problems.push_back("The non-secure image calls " + name + " at " + hex(at) + ", which the secure image no longer has: link it against the secure image's new import library.");
                continue;
            }
            it->second.ns_calls = at;
            if (it->second.veneer && at != it->second.veneer)
                r.problems.push_back("The non-secure image calls " + name + " at " + hex(at) + ", but its veneer is at " + hex(it->second.veneer) +
                                     " now: the import library it was linked against is older than the secure image. Build the non-secure image again.");
        }
    }
    for (auto& [name, v] : by) r.veneers.push_back(v);
    r.secure = loads(secure);
    if (ns) {
        r.nonsecure = loads(*ns);
        for (const TzRange& a : r.secure)
            for (const TzRange& b : r.nonsecure)
                if (same_memory(a.lo) < same_memory(b.hi) && same_memory(b.lo) < same_memory(a.hi))
                    r.problems.push_back("The images overlap: the secure image's " + a.what + " at " + hex(a.lo) + "-" + hex(a.hi - 1) + " and the non-secure image's " + b.what +
                                         " at " + hex(b.lo) + "-" + hex(b.hi - 1) + ".");
    }
    if (tz_sau(header, &r) && r.sau_enable && !r.sau_allns) {
        for (const TzVeneer& v : r.veneers)
            if (v.veneer && !tz_covered(r, v.veneer, v.veneer + 8, true))
                r.problems.push_back(v.name + "'s veneer at " + hex(v.veneer) + " is in no non-secure callable SAU region: a call to it from the non-secure side faults.");
        for (const TzRange& b : r.nonsecure)
            if (!tz_covered(r, b.lo, b.hi, false))
                r.problems.push_back("The non-secure image's " + b.what + " at " + hex(b.lo) + "-" + hex(b.hi - 1) + " is in no non-secure SAU region: the core takes it as secure memory, and the non-secure side faults on it.");
    } else if (r.sau_known && !r.sau_enable && !r.sau_allns) {
        r.problems.push_back("The partition header leaves the SAU off and ALLNS clear: every address is secure, and the non-secure image can't run.");
    }
    return r;
}

std::string tz_markdown(const TzReport& r, const std::string& secure_name, const std::string& ns_name, const std::string& header_name) {
    std::string md = "# TrustZone\n\nSecure image: " + secure_name + ". Non-secure image: " + (ns_name.empty() ? std::string("none given") : ns_name) + ".";
    if (!header_name.empty()) md += " SAU from " + header_name + ".";
    md += "\n\n";
    if (r.problems.empty()) {
        md += "Nothing wrong found.\n\n";
    } else {
        md += "## Problems\n\n";
        for (const std::string& p : r.problems) md += "- " + p + "\n";
        md += "\n";
    }
    md += "## Entry functions\n\n";
    if (r.veneers.empty()) {
        md += "None.\n\n";
    } else {
        md += "| Function | Veneer | SG | Body | Non-secure calls |\n|---|---|---|---|---|\n";
        for (const TzVeneer& v : r.veneers) {
            md += "| " + v.name + " | " + (v.veneer ? hex(v.veneer) + (v.in_stubs ? "" : " (not in .gnu.sgstubs)") : std::string("none")) + " | " + (v.sg ? "yes" : "no") + " | " +
                  hex(v.entry) + " | " + (ns_name.empty() ? std::string("") : v.ns_calls ? hex(v.ns_calls) + (v.ns_calls == v.veneer ? "" : " (stale)") : std::string("not called")) + " |\n";
        }
        md += "\n";
    }
    md += "## Where they load\n\n| Image | What | From | To |\n|---|---|---|---|\n";
    for (const TzRange& a : r.secure) md += "| secure | " + a.what + " | " + hex(a.lo) + " | " + hex(a.hi - 1) + " |\n";
    for (const TzRange& a : r.nonsecure) md += "| non-secure | " + a.what + " | " + hex(a.lo) + " | " + hex(a.hi - 1) + " |\n";
    md += "\n";
    if (r.sau_known) {
        md += std::string("## SAU\n\nThe SAU is ") + (r.sau_enable ? "on" : "off") + (r.sau_allns ? ", ALLNS set (what no region covers is non-secure)" : "") + ".\n\n";
        if (!r.sau.empty()) {
            md += "| Region | From | To | Kind |\n|---|---|---|---|\n";
            for (const TzSau& s : r.sau)
                md += "| " + std::to_string(s.n) + " | " + hex(s.start) + " | " + hex(s.end) + " | " + (s.enabled ? s.nsc ? "non-secure callable" : "non-secure" : "off") + " |\n";
            md += "\n";
        }
    }
    return md;
}

}  // namespace blit
