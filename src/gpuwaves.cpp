#include "gpuwaves.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

}  // namespace

std::vector<GpuWave> read_gpu_waves(std::string_view text) {
    std::vector<GpuWave> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        // "* 1004 AMDGPU Wave 1:1:1:1001 (250,0,0)/0 "vadd" vadd (a=0x..., n=1024) at vadd.hip:9"
        const size_t w = line.find("AMDGPU Wave ");
        if (w == std::string_view::npos) continue;
        GpuWave g;
        size_t k = 0;
        while (k < w && (line[k] == ' ' || line[k] == '*')) g.current |= line[k++] == '*';
        g.thread = std::atoll(std::string(line.substr(k, w - k)).c_str());
        if (g.thread <= 0) continue;
        std::string_view rest = line.substr(w + 12);
        const size_t sp = rest.find(' ');
        g.id = std::string(rest.substr(0, sp));
        g.dispatch = g.id.substr(0, g.id.find_last_of(':'));
        if (sp == std::string_view::npos) {
            out.push_back(std::move(g));
            continue;
        }
        rest = trim(rest.substr(sp + 1));
        if (rest.starts_with('(')) {
            const size_t close = rest.find(')');
            if (close != std::string_view::npos) {
                g.group = std::string(rest.substr(0, close + 1));
                rest = rest.substr(close + 1);
                if (rest.starts_with('/')) {
                    size_t e = 1;
                    while (e < rest.size() && std::isdigit(static_cast<unsigned char>(rest[e]))) ++e;
                    g.index = std::atoi(std::string(rest.substr(1, e - 1)).c_str());
                    rest = rest.substr(e);
                }
            }
        }
        rest = trim(rest);
        if (rest.starts_with('"')) {
            const size_t q = rest.find('"', 1);
            if (q != std::string_view::npos) {
                g.kernel = std::string(rest.substr(1, q - 1));
                rest = trim(rest.substr(q + 1));
            }
        }
        if (const size_t a = rest.rfind(" at "); a != std::string_view::npos) {
            const std::string_view place = rest.substr(a + 4);
            if (const size_t c = place.rfind(':'); c != std::string_view::npos && c + 1 < place.size() && std::isdigit(static_cast<unsigned char>(place[c + 1]))) {
                g.file = std::string(place.substr(0, c));
                g.line = static_cast<u32>(std::atol(std::string(place.substr(c + 1)).c_str()));
                rest = rest.substr(0, a);
            }
        }
        // (A frame without its source: "0x00007fff... in vadd () from ...")
        if (const size_t in = rest.find(" in "); rest.starts_with("0x") && in != std::string_view::npos) rest = rest.substr(in + 4);
        g.frame = std::string(trim(rest));
        if (g.kernel.empty()) g.kernel = g.frame.substr(0, g.frame.find(' '));
        out.push_back(std::move(g));
    }
    return out;
}

std::string gpu_waves_text(const std::vector<GpuWave>& waves, const std::string& filter, std::vector<i64>* thread_of, const std::string& root) {
    thread_of->clear();
    std::string out;
    auto add = [&](const std::string& l, i64 thread) {
        out += l + "\n";
        thread_of->push_back(thread);
    };
    const GpuWave* cur = nullptr;
    std::vector<std::string> dispatches;
    for (const GpuWave& g : waves) {
        if (g.current) cur = &g;
        if (std::ranges::find(dispatches, g.dispatch) == dispatches.end()) dispatches.push_back(g.dispatch);
    }
    auto where = [&](const GpuWave& g) {
        if (g.file.empty()) return std::string("(no source)");
        std::string_view f = g.file;
        if (!root.empty() && f.starts_with(root) && f.size() > root.size() && f[root.size()] == '/') f.remove_prefix(root.size() + 1);
        return std::string(f) + ":" + std::to_string(g.line);
    };
    auto name = [](const GpuWave& g) { return g.group + "/" + std::to_string(g.index); };
    std::string head = std::to_string(waves.size()) + (waves.size() == 1 ? " GPU wave" : " GPU waves") + " in " + std::to_string(dispatches.size()) +
                       (dispatches.size() == 1 ? " dispatch" : " dispatches");
    if (cur) head += " \xC2\xB7 stopped: wave " + name(*cur) + " at " + where(*cur) + " (thread " + std::to_string(cur->thread) + ")";
    add(head, cur ? cur->thread : 0);
    // (A filter with a colon is a dispatch's id, "1:1:2:"; else part of a work-group's and wave's name.)
    const bool by_dispatch = filter.find(':') != std::string::npos;
    if (!filter.empty()) add(by_dispatch ? "only dispatch " + filter.substr(0, filter.size() - (filter.ends_with(':') ? 1 : 0)) + "'s waves (/ and nothing: all)" : "only the waves with \"" + filter + "\" in their work-group", 0);
    // Groups: (dispatch, kernel), then their places, in the order they came, the current one's first.
    struct Place {
        std::string where;
        std::vector<const GpuWave*> waves;
    };
    struct Group {
        std::string dispatch, kernel;
        std::vector<Place> places;
        size_t count = 0;
    };
    std::vector<Group> groups;
    for (const GpuWave& g : waves) {
        if (!filter.empty() && (by_dispatch ? !(g.id + ":").starts_with(filter) : name(g).find(filter) == std::string::npos)) continue;
        auto it = std::ranges::find_if(groups, [&](const Group& x) { return x.dispatch == g.dispatch && x.kernel == g.kernel; });
        if (it == groups.end()) groups.push_back({g.dispatch, g.kernel, {}, 0}), it = groups.end() - 1;
        const std::string w = where(g);
        auto p = std::ranges::find_if(it->places, [&](const Place& x) { return x.where == w; });
        if (p == it->places.end()) it->places.push_back({w, {}}), p = it->places.end() - 1;
        p->waves.push_back(&g);
        ++it->count;
    }
    auto holds = [&](const auto& ws) { return cur && std::ranges::find(ws, cur) != ws.end(); };
    std::ranges::stable_partition(groups, [&](const Group& x) { return std::ranges::any_of(x.places, [&](const Place& p) { return holds(p.waves); }); });
    for (Group& x : groups) {
        std::ranges::stable_partition(x.places, [&](const Place& p) { return holds(p.waves); });
        add("", 0);
        add("Dispatch " + x.dispatch + " \xC2\xB7 " + x.kernel + " \xC2\xB7 " + std::to_string(x.count) + (x.count == 1 ? " wave" : " waves"), x.places[0].waves[0]->thread);
        for (Place& p : x.places) {
            std::ranges::stable_partition(p.waves, [&](const GpuWave* g) { return g == cur; });
            add("  " + p.where + " \xC2\xB7 " + std::to_string(p.waves.size()) + (p.waves.size() == 1 ? " wave" : " waves"), p.waves[0]->thread);
            for (const GpuWave* g : p.waves) {
                std::string n = name(*g);
                if (n.size() < 16) n.resize(16, ' ');  // (in columns: the names are ASCII)
                add((g == cur ? "  \xE2\x96\xB6 " : "    ") + n + "  thread " + std::to_string(g->thread), g->thread);
            }
        }
    }
    if (groups.empty() && !filter.empty()) add("(none)", 0);
    out.pop_back();
    return out;
}

std::vector<GpuLane> read_gpu_lanes(std::string_view text) {
    std::vector<GpuLane> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        // "* 0    A     AMDGPU Lane 1:1:1:1/0 (0,0,0)[0,0,0]   vadd (...) at k.hip:8"
        const size_t l = line.find("AMDGPU Lane ");
        if (l == std::string_view::npos) continue;
        GpuLane g;
        size_t k = 0;
        while (k < l && (line[k] == ' ' || line[k] == '*')) g.current |= line[k++] == '*';
        g.lane = std::atoi(std::string(line.substr(k, l - k)).c_str());
        const std::string_view head = trim(line.substr(k, l - k));
        const size_t sp = head.find(' ');
        g.active = sp != std::string_view::npos && trim(head.substr(sp)) == "A";
        const size_t open = line.find('[', l), close = open == std::string_view::npos ? open : line.find(']', open);
        if (close != std::string_view::npos) g.pos = std::string(line.substr(open, close + 1 - open));
        out.push_back(std::move(g));
    }
    return out;
}

bool gdb_number(std::string_view printed, u64* out) {
    const size_t eq = printed.find("= ");
    std::string v(trim(eq == std::string_view::npos ? printed : printed.substr(eq + 2)));
    while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
    if (v.empty() || v[0] == '-') return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long long n = std::strtoull(v.c_str(), &end, 0);
    if (!end || *end || errno == ERANGE) return false;
    *out = n;
    return true;
}

i64 gdb_number(std::string_view printed) {
    const size_t eq = printed.find("= ");
    std::string v(trim(eq == std::string_view::npos ? printed : printed.substr(eq + 2)));
    while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
    if (v.empty()) return -1;
    char* end = nullptr;
    const unsigned long long n = std::strtoull(v.c_str(), &end, 0);
    if (!end || *end) return -1;
    return static_cast<i64>(n);
}

std::string gpu_lane_cells(u64 exec, int count, std::vector<int>* lane_at) {
    lane_at->clear();
    std::string out;
    for (int l = 0; l < count; ++l) {
        if (l && l % 8 == 0) out += ' ', lane_at->push_back(-1);
        out += (exec >> l) & 1 ? "\xE2\x96\x88" : "\xC2\xB7";
        lane_at->push_back(l);
    }
    return out;
}

GpuVectorRegs read_vector_registers(std::string_view text) {
    GpuVectorRegs r;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        const size_t open = line.find('{'), close = line.rfind('}');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) continue;
        const std::string_view name = trim(line.substr(0, open));
        if (name.empty()) continue;
        std::vector<u32> vals;
        std::string_view body = line.substr(open + 1, close - open - 1);
        while (!body.empty()) {
            size_t comma = body.find(',');
            std::string_view item = trim(body.substr(0, comma));
            body = comma == std::string_view::npos ? std::string_view() : body.substr(comma + 1);
            size_t times = 1;
            if (const size_t rep = item.find(" <repeats "); rep != std::string_view::npos) {
                times = static_cast<size_t>(std::atol(std::string(item.substr(rep + 10)).c_str()));
                item = item.substr(0, rep);
            }
            const u32 v = static_cast<u32>(std::strtoull(std::string(item).c_str(), nullptr, 0));
            vals.insert(vals.end(), times, v);
        }
        r.names.emplace_back(name);
        r.values.push_back(std::move(vals));
    }
    return r;
}

std::vector<GpuDumpWave> read_debug_agent_dump(std::string_view text) {
    std::vector<GpuDumpWave> out;
    GpuDumpWave* w = nullptr;
    std::string file;  // (the disassembly's current source file)
    bool at_pc = false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        // "wave_7: pc=0x7f... (kernel_code_entry=0x... <bad(float*, int)>, kernargs=0x...) (stopped, reason: MEMORY_VIOLATION)"
        if (line.starts_with("wave_") && line.find(": pc=") != std::string_view::npos) {
            GpuDumpWave g;
            g.name = std::string(line.substr(0, line.find(':')));
            const size_t pc = line.find("pc=") + 3;
            g.pc = std::string(line.substr(pc, line.find(' ', pc) - pc));
            if (const size_t lt = line.find('<'), gt = line.find(">,"); lt != std::string_view::npos && gt != std::string_view::npos && gt > lt) g.kernel = std::string(line.substr(lt + 1, gt - lt - 1));
            if (const size_t r = line.find("reason: "); r != std::string_view::npos) g.reason = std::string(line.substr(r + 8, line.find(')', r) - r - 8));
            // (A wave written again: the later block in the earlier's place.)
            const auto same = std::ranges::find_if(out, [&](const GpuDumpWave& x) { return x.name == g.name; });
            if (same != out.end()) {
                *same = std::move(g);
                w = &*same;
            } else {
                out.push_back(std::move(g));
                w = &out.back();
            }
            file.clear();
            at_pc = false;
            w->text = std::string(line) + "\n";
            continue;
        }
        if (!w) continue;
        if (line.starts_with("--------")) continue;
        w->text += std::string(line) + "\n";
        const std::string_view t = trim(line);
        // ("exec: ffffffff", on a line of its own or after pc's: "pc: 00007b58...  exec: ffffffffffffffff")
        if (const size_t e = t.find("exec: "); e != std::string_view::npos && (e == 0 || t[e - 1] == ' ')) {
            std::string_view v = trim(t.substr(e + 6));
            w->exec = std::string(v.substr(0, v.find(' ')));
        }
        // The disassembly's source lines: "/path/k.hip:" then "9   p[i] = a[i];"; the
        // instruction it stopped at is " => 0x...", under the last source line said.
        if (line.starts_with("/") && line.ends_with(":")) file = std::string(line.substr(0, line.size() - 1));
        else if (!file.empty() && !at_pc && !line.empty() && std::isdigit(static_cast<unsigned char>(line[0]))) w->file = file, w->line = static_cast<u32>(std::atol(std::string(line).c_str()));
        else if (t.starts_with("=> ")) at_pc = true;
    }
    return out;
}

bool gpu_address_space(std::string_view typed, std::string* space, std::string* rest) {
    static constexpr std::string_view kSpaces[] = {"global", "local", "private_lane", "private_wave", "generic"};
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    for (const std::string_view k : kSpaces) {
        if (!typed.starts_with(k) || typed.size() <= k.size() || typed[k.size()] != '#') continue;
        *space = k == "global" ? std::string() : std::string(k);
        *rest = std::string(typed.substr(k.size() + 1));
        return true;
    }
    return false;
}

std::vector<int> read_gdb_x_bytes(std::string_view text, size_t count) {
    std::vector<int> out;
    out.reserve(count);
    size_t at = 0;
    while (at < text.size() && out.size() < count) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        const size_t colon = line.find(":\t") != std::string_view::npos ? line.find(":\t") : line.find(": ");
        if (colon == std::string_view::npos || (!line.starts_with("0x") && line.find('#') == std::string_view::npos)) {
            if (line.find("Cannot access memory") != std::string_view::npos) break;
            continue;
        }
        line.remove_prefix(colon + 1);
        while (!line.empty() && out.size() < count) {
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
            size_t end = 0;
            while (end < line.size() && line[end] != ' ' && line[end] != '\t') ++end;
            const std::string_view w = line.substr(0, end);
            line.remove_prefix(end);
            if (w.size() < 3 || w.size() > 4 || !w.starts_with("0x")) continue;
            int v = 0;
            bool ok = true;
            for (const char c : w.substr(2)) {
                const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                ok &= d >= 0;
                v = v * 16 + d;
            }
            if (ok) out.push_back(v);
        }
    }
    out.resize(count, -1);
    return out;
}

}  // namespace blit
