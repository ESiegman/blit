// RGP files (rgpfile.hpp). The file's chunks are as Mesa writes them
// (src/amd/common/ac_rgp.c, MIT), and the markers a driver puts into the
// trace, a register written twice a time, as its ac_sqtt.h has them.
#include "rgpfile.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>

#include "elf.hpp"
#include "sqtt.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

namespace blit {

namespace {

constexpr u32 kMagic = 0x50303042;
constexpr u32 kMarkers[2] = {0xc342, 0xc343};  // SQ_THREAD_TRACE_USERDATA_2 and _3
constexpr size_t kWavesMost = 4'000'000, kInstructionsMost = 20'000'000;

template <class T>
T get(std::string_view b, u64 at) {
    T v{};
    if (at <= b.size() && sizeof v <= b.size() - at) std::memcpy(&v, b.data() + at, sizeof v);
    return v;
}

std::string text_at(std::string_view b, u64 at, size_t most) {
    if (at >= b.size()) return {};
    std::string_view s = b.substr(at, most);
    s = s.substr(0, std::min(s.find('\0'), s.size()));
    return std::string(s);
}

std::string grouped(u64 n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s;
}

std::string hex(u64 v) {
    char s[24];
    std::snprintf(s, sizeof s, "%016llx", static_cast<unsigned long long>(v));
    return s;
}

// A share of a whole, "12.5%".
std::string share(u64 part, u64 all) {
    char s[24];
    std::snprintf(s, sizeof s, "%.1f%%", all ? 100.0 * static_cast<double>(part) / static_cast<double>(all) : 0.0);
    return s;
}

// A Markdown table that reads as one before it is drawn as one too: its
// columns lined up, those from `right` on at their right.
class Rows {
public:
    Rows(std::vector<std::string> head, size_t right) : rows_{std::move(head)}, right_(right) {}
    void add(std::vector<std::string> row) { rows_.push_back(std::move(row)); }
    bool empty() const { return rows_.size() < 2; }
    std::string text() const {
        std::vector<size_t> wide(rows_[0].size(), 4);
        const auto width = [](const std::string& c) { return static_cast<size_t>(std::ranges::count_if(c, [](char x) { return (static_cast<u8>(x) & 0xc0) != 0x80; })); };
        for (const auto& row : rows_)
            for (size_t i = 0; i < wide.size(); ++i) wide[i] = std::max(wide[i], width(row[i]));
        std::string out;
        for (size_t r = 0; r < rows_.size(); ++r) {
            for (size_t i = 0; i < wide.size(); ++i) {
                const std::string pad(wide[i] - width(rows_[r][i]), ' ');
                out += "| " + (i < right_ ? rows_[r][i] + pad : pad + rows_[r][i]) + " ";
            }
            out += "|\n";
            if (r) continue;
            for (size_t i = 0; i < wide.size(); ++i) out += "|" + std::string(wide[i] + 1, '-') + (i < right_ ? "-" : ":");
            out += "|\n";
        }
        return out;
    }

private:
    std::vector<std::vector<std::string>> rows_;
    size_t right_;
};

struct Level {
    u32 number;
    std::string_view name;
};
constexpr Level kLevels[] = {{1, "gfx6"}, {2, "gfx7"}, {3, "gfx8"}, {4, "gfx8.1"}, {5, "gfx9"}, {7, "gfx10.1"}, {9, "gfx10.3"}, {12, "gfx11"}, {13, "gfx11.5"}, {16, "gfx12"}, {17, "gfx11.7"}};

// What a marker of a draw's kind says it is (Mesa's rgp_sqtt_marker_event_type).
std::string_view event_name(u32 type) {
    static constexpr std::string_view kNames[] = {
        "Draw", "Draw indexed", "Draw indirect", "Draw indexed indirect", "Draw indirect count", "Draw indexed indirect count", "Dispatch", "Dispatch indirect",
        "Copy buffer", "Copy image", "Blit image", "Copy buffer to image", "Copy image to buffer", "Update buffer", "Fill buffer", "Clear colour image",
        "Clear depth image", "Clear attachments", "Resolve image", "Wait for events", "Pipeline barrier", "Reset queries", "Copy query results",
        "Colour cleared by the pass", "Depth cleared by the pass", "Resolved by the pass", "The driver's own", "Draw indirect count", "Draw indexed indirect count", "",
        "Trace rays", "Trace rays indirect", "Build acceleration structures", "Build acceleration structures indirect", "Copy acceleration structure",
        "Copy acceleration structure to memory", "Copy memory to acceleration structure", "", "", "", "", "Draw mesh tasks", "Draw mesh tasks indirect count", "Draw mesh tasks indirect"};
    type &= 0x7fff;
    return type < std::size(kNames) && !kNames[type].empty() ? kNames[type] : "Event";
}

}  // namespace

bool rgp_is(std::string_view head) { return head.size() >= 4 && get<u32>(head, 0) == kMagic; }

bool rgp_read(std::string_view b, RgpFile* out, std::string* why) {
    if (!rgp_is(b) || b.size() < 56) return *why = "not a Radeon GPU Profiler file", false;
    if (const u32 major = get<u32>(b, 4); major != 1) return *why = "a Radeon GPU Profiler file of version " + std::to_string(major) + ": blit reads version 1", false;
    std::vector<u64> correlated;  // (the pipelines' own hashes, as their code goes by)
    std::vector<std::string> code;  // (each code object's shaders)
    std::map<i32, RgpFile::Stream> about;
    std::map<i32, std::string_view> data;
    u64 at = get<u32>(b, 16);
    while (at < b.size() && b.size() - at >= 16) {
        const u32 type = get<u8>(b, at);
        const i32 index = get<signed char>(b, at + 1);
        const u64 size = get<u32>(b, at + 8);
        if (size < 16 || size > b.size() - at) return *why = "the file is cut short, or damaged, at byte " + std::to_string(at), false;
        const std::string_view c = b.substr(at, size);
        // A table's records: how large each is, and how many.
        const auto table = [&](u64 least, const std::function<void(u64)>& each) {
            const u64 one = get<u32>(c, 24), n = get<u32>(c, 28);
            if (one < least) return;
            for (u64 i = 0; i < n && 32 + (i + 1) * one <= c.size(); ++i) each(32 + i * one);
        };
        switch (type) {
            case 0:  // the GPU
                out->clock = get<u64>(c, 24);
                out->engines = get<u32>(c, 56);
                out->level = get<u32>(c, 96);
                out->gpu = text_at(c, 152, 256);
                out->stamps = get<u64>(c, 424);
                break;
            case 1:  // a stream's
                about[index].engine = get<u32>(c, 16);
                about[index].version = get<u32>(c, 20);
                if (get<u16>(c, 4) >= 2) about[index].unit = get<i32>(c, 28);
                break;
            case 2: {
                const u64 from = get<u32>(c, 16), n = get<u32>(c, 20);
                if (from > b.size() || n > b.size() - from) return *why = "the file is cut short: a shader engine's trace goes past its end", false;
                data[index] = b.substr(from, n);
                break;
            }
            case 3: {
                static constexpr std::string_view kApis[] = {"Direct3D 12", "Vulkan", "", "OpenCL"};
                const u32 api = get<u32>(c, 16);
                out->made_for = api < std::size(kApis) ? kApis[api] : "";
                break;
            }
            case 5: {  // the queues, and what each was given
                const u64 queues = get<u32>(c, 16), events = get<u32>(c, 24), from = 32 + u64{get<u32>(c, 20)};
                std::vector<std::string> names;
                for (u64 i = 0; i < queues && 32 + (i + 1) * 24 <= c.size(); ++i) {
                    static constexpr std::string_view kQueues[] = {"Queue", "Graphics queue", "Compute queue", "Copy queue"};
                    const u8 kind = get<u8>(c, 32 + i * 24 + 16);
                    names.push_back(std::string(kQueues[kind < 4 ? kind : 0]) + (queues > 1 ? " " + std::to_string(i) : ""));
                }
                for (u64 i = 0; i < events && from + (i + 1) * 56 <= c.size(); ++i) {
                    const u64 e = from + i * 56;
                    const u32 q = get<u32>(c, e + 16);
                    out->submits.push_back({get<u32>(c, e), q < names.size() ? names[q] : "Queue", get<u64>(c, e + 40), get<u64>(c, e + 48)});
                }
                break;
            }
            case 8: out->counters = true; break;
            case 9: {  // the code, each an ELF
                const u64 n = get<u32>(c, 28);
                u64 p = 32;
                for (u64 i = 0; i < n && p + 4 <= c.size(); ++i) {
                    const u64 len = get<u32>(c, p);
                    p += 4;
                    if (len > c.size() - p) break;
                    std::string said, no;
                    if (const auto elf = Elf::read(std::string(c.substr(p, len)), &no))
                        for (const ElfSymbol& s : elf->symbols())
                            if (!s.name.empty() && s.type != 1 && s.shndx && !s.name.ends_with(".kd") && !s.name.starts_with("_symbol_") && !s.name.starts_with("_shdr_") && said.size() < 120 && !(", " + said + ",").contains(", " + std::string(s.name) + ",")) said += (said.empty() ? "" : ", ") + std::string(s.name);
                    code.push_back(said);
                    p += len;
                }
                break;
            }
            case 11:  // the program's pipelines, and the code each is
                table(24, [&](u64 r) {
                    out->pipelines.push_back({get<u64>(c, r), text_at(c, r + 24, 64)});
                    correlated.push_back(get<u64>(c, r + 8));
                });
                break;
            default: break;
        }
        at += size;
    }
    // (One's code is in its place in the list, where each has some.)
    if (code.size() == out->pipelines.size())
        for (size_t i = 0; i < code.size(); ++i)
            if (out->pipelines[i].name.empty()) out->pipelines[i].name = code[i];
    for (auto& [index, bytes] : data) {
        RgpFile::Stream s = about[index];
        s.bytes = bytes;
        out->streams.push_back(s);
    }
    if (out->streams.empty() && out->submits.empty()) return *why = "the profile has no trace in it", false;
    return true;
}

namespace {

// What the markers of one stream say, in order.
struct Marked {
    struct Event {
        u64 at = 0;
        std::string name, about;
        u64 pipeline = 0;
        u64 last = 0;  // the end of the last of its waves, in any engine
        u32 waves = 0;
        u64 busy = 0;  // its waves' time, all told
    };
    struct Stretch {
        u64 from = 0, to = 0;
        std::string name, about;
    };
    std::vector<Event> events;
    std::vector<Stretch> passes, barriers, buffers, pipelines;
    u64 markers = 0;
};

class Markers {
public:
    explicit Markers(const RgpFile& f) : file_(f) {}
    Marked out;

    void word(u64 time, u32 value) {
        if (have_.empty()) at_ = time;
        have_.push_back(value);
        now_ = time;
        if (have_.size() >= wanted()) take(), have_.clear();
    }
    void end(u64 time) {
        for (const size_t i : open_passes_) out.passes[i].to = time;
        if (bound_) out.pipelines.back().to = time;
        if (barrier_) out.barriers.back().to = time;
        if (buffer_) out.buffers.back().to = time;
    }

private:
    // How long the marker is that has started.
    size_t wanted() const {
        const u32 w = have_[0], more = (w >> 4 & 7) + 1;
        size_t least = 1;
        switch (w & 15) {
            case 0: least = w >> 31 ? 6 : 3; break;
            case 1: least = 4; break;
            case 2: case 12: least = 3; break;
            case 3: case 4: case 9: least = 2; break;
            case 5:
                // (A name follows, its length first, but for the end of a stretch.)
                if ((w >> 12 & 255) == 1) return 1;
                if (have_.size() < 2) return 2;
                return 2 + (std::min<u32>(have_[1], 1024) + 3) / 4;
            default: break;
        }
        return std::max<size_t>(least, more);
    }

    void take() {
        ++out.markers;
        const u32 w = have_[0];
        switch (w & 15) {
            case 0: {
                Marked::Event e;
                e.at = at_;
                const bool dims = w >> 31;
                // (A dispatch with its size and no kind of its own is a compute API's.)
                e.name = dims && !(w >> 7 & 0x7fffff) ? "Dispatch" : std::string(event_name(w >> 7 & 0xffffff));
                if (dims) e.about = std::to_string(have_[3]) + " \xC3\x97 " + std::to_string(have_[4]) + " \xC3\x97 " + std::to_string(have_[5]) + " groups";
                e.pipeline = pipeline_;
                out.events.push_back(std::move(e));
                break;
            }
            case 1:
                if (buffer_) out.buffers.back().to = at_;
                out.buffers.push_back({at_, at_, "Command buffer " + std::to_string(w >> 7 & 0xfffff), {}});
                buffer_ = true;
                break;
            case 2:
                if (buffer_) out.buffers.back().to = now_;
                buffer_ = false;
                break;
            case 3:
                if (barrier_) out.barriers.back().to = at_;
                out.barriers.push_back({at_, at_, "Barrier", have_[1] >> 31 ? "the driver's own" : ""});
                barrier_ = true;
                break;
            case 4: {
                if (!barrier_) break;
                barrier_ = false;
                Marked::Stretch& b = out.barriers.back();
                b.to = now_;
                // What it waited for, and what it emptied.
                static constexpr std::pair<u32, std::string_view> kWaits[] = {{27, "the end of the pipe"}, {28, "vertex work"}, {29, "pixel work"}, {30, "compute work"}};
                static constexpr std::pair<u32, std::string_view> kCaches[] = {{1, "vector cache dropped"}, {2, "instruction cache dropped"}, {3, "scalar cache dropped"}, {4, "L2 written back"}, {5, "L2 dropped"}, {6, "colour cache written back"}, {7, "colour cache dropped"}, {8, "depth cache written back"}, {9, "depth cache dropped"}, {26, "L1 dropped"}};
                std::string s;
                for (const auto& [bit, name] : kWaits)
                    if (w >> bit & 1) s += (s.empty() ? "waits for " : ", ") + std::string(name);
                for (const auto& [bit, name] : kCaches)
                    if (have_[1] >> bit & 1) s += (s.empty() ? "" : ", ") + std::string(name);
                if (const u32 n = have_[1] >> 10 & 0xffff) s += (s.empty() ? "" : ", ") + std::to_string(n) + (n == 1 ? " layout changed" : " layouts changed");
                if (!s.empty()) b.about += (b.about.empty() ? "" : ": ") + s;
                break;
            }
            case 5: {
                const u32 kind = w >> 12 & 255;
                if (kind == 1) {
                    close();
                    break;
                }
                std::string name;
                for (size_t i = 2; i < have_.size(); ++i)
                    for (int k = 0; k < 4 && name.size() < have_[1]; ++k) name += static_cast<char>(have_[i] >> (8 * k) & 255);
                while (!name.empty() && !name.back()) name.pop_back();
                if (kind == 2) open(name.empty() ? "Group" : name, "the program's own group");
                break;
            }
            case 6: {
                const u32 api = w >> 7 & 0xfffff;
                const bool ends = w >> 27 & 1;
                if (api == 31 && ends) open("Render pass", "");
                if (api == 33 && !ends) close();
                break;
            }
            case 12: {
                const u64 hash = have_[1] | u64{have_[2]} << 32;
                if (hash == pipeline_ && bound_) break;
                if (bound_) out.pipelines.back().to = at_;
                pipeline_ = hash, bound_ = true;
                out.pipelines.push_back({at_, at_, name_of(file_, hash), ((w >> 7 & 3) == 1 ? "compute, " : "graphics, ") + hex(hash)});
                break;
            }
            default: break;
        }
    }
    void open(std::string name, std::string about) {
        open_passes_.push_back(out.passes.size());
        out.passes.push_back({at_, at_, std::move(name), std::move(about)});
    }
    void close() {
        if (open_passes_.empty()) return;
        out.passes[open_passes_.back()].to = now_;
        open_passes_.pop_back();
    }

public:
    static std::string name_of(const RgpFile& f, u64 hash) {
        for (const RgpFile::Pipeline& p : f.pipelines)
            if (p.api == hash && !p.name.empty()) return p.name;
        return "Pipeline " + hex(hash).substr(0, 8);
    }

private:
    const RgpFile& file_;
    std::vector<u32> have_;
    u64 at_ = 0, now_ = 0, pipeline_ = 0;
    bool bound_ = false, barrier_ = false, buffer_ = false;
    std::vector<size_t> open_passes_;
};

struct Issued {
    u64 at = 0;
    SqttOp op;
    bool wait = false;  // (one that needs no unit: a wait, mostly)
};

struct Wave {
    u64 from = 0;
    u32 event = 0;  // (from 1; 0: none started before it)
    bool on = false;
    std::vector<Issued> did;
    std::vector<u64> pending;  // (gfx9: issued, what is yet to come)
};

// How long waves stood after each kind of instruction.
struct Waits {
    struct Row {
        u64 count = 0, busy = 0, waited = 0, longest = 0;
    };
    std::array<Row, SqttOp::kUnits + 2> rows{};  // (then: waits, and before a wave's first)
    u64 all = 0;  // the waves' time
};
constexpr size_t kAfterWait = SqttOp::kUnits, kAtStart = SqttOp::kUnits + 1;

std::string_view row_name(size_t i) {
    return i == kAfterWait ? "wait or hint" : i == kAtStart ? "before the first" : sqtt_unit(static_cast<SqttOp::Unit>(i));
}

}  // namespace

bool read_rgp_trace(std::string_view bytes, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why) {
    RgpFile f;
    if (!rgp_read(bytes, &f, why)) return false;
    std::string level;
    for (const Level& l : kLevels)
        if (l.number == f.level) level = l.name;
    about->kind = "AMD RGP profile";
    about->gpu = f.gpu + (level.empty() ? "" : (f.gpu.empty() ? "" : ", ") + level);
    about->program = f.made_for.empty() ? "" : f.made_for + (f.made_for == "OpenCL" ? " program" : " frame");

    u32 not_read = 0, version = 0;
    for (const RgpFile::Stream& s : f.streams)
        if (!s.bytes.empty() && !sqtt_layout(s.version)) ++not_read, version = s.version;

    Marked marks;           // the first engine's that has any (each is told of all of them)
    bool marked = false;
    std::vector<Marked::Event> events;
    Waits waits;
    Rows engines({"Engine", "Waves", "Most at once", "Instructions", "Trace"}, 1);
    u64 waves_all = 0, instructions = 0;
    bool cut = false;
    const auto clocks = [&](u64 n) {
        std::string s = grouped(n) + (n == 1 ? " clock" : " clocks");
        if (f.clock) {
            char t[40];
            const double us = static_cast<double>(n) * 1e6 / static_cast<double>(f.clock);
            std::snprintf(t, sizeof t, us < 1 ? " (%.3g ns)" : us < 1000 ? " (%.4g \xC2\xB5s)" : " (%.4g ms)", us < 1 ? us * 1000 : us < 1000 ? us : us / 1000);
            s += t;
        }
        return s;
    };
    struct Drawn {
        u32 track;
        u64 from, to;
        u32 event, detail;
    };
    std::vector<Drawn> drawn;  // (named once the events are known)
    const i32 frame = static_cast<i32>(out->track(f.made_for.empty() ? "The GPU's work" : f.made_for, -1, TraceKind::kGroup, 0));

    for (size_t si = 0; si < f.streams.size(); ++si) {
        const RgpFile::Stream& s = f.streams[si];
        const SqttLayout* const layout = sqtt_layout(s.version);
        if (!layout || s.bytes.empty()) continue;
        const std::string engine = "Shader engine " + std::to_string(s.engine);
        const i32 group = static_cast<i32>(out->track(engine, -1, TraceKind::kGroup, 10 + 2 * static_cast<u32>(si)));
        i32 traced = -1;
        const u32 flying = out->track("Waves at once", group, TraceKind::kCounter, 0);
        std::map<u32, u32> tracks, slots;  // (a SIMD's, and a traced wave's slot's)
        std::unordered_map<u32, Wave> now;
        Markers m(f);
        u32 event = 0, traced_simd = 0, at_once = 0, most = 0;
        u64 end = 0, used = 0, waves = 0, did = 0;  // (used: the last wave's end, or marker)
        std::vector<std::pair<u32, u64>> starts;  // (event, end) of each wave, for the events
        bool unmatched = false;
        const auto key_of = [](const SqttToken& t) { return static_cast<u32>(t.sa) << 16 | static_cast<u32>(t.cu) << 12 | static_cast<u32>(t.simd) << 8 | t.wave; };
        const auto here = [&](const SqttToken& t, u32 simd, u32 slot) -> Wave* {
            (void)t;
            const auto it = now.find(static_cast<u32>(s.unit) << 12 | simd << 8 | slot);
            return it != now.end() && it->second.on ? &it->second : nullptr;
        };
        const auto finish = [&](u32 key, Wave& w, u64 to) {
            to = std::max(to, w.from + 1);
            const u32 simd = key >> 8 & 15, cu = key >> 12 & 15, sa = key >> 16;
            const std::string place = (sa ? "SA 1 " : "") + std::string(layout->compute_unit) + " " + std::to_string(cu) + " SIMD " + std::to_string(simd);
            const u32 where = key >> 8;
            auto t = tracks.find(where);
            if (t == tracks.end()) t = tracks.emplace(where, out->track(place, group, TraceKind::kQueue, 1 + where)).first;
            ++waves;
            used = std::max(used, to);
            waves_all += 1;
            starts.emplace_back(w.event, to);
            std::string said = "wave slot " + std::to_string(key & 255) + ", " + clocks(to - w.from);
            if (!w.did.empty()) {
                if (traced < 0) traced = static_cast<i32>(out->track("Engine " + std::to_string(s.engine) + "'s instructions", -1, TraceKind::kGroup, 11 + 2 * static_cast<u32>(si)));
                auto slot = slots.find(key);
                if (slot == slots.end()) slot = slots.emplace(key, out->track("Wave " + std::to_string(key & 255) + ", " + place, traced, TraceKind::kThread, key)).first;
                std::ranges::stable_sort(w.did, {}, &Issued::at);
                u64 waited = 0;
                const auto rest = [&](size_t row, u64 from, u64 until) {
                    if (until <= from) return;
                    waits.rows[row].waited += until - from;
                    waits.rows[row].longest = std::max(waits.rows[row].longest, until - from);
                    waited += until - from;
                    if (until - from >= 4) out->span(slot->second, from, until, row == kAtStart ? "waiting for its first instruction" : row == kAfterWait ? "waiting" : "waiting after " + std::string(row_name(row)), 0, clocks(until - from));
                };
                rest(kAtStart, w.from, w.did[0].at);
                for (size_t i = 0; i < w.did.size(); ++i) {
                    const Issued& d = w.did[i];
                    const u64 next = std::max(d.at, i + 1 < w.did.size() ? w.did[i + 1].at : to);
                    const u64 busy = std::min<u64>(next - d.at, d.wait ? 1 : d.op.clocks);
                    const size_t row = d.wait ? kAfterWait : static_cast<size_t>(d.op.unit);
                    ++waits.rows[row].count;
                    waits.rows[row].busy += busy;
                    if (busy) out->span(slot->second, d.at, d.at + busy, row_name(row));
                    rest(row, d.at + busy, next);
                }
                waits.all += to - w.from;
                did += w.did.size();
                instructions += w.did.size();
                said += ", " + grouped(w.did.size()) + " instructions, waiting " + share(waited, to - w.from) + " of it";
            }
            drawn.push_back({t->second, w.from, to, w.event, out->detail(std::move(said))});
            w = {};
        };
        const u64 unknown = sqtt_read(s.bytes, *layout, [&](const SqttToken& t) {
            end = std::max(end, t.time);
            switch (t.kind) {
                case SqttToken::kHeader: traced_simd = t.simd; break;
                case SqttToken::kRegister:
                    if (t.reg == kMarkers[0] || t.reg == kMarkers[1]) m.word(t.time, t.value), used = t.time, event = static_cast<u32>(m.out.events.size());
                    break;
                case SqttToken::kWaveStart: {
                    if (waves_all + now.size() >= kWavesMost) {
                        cut = true;
                        break;
                    }
                    Wave& w = now[key_of(t)];
                    if (w.on) finish(key_of(t), w, t.time);  // (its end was lost)
                    else out->counter(flying, t.time, ++at_once), most = std::max(most, at_once);
                    w.from = t.time, w.event = event, w.on = true;
                    break;
                }
                case SqttToken::kWaveEnd: {
                    const auto it = now.find(key_of(t));
                    if (it == now.end() || !it->second.on) {
                        unmatched = true;  // (it started before the trace did)
                        break;
                    }
                    finish(it->first, it->second, t.time);
                    out->counter(flying, t.time, --at_once);
                    break;
                }
                case SqttToken::kVector:
                    if (Wave* w = here(t, traced_simd, t.wave)) w->did.push_back({t.time, {SqttOp::kVector, 1, false}, false});
                    break;
                case SqttToken::kImmediate:
                    for (u32 i = 0; i < 32; ++i)
                        if (t.mask >> i & 1)
                            if (Wave* w = here(t, traced_simd, i)) w->did.push_back({t.time, {SqttOp::kScalar, 1, false}, true});
                    break;
                case SqttToken::kIssue:
                    for (u32 i = 0; i < 10; ++i) {
                        const u32 how = t.mask >> (2 * i) & 3;
                        Wave* const w = how >= 2 ? here(t, t.simd, i) : nullptr;
                        if (!w) continue;
                        if (how == 3) w->did.push_back({t.time, {SqttOp::kScalar, 4, false}, true});
                        else w->pending.push_back(t.time);
                    }
                    break;
                case SqttToken::kInst: {
                    const SqttOp op = layout->op(t.op);
                    if (op.other || instructions >= kInstructionsMost) break;
                    const bool said = s.version == 6;
                    if (Wave* w = here(t, said ? t.simd : traced_simd, t.wave)) {
                        u64 when = t.time;
                        if (!w->pending.empty()) when = w->pending.front(), w->pending.erase(w->pending.begin());
                        w->did.push_back({when, op, false});
                    }
                    break;
                }
                default: break;
            }
        });
        if (stop.stop_requested()) return *why = "stopped", false;
        // (Those still going as the trace ended.)
        std::vector<u32> left;
        for (const auto& [k, w] : now)
            if (w.on) left.push_back(k);
        std::ranges::sort(left);
        for (const u32 k : left) finish(k, now[k], end);
        m.end(used);
        if (!marked && !m.out.events.empty()) marks = std::move(m.out), marked = true;
        else if (!marked && m.out.markers > marks.markers) marks = std::move(m.out);
        if (events.size() < marks.events.size()) events.resize(marks.events.size());
        for (const auto& [e, to] : starts)
            if (e && e <= events.size()) events[e - 1].last = std::max(events[e - 1].last, to), ++events[e - 1].waves;
        engines.add({std::to_string(s.engine), grouped(waves), std::to_string(most), did ? grouped(did) : "\xE2\x80\x93", clocks(end)});
        about->skipped += unknown / 8;
        (void)unmatched;
    }

    // The frame's own lines: what the markers say.
    const auto lines = [&](const char* name, const std::vector<Marked::Stretch>& all, u32 order) {
        if (all.empty()) return;
        const u32 t = out->track(name, frame, TraceKind::kMarker, order);
        for (const Marked::Stretch& s : all) out->span(t, s.from, std::max(s.to, s.from + 1), s.name, 0, s.about.empty() ? clocks(std::max(s.to, s.from) - s.from) : s.about + ", " + clocks(std::max(s.to, s.from) - s.from));
    };
    lines("Command buffers", marks.buffers, 0);
    lines("Passes", marks.passes, 1);
    lines("Pipelines", marks.pipelines, 2);
    if (!marks.events.empty()) {
        const u32 t = out->track("Draws and dispatches", frame, TraceKind::kQueue, 3);
        for (size_t i = 0; i < marks.events.size(); ++i) {
            const Marked::Event& e = marks.events[i];
            const u64 to = std::max(e.at + 1, events[i].last);
            std::string said = e.about;
            if (e.pipeline) said += (said.empty() ? "" : ", ") + Markers::name_of(f, e.pipeline);
            said += (said.empty() ? "" : ", ") + grouped(events[i].waves) + (events[i].waves == 1 ? " wave, " : " waves, ") + clocks(to - e.at);
            out->span(t, e.at, to, std::to_string(i + 1) + " " + e.name, i + 1, std::move(said));
        }
    }
    lines("Barriers", marks.barriers, 4);
    for (const Drawn& d : drawn) {
        const bool of = d.event && d.event <= marks.events.size();
        out->span_with(d.track, d.from, d.to, of ? std::to_string(d.event) + " " + marks.events[d.event - 1].name : "Wave", of ? d.event : 0, d.detail);
    }

    // The queues' times are of another clock: on their own where nothing else is read, else in the page.
    Rows queued({"Queue", "What", "From", "Took"}, 2);
    if (!f.submits.empty()) {
        const double ns = f.stamps ? 1e9 / static_cast<double>(f.stamps) : 10;
        static constexpr std::string_view kKinds[] = {"Command buffers", "Semaphore signalled", "Semaphore waited for", "Present"};
        std::map<std::string, u32> tracks;
        u64 first = ~u64{0};
        for (const RgpFile::Submit& s : f.submits)
            if (s.from) first = std::min(first, s.from);
        for (const RgpFile::Submit& s : f.submits) {
            const std::string_view kind = kKinds[s.kind < 4 ? s.kind : 0];
            if (!s.from || s.to < s.from) continue;
            const u64 from = static_cast<u64>(static_cast<double>(s.from - first) * ns), len = static_cast<u64>(static_cast<double>(s.to - s.from) * ns);
            if (drawn.empty() && marks.events.empty()) {
                if (!tracks.contains(s.queue)) tracks[s.queue] = out->track(s.queue, frame, TraceKind::kQueue, 20 + static_cast<u32>(tracks.size()));
                out->span(tracks[s.queue], from, from + std::max<u64>(1, len), kind);
                ++about->spans;
            }
            const auto ms = [](u64 v) {
                char t[40];
                std::snprintf(t, sizeof t, "%.3f ms", static_cast<double>(v) / 1e6);
                return std::string(t);
            };
            queued.add({s.queue, std::string(kind), ms(from), ms(len)});
        }
    }
    out->finish();
    const bool read = !drawn.empty() || !marks.events.empty();
    if (read) about->unit = "clocks";
    about->no_source = "an RGP profile has none";
    about->dispatches = marks.events.size();
    about->markers = marks.markers;
    about->spans += waves_all;
    const std::string unread = not_read ? "Its trace is of version " + sqtt_version_name(version) + ", whose waves blit does not read: gfx9, gfx11 and gfx12's it does." : "";
    if (out->spans().empty()) return *why = unread.empty() ? "nothing ran while the profile was taken: no wave, no draw and no marker is in it" : unread, false;

    std::string& p = about->waits;
    p = "# Where the GPU's waves waited\n\n" + about->gpu + (f.clock ? ", shaders at " + grouped(f.clock / 1'000'000) + " MHz" : "") + ". " + (marks.events.size() == 1 ? "1 draw or dispatch" : grouped(marks.events.size()) + " draws and dispatches") + " ran as " + grouped(waves_all) + (waves_all == 1 ? " wave" : " waves") + ".\n\n";
    if (!unread.empty()) p += unread + "\n\n";
    if (cut) p += "Only the first " + grouped(kWavesMost) + " waves are shown.\n\n";
    if (instructions) {
        std::vector<size_t> order;
        for (size_t i = 0; i < waits.rows.size(); ++i)
            if (waits.rows[i].count || waits.rows[i].waited) order.push_back(i);
        std::ranges::stable_sort(order, std::greater{}, [&](size_t i) { return waits.rows[i].waited; });
        p += "The GPU traces the instructions of one SIMD in each shader engine that was asked to. A wave waits from the end of one instruction to its next one, and that time is put down to the instruction before it: after a load from memory, most of it is the load's data being waited for. In clocks; the share is of the traced waves' whole time.\n\n";
        Rows t({"After", "Count", "Busy", "Waited", "Share", "Longest"}, 1);
        for (const size_t i : order) {
            const Waits::Row& r = waits.rows[i];
            t.add({std::string(row_name(i)), i == kAtStart ? std::string("\xE2\x80\x93") : grouped(r.count), grouped(r.busy), grouped(r.waited), share(r.waited, waits.all), grouped(r.longest)});
        }
        p += t.text() + "\n";
    } else if (waves_all) {
        p += "No instructions are in it: the profile was taken without instruction timing (RADV_THREAD_TRACE_INSTRUCTION_TIMING=1 with Mesa, \"Enable instruction tracing\" in Radeon Developer Panel).\n\n";
    }
    if (!marks.events.empty()) {
        // The longest of them.
        std::vector<size_t> order(marks.events.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        const auto length = [&](size_t i) { return events[i].last > marks.events[i].at ? events[i].last - marks.events[i].at : 0; };
        std::ranges::stable_sort(order, std::greater{}, length);
        p += "## The longest draws and dispatches\n\nA wave is put down to the last draw or dispatch the GPU had been given when it started.\n\n";
        Rows t({"Event", "Pipeline", "Waves", "Took"}, 2);
        for (size_t k = 0; k < order.size() && k < 30; ++k) {
            const Marked::Event& e = marks.events[order[k]];
            t.add({std::to_string(order[k] + 1) + " " + e.name + (e.about.empty() ? "" : ", " + e.about), e.pipeline ? Markers::name_of(f, e.pipeline) : "", grouped(events[order[k]].waves), clocks(length(order[k]))});
        }
        p += t.text() + "\n";
    }
    if (!engines.empty()) p += "## Shader engines\n\n" + engines.text() + "\n";
    if (!queued.empty()) p += "## Queues\n\n" + queued.text() + "\n";
    if (f.counters) p += "The file has performance counters as well, which blit does not show.\n";
    return true;
}

}  // namespace blit
