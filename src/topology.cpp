#include "topology.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <set>

#include "profile.hpp"

namespace blit {

namespace {

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

u64 num(std::string_view s) {
    u64 v = 0;
    s = trim_sv(s);
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

// "0-7,16-23" -> 0..7, 16..23
std::vector<u32> cpu_list(std::string_view s) {
    std::vector<u32> out;
    s = trim_sv(s);
    while (!s.empty()) {
        const size_t comma = s.find(',');
        const std::string_view part = s.substr(0, comma);
        const size_t dash = part.find('-');
        const u32 a = static_cast<u32>(num(part.substr(0, dash)));
        const u32 b = dash == std::string_view::npos ? a : static_cast<u32>(num(part.substr(dash + 1)));
        for (u32 c = a; c <= b && c - a < 65536; ++c) out.push_back(c);
        if (comma == std::string_view::npos) break;
        s = s.substr(comma + 1);
    }
    return out;
}

// 0..7, 16..23 -> "0-7,16-23"
std::string list_text(std::vector<u32> v) {
    std::ranges::sort(v);
    std::string out;
    for (size_t i = 0; i < v.size();) {
        size_t j = i;
        while (j + 1 < v.size() && v[j + 1] == v[j] + 1) ++j;
        out += (out.empty() ? "" : ",") + std::to_string(v[i]) + (j > i ? "-" + std::to_string(v[j]) : std::string());
        i = j + 1;
    }
    return out;
}

// "32K", "1024K", "96M" (sysfs's) -> bytes
u64 size_bytes(std::string_view s) {
    s = trim_sv(s);
    u64 n = num(s);
    if (s.ends_with('K')) n <<= 10;
    else if (s.ends_with('M')) n <<= 20;
    else if (s.ends_with('G')) n <<= 30;
    return n;
}

std::string bytes_text(u64 b) {
    char out[32];
    if (b >= (1ull << 20) && b % (1ull << 20) == 0) std::snprintf(out, sizeof out, "%llu MB", static_cast<unsigned long long>(b >> 20));
    else if (b >= (1ull << 20)) std::snprintf(out, sizeof out, "%.1f MB", static_cast<double>(b) / (1 << 20));
    else std::snprintf(out, sizeof out, "%llu KB", static_cast<unsigned long long>(b >> 10));
    return out;
}

std::string pad(std::string s, size_t n) {
    while (s.size() < n) s += ' ';
    return s;
}

const char* cache_word(const TopoCache& c) { return c.type == "Data" ? "d" : c.type == "Instruction" ? "i" : ""; }

}  // namespace

std::string topology_command() {
    return "if [ -d /sys/devices/system/cpu/cpu0/topology ]; then cd /sys/devices/system/cpu && "
           "grep -H . cpu[0-9]*/topology/core_id cpu[0-9]*/topology/physical_package_id cpu[0-9]*/topology/die_id "
           "cpu[0-9]*/cache/index*/level cpu[0-9]*/cache/index*/type cpu[0-9]*/cache/index*/size cpu[0-9]*/cache/index*/shared_cpu_list 2>/dev/null; "
           "cd /sys/devices/system && grep -H . node/node[0-9]*/cpulist 2>/dev/null; grep -m1 '^model name' /proc/cpuinfo; "
           "else sysctl machdep.cpu.brand_string hw.packages hw.physicalcpu hw.logicalcpu hw.nperflevels hw.l1dcachesize hw.l1icachesize hw.l2cachesize hw.l3cachesize 2>/dev/null; "
           "sysctl hw.perflevel0 hw.perflevel1 hw.perflevel2 2>/dev/null; fi";
}

bool topology_read(std::string_view text, Topology* out, std::string* why) {
    Topology t;
    std::map<u32, TopoCpu> cpus;
    struct Idx {
        u32 level = 0;
        std::string type;
        u64 bytes = 0;
        std::string shared;
    };
    std::map<std::pair<u32, u32>, Idx> idx;  // (cpu, index) -> its cache
    std::map<std::string, std::map<std::string, std::string>> mac;  // "hw.perflevel0" -> "name" -> value; "" -> the rest
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.starts_with("model name")) {
            const size_t c = line.find(':');
            if (c != std::string_view::npos) t.model = std::string(trim_sv(line.substr(c + 1)));
            continue;
        }
        if (line.starts_with("cpu")) {  // "cpu3/topology/core_id:3", "cpu3/cache/index2/size:1024K"
            const size_t colon = line.find(':');
            if (colon == std::string_view::npos) continue;
            const std::string_view path = line.substr(0, colon), value = line.substr(colon + 1);
            const u32 cpu = static_cast<u32>(num(path.substr(3, path.find('/') - 3)));
            TopoCpu& c = cpus[cpu];
            c.id = cpu;
            if (path.ends_with("/core_id")) c.core = static_cast<u32>(num(value));
            else if (path.ends_with("/physical_package_id")) c.package = static_cast<u32>(num(value));
            else if (path.ends_with("/die_id")) c.die = static_cast<u32>(num(value));
            else if (const size_t ix = path.find("/cache/index"); ix != std::string_view::npos) {
                const std::string_view rest = path.substr(ix + 12);
                Idx& x = idx[{cpu, static_cast<u32>(num(rest.substr(0, rest.find('/'))))}];
                if (rest.ends_with("/level")) x.level = static_cast<u32>(num(value));
                else if (rest.ends_with("/type")) x.type = std::string(trim_sv(value));
                else if (rest.ends_with("/size")) x.bytes = size_bytes(value);
                else if (rest.ends_with("/shared_cpu_list")) x.shared = std::string(trim_sv(value));
            }
            continue;
        }
        if (line.starts_with("node/node")) {  // "node/node0/cpulist:0-31"
            const size_t colon = line.find(':');
            if (colon != std::string_view::npos) t.nodes.push_back(cpu_list(line.substr(colon + 1)));
            continue;
        }
        if (line.starts_with("machdep.") || line.starts_with("hw.")) {  // a Mac's sysctl: "hw.perflevel0.name: Performance"
            const size_t colon = line.find(':');
            if (colon == std::string_view::npos) continue;
            std::string key(line.substr(0, colon));
            const std::string value(trim_sv(line.substr(colon + 1)));
            if (key == "machdep.cpu.brand_string") t.model = value;
            else if (key.starts_with("hw.perflevel") && key.find('.', 3) != std::string::npos) {
                const size_t dot = key.find('.', 3);
                mac[key.substr(0, dot)][key.substr(dot + 1)] = value;
            } else
                mac[""][key] = value;
        }
    }
    for (auto& [id, c] : cpus) t.cpus.push_back(c);
    std::set<std::tuple<u32, std::string, std::string>> seen;
    for (const auto& [key, x] : idx) {
        if (!x.level || !seen.insert({x.level, x.type, x.shared}).second) continue;
        t.caches.push_back({x.level, x.type, x.bytes, cpu_list(x.shared)});
    }
    std::ranges::stable_sort(t.caches, [](const TopoCache& a, const TopoCache& b) {
        return a.level != b.level ? a.level > b.level : a.cpus.front() != b.cpus.front() ? a.cpus.front() < b.cpus.front() : a.type < b.type;
    });
    for (std::vector<u32>& n : t.nodes)
        for (u32 c : n)
            for (TopoCpu& tc : t.cpus)
                if (tc.id == c) tc.node = static_cast<u32>(&n - t.nodes.data());
    for (const auto& [lv, kv] : mac) {
        if (lv.empty()) continue;
        Topology::Level l;
        const auto get = [&](const char* k) {
            const auto it = kv.find(k);
            return it == kv.end() ? std::string() : it->second;
        };
        l.name = get("name");
        l.cores = static_cast<u32>(num(get("physicalcpu")));
        l.threads = static_cast<u32>(num(get("logicalcpu")));
        l.l1d = num(get("l1dcachesize")), l.l1i = num(get("l1icachesize")), l.l2 = num(get("l2cachesize")), l.l3 = num(get("l3cachesize"));
        l.per_l2 = static_cast<u32>(num(get("cpusperl2")));
        if (l.cores) t.levels.push_back(l);
    }
    if (t.cpus.empty() && t.levels.empty()) {
        const auto& rest = mac[""];
        if (rest.contains("hw.physicalcpu")) {
            Topology::Level l;
            l.name = "Cores";
            l.cores = static_cast<u32>(num(rest.at("hw.physicalcpu")));
            l.threads = rest.contains("hw.logicalcpu") ? static_cast<u32>(num(rest.at("hw.logicalcpu"))) : l.cores;
            if (rest.contains("hw.l2cachesize")) l.l2 = num(rest.at("hw.l2cachesize"));
            if (rest.contains("hw.l3cachesize")) l.l3 = num(rest.at("hw.l3cachesize"));
            t.levels.push_back(l);
        }
    }
    if (t.cpus.empty() && t.levels.empty()) {
        if (why) *why = "no CPU topology there (Linux's /sys/devices/system/cpu, or a Mac's sysctl)";
        return false;
    }
    *out = std::move(t);
    return true;
}

std::vector<TopoGroup> topology_groups(const Topology& t) {
    std::vector<TopoGroup> out;
    u32 top = 0;
    for (const TopoCache& c : t.caches)
        if (c.type == "Unified" || c.type.empty()) top = std::max(top, c.level);
    for (const TopoCache& c : t.caches)
        if (c.level == top && top >= 2 && (c.type == "Unified" || c.type.empty())) out.push_back({c.cpus, c.bytes, c.level});
    if (out.empty()) {
        TopoGroup g;
        for (const TopoCpu& c : t.cpus) g.cpus.push_back(c.id);
        out.push_back(g);
    }
    std::ranges::stable_sort(out, [](const TopoGroup& a, const TopoGroup& b) { return a.cpus.front() < b.cpus.front(); });
    return out;
}

namespace {

// Physical cores: (package, die, core) -> its CPUs.
std::map<std::tuple<u32, u32, u32>, std::vector<u32>> cores_of(const Topology& t) {
    std::map<std::tuple<u32, u32, u32>, std::vector<u32>> out;
    for (const TopoCpu& c : t.cpus) out[{c.package, c.die, c.core}].push_back(c.id);
    return out;
}

}  // namespace

std::string topology_summary(const Topology& t) {
    if (t.cpus.empty()) {
        std::string out;
        for (const Topology::Level& l : t.levels) out += (out.empty() ? "" : ", ") + std::to_string(l.cores) + " " + l.name + " cores";
        return out;
    }
    const auto cores = cores_of(t);
    const std::vector<TopoGroup> groups = topology_groups(t);
    std::string out = std::to_string(cores.size()) + " cores, " + std::to_string(t.cpus.size()) + " threads";
    if (groups.size() > 1 || groups[0].level) {
        out += "; " + std::to_string(groups.size()) + " L" + std::to_string(groups[0].level) + (groups.size() == 1 ? " group (" : " groups (");
        for (size_t i = 0; i < groups.size(); ++i) out += (i ? ", " : "") + bytes_text(groups[i].bytes);
        out += ")";
    }
    const size_t nodes = std::max<size_t>(1, t.nodes.size());
    out += "; " + std::to_string(nodes) + (nodes == 1 ? " NUMA node" : " NUMA nodes");
    return out;
}

std::string topology_text(const Topology& t, const Profile* p) {
    std::string out = (t.model.empty() ? std::string("This machine") : t.model) + ": " + topology_summary(t) + "\n";
    if (t.cpus.empty()) {  // (a Mac: its kinds of core)
        out += "\n";
        for (const Topology::Level& l : t.levels) {
            out += l.name + ": " + std::to_string(l.cores) + " cores";
            if (l.l1d) out += ", L1d " + bytes_text(l.l1d);
            if (l.l1i) out += ", L1i " + bytes_text(l.l1i);
            if (l.l2) out += ", L2 " + bytes_text(l.l2) + (l.per_l2 ? " shared by " + std::to_string(l.per_l2) + " cores" : std::string());
            if (l.l3) out += ", L3 " + bytes_text(l.l3);
            out += "\n";
        }
        out += "\nmacOS places threads itself (by their quality of service), and names no CPU to pin one to.\n";
        return out;
    }
    const std::vector<TopoGroup> groups = topology_groups(t);
    const auto cores = cores_of(t);
    // (Each CPU's caches inside its group: L2 and L1, by the first CPU.)
    auto caches_of = [&](u32 cpu, u32 below) {
        std::string s;
        for (const TopoCache& c : t.caches)
            if (c.level < below && std::ranges::find(c.cpus, cpu) != c.cpus.end())
                s += "   L" + std::to_string(c.level) + cache_word(c) + " " + bytes_text(c.bytes) + (c.cpus.size() > 2 && c.level >= 2 ? " (shared by " + std::to_string(c.cpus.size()) + " CPUs)" : "");
        return s;
    };
    u64 most = 0, least = ~0ull;
    for (const TopoGroup& g : groups) most = std::max(most, g.bytes), least = std::min(least, g.bytes);
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const TopoGroup& g = groups[gi];
        std::vector<std::tuple<u32, u32, u32>> in;
        for (const auto& [k, cpus] : cores)
            if (std::ranges::find(g.cpus, cpus.front()) != g.cpus.end()) in.push_back(k);
        out += "\n";
        if (g.level) out += "L" + std::to_string(g.level) + " group " + std::to_string(gi + 1) + ": " + bytes_text(g.bytes) + " L" + std::to_string(g.level) + ", ";
        else out += "All: ";
        out += std::to_string(in.size()) + " cores, CPUs " + list_text(g.cpus);
        if (groups.size() > 1 && most != least && g.bytes == most) out += "   (the largest L" + std::to_string(g.level) + ")";
        out += "\n";
        for (const auto& k : in) {
            const std::vector<u32>& cpus = cores.at(k);
            std::string label = "  core " + std::to_string(std::get<2>(k));
            if (std::get<0>(k)) label += " of package " + std::to_string(std::get<0>(k));
            std::string ids;
            for (u32 c : cpus) ids += (ids.empty() ? "" : " ") + std::to_string(c);
            out += pad(label, 12) + pad((cpus.size() == 1 ? "CPU " : "CPUs ") + ids, 13) + caches_of(cpus.front(), g.level ? g.level : 99) + "\n";
        }
    }
    if (t.nodes.size() > 1) {
        out += "\nNUMA nodes:";
        for (size_t i = 0; i < t.nodes.size(); ++i) out += " " + std::to_string(i) + " (CPUs " + list_text(t.nodes[i]) + ")";
        out += "\n";
    }
    if (groups.size() > 1 && most != least) {
        const TopoGroup& big = *std::ranges::find_if(groups, [&](const TopoGroup& g) { return g.bytes == most; });
        char ratio[32];
        std::snprintf(ratio, sizeof ratio, "%.0f", static_cast<double>(most) / static_cast<double>(least));
        out += "\nThe L" + std::to_string(big.level) + " groups differ: the largest has " + bytes_text(most) + ", " + ratio + " times the smallest's " + bytes_text(least) +
               ". A program whose data fits in the larger but not the smaller runs faster there, and the scheduler may put it on either: "
               "taskset -c " + list_text(big.cpus) + " PROGRAM keeps it on the larger.\n";
    }
    if (p) {
        out += "\nWhere each thread ran (" + (p->program.empty() ? std::string("the profile") : p->program.substr(p->program.find_last_of('/') + 1)) + "'s profile)\n";
        if (p->cpus.empty()) {
            out += "  The profile does not say: it was recorded without each sample's CPU (perf record --sample-cpu; blit's own perf recordings keep it).\n";
            return out;
        }
        std::string head = "  " + pad("thread", 22);
        for (size_t gi = 0; gi < groups.size(); ++gi) head += pad(groups.size() == 1 ? "all" : "group " + std::to_string(gi + 1), 10);
        out += head + "CPUs it ran on most\n";
        for (const ProfileThread& th : p->by_thread) {
            const auto it = p->cpus.find(th.id);
            if (it == p->cpus.end()) continue;
            u64 all = 0;
            for (const auto& [c, w] : it->second) all += w;
            if (!all) continue;
            std::string row = "  " + pad((std::to_string(th.id) + " " + th.name).substr(0, 21), 22);
            for (const TopoGroup& g : groups) {
                u64 in = 0;
                for (const auto& [c, w] : it->second)
                    if (std::ranges::find(g.cpus, c) != g.cpus.end()) in += w;
                char b[16];
                std::snprintf(b, sizeof b, "%.0f%%", 100.0 * static_cast<double>(in) / static_cast<double>(all));
                row += pad(b, 10);
            }
            std::vector<std::pair<u64, u32>> by;
            for (const auto& [c, w] : it->second) by.push_back({w, c});
            std::ranges::sort(by, [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
            for (size_t k = 0; k < by.size() && k < 4; ++k) {
                char b[32];
                std::snprintf(b, sizeof b, "%s%u (%.0f%%)", k ? ", " : "", by[k].second, 100.0 * static_cast<double>(by[k].first) / static_cast<double>(all));
                row += b;
            }
            if (by.size() > 4) row += ", " + std::to_string(by.size() - 4) + " more";
            out += row + "\n";
        }
    }
    return out;
}

}  // namespace blit
