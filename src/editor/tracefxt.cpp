// A Fuchsia trace (fuchsia.dev's trace format: .fxt, .ftf) into a TraceIndex
// (tracecpu.hpp), which magic-trace writes: every call of the last moments of
// a program, from Intel PT. Records of 8-byte words, the first of each its
// type (4 bits) and its size in words (12):
// - 0 metadata: which provider wrote what follows, 1 initialization (ticks
//   a second), 2 a string and 3 a thread, each by a number that later
//   records name it with (a provider's own);
// - 4 an event, by its kind (instant, counter, duration's begin, end or
//   both, async, flow), with its thread, category, name and arguments;
// - 7 a process's or a thread's name.
// The kernel's switches (8), logs and blobs are passed over and counted.
// magic-trace gives a call its address, and its file and line where the
// program's debug information has them by address; where they are not there
// (a program that is loaded anywhere, as most are now) the function is
// looked for by name in the program itself. Checked on a Fuchsia device's
// trace, and on bytes written as magic-trace's own writer does.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

#include "tracecpu.hpp"

namespace blit {

namespace {

constexpr std::string_view kMagic("\x10\x00\x04\x46\x78\x54\x16\x00", 8);
constexpr std::string_view kMagicTrace = "jane_tracing";  // (the provider's name magic-trace gives)

class Fxt {
public:
    Fxt(std::string_view b, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about) : b_(b), sources_(sources), reading_(reading), out_(*out), about_(*about) {}

    bool read(std::string* why) {
        about_.kind = "Fuchsia trace";
        about_.no_source = "the trace names no source, and its program isn't here with debug information (-g)";
        out_.reserve(b_.size() / 32 + 64);
        now_ = &providers_[0];
        u64 events = 0, step = 0;
        size_t at = 0;
        while (at + 8 <= b_.size()) {
            if ((++step & 0xfffff) == 0) {
                if (reading_.stop.stop_requested()) return false;
                reading_.at(static_cast<double>(at) / static_cast<double>(b_.size()) * 0.9);
            }
            const u64 head = word(at);
            const u32 type = head & 15;
            const u64 words = type == 15 ? (head >> 4) & 0xffffffff : (head >> 4) & 0xfff;
            if (!words || words * 8 > b_.size() - at) break;  // (cut short, as a trace stopped in its middle is)
            const std::string_view r = b_.substr(at, words * 8);
            at += words * 8;
            switch (type) {
                case 0: metadata(head, r); break;
                case 1: now_->ticks = std::max<u64>(1, get(r, 1)); break;
                case 2: string(head, r); break;
                case 3: now_->threads[(head >> 16) & 0xff] = {get(r, 1), get(r, 2), kNone}; break;
                case 4: event(head, r), ++events; break;
                case 7: name_of_object(head, r); break;
                default: ++about_.skipped; break;
            }
        }
        if (at < b_.size()) about_.said = "cut short: read as far as it goes";
        for (Lane& l : lanes_) {
            if (!l.open.empty()) l.last = std::max(l.last, out_.spans()[l.open.back()].t0 + 1);  // (one just begun: inside those it is in)
            for (; !l.open.empty(); l.open.pop_back()) {
                const std::string& had = out_.detail_of(out_.span_detail(l.open.back()));
                out_.set_detail(l.open.back(), out_.detail(had + (had.empty() ? "" : " \xC2\xB7 ") + "did not end in the recording"));
                out_.end(l.open.back(), l.last);
            }
        }
        for (Lane& l : lanes_)
            if (!l.flows.empty()) join(l);
        about_.spans = spans_;
        if (!events) return *why = "no events in it", false;
        name_tracks();
        reading_.at(1);
        out_.finish();
        return true;
    }

private:
    struct Lane {  // a thread's track
        u32 track = 0;
        u64 pid = 0, tid = 0, last = 0;
        std::vector<u32> open;
        std::vector<std::pair<u64, u64>> flows;  // (when, the number its two ends share)
    };

    // A track's flows, each to the innermost of its spans that holds its time.
    void join(Lane& l) {
        const std::vector<TraceSpan>& spans = out_.spans();
        std::vector<u32> its, open;
        for (u32 s = 0; s < spans.size(); ++s)
            if (spans[s].track == l.track) its.push_back(s);
        std::ranges::sort(its, {}, [&](u32 s) { return std::pair(spans[s].t0, ~spans[s].t1); });
        std::ranges::sort(l.flows);
        size_t next = 0;
        for (const auto& [t, id] : l.flows) {
            for (; next < its.size() && spans[its[next]].t0 <= t; ++next) {
                while (!open.empty() && spans[open.back()].t1 <= spans[its[next]].t0) open.pop_back();
                open.push_back(its[next]);
            }
            while (!open.empty() && spans[open.back()].t1 < t) open.pop_back();
            if (!open.empty()) out_.set_corr(open.back(), id);
        }
    }

    static constexpr u32 kNone = ~0u;
    struct Thread {
        u64 pid = 0, tid = 0;
        u32 lane = kNone;
    };
    struct Provider {
        std::string name;
        u64 ticks = 1'000'000'000;  // a second's
        std::unordered_map<u32, std::string_view> strings;
        std::unordered_map<u32, u32> ids;  // (a string's as a name of the index)
        Thread threads[256];
        // An event's arguments read once for the same bytes (a call says the
        // same each time): until a string they name is another.
        struct Said {
            u32 detail = 0, place = 0;
        };
        std::unordered_map<std::string_view, Said> said;
    };
    struct Arg {
        u32 type = 0;
        std::string_view name, text;
        u64 value = 0;
    };

    u64 word(size_t at) const {
        u64 v = 0;
        if (at + 8 <= b_.size()) std::memcpy(&v, b_.data() + at, 8);
        return v;
    }
    static u64 get(std::string_view r, size_t w) {
        u64 v = 0;
        if (w * 8 + 8 <= r.size()) std::memcpy(&v, r.data() + w * 8, 8);
        return v;
    }
    static double as_double(u64 v) {
        double d = 0;
        std::memcpy(&d, &v, 8);
        return d;
    }
    // A string named by its number, or (the top bit) written where `*w` is.
    std::string_view text(u32 ref, std::string_view r, size_t* w) const {
        if (!(ref & 0x8000)) {
            const auto s = now_->strings.find(ref);
            return s == now_->strings.end() ? std::string_view() : s->second;
        }
        const size_t n = ref & 0x7fff, at = std::min(r.size(), *w * 8);
        *w += (n + 7) / 8;
        return r.substr(at, n);
    }
    u32 name_id(u32 ref, std::string_view r, size_t* w) {
        if (ref & 0x8000) return out_.name(text(ref, r, w));
        const auto [it, fresh] = now_->ids.try_emplace(ref, 0);
        if (fresh) it->second = out_.name(text(ref, r, w));
        return it->second;
    }
    u64 ns(u64 ticks) const {
        const u64 a = now_->ticks;
        return a == 1'000'000'000 ? ticks : ticks / a * 1'000'000'000 + static_cast<u64>(static_cast<double>(ticks % a) * 1e9 / static_cast<double>(a));
    }

    void metadata(u64 head, std::string_view r) {
        const u32 kind = (head >> 16) & 15, id = static_cast<u32>(head >> 20);
        if (kind != 1 && kind != 2) return;
        now_ = &providers_[id];
        if (kind == 1) {
            now_->name = r.substr(8, (head >> 52) & 0xff);
            if (now_->name == kMagicTrace) about_.kind = "magic-trace";
        }
    }

    void string(u64 head, std::string_view r) {
        const u32 id = (head >> 16) & 0x7fff;
        const std::string_view s = r.substr(8, (head >> 32) & 0x7fff);
        std::string_view& slot = now_->strings[id];
        if (slot.data() && slot != s) now_->ids.erase(id), now_->said.clear();
        slot = s;
    }

    Arg argument(std::string_view r, size_t* w) const {
        const size_t start = *w;
        const u64 head = get(r, start);
        const size_t size = std::max<u64>(1, (head >> 4) & 0xfff);
        Arg a;
        a.type = head & 15;
        size_t at = start + 1;
        a.name = text((head >> 16) & 0xffff, r, &at);
        switch (a.type) {
            case 1: a.value = static_cast<u64>(static_cast<i64>(static_cast<i32>(head >> 32))); break;
            case 2: a.value = head >> 32; break;
            case 9: a.value = (head >> 32) & 1; break;
            case 6: a.text = text((head >> 32) & 0xffff, r, &at); break;
            default: a.value = get(r, at); break;
        }
        *w = start + size;
        return a;
    }
    static double number(const Arg& a) { return a.type == 5 ? as_double(a.value) : a.type == 1 || a.type == 3 ? static_cast<double>(static_cast<i64>(a.value)) : static_cast<double>(a.value); }
    static std::string words(const Arg& a) {
        char b[40];
        switch (a.type) {
            case 1:
            case 3: return std::to_string(static_cast<i64>(a.value));
            case 5: std::snprintf(b, sizeof b, "%g", as_double(a.value)); return b;
            case 6: return std::string(a.text);
            case 7: std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(a.value)); return b;
            case 9: return a.value ? "true" : "false";
            default: return std::to_string(a.value);
        }
    }

    // An event's arguments: where it is from, as magic-trace, Chromium and
    // Perfetto name it, and the rest as a line.
    Provider::Said said(std::string_view r, size_t w, u32 count, std::string_view name) {
        if (!count) return {};
        const std::string_view key = r.substr(std::min(r.size(), w * 8));
        if (const auto had = now_->said.find(key); had != now_->said.end()) return had->second;
        std::string line, file;
        u64 file_line = 1;
        for (u32 i = 0; i < count; ++i) {
            const Arg a = argument(r, &w);
            if (a.type == 6 && (a.name == "file" || a.name == "src_file" || a.name == "file_name")) file = a.text;
            else if (a.type != 6 && (a.name == "line" || a.name == "src_line" || a.name == "line_number")) file_line = std::max<u64>(1, a.value);
            else if (a.name == "symbol" ? a.text == name : a.name == "col") continue;  // (its name again)
            else if (a.name == "inferred_start_time") line += std::string(line.empty() ? "" : " \xC2\xB7 ") + "when it began is not known: shown as early as it could be";
            else line += (line.empty() ? "" : " \xC2\xB7 ") + std::string(a.name) + " " + words(a);
        }
        Provider::Said s;
        s.detail = out_.detail(std::move(line));
        if (!file.empty()) s.place = out_.name((sources_ && !file.starts_with('/') ? sources_->whole(file) : file) + ":" + std::to_string(file_line));
        now_->said.emplace(key, s);
        return s;
    }

    u32 lane_of(Thread& t) {
        if (t.lane != kNone) return t.lane;
        const auto [it, fresh] = lane_ids_.try_emplace({t.pid, t.tid}, static_cast<u32>(lanes_.size()));
        if (fresh) {
            Lane l;
            l.pid = t.pid, l.tid = t.tid;
            l.track = out_.track("", static_cast<i32>(group_of(t.pid)), TraceKind::kThread, static_cast<u32>(lanes_.size()));
            lanes_.push_back(std::move(l));
        }
        return t.lane = it->second;
    }
    u32 group_of(u64 pid) {
        const auto it = groups_.find(pid);
        if (it != groups_.end()) return it->second;
        if (about_.kind == "magic-trace")  // (its process of each thread: those of one process together)
            if (const std::string own = magic_name(pid).pid; !own.empty())
                for (const auto& [other, track] : groups_)
                    if (magic_name(other).pid == own) return groups_.emplace(pid, track).first->second;
        return groups_[pid] = out_.track("", -1, TraceKind::kGroup, static_cast<u32>(groups_.size()));
    }

    // Where a call of a program's function is, by its name alone.
    u32 place_by_name(u64 pid, u32 name) {
        if (!sources_ || now_->name != kMagicTrace) return 0;
        const auto [it, fresh] = by_name_.try_emplace({pid, name}, 0);
        if (fresh)
            if (const std::string program = magic_name(pid).program; !program.empty()) it->second = out_.name(sources_->named(program, out_.name_of(name)));
        return it->second;
    }

    void event(u64 head, std::string_view r) {
        const u32 kind = (head >> 16) & 15, count = (head >> 20) & 15, thread = (head >> 24) & 0xff;
        const u64 t = ns(get(r, 1));
        size_t w = 2;
        Thread here;
        if (!thread) here = {get(r, 2), get(r, 3), kNone}, w = 4;
        Thread& th = thread ? now_->threads[thread] : here;
        const u32 cat = name_id((head >> 32) & 0xffff, r, &w), name = name_id((head >> 48) & 0xffff, r, &w);
        if (kind == 1) return counter(th.pid, t, name, count, r, w);
        Lane& l = lanes_[lane_of(th)];
        l.last = std::max(l.last, t);
        const u64 extra = get(r, r.size() / 8 - 1);  // (an end's time, an id: the record's last word)
        const std::string_view args = kind >= 4 ? r.substr(0, r.size() - 8) : r;
        const auto starts = [&] {
            const Provider::Said s = said(args, w, count, out_.name_of(name));
            ++spans_;
            return out_.begin(l.track, t, name, cat, s.place ? s.place : place_by_name(l.pid, name), s.detail);
        };
        switch (kind) {
            case 0: out_.instant(l.track, t, out_.name_of(name)); break;
            case 2: l.open.push_back(starts()); break;
            case 3: {
                if (l.open.empty()) {
                    ++about_.skipped;  // (an end with no beginning)
                    break;
                }
                const u32 s = l.open.back();
                l.open.pop_back();
                out_.end(s, t);
                if (const u32 more = said(args, w, count, out_.name_of(name)).detail) {
                    const std::string& had = out_.detail_of(out_.span_detail(s));
                    out_.set_detail(s, had.empty() ? more : out_.detail(had + " \xC2\xB7 " + out_.detail_of(more)));
                }
                break;
            }
            case 4: {
                const u64 end = ns(extra);
                out_.end(starts(), end);
                l.last = std::max(l.last, end);
                break;
            }
            case 5:
            case 6:
            case 7: async(l.pid, kind, t, name, cat, extra, said(args, w, count, out_.name_of(name))); break;
            case 8:
            case 9:
            case 10:  // (a flow's is the span it is in, which may be written after it)
                l.flows.push_back({t, (1ull << 60) | flows_.try_emplace({cat, name, extra}, flows_.size() + 1).first->second});
                break;
            default: ++about_.skipped; break;
        }
    }

    // Work that overlaps, matched by its number: a track for each category.
    void async(u64 pid, u32 kind, u64 t, u32 name, u32 cat, u64 id, Provider::Said s) {
        auto it = async_tracks_.find({pid, cat});
        if (it == async_tracks_.end()) {
            const std::string& c = out_.name_of(cat);
            it = async_tracks_.emplace(std::pair{pid, cat}, out_.track(c.empty() ? "Async" : c + " (async)", static_cast<i32>(group_of(pid)), TraceKind::kThread, 500'000 + static_cast<u32>(async_tracks_.size()))).first;
        }
        if (kind == 6) return out_.instant(it->second, t, out_.name_of(name));
        std::vector<u32>& open = async_open_[{pid, cat, id}];
        if (kind == 5) {
            open.push_back(out_.begin(it->second, t, name, cat, s.place, s.detail)), ++spans_;
        } else if (open.empty()) {
            ++about_.skipped;
        } else {
            out_.end(open.back(), t);
            open.pop_back();
        }
    }

    void counter(u64 pid, u64 t, u32 name, u32 count, std::string_view r, size_t w) {
        const u64 id = get(r, r.size() / 8 - 1);
        for (u32 i = 0; i < count; ++i) {
            const Arg a = argument(r, &w);
            if (a.type == 6 || !a.type) continue;
            const std::string label = count == 1 ? out_.name_of(name) : out_.name_of(name) + "." + std::string(a.name);
            auto it = counters_.find({pid, label, id});
            if (it == counters_.end()) {
                const bool same = std::ranges::any_of(counters_, [&](const auto& c) { return std::get<0>(c.first) == pid && std::get<1>(c.first) == label; });
                it = counters_.emplace(std::tuple{pid, label, id}, out_.track(same ? label + " #" + std::to_string(id) : label, static_cast<i32>(group_of(pid)), TraceKind::kCounter, 1'000'000 + static_cast<u32>(counters_.size()))).first;
            }
            out_.counter(it->second, t, number(a));
        }
    }

    void name_of_object(u64 head, std::string_view r) {
        size_t w = 2;
        const std::string name(text((head >> 24) & 0xffff, r, &w));
        const u32 kind = (head >> 16) & 0xff;
        if (kind == 1) processes_[get(r, 1)] = name;
        else if (kind == 2) threads_[get(r, 1)] = name;
    }

    // magic-trace's "processes" are threads, each called "COMMAND LINE
    // [pid=1] [tid=2]", their one thread "main".
    struct MagicName {
        std::string program, pid, tid;
    };
    MagicName magic_name(u64 koid) const {
        MagicName m;
        const auto p = processes_.find(koid);
        if (p == processes_.end()) return m;
        const std::string& s = p->second;
        const size_t at = s.rfind("[pid=");
        if (at == std::string::npos) return m;
        m.program = s.substr(0, std::min(at, s.find(' ')));
        m.pid = s.substr(at + 5, s.find(']', at) - at - 5);
        const size_t tid = s.find("[tid=", at);
        m.tid = tid == std::string::npos ? m.pid : s.substr(tid + 5, s.find(']', tid) - tid - 5);
        return m;
    }

    void name_tracks() {
        std::map<u64, MagicName> magic;
        for (const auto& [pid, track] : groups_) {
            if (about_.kind == "magic-trace") magic[pid] = magic_name(pid);
            const MagicName& m = magic[pid];
            const auto p = processes_.find(pid);
            if (!m.pid.empty()) {
                if (about_.program.empty()) about_.program = m.program;
                out_.set_track_name(track, (m.program.empty() ? "Process" : m.program.substr(m.program.find_last_of('/') + 1)) + " " + m.pid);
            } else {
                out_.set_track_name(track, p != processes_.end() && !p->second.empty() ? about_.kind == "magic-trace" ? p->second : p->second + " " + std::to_string(pid) : "Process " + std::to_string(pid));
            }
        }
        for (const Lane& l : lanes_) {
            const MagicName& m = magic[l.pid];
            const auto t = threads_.find(l.tid);
            const std::string own = t == threads_.end() ? std::string() : t->second;
            if (!m.pid.empty()) out_.set_track_name(l.track, own != "main" && !own.empty() ? own : m.tid == m.pid ? "Main thread " + m.pid : "Thread " + m.tid);
            else out_.set_track_name(l.track, own.empty() ? "Thread " + std::to_string(l.tid) : own);
        }
    }

    std::string_view b_;
    FunctionSources* sources_;
    const TraceReading& reading_;
    TraceIndex& out_;
    TraceAbout& about_;
    std::map<u32, Provider> providers_;
    Provider* now_ = nullptr;
    std::vector<Lane> lanes_;
    std::map<std::pair<u64, u64>, u32> lane_ids_;
    std::map<u64, u32> groups_;
    std::map<u64, std::string> processes_, threads_;
    std::map<std::pair<u64, u32>, u32> by_name_, async_tracks_;
    std::map<std::tuple<u64, u32, u64>, std::vector<u32>> async_open_;
    std::map<std::tuple<u32, u32, u64>, u64> flows_;
    std::map<std::tuple<u64, std::string, u64>, u32> counters_;
    u64 spans_ = 0;
};

}  // namespace

bool looks_like_fxt(std::string_view head) { return head.starts_with(kMagic); }

bool read_fxt(std::string_view bytes, FunctionSources* sources, const TraceReading& reading, TraceIndex* out, TraceAbout* about, std::string* why) {
    if (!looks_like_fxt(bytes)) return *why = "not a Fuchsia trace", false;
    return Fxt(bytes, sources, reading, out, about).read(why);
}

}  // namespace blit
