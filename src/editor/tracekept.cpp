// A trace's view as it is kept (tracekept.hpp).
#include "tracekept.hpp"

#include <algorithm>
#include <unordered_map>

#include "json.hpp"

namespace blit {

namespace {

constexpr i64 kVersion = 1;

}  // namespace

std::vector<std::string> trace_track_names(const TraceIndex& ix) {
    const auto& tracks = ix.tracks();
    std::vector<std::string> out(tracks.size());
    std::unordered_map<std::string, u32> had;
    for (u32 t = 0; t < tracks.size(); ++t) {
        std::string name = tracks[t].name;
        u32 depth = 0;  // (a trace's own file says what is in what: no further round than there are tracks)
        for (i32 p = tracks[t].parent; p >= 0 && depth++ < tracks.size(); p = tracks[static_cast<size_t>(p)].parent) name = tracks[static_cast<size_t>(p)].name + "\n" + name;
        if (const u32 n = had[name]++) name += "\n#" + std::to_string(n + 1);
        out[t] = std::move(name);
    }
    return out;
}

std::string trace_kept_json(const TraceView& v, const std::vector<std::string>& names) {
    json::Writer j;
    j.begin_object();
    j.member("version", kVersion);
    if (!v.whole()) {  // (else the whole trace, however long it is when it is opened again)
        j.member("from", v.t0);
        j.member("to", v.t1);
    }
    j.member("cursor", v.cursor);
    if (v.line < v.lines.size()) {
        j.member("track", names[v.lines[v.line].track]);
        if (v.lines[v.line].row) j.member("row", v.lines[v.line].row);
    }
    if (v.top) j.member("top", v.top);
    for (const auto& [key, of] : {std::pair("folded", &v.folded), std::pair("hidden", &v.hidden)}) {
        if (of->empty()) continue;
        j.key(key).begin_array();
        for (const u32 t : *of) j.value(names[t]);
        j.end_array();
    }
    if (v.marked) {
        j.key("markers").begin_object();
        for (u32 k = 0; k < 26; ++k)
            if (v.marked & (1u << k)) j.member(std::string(1, static_cast<char>('a' + k)), v.marks[k]);
        j.end_object();
        if (v.last_mark >= 0) j.member("last", std::string(1, static_cast<char>('a' + v.last_mark)));
    }
    j.end_object();
    return std::move(j.out);
}

bool trace_kept_parse(TraceView& v, const std::vector<std::string>& names, std::string_view text, u32* lost) {
    *lost = 0;
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return false;
    const json::Value root = doc.root();
    if (const i64 version = root["version"].integer(); version < 1 || version > kVersion) return false;
    std::unordered_map<std::string_view, u32> by_name;
    for (u32 t = 0; t < names.size(); ++t) by_name.emplace(names[t], t);
    v.folded.clear(), v.hidden.clear();
    for (const auto& [key, of] : {std::pair("folded", &v.folded), std::pair("hidden", &v.hidden)})
        for (const json::Value name : root[key]) {
            if (const auto it = by_name.find(name.str()); it != by_name.end()) of->insert(it->second);
            else ++*lost;
        }
    v.build_lines();
    if (v.lines.empty() && !v.hidden.empty()) v.hidden.clear(), v.build_lines();  // (all there is now was hidden)
    const double end = static_cast<double>(v.ix->length());
    v.marked = 0, v.last_mark = -1;
    for (const json::Value m : root["markers"]) {
        const std::string_view k = m.key();
        if (k.size() != 1 || k[0] < 'a' || k[0] > 'z' || !m.is_number()) continue;
        if (const double at = m.number(); at >= 0 && at <= end) v.set_mark(static_cast<u32>(k[0] - 'a'), at);
        else ++*lost;
    }
    if (const std::string_view k = root["last"].str(); k.size() == 1 && k[0] >= 'a' && k[0] <= 'z' && v.marked & (1u << (k[0] - 'a'))) v.last_mark = k[0] - 'a';
    if (const auto it = by_name.find(root["track"].str()); it != by_name.end()) {
        const u32 row = static_cast<u32>(std::clamp<i64>(root["row"].integer(), 0, 1 << 30));
        u32 on = ~0u;
        for (u32 i = 0; i < v.lines.size(); ++i)
            if (v.lines[i].track == it->second && (on == ~0u || v.lines[i].row == row)) on = i;
        if (on != ~0u) v.line = on;
    }
    v.top = static_cast<u32>(std::clamp<i64>(root["top"].integer(), 0, static_cast<i64>(v.lines.size())));  // (the tab drawn: no further than there are lines)
    v.fit();
    if (const double a = root["from"].number(), b = root["to"].number(); b > a && a < end) v.show_window(a, b);
    v.cursor = 0;
    v.go_time(root["cursor"].number());
    return true;
}

}  // namespace blit
