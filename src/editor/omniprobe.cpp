#include "omniprobe.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <tuple>

#include "json.hpp"
#include "mdtext.hpp"

namespace blit {

namespace {

std::string num(u64 v) {
    // (Thousands grouped: 63,488.)
    std::string s = std::to_string(v), o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i && (s.size() - i) % 3 == 0) o += ',';
        o += s[i];
    }
    return o;
}

u64 u(json::Value v) { return v.is_number() && v.number() > 0 ? static_cast<u64>(v.number()) : 0; }

}  // namespace

std::string omniprobe_kernel(std::string_view name) {
    std::string k(name);
    for (const char* tail : {" [clone .kd]", ".kd"})
        if (k.ends_with(tail)) {
            k.resize(k.size() - std::string_view(tail).size());
            break;
        }
    return k;
}

OpReport omniprobe_read(std::string_view text) {
    OpReport r;
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
        r.error = "it wrote an empty report";
        return r;
    }
    json::Doc d;
    if (!d.parse(std::string(text))) {
        r.error = "not Omniprobe's JSON (" + d.error_where() + ")";
        return r;
    }
    const json::Value root = d.root();
    if (!root.is_array()) {
        r.error = "not Omniprobe's JSON: no list of dispatches";
        return r;
    }
    for (json::Value dv : root) {
        if (!dv.is_object()) continue;
        OpDispatch dp;
        dp.kernel = std::string(dv["kernel"].str());
        dp.id = u(dv["dispatch_id"]);
        if (const json::Value gi = dv["metadata"]["gpu_info"]; gi.is_object()) {
            if (r.arch.empty()) r.arch = std::string(gi["architecture"].str());
            if (!r.line_bytes) r.line_bytes = static_cast<u32>(u(gi["cache_line_size"]));
        }
        for (json::Value av : dv["accesses"]) {
            if (!av.is_object()) continue;
            OpAccess a;
            a.file = std::string(av["source_file"].str());
            if (a.file.starts_with('<')) a.file.clear();  // ("<unknown source file>": a program built without -g)
            a.line = static_cast<u32>(u(av["line"]));
            a.col = static_cast<u32>(u(av["column"]));
            a.space = std::string(av["memory_space"].str());
            a.type = std::string(av["access_type"].str());
            a.runs = u(av["execution_count"]);
            a.bytes = static_cast<u32>(u(av["isa_bytes"]));
            if (!a.bytes) a.bytes = static_cast<u32>(u(av["ir_bytes"]));
            a.isa = std::string(av["isa_instruction"].str());
            a.needed = u(av["cache_lines_needed"]);
            a.used = u(av["cache_lines_used"]);
            a.excess = u(av["excess_cache_lines"]);
            if (!a.excess && a.used > a.needed) a.excess = a.used - a.needed;
            a.conflicts = u(av["bank_conflicts"]);
            dp.accesses.push_back(std::move(a));
        }
        dp.unplaced = u(dv["unattributed_accesses"]), dp.mixed = u(dv["unanalyzed_flat_accesses"]);
        r.unplaced += dp.unplaced, r.mixed += dp.mixed;
        r.dispatches.push_back(std::move(dp));
    }
    // The findings: by kernel and place, summed over its dispatches.
    std::map<std::tuple<std::string, std::string, u32, u32, std::string, std::string>, OpFinding> by;
    for (const OpDispatch& dp : r.dispatches)
        for (const OpAccess& a : dp.accesses) {
            if (!a.excess && !a.conflicts) continue;
            OpFinding& f = by[{omniprobe_kernel(dp.kernel), a.file, a.line, a.col, a.space, a.type}];
            if (f.kernel.empty()) {
                f.kernel = omniprobe_kernel(dp.kernel);
                f.a = a;
            } else {
                f.a.runs += a.runs, f.a.needed += a.needed, f.a.used += a.used, f.a.excess += a.excess, f.a.conflicts += a.conflicts;
            }
        }
    for (auto& [k, f] : by) {
        const OpAccess& a = f.a;
        // (The kernel's name up to its arguments, for a short message.)
        const std::string shortk = f.kernel.substr(0, f.kernel.find('('));
        if (a.excess) {
            char ratio[32];
            std::snprintf(ratio, sizeof ratio, "%.0f", a.needed ? static_cast<double>(a.used) / static_cast<double>(a.needed) : 0.0);
            f.message = shortk + ": this " + a.type + " is not coalesced: it uses " + num(a.used) + " cache lines where " + num(a.needed) + " would do (" + ratio + "\xC3\x97, " +
                        num(a.excess) + " more)";
        } else {
            f.message = shortk + ": this LDS " + a.type + " has " + num(a.conflicts) + " bank conflicts (lanes waiting on the same bank)";
        }
        f.message += " \xC2\xB7 " + (a.isa.empty() ? std::string() : a.isa + ", ") + "run " + num(a.runs) + (a.runs == 1 ? " time" : " times");
        r.findings.push_back(std::move(f));
    }
    // (The worst first; as bad, in the order of their places.)
    std::ranges::stable_sort(r.findings, [](const OpFinding& x, const OpFinding& y) {
        const u64 wx = std::max(x.a.excess, x.a.conflicts), wy = std::max(y.a.excess, y.a.conflicts);
        if (wx != wy) return wx > wy;
        return std::tie(x.a.file, x.a.line, x.a.col) < std::tie(y.a.file, y.a.line, y.a.col);
    });
    return r;
}

std::string omniprobe_report(const OpReport& r, const std::string& dir) {
    std::string md = "# GPU memory accesses (Omniprobe)\n\n";
    if (!r.error.empty()) return md + "Nothing to show: " + r.error + ".\n";
    auto place = [&](const OpAccess& a) {
        if (a.file.empty()) return std::string("no line");
        std::string shown = a.file;
        if (!dir.empty() && shown.starts_with(dir + "/")) shown = shown.substr(dir.size() + 1);
        const std::string at = std::to_string(a.line) + (a.col ? ":" + std::to_string(a.col) : "");
        return md_line_link(md_escape(shown + ":" + at), a.file, a.line);
    };
    size_t accesses = 0;
    for (const OpDispatch& dp : r.dispatches) accesses += dp.accesses.size();
    md += std::to_string(r.dispatches.size()) + (r.dispatches.size() == 1 ? " kernel dispatch" : " kernel dispatches") + " instrumented, " + std::to_string(accesses) +
          (accesses == 1 ? " access" : " accesses") + " analyzed";
    if (!r.arch.empty()) md += " on " + md_escape(r.arch);
    if (r.line_bytes) md += " (" + std::to_string(r.line_bytes) + "-byte cache lines)";
    md += ".\n\n";
    if (r.dispatches.empty())
        md += "No kernel was instrumented: build the program with Omniprobe's pass plugin (`-fpass-plugin=.../lib/plugins/libAMDGCNSubmitAddressMessages-rocm.so`) and with `-g`, and with ROCm 7: Omniprobe does not see the queues ROCm 10's HIP makes.\n";
    else if (r.findings.empty() && !accesses) md += "Nothing is known of the accesses.\n";
    else if (r.findings.empty()) md += r.unplaced || r.mixed ? "Every access analyzed is coalesced, and none of LDS has bank conflicts.\n" : "Every access is coalesced, and no LDS access has bank conflicts.\n";
    else {
        md += "| Line | Kernel | Access | Cache lines used / needed | Bank conflicts | Runs |\n|---|---|---|---|---|---|\n";
        for (const OpFinding& f : r.findings) {
            const OpAccess& a = f.a;
            md += "| " + place(a) + " | " + md_escape(f.kernel.substr(0, f.kernel.find('('))) + " | " + md_escape(a.space + " " + a.type + (a.isa.empty() ? "" : " (" + a.isa + ")")) + " | " +
                  (a.space == "lds" ? std::string("\xE2\x80\x94") : num(a.used) + " / " + num(a.needed)) + " | " + (a.space == "lds" ? num(a.conflicts) : std::string("\xE2\x80\x94")) + " | " + num(a.runs) + " |\n";
        }
    }
    for (const OpDispatch& dp : r.dispatches) {
        md += "\n## " + md_escape(omniprobe_kernel(dp.kernel)) + " (dispatch " + std::to_string(dp.id) + ")\n\n";
        if (dp.unplaced) md += "- " + num(dp.unplaced) + (dp.unplaced == 1 ? " access" : " accesses") + " left out: no line is known for them (build with `-g`)\n";
        if (dp.mixed) md += "- " + num(dp.mixed) + (dp.mixed == 1 ? " access" : " accesses") + " left out: made through a pointer whose lanes were in several memories at once\n";
        if (dp.accesses.empty()) {
            if (!dp.unplaced && !dp.mixed) md += "No accesses it could attribute to a line.\n";
            continue;
        }
        for (const OpAccess& a : dp.accesses) {
            md += "- " + place(a) + " \xC2\xB7 " + md_escape(a.space + " " + a.type) + ", " + std::to_string(a.bytes) + " bytes" + (a.isa.empty() ? "" : " (" + md_escape(a.isa) + ")") + ", run " + num(a.runs) + " times";
            if (a.space != "lds" && a.used) md += ", " + num(a.used) + " cache lines for " + num(a.needed);
            if (a.conflicts) md += ", " + num(a.conflicts) + " bank conflicts";
            md += "\n";
        }
    }
    return md;
}

}  // namespace blit
