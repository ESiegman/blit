#include "gpuwaves.hpp"

#include <algorithm>
#include <cctype>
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

std::string gpu_waves_text(const std::vector<GpuWave>& waves, const std::string& filter, std::vector<i64>* thread_of) {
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
    auto where = [](const GpuWave& g) { return g.file.empty() ? std::string("(no source)") : g.file + ":" + std::to_string(g.line); };
    auto name = [](const GpuWave& g) { return g.group + "/" + std::to_string(g.index); };
    std::string head = std::to_string(waves.size()) + (waves.size() == 1 ? " GPU wave" : " GPU waves") + " in " + std::to_string(dispatches.size()) +
                       (dispatches.size() == 1 ? " dispatch" : " dispatches");
    if (cur) head += " \xC2\xB7 stopped: wave " + name(*cur) + " at " + where(*cur) + " (thread " + std::to_string(cur->thread) + ")";
    add(head, cur ? cur->thread : 0);
    if (!filter.empty()) add("only the waves with \"" + filter + "\" in their work-group", 0);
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
        if (!filter.empty() && name(g).find(filter) == std::string::npos) continue;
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

}  // namespace blit
