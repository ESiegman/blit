#include "cellcost.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "amount.hpp"
#include "csv.hpp"

namespace blit {

namespace {

constexpr i64 kMB = 1 << 20;

std::string time_of(double ms) { return time_text(ms * 1e6); }
std::string size_of(i64 bytes) { return (bytes < 0 ? "\xE2\x88\x92" : "+") + size_text(static_cast<u64>(std::llabs(bytes))); }  // (− or +)

// Whether two runs' figures are apart by more than runs always are.
bool other_time(double now, double was) { return std::fabs(now - was) > std::max(20.0, 0.1 * std::max(now, was)); }
bool other_size(i64 now, i64 was) { return std::llabs(now - was) > std::max<i64>(kMB, std::max(std::llabs(now), std::llabs(was)) / 10); }

}  // namespace

std::string cell_cost_text(const CellCosts& c) {
    if (c.now.ms < 0) return {};
    const bool before = c.was.ms >= 0;
    std::string out = time_of(c.now.ms);
    if (before && other_time(c.now.ms, c.was.ms)) out += " (was " + time_of(c.was.ms) + ")";
    if (!c.now.most) return out;
    const bool known = before && c.was.most;
    const auto part = [&](i64 now, i64 was, const char* what) {
        const bool other = known && other_size(now, was);
        if (std::llabs(now) < kMB && !(other && std::llabs(was) >= kMB)) return;
        out += " \xC2\xB7 " + (std::llabs(now) < kMB ? std::string("no memory") : size_of(now)) + " " + what;
        if (other) out += " (was " + (std::llabs(was) < kMB ? std::string("none") : size_of(was)) + ")";
    };
    // (All it needed still in use: said once.)
    const i64 peak = c.now.peak(), kept = c.now.kept();
    if (other_size(peak, kept)) part(peak, c.was.peak(), "at its peak");
    part(kept, c.was.kept(), "kept");
    return out;
}

std::string cell_said(const std::string& code) {
    std::string first;
    for (size_t at = 0; at < code.size();) {
        const size_t nl = std::min(code.find('\n', at), code.size());
        const std::string line = code.substr(at, nl - at);
        at = nl + 1;
        const size_t from = line.find_first_not_of(" \t\r");
        if (from == std::string::npos) continue;
        if (first.empty()) first = line.substr(from);
        if (line[from] != '#' && line[from] != '%') return line.substr(from);
    }
    return first;
}

std::string cell_costs_csv(const std::vector<CellCostRow>& rows) {
    std::string out = "line,cell,time (s),before (s),change (s),peak (MB),before (MB),kept (MB),kernel after (MB)\n";
    char b[64];
    const auto seconds = [&](bool known, double ms) {
        if (known) std::snprintf(b, sizeof b, "%.3f", ms / 1000), out += b;
    };
    const auto mb = [&](bool known, i64 bytes) {
        if (known) std::snprintf(b, sizeof b, "%.1f", static_cast<double>(bytes) / static_cast<double>(kMB)), out += b;
    };
    for (const CellCostRow& r : rows) {
        const CellCost &now = r.costs.now, &was = r.costs.was;
        if (now.ms < 0) continue;
        const bool again = was.ms >= 0, memory = now.most != 0;
        out += std::to_string(r.line) + "," + csv_field(r.cell) + ",";
        seconds(true, now.ms);
        out += ",";
        seconds(again, was.ms);
        out += ",";
        if (again && now.ms >= was.ms) out += "+";
        seconds(again, now.ms - was.ms);
        out += ",";
        mb(memory, now.peak());
        out += ",";
        mb(again && was.most, was.peak());
        out += ",";
        mb(memory, now.kept());
        out += ",";
        mb(memory, static_cast<i64>(now.after));
        out += "\n";
    }
    return out;
}

}  // namespace blit
