#include "topdown.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "json.hpp"

namespace blit {

namespace {

struct Known {
    const char* metric;
    const char* top;    // the level-1 metric it is (or is part of)
    const char* name;   // as shown
};
// AMD's (perf's pmu-events/arch/x86/amdzen4 and amdzen5 pipeline.json) and Intel's (tma_*).
constexpr Known kKnown[] = {
    {"frontend_bound", "frontend_bound", "Frontend bound"},
    {"frontend_bound_by_latency", "frontend_bound", "latency"},
    {"frontend_bound_by_bandwidth", "frontend_bound", "bandwidth"},
    {"bad_speculation", "bad_speculation", "Bad speculation"},
    {"bad_speculation_from_mispredicts", "bad_speculation", "mispredicts"},
    {"bad_speculation_from_pipeline_restarts", "bad_speculation", "pipeline restarts"},
    {"backend_bound", "backend_bound", "Backend bound"},
    {"backend_bound_by_memory", "backend_bound", "memory"},
    {"backend_bound_by_cpu", "backend_bound", "CPU"},
    {"retiring", "retiring", "Retiring"},
    {"retiring_from_fastpath", "retiring", "fastpath"},
    {"retiring_from_microcode", "retiring", "microcode"},
    {"smt_contention", "smt_contention", "SMT contention"},
    {"tma_frontend_bound", "tma_frontend_bound", "Frontend bound"},
    {"tma_fetch_latency", "tma_frontend_bound", "fetch latency"},
    {"tma_fetch_bandwidth", "tma_frontend_bound", "fetch bandwidth"},
    {"tma_bad_speculation", "tma_bad_speculation", "Bad speculation"},
    {"tma_branch_mispredicts", "tma_bad_speculation", "branch mispredicts"},
    {"tma_machine_clears", "tma_bad_speculation", "machine clears"},
    {"tma_backend_bound", "tma_backend_bound", "Backend bound"},
    {"tma_memory_bound", "tma_backend_bound", "memory"},
    {"tma_core_bound", "tma_backend_bound", "core"},
    {"tma_retiring", "tma_retiring", "Retiring"},
    {"tma_light_operations", "tma_retiring", "light operations"},
    {"tma_heavy_operations", "tma_retiring", "heavy operations"},
};

const Known* known(std::string_view metric) {
    for (const Known& k : kKnown)
        if (metric == k.metric) return &k;
    return nullptr;
}

}  // namespace

std::vector<TopdownShare> topdown_read(std::string_view text) {
    std::map<std::string, double> got;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view l = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.remove_prefix(1);
        if (!l.starts_with('{')) continue;
        json::Doc doc;
        if (!doc.parse(std::string(l))) continue;
        const json::Value r = doc.root();
        // ("metric-unit" : "%slots  backend_bound": the unit, then the metric's name.)
        std::string_view unit = r["metric-unit"].str();
        if (unit.empty()) continue;
        const size_t sp = unit.find_last_of(' ');
        const std::string_view metric = sp == std::string_view::npos ? unit : unit.substr(sp + 1);
        if (!known(metric)) continue;
        const double v = r["metric-value"].is_number() ? r["metric-value"].number() : std::strtod(std::string(r["metric-value"].str()).c_str(), nullptr);
        if (!std::isfinite(v)) continue;
        got[std::string(metric)] = v;
    }
    std::vector<std::pair<double, std::string>> tops;
    for (const auto& [m, v] : got)
        if (const Known* k = known(m); k && std::string_view(k->top) == m) tops.emplace_back(v, m);
    // (A part with no top of its own read: its top made the sum of its parts.)
    for (const auto& [m, v] : got) {
        const Known* k = known(m);
        if (!k || std::string_view(k->top) == m || got.contains(k->top)) continue;
        if (std::ranges::none_of(tops, [&](const auto& t) { return t.second == k->top; })) {
            double sum = 0;
            for (const auto& [m2, v2] : got)
                if (const Known* k2 = known(m2); k2 && std::string_view(k2->top) == k->top && m2 != k->top) sum += v2;
            tops.emplace_back(sum, k->top);
        }
    }
    std::ranges::sort(tops, [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<TopdownShare> out;
    for (const auto& [v, top] : tops) {
        const Known* k = known(top);
        out.push_back({k->name, v, 1});
        std::vector<std::pair<double, const Known*>> parts;
        for (const Known& p : kKnown)
            if (std::string_view(p.top) == top && std::string_view(p.metric) != top)
                if (const auto it = got.find(p.metric); it != got.end()) parts.emplace_back(it->second, &p);
        std::ranges::stable_sort(parts, [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [pv, p] : parts) out.push_back({p->name, pv, 2});
    }
    return out;
}

std::vector<std::string> topdown_lines(const std::vector<TopdownShare>& shares) {
    std::vector<std::string> out;
    size_t w = 0;
    for (const TopdownShare& s : shares) w = std::max(w, s.name.size() + (s.level == 2 ? 2 : 0));
    for (const TopdownShare& s : shares) {
        std::string l = (s.level == 2 ? "  " : "") + s.name;
        l.append(w + 1 - l.size(), ' ');
        char pct[32];
        std::snprintf(pct, sizeof pct, "%5.1f%%", s.percent);
        l += pct;
        const int bars = static_cast<int>(std::lround(std::clamp(s.percent, 0.0, 100.0) / 2.5));
        if (bars > 0) {
            l += "  ";
            for (int i = 0; i < bars; ++i) l += "\xE2\x96\x88";
        }
        out.push_back(std::move(l));
    }
    return out;
}

std::string topdown_script(const std::string& program, const std::string& args) {
    return "command -v perf >/dev/null 2>&1 || { echo 'blit: no perf'; exit 0; }; "
           "g=; l=$(perf list metricgroups 2>/dev/null); case \"$l\" in *PipelineL1*) g=PipelineL1,PipelineL2 ;; *TopdownL1*) g=TopdownL1,TopdownL2 ;; esac; "
           "if [ -z \"$g\" ]; then echo 'blit: no top-down metrics'; exit 0; fi; f=$(mktemp) && e=$(mktemp) && perf stat -j -M \"$g\" -o \"$f\" -- " +
           program + (args.empty() ? "" : " " + args) + " >/dev/null 2>\"$e\"; echo \"blit: groups $g\"; cat \"$f\"; echo; sed -n '/[^ ]/{s/^/blit: said /p;q;}' \"$e\"; rm -f \"$f\" \"$e\"";
}

std::string topdown_said(std::string_view out) {
    constexpr std::string_view kSaid = "blit: said ";
    const size_t at = out.find(kSaid);
    if (at == std::string_view::npos) return {};
    const std::string_view line = out.substr(at + kSaid.size());
    return std::string(line.substr(0, std::min(line.find('\n'), size_t{300})));
}

std::string topdown_summary(const std::vector<TopdownShare>& shares) {
    std::string out;
    for (size_t i = 0; i < shares.size(); ++i) {
        const TopdownShare& s = shares[i];
        if (s.level != 1) continue;
        char pct[32];
        std::snprintf(pct, sizeof pct, " %.1f%%", s.percent);
        std::string name = s.name;
        if (!out.empty() && name.size() > 1 && !std::isupper(static_cast<unsigned char>(name[1]))) name[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
        out += (out.empty() ? "" : " \xC2\xB7 ") + name + pct;
        std::string parts;
        for (size_t j = i + 1; j < shares.size() && shares[j].level == 2; ++j) {
            std::snprintf(pct, sizeof pct, " %.1f%%", shares[j].percent);
            parts += (parts.empty() ? "" : ", ") + shares[j].name + pct;
        }
        if (!parts.empty() && i == 0) out += " (" + parts + ")";  // (the largest's parts: where to look first)
    }
    return out;
}

}  // namespace blit
