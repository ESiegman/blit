// An Nsight Compute report's samples by source line (ncusource.hpp).
#include "ncusource.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>

#include "dwarf.hpp"
#include "elf.hpp"

namespace blit {

namespace {

constexpr std::string_view kSamples = "smsp__pcsamp_sample_count", kStalled = "smsp__pcsamp_warps_issue_stalled_", kNotIssued = "_not_issued";
constexpr std::string_view kRuns = "inst_executed", kThreads = "thread_inst_executed_true";
constexpr u32 kFunctionShift = 48;  // (an address's bits above this: whose code it is in)

u64 number_at(std::string_view b, u64 at, u32 n) {
    u64 v = 0;
    if (at > b.size() || n > b.size() - at) return 0;
    for (u32 i = n; i-- > 0;) v = v << 8 | static_cast<u8>(b[at + i]);
    return v;
}

std::string percent(double part, double whole) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f%%", whole > 0 ? part / whole * 100 : 0.0);
    return b;
}
std::string count(double v) {
    std::string s = std::to_string(static_cast<u64>(std::max(0.0, std::round(v))));
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s;
}

}  // namespace

// The line table is of every kernel in the program, each one's part of it
// beginning at an address the linker fills in: 0 in the file, and a
// relocation that names the kernel. So those are filled in here, this
// kernel's with a mark that the rest do not have.
NcuLines ncu_lines(std::string_view cubin, const std::string& function) {
    NcuLines out;
    std::string why;
    const std::shared_ptr<const Elf> elf = is_elf(cubin) ? Elf::read(std::string(cubin), &why) : nullptr;
    if (!elf || !elf->wide() || !elf->little()) return out;
    u64 own = 0;
    for (size_t i = 0; i < elf->sections().size() && !own; ++i)
        if (elf->sections()[i].name == ".text." + function) own = i;
    std::string table(elf->data(".debug_line"));
    if (!own || table.empty()) return out;
    const std::string_view symbols = elf->data(".symtab");
    for (const auto& [name, size] : {std::pair<std::string_view, u64>{".rel.debug_line", 16}, {".rela.debug_line", 24}}) {
        const std::string_view fixes = elf->data(name);
        for (u64 at = 0; at + size <= fixes.size(); at += size) {
            const u64 where = number_at(fixes, at, 8), symbol = number_at(fixes, at + 8, 8) >> 32;
            const u64 value = (number_at(symbols, symbol * 24 + 6, 2) == own ? 1ull : 2ull) << kFunctionShift;  // (a symbol's section)
            if (where > table.size() || table.size() - where < 8) continue;
            const u64 full = value + (size == 24 ? number_at(fixes, at + 16, 8) : number_at(table, where, 8));
            for (u32 i = 0; i < 8; ++i) table[where + i] = static_cast<char>(full >> 8 * i);
        }
    }
    dwarf::Reader reader;
    reader.s.line = table;
    reader.s.str = elf->data(".debug_str");
    reader.s.line_str = elf->data(".debug_line_str");
    for (u64 at = 0; at + 4 <= table.size();) {
        const u64 length = number_at(table, at, 4);
        if (length >= 0xfffffff0u) break;
        dwarf::Head unit;
        unit.version = 4, unit.addr_size = 8, unit.stmt_list = at;
        std::vector<std::string> files;
        const u32 first = static_cast<u32>(out.files.size());
        reader.read_lines(unit, &files, [&](const dwarf::LineRow& r) {
            if (r.addr >> kFunctionShift != 1) return;
            const bool none = (r.flags & dwarf::LineRow::kEnd) != 0 || r.line == 0;
            out.rows.push_back({r.addr & ((1ull << kFunctionShift) - 1), first + r.file, none ? 0 : r.line});
        });
        std::ranges::move(files, std::back_inserter(out.files));
        at += 4 + length;
    }
    std::erase_if(out.rows, [&](const NcuLines::Row& r) { return r.line && r.file >= out.files.size(); });
    std::ranges::stable_sort(out.rows, {}, &NcuLines::Row::at);
    return out;
}

bool ncu_by_line(std::string_view metric) {
    return metric == kSamples || metric == kRuns || metric == kThreads || (metric.starts_with(kStalled) && !metric.ends_with(kNotIssued));
}

std::vector<ComputeNote> ncu_source_notes(const NcuCounts& counts, u64 base, const NcuLines& lines, size_t most) {
    struct Line {
        double samples = 0, runs = 0, threads = 0;
        std::map<std::string_view, double> waits;
    };
    std::map<std::pair<u32, u32>, Line> of;
    Line whole;
    for (const auto& [metric, values] : counts)
        for (const auto& [pc, v] : values) {
            if (pc < base || !std::isfinite(v)) continue;
            auto row = std::ranges::upper_bound(lines.rows, pc - base, {}, &NcuLines::Row::at);
            if (row == lines.rows.begin()) continue;
            --row;
            Line* const to[] = {&whole, row->line ? &of[{row->file, row->line}] : nullptr};
            for (Line* l : to) {
                if (!l) continue;
                if (metric == kSamples) l->samples += v;
                else if (metric == kRuns) l->runs += v;
                else if (metric == kThreads) l->threads += v;
                else l->waits[std::string_view(metric).substr(kStalled.size())] += v;
            }
        }
    const bool sampled = whole.samples > 0;
    auto weight = [&](const Line& l) { return sampled ? l.samples : l.runs; };
    std::vector<std::pair<std::pair<u32, u32>, const Line*>> by;
    for (const auto& [place, l] : of)
        if (weight(l) > 0) by.emplace_back(place, &l);
    std::ranges::stable_sort(by, [&](const auto& a, const auto& b) { return weight(*a.second) > weight(*b.second); });

    std::vector<ComputeNote> out;
    for (size_t i = 0; i < by.size() && i < most; ++i) {
        const Line& l = *by[i].second;
        ComputeNote n;
        n.file = lines.files[by[i].first.first], n.line = by[i].first.second;
        n.title = n.file.substr(n.file.find_last_of("/\\") + 1) + ":" + std::to_string(n.line) + "  " + percent(weight(l), weight(whole)) + (sampled ? " of the samples" : " of the instructions run");
        std::string says;
        if (sampled) {
            // (A warp sampled as "selected" was at work; the others waited, each for its reason.)
            std::vector<std::pair<double, std::string_view>> waits;
            for (const auto& [reason, v] : l.waits)
                if (v > 0 && reason != "selected") waits.emplace_back(v, reason);
            std::ranges::stable_sort(waits, std::ranges::greater{}, [](const auto& w) { return w.first; });
            says = count(l.samples) + " samples";
            for (size_t k = 0; k < waits.size() && k < 3; ++k) {
                std::string reason(waits[k].second);
                std::ranges::replace(reason, '_', ' ');
                says += (k ? ", " : ", waiting for: ") + reason + " " + percent(waits[k].first, l.samples);
            }
        }
        if (l.runs > 0) {
            says += (says.empty() ? "" : "; ") + count(l.runs) + " instructions run";
            char each[48];
            std::snprintf(each, sizeof each, ", by %.1f threads each", l.threads / l.runs);
            if (l.threads > 0) says += each;
        }
        n.text.push_back(std::move(says));
        out.push_back(std::move(n));
    }
    if (by.size() > most) {
        double rest = 0;
        for (size_t i = most; i < by.size(); ++i) rest += weight(*by[i].second);
        ComputeNote n;
        n.title = std::to_string(by.size() - most) + " more lines  " + percent(rest, weight(whole));
        out.push_back(std::move(n));
    }
    return out;
}

}  // namespace blit
