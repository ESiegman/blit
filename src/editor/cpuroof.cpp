// (cpuroof.hpp)
#include "cpuroof.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <set>

#include "countergroups.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
constexpr size_t at(RoofCount c) { return static_cast<size_t>(c); }
constexpr const char* kLevel[] = {"", "", "", "L2", "L3", "DRAM"};
constexpr RoofCount kBytesFrom[] = {RoofCount::kL2, RoofCount::kL3, RoofCount::kDram};

constexpr const char* kSpeculative = "operations are counted as they are started, those thrown away after a wrong guess too";
constexpr const char* kDemand = "what the hardware fetched ahead of need, and what was written back, is not counted";
constexpr const char* kWhole = "counted at the memory itself: every program's";

template <class Fn>
void each_line(std::string_view text, const Fn& fn) {
    for (size_t p = 0; p < text.size();) {
        const size_t nl = std::min(text.find('\n', p), text.size());
        fn(text.substr(p, nl - p));
        p = nl + 1;
    }
}

bool has(const std::vector<std::string>& list, std::string_view s) { return std::ranges::find(list, s) != list.end(); }

// LIKWID's groups that count a thing, in the order they are looked for, and
// what the metric is called (its start) and is in.
struct LikwidSource {
    RoofCount what;
    std::vector<std::vector<const char*>> groups;  // each: all of them, a run each
    const char *metric, *unit;
};
const std::vector<LikwidSource>& likwid_sources() {
    static const std::vector<LikwidSource> k = {
        {RoofCount::kDouble, {{"MEM_DP"}, {"FLOPS_DP"}}, "DP", "MFLOP/s"},
        {RoofCount::kSingle, {{"MEM_SP"}, {"FLOPS_SP"}}, "SP", "MFLOP/s"},
        {RoofCount::kL2, {{"L2"}, {"L2CACHE"}}, "L2 data volume", "GBytes"},
        {RoofCount::kL3, {{"L3"}, {"L3CACHE"}}, "L3 data volume", "GBytes"},
        {RoofCount::kDram, {{"MEM_DP"}, {"MEM_SP"}, {"MEM"}, {"MEM1", "MEM2"}}, "Memory data volume", "GBytes"},
    };
    return k;
}

std::string gflops(double v) { return chart_number(v / 1e9) + " GFLOP/s"; }
std::string gbytes(double v) { return chart_number(v / 1e9) + " GB/s"; }
std::string figure(double v) { return std::format("{:.3g}", v); }
std::string size_words(double b) { return b >= 1048576 ? figure(b / 1048576) + " MB" : figure(b / 1024) + " KB"; }

// The peak a program's operations are held to: its precision's, where that is known.
const char* peak_of(const RoofMeasure& m) {
    const double d = m.count[at(RoofCount::kDouble)], s = m.count[at(RoofCount::kSingle)];
    return !std::isnan(s) && s > (std::isnan(d) ? 0 : d) ? "sp vector" : "dp vector";
}
double ceiling(const std::map<std::string, double>& of, const std::string& name) {
    const auto it = of.find(name);
    return it == of.end() ? kNone : it->second;
}

}  // namespace

const char* roof_count_words(RoofCount c) {
    switch (c) {
        case RoofCount::kDouble: return "double-precision operations";
        case RoofCount::kSingle: return "single-precision operations";
        case RoofCount::kFlops: return "floating-point operations";
        case RoofCount::kL2: return "bytes from L2 or past it";
        case RoofCount::kL3: return "bytes from L3 or past it";
        case RoofCount::kDram: return "bytes from memory";
    }
    return "";
}

const std::vector<RoofSource>& roof_sources() {
    using enum RoofCount;
    constexpr auto kLine = RoofEvent::kLine;
    constexpr auto kVector = RoofEvent::kVector;
    static const std::vector<RoofSource> k = {
        // Intel's (Broadwell and later), with 512-bit vectors and without.
        {kDouble, {{"fp_arith_inst_retired.scalar_double"}, {"fp_arith_inst_retired.128b_packed_double", 2}, {"fp_arith_inst_retired.256b_packed_double", 4}, {"fp_arith_inst_retired.512b_packed_double", 8}}, ""},
        {kDouble, {{"fp_arith_inst_retired.scalar_double"}, {"fp_arith_inst_retired.128b_packed_double", 2}, {"fp_arith_inst_retired.256b_packed_double", 4}}, ""},
        {kSingle, {{"fp_arith_inst_retired.scalar_single"}, {"fp_arith_inst_retired.128b_packed_single", 4}, {"fp_arith_inst_retired.256b_packed_single", 8}, {"fp_arith_inst_retired.512b_packed_single", 16}}, ""},
        {kSingle, {{"fp_arith_inst_retired.scalar_single"}, {"fp_arith_inst_retired.128b_packed_single", 4}, {"fp_arith_inst_retired.256b_packed_single", 8}}, ""},
        // AMD's: Zen 5 by precision, the Zens before it together.
        {kDouble, {{"fp_ret_sse_avx_ops.scalar_double_flops"}, {"fp_ret_sse_avx_ops.packed_double_flops"}}, ""},
        {kSingle, {{"fp_ret_sse_avx_ops.scalar_single_flops"}, {"fp_ret_sse_avx_ops.packed_single_flops"}}, ""},
        {kFlops, {{"fp_ret_sse_avx_ops.all"}}, ""},
        // Arm's: by precision (A64FX, Armv9's later cores), together (Neoverse V1, N2, V2).
        {kDouble, {{"fp_dp_fixed_ops_spec"}, {"fp_dp_scale_ops_spec", 1, kVector}}, kSpeculative},
        {kSingle, {{"fp_sp_fixed_ops_spec"}, {"fp_sp_scale_ops_spec", 1, kVector}}, kSpeculative},
        {kFlops, {{"fp_fixed_ops_spec"}, {"fp_scale_ops_spec", 1, kVector}}, kSpeculative},

        // Lines brought into L1: Zen 4 and 5, Zen 3, Intel's, Arm's, whatever perf calls L1's misses.
        {kL2, {{"ls_any_fills_from_sys.all", 1, kLine}}, ""},
        {kL2, {{"ls_any_fills_from_sys.lcl_l2", 1, kLine}, {"ls_any_fills_from_sys.int_cache", 1, kLine}, {"ls_any_fills_from_sys.ext_cache_local", 1, kLine}, {"ls_any_fills_from_sys.ext_cache_remote", 1, kLine}, {"ls_any_fills_from_sys.mem_io_local", 1, kLine}, {"ls_any_fills_from_sys.mem_io_remote", 1, kLine}}, ""},
        {kL2, {{"l1d.replacement", 1, kLine}}, ""},
        {kL2, {{"l1d_cache_refill", 1, kLine}}, ""},
        {kL2, {{"L1-dcache-load-misses", 1, kLine}}, "of loads only"},
        // Lines from past L2.
        {kL3, {{"ls_any_fills_from_sys.local_ccx", 1, kLine}, {"ls_any_fills_from_sys.near_cache", 1, kLine}, {"ls_any_fills_from_sys.far_cache", 1, kLine}, {"ls_any_fills_from_sys.dram_io_near", 1, kLine}, {"ls_any_fills_from_sys.dram_io_far", 1, kLine}}, "what was fetched ahead into L2 and found there is counted as L2's"},
        {kL3, {{"ls_any_fills_from_sys.int_cache", 1, kLine}, {"ls_any_fills_from_sys.ext_cache_local", 1, kLine}, {"ls_any_fills_from_sys.ext_cache_remote", 1, kLine}, {"ls_any_fills_from_sys.mem_io_local", 1, kLine}, {"ls_any_fills_from_sys.mem_io_remote", 1, kLine}}, "what was fetched ahead into L2 and found there is counted as L2's"},
        {kL3, {{"l2_lines_in.all", 1, kLine}}, ""},
        {kL3, {{"l2d_cache_refill", 1, kLine}}, ""},
        // Memory: at its controllers, where perf may count the whole machine;
        // else what the cores had from it.
        {kDram, {{"uncore_imc/cas_count_read/"}, {"uncore_imc/cas_count_write/"}}, kWhole},
        {kDram, {{"uncore_imc_free_running/data_read/"}, {"uncore_imc_free_running/data_write/"}}, kWhole},
        {kDram, {{"uncore_imc/data_reads/"}, {"uncore_imc/data_writes/"}}, kWhole},
        {kDram, {{"umc_cas_cmd.all", 64}}, kWhole},
        {kDram, {{"ls_any_fills_from_sys.dram_io_near", 1, kLine}, {"ls_any_fills_from_sys.dram_io_far", 1, kLine}}, kDemand},
        {kDram, {{"ls_any_fills_from_sys.mem_io_local", 1, kLine}, {"ls_any_fills_from_sys.mem_io_remote", 1, kLine}}, kDemand},
        {kDram, {{"longest_lat_cache.miss", 1, kLine}}, kDemand},
        {kDram, {{"ll_cache_miss_rd", 1, kLine}}, "what was written back is not counted"},
        {kDram, {{"LLC-load-misses", 1, kLine}}, kDemand},
    };
    return k;
}

// ---------------------------------------------------------------- what can be counted

std::string roof_probe_script() {
    std::set<std::string> all;
    std::string names;
    for (const RoofSource& s : roof_sources())
        for (const RoofEvent& e : s.events)
            if (all.insert(e.name).second) names += std::string(" ") + e.name;
    // Each asked for alone: perf refuses a whole list for one name it does not know.
    return "echo \"blit: line $(cat /sys/devices/system/cpu/cpu0/cache/index0/coherency_line_size 2>/dev/null)\"; "
           "echo \"blit: vector $(cat /proc/sys/abi/sve_default_vector_length 2>/dev/null)\"; "
           "for c in cc gcc clang; do command -v $c >/dev/null 2>&1 && echo 'blit: compiler' && break; done; "
           "if command -v perf >/dev/null 2>&1; then echo 'blit: perf'; w=; for e in" +
           names +
           "; do if o=$(LC_ALL=C perf stat -e \"$e\" -- true 2>&1); then case \"$o\" in *'not supported'*|*'not counted'*) ;; *) echo \"blit: has $e\" ;; esac; "
           "else case \"$o\" in *aranoid*|*ermission*) w=$(printf '%s\\n' \"$o\" | grep -m1 -iE 'paranoid|permission') ;; esac; fi; done; "
           "if [ -n \"$w\" ]; then echo \"blit: why $w\"; fi; fi; "
           "if command -v likwid-perfctr >/dev/null 2>&1; then echo 'blit: likwid'; likwid-perfctr -a 2>/dev/null; fi";
}

RoofProbe roof_probe(std::string_view text) {
    RoofProbe p;
    each_line(text, [&](std::string_view l) {
        if (p.likwid || !l.starts_with("blit: ")) return;
        l.remove_prefix(6);
        const std::string rest(l.substr(std::min(l.find(' ') + 1, l.size())));
        if (l == "perf") p.perf = true;
        else if (l == "likwid") p.likwid = true;
        else if (l == "compiler") p.compiler = true;
        else if (l.starts_with("has ")) p.events.push_back(rest);
        else if (l.starts_with("why ")) p.why = rest;
        else if (const int n = std::atoi(rest.c_str()); n > 0 && l.starts_with("line ")) p.line = static_cast<u32>(n);
        else if (n > 0 && l.starts_with("vector ")) p.vector_bits = static_cast<u32>(n) * 8;
    });
    if (const size_t from = text.find("blit: likwid\n"); from != std::string_view::npos)
        for (const CounterTool& t : counter_tools())
            if (std::string_view(t.program) == "likwid-perfctr")
                for (const CounterGroup& g : t.groups(text.substr(from + 13))) p.groups.push_back(g.name);
    return p;
}

RoofPlan roof_plan(RoofProbe probe) {
    RoofPlan plan;
    plan.probe = std::move(probe);
    const RoofProbe& p = plan.probe;
    std::array<bool, kRoofCounts> done{};
    const std::vector<RoofSource>& all = roof_sources();
    for (size_t i = 0; i < all.size(); ++i) {
        const RoofSource& s = all[i];
        // (By precision where that is known, not all together too.)
        if (done[at(s.what)] || (s.what == RoofCount::kFlops && done[at(RoofCount::kDouble)] && done[at(RoofCount::kSingle)])) continue;
        if (!std::ranges::all_of(s.events, [&](const RoofEvent& e) { return has(p.events, e.name); })) continue;
        done[at(s.what)] = true;
        plan.sources.push_back(i);
    }
    if (done[at(RoofCount::kFlops)]) {
        done[at(RoofCount::kDouble)] = done[at(RoofCount::kSingle)] = true;
        std::erase_if(plan.sources, [&](size_t i) { return all[i].what == RoofCount::kDouble || all[i].what == RoofCount::kSingle; });
    }
    for (const LikwidSource& s : likwid_sources()) {
        if (done[at(s.what)]) continue;
        // (One asked for already, for something else, first.)
        const auto there = [&](const auto& set, bool asked) { return std::ranges::all_of(set, [&](const char* g) { return has(asked ? plan.groups : p.groups, g); }); };
        const auto it = std::ranges::find_if(s.groups, [&](const auto& set) { return there(set, true); });
        const auto use = it != s.groups.end() ? it : std::ranges::find_if(s.groups, [&](const auto& set) { return there(set, false); });
        if (use == s.groups.end()) continue;
        done[at(s.what)] = true;
        for (const char* g : *use)
            if (!has(plan.groups, g)) plan.groups.push_back(g);
    }
    return plan;
}

// ---------------------------------------------------------------- the program counted

std::string roof_count_script(const RoofPlan& plan, const std::string& program, const std::string& args) {
    std::string s;
    if (plan.probe.perf) {
        std::string events = "task-clock,duration_time";
        std::set<std::string> asked;
        for (const size_t i : plan.sources)
            for (const RoofEvent& e : roof_sources()[i].events)
                if (asked.insert(e.name).second) events += std::string(",") + e.name;
        s = "f=$(mktemp) && e=$(mktemp) && LC_ALL=C perf stat -j -e " + sh_word(events) + " -o \"$f\" -- " + program + (args.empty() ? "" : " " + args) +
            " >/dev/null 2>\"$e\"; echo \"blit: status $?\"; echo 'blit: perf'; cat \"$f\"; head -n 5 \"$e\" | sed 's/^/blit: err /'; rm -f \"$f\" \"$e\"; ";
    }
    for (const std::string& g : plan.groups)
        for (const CounterTool& t : counter_tools())
            if (std::string_view(t.program) == "likwid-perfctr") s += "echo 'blit: likwid " + g + "'; " + t.run(g, program, args) + "; ";
    return s;
}

RoofMeasure::RoofMeasure() { count.fill(kNone); }
bool RoofMeasure::has(RoofCount c) const { return !std::isnan(count[at(c)]); }

RoofMeasure roof_measure(const RoofPlan& plan, std::string_view text) {
    RoofMeasure m;
    const size_t first = std::min(text.find("blit: likwid "), text.size());
    const std::string_view perf = text.substr(0, first);
    if (const size_t s = text.find("blit: status "); s != std::string_view::npos) m.status = std::atoi(std::string(text.substr(s + 13, 8)).c_str());
    const CounterReading r = perf_stat_read(perf);
    m.seconds = r.seconds;
    const auto event = [&](std::string_view name) -> const CounterValue* {
        const auto it = std::ranges::find(r.events, name, &CounterValue::name);
        return it == r.events.end() ? nullptr : &*it;
    };
    if (const CounterValue* t = event("task-clock"); t && !std::isnan(t->total())) m.cpu_seconds = t->total() / 1e3;  // (ms)
    for (const size_t i : plan.sources) {
        const RoofSource& s = roof_sources()[i];
        double sum = 0;
        std::string by;
        for (const RoofEvent& e : s.events) {
            const CounterValue* v = event(e.name);
            const double n = v ? v->total() : kNone;
            if (std::isnan(n)) m.missing.push_back(e.name);
            const double each = e.unit == RoofEvent::kLine ? plan.probe.line : e.unit == RoofEvent::kVector ? std::max(1.0, plan.probe.vector_bits / 128.0) : 1;
            const double bytes = v && v->unit == "MiB" ? 1048576 : v && v->unit == "KiB" ? 1024 : v && v->unit == "GiB" ? 1073741824 : 1;
            sum += n * e.times * each * bytes;
            by += (by.empty() ? "" : " + ") + std::string("`") + e.name + "`";
        }
        if (std::isnan(sum)) continue;
        m.count[at(s.what)] = sum, m.by[at(s.what)] = by, m.note[at(s.what)] = s.note;
    }
    for (size_t p = first; p < text.size();) {
        const size_t next = std::min(text.find("blit: likwid ", p + 1), text.size());
        const std::string_view its = text.substr(p, next - p);
        p = next;
        for (const CounterTool& t : counter_tools()) {
            if (std::string_view(t.program) != "likwid-perfctr") continue;
            const CounterReading l = t.read(its);
            if (!l.error.empty()) {
                if (m.error.empty()) m.error = l.error;
                continue;
            }
            if (m.seconds <= 0) m.seconds = l.seconds;
            if (const CounterValue* u = l.metric("Runtime unhalted", "s"); u && m.cpu_seconds <= 0 && !std::isnan(u->total())) m.cpu_seconds = u->total();
            for (const LikwidSource& s : likwid_sources()) {
                if (std::ranges::any_of(plan.sources, [&](size_t i) { return roof_sources()[i].what == s.what || (s.what <= RoofCount::kSingle && roof_sources()[i].what == RoofCount::kFlops); })) continue;
                if (std::ranges::none_of(s.groups, [&](const auto& set) { return std::ranges::find(set, l.group, [](const char* g) { return std::string(g); }) != set.end(); })) continue;
                // ("DP (FP+SVE512)": one a vector length: this machine's.)
                const std::string own = "SVE" + std::to_string(plan.probe.vector_bits) + ")";
                const CounterValue* found = nullptr;
                for (const CounterValue& v : l.metrics)
                    if (v.unit == s.unit && (v.name == s.metric || v.name.starts_with(std::string(s.metric) + " (")) && (!found || v.name.ends_with(own))) found = &v;
                if (!found || std::isnan(found->total())) continue;
                double& to = m.count[at(s.what)];
                const double n = s.what <= RoofCount::kSingle ? found->total() * 1e6 * l.seconds : found->total() * 1e9;
                const std::string name = "LIKWID's " + l.group;
                if (m.by[at(s.what)].find(name) != std::string::npos) continue;
                if (std::isnan(to)) to = n;
                else if (s.what > RoofCount::kSingle && !l.group.ends_with("P") && m.by[at(s.what)].starts_with("LIKWID's MEM") && !m.by[at(s.what)].ends_with("P")) to += n;  // (MEM1's channels, then MEM2's)
                else continue;
                m.by[at(s.what)] += (m.by[at(s.what)].empty() ? "" : " + ") + name;
                m.note[at(s.what)] = "every program's";
            }
        }
    }
    if (r.events.empty() && m.seconds <= 0 && m.error.empty()) {
        const size_t e = text.find("blit: err ");
        m.error = e == std::string_view::npos ? "nothing was counted" : std::string(text.substr(e + 10, text.find('\n', e) - e - 10));
    }
    return m;
}

double RoofMeasure::flops() const {
    if (has(RoofCount::kFlops)) return count[at(RoofCount::kFlops)];
    const double d = count[at(RoofCount::kDouble)], s = count[at(RoofCount::kSingle)];
    return std::isnan(d) ? s : std::isnan(s) ? d : d + s;
}
double RoofMeasure::rate() const { return seconds > 0 ? flops() / seconds : kNone; }
double RoofMeasure::intensity(RoofCount from) const {
    const double b = count[at(from)];
    return b > 0 ? flops() / b : kNone;
}
u32 RoofMeasure::threads() const { return seconds > 0 && cpu_seconds > 0 ? std::max(1u, static_cast<u32>(std::ceil(cpu_seconds / seconds - 0.2))) : 1; }

// ---------------------------------------------------------------- the ceilings

std::string roof_bench_script(u32 threads) {
    // For this CPU: by the first of the two that this compiler takes; and its
    // widest vectors, where it would hold back from them.
    return "c=; for x in \"$CC\" cc gcc clang; do [ -n \"$x\" ] && command -v \"$x\" >/dev/null 2>&1 && c=$x && break; done; "
           "if [ -z \"$c\" ]; then echo 'blit: no compiler'; exit 0; fi; d=$(mktemp -d) && cd \"$d\" || exit 1\n"
           "cat >roof.c <<'BLIT_ROOF_END'\n" +
           std::string(roof_bench_source()) +
           "\nBLIT_ROOF_END\n"
           "f=; for x in -march=native -mcpu=native; do if $c $x -Werror -E -x c /dev/null >/dev/null 2>&1; then f=$x; break; fi; done; "
           "$c $f -mprefer-vector-width=512 -Werror -E -x c /dev/null >/dev/null 2>&1 && f=\"$f -mprefer-vector-width=512\"; f=\"$f -O3 -ffp-contract=fast\"; "
           "if $c $f -fno-tree-vectorize -fno-tree-slp-vectorize -DONE_AT_A_TIME -c roof.c -o one.o 2>err && $c $f roof.c one.o -o roof -pthread 2>err; then ./roof " +
           std::to_string(threads) + "; else head -n 3 err | sed 's/^/blit: err /'; fi; cd /; rm -rf \"$d\"";
}

RoofCeilings roof_ceilings(std::string_view text) {
    RoofCeilings c;
    bool done = false;
    each_line(text, [&](std::string_view l) {
        if (l == "blit: no compiler") c.error = "there is no C compiler to build the program that measures them (cc)";
        else if (l.starts_with("blit: err ") && c.error.empty()) c.error = l.substr(10);
        else if (l == "roof done") done = true;
        if (!l.starts_with("roof ")) return;
        l.remove_prefix(5);
        const size_t kind = l.find(' '), last = l.rfind(' ');
        if (kind == std::string_view::npos) return;
        const std::string_view word = l.substr(0, kind);
        const double v = std::strtod(std::string(l.substr(last + 1)).c_str(), nullptr);
        if (!(v > 0) || !std::isfinite(v)) return;
        if (word == "cores") c.cores = static_cast<u32>(v);
        else if (word == "threads") c.threads = static_cast<u32>(v);
        else if (last > kind) (word == "peak" ? c.peak : word == "read" ? c.read : c.size)[std::string(l.substr(kind + 1, last - kind - 1))] = v;
    });
    if (c.error.empty() && !done) c.error = c.empty() ? "the program that measures them did not run" : "the program that measures them did not end";
    return c;
}

// ---------------------------------------------------------------- the two together

std::vector<RoofPoint> roof_points(const RoofCeilings& c, const RoofMeasure& m) {
    std::vector<RoofPoint> out;
    if (!(m.flops() > 0) || !(m.rate() > 0)) return out;
    for (const RoofCount from : kBytesFrom) {
        const double x = m.intensity(from);
        if (!std::isfinite(x) || x <= 0) continue;
        RoofPoint p;
        p.from = from, p.intensity = x, p.rate = m.rate();
        const double peak = ceiling(c.peak, peak_of(m)), by = x * ceiling(c.read, kLevel[at(from)]);
        p.by_level = by < peak || std::isnan(peak);
        p.bound = p.by_level ? by : peak;  // (NaN: neither is known)
        out.push_back(p);
    }
    return out;
}

bool roof_chart(const RoofCeilings& c, const RoofMeasure& m, const std::string& name, Chart* out) {
    *out = Chart{};
    const std::vector<RoofPoint> points = roof_points(c, m);
    if (c.empty() && points.empty()) return false;
    out->title = name + (c.threads ? " under the ceilings of " + std::to_string(c.threads) + (c.threads == 1 ? " core" : " cores") : "");
    out->x.log = out->y.log = true;
    out->x.title = "Operations for each byte read (FLOP/byte)";
    out->y.title = "GFLOP/s";
    double xlo = 1.0 / 64, xhi = 64, ylo = INFINITY, yhi = 0, top = 0;
    for (const RoofPoint& p : points) {
        ChartSeries s;
        s.kind = ChartSeries::kMarkers;
        s.name = std::string("from ") + kLevel[at(p.from)];
        s.x.push_back(p.intensity), s.y.push_back(p.rate / 1e9);
        out->series.push_back(std::move(s));
        xlo = std::min(xlo, p.intensity / 2), xhi = std::max(xhi, p.intensity * 2);
        ylo = std::min(ylo, p.rate / 2e9), yhi = std::max(yhi, p.rate / 5e8);
    }
    for (const auto& [n, v] : c.peak) top = std::max(top, v / 1e9);
    double fastest = 0;
    for (const auto& [n, v] : c.read) fastest = std::max(fastest, v / 1e9);
    if (top > 0) {
        for (const auto& [n, v] : c.read) {
            const double b = v / 1e9;
            out->rules.push_back({xlo, xlo * b, top / b, top, n + " " + gbytes(v), kMdMuted, false, 0.02f});
            ylo = std::min(ylo, xlo * b);
        }
        const std::string own = peak_of(m);
        for (const auto& [n, v] : c.peak) {
            const bool vector = n.ends_with("vector");
            const std::string say = std::string(n.starts_with("dp") ? "double" : "single") + (vector ? ", vectors " : ", one at a time ") + gflops(v);
            if (n == "sp scalar") continue;  // (as the doubles' one at a time)
            out->rules.push_back({fastest > 0 ? v / 1e9 / fastest : xlo, v / 1e9, xhi, v / 1e9, say, kMdMuted, n != own});
        }
        yhi = std::max(yhi, top * 3);
    }
    if (!std::isfinite(ylo) || yhi <= 0) return false;
    if (out->series.empty()) {  // (the ceilings alone: a chart of no point is none)
        ChartSeries s;
        s.kind = ChartSeries::kLine;
        s.x.push_back(xlo), s.y.push_back(yhi);
        out->series.push_back(std::move(s));
    }
    out->x.lo = xlo, out->x.hi = xhi, out->y.lo = ylo, out->y.hi = yhi;
    return true;
}

std::string roof_said(const RoofCeilings& c, const RoofMeasure& m) {
    if (std::isnan(m.flops())) return "its operations are not counted here, so it has no place under the ceilings";
    if (!(m.flops() > 0)) return "no floating-point operation was counted: a roofline says nothing of it";
    const std::vector<RoofPoint> points = roof_points(c, m);
    if (points.empty()) return gflops(m.rate()) + "; the bytes it read are not counted here";
    // The level that holds it closest: the one it reached most of.
    const RoofPoint* near = nullptr;
    for (const RoofPoint& p : points)
        if (std::isfinite(p.bound) && (!near || p.rate / p.bound > near->rate / near->bound)) near = &p;
    if (!near) return gflops(m.rate()) + ", " + figure(points.back().intensity) + " operations for each byte from " + kLevel[at(points.back().from)];
    return std::format("{}, {:.0f}% of what {} allows", gflops(near->rate), 100 * near->rate / near->bound,
                       near->by_level ? std::string(near->from == RoofCount::kDram ? "memory" : kLevel[at(near->from)]) + "'s bandwidth" : std::string("the peak"));
}

std::string roof_markdown(const RoofPlan& plan, const RoofCeilings& c, const RoofMeasure& m, const std::string& name) {
    std::string md = "# Roofline: " + name + "\n\n";
    if (!m.error.empty()) md += "Not counted: " + m.error + ".\n\n";
    if (m.seconds > 0) {
        std::string said = roof_said(c, m);
        md += "It ran for " + figure(m.seconds) + " s" + (m.cpu_seconds > 0 ? ", " + figure(m.cpu_seconds / m.seconds) + " CPUs busy" : "") + (m.status ? ", and ended with status " + std::to_string(m.status) : "") + ": " + said + ".\n\n";
    }
    const std::vector<RoofPoint> points = roof_points(c, m);
    if (!points.empty()) {
        md += "| Bytes from | FLOP/byte | Did | Could do | Reached | Held by |\n|---|---:|---:|---:|---:|---|\n";
        for (const RoofPoint& p : points)
            md += std::string("| ") + kLevel[at(p.from)] + " | " + figure(p.intensity) + " | " + gflops(p.rate) + " | " + (std::isfinite(p.bound) ? gflops(p.bound) + " | " + std::format("{:.0f}%", 100 * p.rate / p.bound) + " | " + (p.by_level ? std::string(kLevel[at(p.from)]) + "'s bandwidth" : std::string("the peak")) : std::string("\xE2\x80\x94 | \xE2\x80\x94 | \xE2\x80\x94")) + " |\n";
        md += "\nHeld by a bandwidth: doing more with each byte (blocking for a cache, fewer passes over the data) raises the ceiling itself. Held by the peak: only better use of the units (vectors, multiply-adds) helps.\n\n";
    }
    md += "## Counted\n\n| What | Count | By |\n|---|---:|---|\n";
    std::string none;
    for (size_t i = 0; i < kRoofCounts; ++i) {
        const RoofCount what = static_cast<RoofCount>(i);
        const bool flops = what <= RoofCount::kFlops;
        if (m.has(what)) md += std::string("| ") + roof_count_words(what) + " | " + counter_amount(m.count[i]) + (flops ? "" : "B") + " | " + m.by[i] + (m.note[i].empty() ? "" : " (" + m.note[i] + ")") + " |\n";
        else if (!flops || (what == RoofCount::kFlops && std::isnan(m.flops()))) none += (none.empty() ? "" : ", ") + std::string(roof_count_words(what));
    }
    if (!none.empty()) {
        md += "\nMissing here: " + none + ". ";
        if (!plan.probe.perf && !plan.probe.likwid) md += "Neither perf nor LIKWID is installed.";
        else if (!plan.probe.why.empty()) md += "perf may not count them as you: " + plan.probe.why + ".";
        else md += std::string("This CPU, or this machine, has no event for them that ") + (plan.probe.perf ? "perf" : "LIKWID") + (plan.probe.perf && plan.probe.likwid ? " or LIKWID" : "") + " knows (a virtual machine often has no counters).";
        md += "\n";
    }
    if (!m.missing.empty()) {
        md += "\nAsked for and not counted:";
        for (const std::string& e : m.missing) md += " `" + e + "`";
        md += ".\n";
    }
    md += "\n## Ceilings\n\n";
    if (c.empty()) return md + "Not measured: " + c.error + ".\n";
    md += "Measured on this machine, with " + std::to_string(c.threads) + (c.threads == 1 ? " core" : " cores") + " of " + std::to_string(c.cores) + ", as many as it kept busy.\n\n| Ceiling | |\n|---|---:|\n";
    for (const auto& [n, words] : {std::pair("dp vector", "Double precision, whole vectors"), std::pair("sp vector", "Single precision, whole vectors"), std::pair("dp scalar", "Double precision, one at a time"), std::pair("sp scalar", "Single precision, one at a time")})
        if (c.peak.contains(n)) md += std::string("| ") + words + " | " + gflops(c.peak.at(n)) + " |\n";
    for (const char* n : {"L1", "L2", "L3", "DRAM"})
        if (c.read.contains(n)) md += std::string("| Read from ") + (n == std::string_view("DRAM") ? "memory" : n) + (c.size.contains(n) ? " (" + size_words(c.size.at(n)) + ")" : "") + " | " + gbytes(c.read.at(n)) + " |\n";
    if (!c.read.contains("L2")) md += "\nThis machine does not say how large its caches are, so only its memory was measured.\n";
    if (!c.error.empty()) md += "\nNot all of them: " + c.error + ".\n";
    return md;
}

}  // namespace blit
