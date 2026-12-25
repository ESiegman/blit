#include "gpusample.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "json.hpp"

namespace blit {

namespace {

// A figure as amd-smi writes it: {"value": 1, "unit": "%"}, a bare number,
// or "N/A" (-1).
double figure(json::Value v) {
    if (v.is_object()) v = v["value"];
    if (v.is_number()) return v.number();
    if (v.is_string()) {
        const std::string s(v.str());
        char* end = nullptr;
        const double d = std::strtod(s.c_str(), &end);
        if (end && end != s.c_str()) return d;
    }
    return -1;
}

// The top-level JSON values of a text (amd-smi -w's: a banner, then arrays
// back to back, then one object repeating them), each as its text.
std::vector<std::string_view> values_of(std::string_view text) {
    std::vector<std::string_view> out;
    size_t at = 0;
    while (at < text.size()) {
        const size_t open = text.find_first_of("[{", at);
        if (open == std::string_view::npos) break;
        int depth = 0;
        bool in_str = false, esc = false;
        size_t k = open;
        for (; k < text.size(); ++k) {
            const char c = text[k];
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
                continue;
            }
            if (c == '"') in_str = true;
            else if (c == '[' || c == '{') ++depth;
            else if ((c == ']' || c == '}') && --depth == 0) break;
        }
        if (k >= text.size()) break;  // (cut short)
        out.push_back(text.substr(open, k + 1 - open));
        at = k + 1;
    }
    return out;
}

GpuStat stat_of(json::Value g) {
    GpuStat s;
    s.gpu = static_cast<int>(g["gpu"].integer());
    s.timestamp = g["timestamp"].integer();
    const json::Value u = g["usage"];
    s.busy = figure(u["gfx_activity"]);
    s.mem_busy = figure(u["umc_activity"]);
    s.power = figure(g["power"]["socket_power"]);
    const json::Value t = g["temperature"];
    s.temp_edge = figure(t["edge"]), s.temp_hotspot = figure(t["hotspot"]), s.temp_mem = figure(t["mem"]);
    s.vram_used = figure(g["mem_usage"]["used_vram"]);
    s.vram_total = figure(g["mem_usage"]["total_vram"]);
    s.gfx_clock = figure(g["clock"]["gfx_0"]["clk"]);
    return s;
}

}  // namespace

bool read_amd_smi_metric(std::string_view text, std::vector<GpuStat>* out) {
    out->clear();
    // (The last array, which -w ends its looks with; else the one object.)
    const std::vector<std::string_view> vals = values_of(text);
    std::string_view pick;
    for (const std::string_view v : vals)
        if (v.front() == '[') pick = v;
    if (pick.empty() && !vals.empty()) pick = vals.back();
    if (pick.empty()) return false;
    json::Doc doc;
    if (!doc.parse(std::string(pick))) return false;
    json::Value list = doc.root();
    if (list.is_object()) list = list["gpu_data"];
    if (!list.is_array()) return false;
    for (const json::Value g : list)
        if (g.is_object() && g["gpu"].exists()) out->push_back(stat_of(g));
    return !out->empty();
}

bool read_amd_smi_process(std::string_view text, std::vector<GpuProc>* out) {
    out->clear();
    const std::vector<std::string_view> vals = values_of(text);
    if (vals.empty()) return false;
    json::Doc doc;
    if (!doc.parse(std::string(vals.back()))) return false;
    json::Value list = doc.root();
    if (list.is_object()) list = list["gpu_data"];
    if (!list.is_array()) return false;
    for (const json::Value g : list)
        for (const json::Value p : g["process_list"]) {
            const json::Value i = p["process_info"];
            if (!i.is_object()) continue;  // ("No running processes detected")
            GpuProc r;
            r.gpu = static_cast<int>(g["gpu"].integer());
            r.pid = i["pid"].integer();
            r.name = std::string(i["name"].str());
            r.vram = std::max(0.0, figure(i["memory_usage"]["vram_mem"]));
            r.cu_occupancy = i["cu_occupancy"].is_number() ? static_cast<int>(i["cu_occupancy"].integer()) : -1;
            out->push_back(std::move(r));
        }
    return true;
}

std::string gpu_sysfs_script() {
    return "for d in /sys/class/drm/card*/device; do [ -r \"$d/gpu_busy_percent\" ] && [ -r \"$d/mem_info_vram_total\" ] && "
           "echo \"${d%/device}\" \"$(cat \"$d/gpu_busy_percent\")\" \"$(cat \"$d/mem_info_vram_used\")\" \"$(cat \"$d/mem_info_vram_total\")\"; done; true\n";
}

std::vector<GpuStat> read_gpu_sysfs(std::string_view text) {
    std::vector<GpuStat> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        char card[256];
        double busy = 0, used = 0, total = 0;
        if (std::sscanf(line.c_str(), "%255s %lf %lf %lf", card, &busy, &used, &total) != 4 || total <= 0) continue;
        GpuStat s;
        s.gpu = static_cast<int>(out.size());
        s.busy = busy;
        s.vram_used = used / (1024.0 * 1024.0), s.vram_total = total / (1024.0 * 1024.0);
        out.push_back(s);
    }
    return out;
}

std::string gpu_status_word(const std::vector<GpuStat>& gpus) {
    double busy = -1, used = 0, total = 0;
    for (const GpuStat& g : gpus) {
        if (g.busy < 0) continue;  // (an APU beside the card, saying nothing of itself)
        busy = std::max(busy, g.busy);
        if (g.vram_total > 0 && g.vram_used >= 0) used += g.vram_used, total += g.vram_total;
    }
    if (busy < 0) return {};
    std::string out = "GPU " + std::to_string(static_cast<int>(std::lround(busy / 5.0) * 5)) + "%";
    if (total > 0) out += " " + std::to_string(static_cast<long>(std::lround(used / 1024.0))) + "/" + std::to_string(static_cast<long>(std::lround(total / 1024.0))) + " GB";
    return out;
}

}  // namespace blit
