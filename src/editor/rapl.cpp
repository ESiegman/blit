// (rapl.hpp)
#include "rapl.hpp"

#include <cmath>
#include <format>
#include <cstdlib>

#include "amount.hpp"
#include "runfeed.hpp"

namespace blit {

namespace {

// "counter-value" : "12.5" in one of perf's JSON lines.
std::string field(std::string_view line, std::string_view key) {
    const std::string k = "\"" + std::string(key) + "\"";
    size_t at = line.find(k);
    if (at == std::string_view::npos) return {};
    at = line.find(':', at + k.size());
    if (at == std::string_view::npos) return {};
    ++at;
    while (at < line.size() && line[at] == ' ') ++at;
    if (at < line.size() && line[at] == '"') {
        const size_t e = line.find('"', at + 1);
        return std::string(line.substr(at + 1, e == std::string_view::npos ? std::string_view::npos : e - at - 1));
    }
    const size_t e = line.find_first_of(",}", at);
    std::string v(line.substr(at, e == std::string_view::npos ? std::string_view::npos : e - at));
    while (!v.empty() && v.back() == ' ') v.pop_back();
    return v;
}

std::string short_name(const std::string& event) {
    std::string s = event;
    if (s.starts_with("power/")) s.erase(0, 6);
    if (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

const char* domain_words(const std::string& d) {
    if (d == "energy-pkg") return "the CPU package";
    if (d == "energy-cores") return "its cores";
    if (d == "energy-ram") return "memory";
    if (d == "energy-gpu") return "the integrated GPU";
    if (d == "energy-psys") return "the whole SoC";
    return "";
}


std::string joules(double j) {
    if (std::fabs(j) >= 1) return std::format("{:.3g} J", j);
    if (std::fabs(j) >= 1e-3) return std::format("{:.3g} mJ", j * 1e3);
    return std::format("{:.3g} \xC2\xB5J", j * 1e6);
}

}  // namespace

RaplRun rapl_perf_json(std::string_view text) {
    RaplRun r;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.find("\"counter-value\"") == std::string_view::npos) continue;
        const std::string event = field(line, "event"), value = field(line, "counter-value");
        if (value.empty() || value.find_first_of("0123456789") == std::string::npos) {  // ("<not counted>", "<not supported>")
            r.unsupported += event.find("energy") != std::string::npos;
            continue;
        }
        const double v = std::strtod(value.c_str(), nullptr), spread = std::strtod(field(line, "variance").c_str(), nullptr);
        if (event == "duration_time") r.seconds = v / 1e9, r.seconds_spread = spread;
        else if (event.find("energy") != std::string::npos) r.energy.push_back({event, v, field(line, "unit"), spread});
    }
    return r;
}

RaplMeasure rapl_output(std::string_view text) {
    RaplMeasure m;
    std::string run, idle, *into = nullptr;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        if (line == "blit: no rapl") m.no_counters = true;
        else if (line.starts_with("blit: status ")) m.status = std::atoi(line.c_str() + 13);
        else if (line.starts_with("blit: err ")) {
            const std::string e = line.substr(10);
            if (!e.empty() && e != "Error:") m.error += (m.error.empty() ? "" : " ") + e;
        } else if (line == "blit: run") into = &run;
        else if (line == "blit: idle") into = &idle;
        else if (into) *into += line + "\n";
    }
    m.run = rapl_perf_json(run);
    m.idle = rapl_perf_json(idle);
    return m;
}

std::string rapl_script(const std::string& program, const std::string& args, int repeats) {
    // The energy events this machine's power PMU has (their .scale and .unit files left out).
    std::string s =
        "d=${BLIT_RAPL_EVENTS:-/sys/bus/event_source/devices/power/events}; ev=; for e in \"$d\"/energy-*; do case \"$e\" in *.*|*'*') ;; *) ev=\"${ev}power/${e##*/}/,\" ;; esac; done; "
        "if [ -z \"$ev\" ]; then echo 'blit: no rapl'; exit 0; fi; "
        "f=$(mktemp) && g=$(mktemp) && e=$(mktemp) || exit 1; ";
    s += "perf stat -a -r " + std::to_string(repeats) + " -j -e \"${ev}duration_time\" -o \"$f\" -- " + program;
    if (!args.empty()) s += " " + args;
    s += " >/dev/null 2>\"$e\"; echo \"blit: status $?\"; head -n 5 \"$e\" | sed 's/^/blit: err /'; echo 'blit: run'; cat \"$f\"; ";
    // Idle, for as long as one run took: what the machine draws anyway.
    s += "d=$(sed -n 's/.*\"counter-value\" : \"\\([0-9.]*\\)\".*\"event\" : \"duration_time\".*/\\1/p' \"$f\"); "
         "if [ -n \"$d\" ]; then t=$(awk \"BEGIN { print $d / 1e9 }\"); perf stat -a -j -e \"${ev%,}\" -o \"$g\" -- sleep \"$t\" >/dev/null 2>&1; echo 'blit: idle'; cat \"$g\"; fi; "
         "rm -f \"$f\" \"$g\" \"$e\"";
    return s;
}

std::string rapl_why(const RaplMeasure& m) {
    if (m.no_counters) return "this machine has no RAPL energy counters (no power events in /sys/bus/event_source/devices/power): a virtual machine, or a CPU perf doesn't know";
    if (!m.run.empty()) return {};  // (counted: what is in m.error is the program's own)
    // (perf writes its lines only once the program has run: m.error, and the status, are the program's then too.)
    if (m.run.unsupported == 0 && m.run.seconds > 0) return "perf counted none of its energy events";
    if (m.run.unsupported == 0 && (m.status == 127 || m.error.find("not found") != std::string::npos)) return "perf is not installed (linux-perf, or linux-tools for this kernel)";
    if (m.error.find("ermission") != std::string::npos || m.error.find("paranoid") != std::string::npos || m.run.unsupported > 0)
        return "perf may not count the whole machine's energy as you: sudo sysctl kernel.perf_event_paranoid=0 (or give perf CAP_PERFMON)";
    return m.error.empty() ? "perf counted nothing" : m.error;
}

std::string rapl_markdown(const RaplMeasure& m, const std::string& name, const RaplRun& before, int repeats) {
    std::string md = "# Energy: " + name + "\n\n";
    if (const std::string why = rapl_why(m); !why.empty()) return md + "Not measured: " + why + ".\n";
    md += std::to_string(repeats) + " runs, each " + time_text(m.run.seconds * 1e9) + " (\xC2\xB1" + std::format("{:.2g}", m.run.seconds_spread) + "%)";
    if (m.status) md += ", the program ending with status " + std::to_string(m.status);
    md += ". RAPL counts the whole machine, so the machine was then left idle for as long, and what it drew then is taken off.\n\n";
    md += "| Domain | Per run | \xC2\xB1 | Idle for as long | The program's | Its mean power | Since the last time |\n|---|---:|---:|---:|---:|---:|---:|\n";
    bool any = false;
    for (const RaplCount& c : m.run.energy) {
        const std::string d = short_name(c.event);
        double idle = -1;
        for (const RaplCount& i : m.idle.energy)
            if (i.event == c.event) idle = i.value;
        const double own = idle >= 0 ? c.value - idle : c.value;
        any = any || c.value > 0;
        std::string was = "\xE2\x80\x94";
        for (const RaplCount& b : before.energy)
            if (b.event == c.event && b.value > 0) was = std::format("{:+.1f}%", 100 * (c.value - b.value) / b.value);
        const char* words = domain_words(d);
        md += "| " + d + (*words ? std::string(" (") + words + ")" : "") + " | " + joules(c.value) + " | " + std::format("{:.2g}", c.spread) + "% | " + (idle >= 0 ? joules(idle) : "\xE2\x80\x94") + " | " + joules(own) +
              " | " + (m.run.seconds > 0 ? std::format("{:.3g} W", own / m.run.seconds) : "\xE2\x80\x94") + " | " + was + " |\n";
    }
    if (!any) md += "\nEvery counter read 0: a virtual machine's RAPL counters are often there but empty.\n";
    if (before.seconds > 0) md += "\nThe last time each run took " + time_text(before.seconds * 1e9) + " (" + std::format("{:+.1f}%", 100 * (m.run.seconds - before.seconds) / before.seconds) + " now).\n";
    md += "\npkg is the whole CPU package (cores, caches, and the uncore); cores is within it; ram is the memory's, where the CPU counts it; psys is the whole SoC's. Another program running at the same time counts too.\n";
    return md;
}

std::vector<FeedMetric> rapl_metrics(const RaplMeasure& m, const std::string& name) {
    std::vector<FeedMetric> out;
    if (m.status || !rapl_why(m).empty()) return out;
    for (const RaplCount& c : m.run.energy) {
        std::string domain = short_name(c.event);
        if (domain.starts_with("energy-")) domain.erase(0, 7);
        // (perf's +- is the standard error of its runs' mean, in percent of it.)
        if (c.value > 0) out.push_back({"energy: " + name + " (" + domain + ")", c.value, "J", c.spread > 0 ? c.value * c.spread / 100 : -1});
    }
    return out;
}

}  // namespace blit
