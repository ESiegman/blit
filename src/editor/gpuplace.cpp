#include "gpuplace.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <unordered_set>

namespace blit {

namespace {
constexpr const char* kIn = " \xE2\x80\xBA ";
constexpr size_t kNearest = 2;  // (of the calls around it, those named: a Python stack has dozens)
}  // namespace

GpuPlaces::GpuPlaces(const TraceIndex& ix, const GpuUse& use) : ix_(ix), use_(use) {
    std::unordered_set<u64> asked;
    for (const GpuUse::Event& e : use.events)
        if (e.corr) asked.insert(e.corr);
    for (const GpuUse::Event& e : use.failed)
        if (e.corr) asked.insert(e.corr);
    for (const GpuUse::Copy& c : use.copies)
        if (c.corr) asked.insert(c.corr);
    if (asked.empty()) return;
    const std::vector<TraceSpan>& spans = ix.spans();
    for (u32 i = 0; i < spans.size(); ++i) {
        const TraceSpan& s = spans[i];
        if (!s.corr || ix.tracks()[s.track].kind != TraceKind::kThread || !asked.contains(s.corr)) continue;
        // (A HIP call and the HSA call in it can share an id: the outer one is the program's.)
        const auto [it, first] = calls_.try_emplace(s.corr, i);
        if (!first && s.t0 < spans[it->second].t0) it->second = i;
    }
}

i64 GpuPlaces::call(u64 corr) const {
    const auto it = corr ? calls_.find(corr) : calls_.end();
    return it == calls_.end() ? -1 : static_cast<i64>(it->second);
}

GpuPlace GpuPlaces::of(u64 corr, i32 track, u64 t) const {
    GpuPlace p;
    p.span = call(corr);
    if (p.span >= 0) track = static_cast<i32>(ix_.spans()[static_cast<size_t>(p.span)].track), t = ix_.spans()[static_cast<size_t>(p.span)].t0;
    if (track < 0) return p;
    const auto around = [&](u32 on) {
        std::vector<i64> out;
        for (u32 r = 0; r < ix_.tracks()[on].rows; ++r)
            if (const i64 s = ix_.prev_span(on, r, t + 1); s >= 0 && s != p.span && ix_.spans()[static_cast<size_t>(s)].t1 >= t) out.push_back(s);
        return out;
    };
    std::vector<i64> calls = around(static_cast<u32>(track));
    if (p.span < 0 && !calls.empty()) p.span = calls.back(), calls.pop_back();
    if (p.span < 0) return p;
    const TraceSpan& s = ix_.spans()[static_cast<size_t>(p.span)];
    p.call = ix_.name_of(s.name);
    if (const std::string& at = ix_.name_of(s.place); !at.empty()) {
        const size_t colon = at.rfind(':');
        p.file = at.substr(0, colon);
        p.line = colon == std::string::npos ? 0 : static_cast<u32>(std::strtoul(at.c_str() + colon + 1, nullptr, 10));
    }
    if (calls.size() > kNearest) calls.erase(calls.begin(), calls.end() - kNearest);
    if (const auto m = use_.markers.find(static_cast<u32>(track)); m != use_.markers.end()) {
        const std::vector<i64> marks = around(m->second);
        calls.insert(calls.begin(), marks.begin(), marks.end());
    }
    for (const i64 c : calls) p.in += (p.in.empty() ? "" : kIn) + ix_.name_of(ix_.spans()[static_cast<size_t>(c)].name);
    return p;
}

std::string gpu_same_name(const std::string& name) {
    std::string out;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.'; };
    for (size_t i = 0; i < name.size();) {
        size_t e = i;
        while (e < name.size() && digit(name[e])) ++e;
        if (e == i || (i && letter(name[i - 1])) || (e < name.size() && letter(name[e]))) {
            e = std::max(e, i + 1);
            out.append(name, i, e - i);
        } else if (out.empty() || out.back() != '#') {
            out += '#';
        }
        i = e;
    }
    return out;
}

std::string gpu_bytes(u64 n) {
    char b[32];
    const double d = static_cast<double>(n);
    if (n >= 1ull << 30) std::snprintf(b, sizeof b, "%.2f GiB", d / 1073741824);
    else if (n >= 1ull << 20) std::snprintf(b, sizeof b, "%.1f MiB", d / 1048576);
    else if (n >= 1024) std::snprintf(b, sizeof b, "%.1f KiB", d / 1024);
    else std::snprintf(b, sizeof b, "%u B", static_cast<unsigned>(n));
    return b;
}

std::string gpu_time(u64 ns) {
    char b[32];
    const double d = static_cast<double>(ns);
    if (ns >= 10'000'000'000) std::snprintf(b, sizeof b, "%.1f s", d / 1e9);
    else if (ns >= 1'000'000'000) std::snprintf(b, sizeof b, "%.2f s", d / 1e9);
    else if (ns >= 1'000'000) std::snprintf(b, sizeof b, "%.2f ms", d / 1e6);
    else std::snprintf(b, sizeof b, "%.1f \xC2\xB5s", d / 1e3);
    return b;
}

std::string gpu_lines(std::string_view text) {
    std::string out;
    size_t row = 0;
    while (!text.empty()) {
        const std::string_view word = text.substr(0, text.find(' '));
        text.remove_prefix(std::min(text.size(), word.size() + 1));
        if (row && row + 1 + word.size() > 84) out += '\n', row = 0;
        if (row) out += ' ', ++row;
        out += word, row += word.size();
    }
    return out;
}

}  // namespace blit
