#include "gpusample.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>

#include "csv.hpp"
#include "json.hpp"
#include "strutil.hpp"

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
           "echo \"${d%/device}\" \"$(cat \"$d/gpu_busy_percent\")\" \"$(cat \"$d/mem_info_vram_used\")\" \"$(cat \"$d/mem_info_vram_total\")\" "
           "\"$(sed -n 's/^PCI_SLOT_NAME=//p' \"$d/uevent\" 2>/dev/null)\"; done; "
           "for f in /sys/class/kfd/kfd/topology/nodes/*/properties; do [ -r \"$f\" ] && awk -v \"n=${f%/properties}\" "
           "'$1 == \"gfx_target_version\" { g = $2 } $1 == \"location_id\" { l = $2 } $1 == \"domain\" { d = $2 } "
           "END { sub(/.*\\//, \"\", n); print \"kfd\", n, g + 0, l + 0, d + 0 }' \"$f\" 2>/dev/null; done; true\n";
}

std::vector<GpuStat> read_gpu_sysfs(std::string_view text) {
    std::vector<GpuStat> out;
    std::vector<std::string> address;                 // (each card's on the PCI bus, "0000:03:00.0"; "" if not said)
    std::vector<std::pair<int, std::string>> agents;  // (the GPUs ROCm sees: the node, its address)
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        int node = 0;
        unsigned gfx = 0, place = 0, domain = 0;
        if (std::sscanf(line.c_str(), "kfd %d %u %u %u", &node, &gfx, &place, &domain) == 4) {
            if (!gfx) continue;  // (a processor's node)
            char b[48];
            std::snprintf(b, sizeof b, "%04x:%02x:%02x.%x", domain, (place >> 8) & 0xff, (place >> 3) & 0x1f, place & 7);
            agents.emplace_back(node, b);
            continue;
        }
        char card[256], pci[64] = "";
        double busy = 0, used = 0, total = 0;
        if (std::sscanf(line.c_str(), "%255s %lf %lf %lf %63s", card, &busy, &used, &total, pci) < 4 || total <= 0) continue;
        GpuStat s;
        s.gpu = static_cast<int>(out.size());
        s.busy = busy;
        s.vram_used = used / (1024.0 * 1024.0), s.vram_total = total / (1024.0 * 1024.0);
        out.push_back(s);
        address.emplace_back(pci);
    }
    // ROCm's numbers, which the runs' choice of GPUs is in: its nodes' order,
    // not the cards' (a processor's own GPU may be card0 and ROCm's GPU 1).
    // A card ROCm does not see comes after them, and cannot be chosen.
    if (agents.empty() || std::ranges::all_of(address, [](const std::string& a) { return a.empty(); })) return out;
    std::ranges::stable_sort(agents, {}, &std::pair<int, std::string>::first);
    int next = static_cast<int>(agents.size());
    for (size_t i = 0; i < out.size(); ++i) {
        const auto it = std::ranges::find(agents, address[i], &std::pair<int, std::string>::second);
        out[i].numbered = it != agents.end();
        out[i].gpu = out[i].numbered ? static_cast<int>(it - agents.begin()) : next++;
    }
    std::ranges::stable_sort(out, {}, &GpuStat::gpu);
    return out;
}

bool read_nvidia_smi(std::string_view text, std::vector<GpuStat>* gpus, std::vector<GpuProc>* procs) {
    gpus->clear(), procs->clear();
    // (Each table by its header: "index, name, utilization.gpu [%], ...". A
    // message before one, of a field this driver does not know, is passed over.)
    std::vector<std::string> cols;
    std::map<std::string, int> by_uuid;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = str_trim(text.substr(at, nl - at));
        at = nl + 1;
        if (line.starts_with("index, ") || line.starts_with("gpu_uuid, ")) {
            cols.clear();
            for (const std::string& f : csv_fields(line)) cols.emplace_back(str_trim(std::string_view(f).substr(0, f.find('['))));
            continue;
        }
        if (cols.empty() || line.empty()) continue;
        std::vector<std::string> f = csv_fields(line);
        if (f.size() < cols.size()) continue;
        // (A process's name may have commas, and is not quoted: it is asked for last.)
        for (size_t i = cols.size(); i < f.size(); ++i) f[cols.size() - 1] += "," + f[i];
        const auto get = [&](std::string_view name) {
            const auto it = std::ranges::find(cols, name);
            return it == cols.end() ? std::string() : std::string(str_trim(f[static_cast<size_t>(it - cols.begin())]));
        };
        const auto num = [&](std::string_view name) {  // ("[N/A]", "[Not Supported]": -1)
            const std::string v = get(name);
            char* end = nullptr;
            const double d = std::strtod(v.c_str(), &end);
            return end == v.c_str() ? -1.0 : d;
        };
        if (cols.front() == "index") {
            const double index = num("index");
            if (index < 0) continue;
            GpuStat s;
            s.maker = "nvidia";
            s.gpu = static_cast<int>(index);
            s.name = get("name");
            s.busy = num("utilization.gpu"), s.mem_busy = num("utilization.memory");
            s.vram_used = num("memory.used"), s.vram_total = num("memory.total");
            s.power = num("power.draw");
            s.temp_edge = num("temperature.gpu"), s.temp_mem = num("temperature.memory");
            s.gfx_clock = num("clocks.current.graphics");
            by_uuid[get("uuid")] = s.gpu;
            gpus->push_back(std::move(s));
        } else {
            const auto of = by_uuid.find(get("gpu_uuid"));
            const double pid = num("pid");
            if (of == by_uuid.end() || pid <= 0) continue;
            GpuProc p;
            p.maker = "nvidia";
            p.gpu = of->second;
            p.pid = static_cast<i64>(pid);
            p.name = get("process_name");
            p.vram = std::max(0.0, num("used_gpu_memory")) * 1048576.0;
            procs->push_back(std::move(p));
        }
    }
    return !gpus->empty();
}

// ---------------------------------------------------------------- every maker's

namespace {

constexpr std::string_view kMakerMark = "@@blit-gpus ";  // (before each maker's answer: "@@blit-gpus nvidia")
constexpr std::string_view kProcessMark = "\n@@blit-process\n";

struct GpuMaker {
    const char* id;
    std::string (*look)(bool brief);  // the shell lines
    void (*read)(std::string_view text, GpuLook* into);
};

std::string amd_look(bool brief) {
    const std::string files = "echo blit-sysfs; " + gpu_sysfs_script();
    if (brief) return files;
    // (A blit started from the desktop has no ROCm on its PATH.)
    return "PATH=\"$PATH:${ROCM_PATH:-/opt/rocm}/bin\"; if command -v amd-smi >/dev/null 2>&1; then amd-smi metric --json 2>/dev/null; echo; echo '@@blit-process'; amd-smi process --json 2>/dev/null; "
           "else " + files + "fi\n";
}

void amd_read(std::string_view text, GpuLook* into) {
    std::vector<GpuStat> gpus;
    std::vector<GpuProc> procs;
    const bool files = text.starts_with("blit-sysfs");
    if (files) {
        gpus = read_gpu_sysfs(text);
    } else {
        const size_t mark = text.find(kProcessMark);
        read_amd_smi_metric(text.substr(0, mark), &gpus);
        if (mark != std::string_view::npos) read_amd_smi_process(text.substr(mark + kProcessMark.size()), &procs);
    }
    if (!gpus.empty()) into->from.emplace_back(files ? "sysfs" : "amd-smi");
    std::ranges::move(gpus, std::back_inserter(into->gpus));
    std::ranges::move(procs, std::back_inserter(into->procs));
}

// (WSL has nvidia-smi in a folder of its own, which only a login shell's
// PATH has. A driver too old for a field answers with none of them: asked
// again without the newer ones.)
std::string nvidia_look(bool brief) {
    const std::string ask = " --format=csv,nounits 2>/dev/null";
    const std::string least = "nvidia-smi --query-gpu=index,uuid,name,utilization.gpu,memory.used,memory.total" + ask;
    std::string s = "PATH=\"$PATH:/usr/lib/wsl/lib\"; if command -v nvidia-smi >/dev/null 2>&1; then ";
    if (brief) return s + least + "; fi\n";
    return s + "nvidia-smi --query-gpu=index,uuid,name,utilization.gpu,utilization.memory,memory.used,memory.total,power.draw,temperature.gpu,temperature.memory,clocks.current.graphics" + ask + " || " + least +
           "; nvidia-smi --query-compute-apps=gpu_uuid,pid,used_gpu_memory,process_name" + ask + "; fi\n";
}

void nvidia_read(std::string_view text, GpuLook* into) {
    std::vector<GpuStat> gpus;
    std::vector<GpuProc> procs;
    if (!read_nvidia_smi(text, &gpus, &procs)) return;
    into->from.emplace_back("nvidia-smi");
    std::ranges::move(gpus, std::back_inserter(into->gpus));
    std::ranges::move(procs, std::back_inserter(into->procs));
}

constexpr GpuMaker kMakers[] = {
    {"amd", amd_look, amd_read},
    {"nvidia", nvidia_look, nvidia_read},
};

}  // namespace

std::string gpu_look_script(bool brief, const char* drm) {
    std::string out;
    for (const GpuMaker& m : kMakers) out += "echo; echo '" + std::string(kMakerMark) + m.id + "'\n" + m.look(brief);
    if (drm && *drm) {
        const std::string at = drm;
        for (const auto& [what, with] : {std::pair<std::string_view, std::string>{"/sys/class/drm", at}, {"/sys/class/kfd/kfd/topology/nodes", at + "/kfd"}, {":${ROCM_PATH:-/opt/rocm}/bin", ""}})
            for (size_t i; (i = out.find(what)) != std::string::npos;) out.replace(i, what.size(), with);
    }
    return out + "true\n";
}

GpuLook read_gpu_look(std::string_view text) {
    GpuLook out;
    for (const GpuMaker& m : kMakers) {
        const std::string mark = "\n" + std::string(kMakerMark) + m.id + "\n";
        const size_t at = text.find(mark);
        if (at == std::string_view::npos) continue;
        const std::string_view rest = text.substr(at + mark.size());
        m.read(rest.substr(0, rest.find("\n" + std::string(kMakerMark))), &out);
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
