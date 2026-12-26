#include "sysview.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>

#include "amount.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

namespace blit {

namespace {

// SYSVIEW_EVTID_* (SEGGER_SYSVIEW.h).
enum : u32 {
    kNop = 0, kOverflow = 1, kIsrEnter = 2, kIsrExit = 3, kTaskStartExec = 4, kTaskStopExec = 5, kTaskStartReady = 6, kTaskStopReady = 7,
    kTaskCreate = 8, kTaskInfo = 9, kTraceStart = 10, kTraceStop = 11, kSystimeCycles = 12, kSystimeUs = 13, kSysdesc = 14, kMarkStart = 15,
    kMarkStop = 16, kIdle = 17, kIsrToScheduler = 18, kTimerEnter = 19, kTimerExit = 20, kStackInfo = 21, kModuleDesc = 22, kDataSample = 23,
    kInit = 24, kNameResource = 25, kPrintFormatted = 26, kNumModules = 27, kEndCall = 28, kTaskTerminate = 29, kEx = 31,
};
// SYSVIEW_EVTID_EX_*: an EX packet's first parameter.
enum : u32 { kExMark = 0, kExNameMarker = 1 };

// A U32 as SystemView codes it (7 bits a byte, low first); false if it is not all there.
bool take_u32(std::string_view& in, u32* v) {
    u32 out = 0;
    for (size_t i = 0; i < 5; ++i) {
        if (i >= in.size()) return false;
        const u8 b = static_cast<u8>(in[i]);
        out |= static_cast<u32>(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) {
            in.remove_prefix(i + 1);
            *v = out;
            return true;
        }
    }
    in.remove_prefix(5);  // (more than five: not SystemView's; taken as it is)
    *v = out;
    return true;
}

// A string: its length (a byte, or 255 and two bytes, high first), then its bytes.
bool take_str(std::string_view& in, std::string* s) {
    if (in.empty()) return false;
    size_t n = static_cast<u8>(in[0]), head = 1;
    if (n == 255) {
        if (in.size() < 3) return false;
        n = (static_cast<size_t>(static_cast<u8>(in[1])) << 8) | static_cast<u8>(in[2]);
        head = 3;
    }
    if (in.size() < head + n) return false;
    s->assign(in.substr(head, n));
    in.remove_prefix(head + n);
    return true;
}

std::string with_commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

}  // namespace

void SysviewDecoder::feed(std::string_view bytes) {
    pending_.append(bytes);
    std::string_view in(pending_);
    while (!in.empty() && one(in)) {
    }
    pending_.erase(0, pending_.size() - in.size());
}

bool SysviewDecoder::one(std::string_view& in) {
    std::string_view at = in;
    const u8 first = static_cast<u8>(at[0]);
    if (first == kNop) {  // (a sync's zeros: nothing after them, no time)
        at.remove_prefix(1);
        in = at;
        return true;
    }
    SysviewEvent e;
    if (first < 24) {
        e.id = first;
        at.remove_prefix(1);
        int u32s = 0;
        bool str = false;
        switch (first) {
            case kOverflow: case kIsrEnter: case kTaskStartExec: case kTaskStartReady: case kTaskCreate: case kSystimeCycles:
            case kMarkStart: case kMarkStop: case kTimerEnter: u32s = 1; break;
            case kTaskStopReady: case kSystimeUs: case kDataSample: u32s = 2; break;
            case kTaskInfo: u32s = 2, str = true; break;
            case kSysdesc: str = true; break;
            case kStackInfo: u32s = 4; break;
            case kModuleDesc: u32s = 2, str = true; break;
            default: break;
        }
        for (int i = 0; i < u32s; ++i) {
            u32 v = 0;
            if (!take_u32(at, &v)) return false;
            e.args.push_back(v);
        }
        if (str && !take_str(at, &e.text)) return false;
    } else {
        u32 id = 0, len = 0;
        if (!take_u32(at, &id) || !take_u32(at, &len)) return false;
        if (at.size() < len) return false;
        e.id = id;
        std::string_view p = at.substr(0, len);
        at.remove_prefix(len);
        switch (id) {
            case kNameResource: {
                u32 v = 0;
                if (take_u32(p, &v)) e.args.push_back(v);
                (void)take_str(p, &e.text);
                break;
            }
            case kEx: {  // (its kind, then a marker's id and, naming one, its name)
                u32 v = 0;
                if (take_u32(p, &v)) e.args.push_back(v);
                if (v == kExNameMarker && take_u32(p, &v)) e.args.push_back(v), (void)take_str(p, &e.text);
                for (; !p.empty() && take_u32(p, &v);) e.args.push_back(v);
                break;
            }
            case kPrintFormatted: (void)take_str(p, &e.text); [[fallthrough]];
            default:
                for (u32 v = 0; !p.empty() && take_u32(p, &v);) e.args.push_back(v);
                break;
        }
    }
    u32 delta = 0;
    if (!take_u32(at, &delta)) return false;
    tick_ += delta;
    e.tick = tick_;
    in = at;
    switch (e.id) {
        case kInit:
            if (e.args.size() >= 2) sys_freq_ = e.args[0], cpu_freq_ = e.args[1];
            started_ = true;
            break;
        case kTraceStart: started_ = true; break;
        case kOverflow: dropped_ += e.args.empty() ? 0 : e.args[0]; break;
        case kTaskInfo:
            if (!e.args.empty()) tasks_[e.args[0]] = e.text;
            break;
        case kSysdesc: sysdesc_ += (sysdesc_.empty() ? "" : ",") + e.text; break;
        default: break;
    }
    if (count_++ == 0) first_tick_ = e.tick;
    last_tick_ = e.tick;
    if (each_) each_(e);
    if (keep_) events_.push_back(std::move(e));
    return true;
}

std::string SysviewDecoder::summary() const {
    const u64 span = last_tick_ - first_tick_;
    const std::string when = sys_freq_ ? ", " + time_text(static_cast<double>(span) * 1e9 / sys_freq_) : std::string();
    std::string out = "SystemView: " + with_commas(count_) + " events, " + std::to_string(tasks_.size()) + (tasks_.size() == 1 ? " task" : " tasks") + when;
    if (dropped_) out += ", " + with_commas(dropped_) + " dropped (the RTT buffer was full)";
    return out;
}

bool looks_like_sysview(std::string_view head, std::string_view path) {
    const auto ends = [&](std::string_view e) {
        return path.size() >= e.size() && std::equal(e.begin(), e.end(), path.end() - static_cast<std::ptrdiff_t>(e.size()), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
               });
    };
    if (ends(".svdat")) return true;
    return head.find(std::string_view("\0\0\0\0\0\0\0\0\0\0\x0a", 11)) == 0 || (head.starts_with(";") && head.find("SystemView") != std::string_view::npos);
}

bool read_sysview_trace(std::string_view bytes, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    while (bytes.starts_with(";")) {  // (a .SVDat's header: its lines of text)
        const size_t nl = bytes.find('\n');
        bytes = nl == std::string_view::npos ? std::string_view{} : bytes.substr(nl + 1);
    }
    // Read twice: the names first, which may come after what they name, then
    // the events as they come (kept, they would take many times the capture).
    const auto decode = [&](SysviewDecoder& into, std::function<void(const SysviewEvent&)> fn) {
        into.each(std::move(fn));
        for (std::string_view left = bytes; !left.empty(); left.remove_prefix(std::min(left.size(), size_t{1} << 20))) {
            if (stop.stop_requested()) return false;
            into.feed(left.substr(0, size_t{1} << 20));
        }
        return true;
    };
    std::map<u32, std::string> isr_names, resources, marks;
    SysviewDecoder dec(false);
    if (!decode(dec, [&](const SysviewEvent& e) {
            if (e.id == kNameResource && !e.args.empty()) resources[e.args[0]] = e.text;
            if (e.id == kEx && e.args.size() >= 2 && e.args[0] == kExNameMarker) marks[e.args[1]] = e.text;  // (EX's own string: kept in args' place)
        }))
        return *why = "Stopped", false;
    if (!dec.count()) return *why = "no SystemView packets in it", false;
    // Names: the system's (N=), its interrupts' (I#15=SysTick), the resources' (timers, marks).
    std::string system = "Target";
    for (std::string_view rest = dec.sysdesc(); !rest.empty();) {
        const size_t comma = rest.find(',');
        const std::string_view item = rest.substr(0, comma);
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        const size_t eq = item.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = item.substr(0, eq), val = item.substr(eq + 1);
        if (key == "N") system = std::string(val);
        else if (key.starts_with("I#")) isr_names[static_cast<u32>(std::atoi(std::string(key.substr(2)).c_str()))] = std::string(val);
    }
    const double ns_per_tick = dec.sys_freq() ? 1e9 / dec.sys_freq() : 1000.0;  // (no INIT: microseconds, as most ports count)
    const u64 base = dec.first_tick();
    auto ns = [&](u64 tick) { return static_cast<u64>(static_cast<double>(tick - base) * ns_per_tick); };

    const u32 group = out->track(system, -1, TraceKind::kGroup, 0);
    // (Each made as it is first needed: a recording with no timers has no
    // Timers track.)
    auto lazy = [&](const char* name, TraceKind kind, u32 order) {
        return [out, group, name, kind, order, id = std::optional<u32>()]() mutable {
            if (!id) id = out->track(name, static_cast<i32>(group), kind, order);
            return *id;
        };
    };
    auto isr_track = lazy("Interrupts", TraceKind::kThread, 0);
    auto timer_track = lazy("Timers", TraceKind::kThread, 1);
    auto idle_track = lazy("Idle", TraceKind::kThread, 100000);
    auto mark_track = lazy("Marks", TraceKind::kMarker, 100001);
    std::map<u32, u32> task_tracks;
    auto task_track = [&](u32 id) {
        const auto it = task_tracks.find(id);
        if (it != task_tracks.end()) return it->second;
        const auto n = dec.task_names().find(id);
        char hex[24];
        std::snprintf(hex, sizeof hex, "Task 0x%X", id);
        return task_tracks[id] = out->track(n != dec.task_names().end() && !n->second.empty() ? n->second : std::string(hex), static_cast<i32>(group), TraceKind::kThread, 10 + static_cast<u32>(task_tracks.size()));
    };
    auto isr_name = [&](u32 n) {
        const auto it = isr_names.find(n);
        return it != isr_names.end() ? it->second : "ISR " + std::to_string(n);
    };

    // What runs: a task, idle, or nothing yet (the scheduler's), under the interrupts on top of it.
    enum : u8 { kNone, kTask, kIdleRun };
    u8 base_kind = kNone;
    u32 base_id = 0;
    u64 base_t = 0;
    struct Isr {
        u32 n;
        u64 t;
    };
    std::vector<Isr> isrs;
    std::vector<std::pair<u64, u64>> idle;  // (the idle spans, for the load)
    std::map<u32, u64> ready_since;
    std::map<u32, u64> mark_since;
    std::vector<std::pair<u32, u64>> timers;
    u64 spans = 0;
    auto end_base = [&](u64 t) {
        if (isrs.empty() && base_kind != kNone && t >= base_t) {
            if (base_kind == kTask) {
                const u32 tr = task_track(base_id);
                out->span(tr, base_t, t, out->tracks()[tr].name);
            } else {
                out->span(idle_track(), base_t, t, "Idle");
                idle.emplace_back(base_t, t);
            }
            ++spans;
        }
    };
    auto here = [&]() { return !isrs.empty() ? isr_track() : base_kind == kTask ? task_track(base_id) : base_kind == kIdleRun ? idle_track() : group; };
    u64 last = 0;
    const auto event = [&](const SysviewEvent& e) {
        const u64 t = ns(e.tick);
        last = std::max(last, t);
        const u32 a0 = e.args.empty() ? 0 : e.args[0];
        switch (e.id) {
            case kTaskStartExec:
                end_base(t);
                base_kind = kTask, base_id = a0, base_t = t;
                break;
            case kTaskStopExec:
                end_base(t);
                base_kind = kNone;
                break;
            case kIdle:
                end_base(t);
                base_kind = kIdleRun, base_t = t;
                break;
            case kIsrEnter:
                if (isrs.empty()) end_base(t);
                isrs.push_back({a0, t});
                break;
            case kIsrExit:
            case kIsrToScheduler:
                if (!isrs.empty()) {
                    out->span(isr_track(), isrs.back().t, t, isr_name(isrs.back().n));
                    ++spans;
                    isrs.pop_back();
                }
                if (isrs.empty()) {
                    base_t = t;
                    if (e.id == kIsrToScheduler) base_kind = kNone;  // (the scheduler says what runs next)
                }
                break;
            case kTaskStartReady:
                ready_since.try_emplace(a0, t);
                task_track(a0);
                break;
            case kTaskStopReady:
                if (const auto it = ready_since.find(a0); it != ready_since.end()) {
                    // (Cause: what it waits on now, as the port says it.)
                    out->span(task_track(a0), it->second, t, "ready", 0, e.args.size() > 1 ? "blocked, cause " + std::to_string(e.args[1]) : std::string());
                    ++spans;
                    ready_since.erase(it);
                }
                break;
            case kTaskCreate:
            case kTaskInfo:
                task_track(a0);
                break;
            case kTimerEnter: timers.emplace_back(a0, t); break;
            case kTimerExit:
                if (!timers.empty()) {
                    const auto r = resources.find(timers.back().first);
                    out->span(timer_track(), timers.back().second, t, r != resources.end() ? r->second : "Timer " + std::to_string(timers.back().first));
                    ++spans;
                    timers.pop_back();
                }
                break;
            case kMarkStart: mark_since[a0] = t; break;
            case kMarkStop:
                if (const auto it = mark_since.find(a0); it != mark_since.end()) {
                    const auto m = marks.find(a0);
                    out->span(mark_track(), it->second, t, m != marks.end() ? m->second : "Mark " + std::to_string(a0));
                    ++spans;
                    mark_since.erase(it);
                }
                break;
            case kEx:
                if (a0 == kExMark && e.args.size() >= 2) {
                    const auto m = marks.find(e.args[1]);
                    out->instant(mark_track(), t, m != marks.end() ? m->second : "Mark " + std::to_string(e.args[1]));
                }
                break;
            case kPrintFormatted: out->instant(here(), t, e.text); break;
            case kOverflow: out->instant(group, t, std::to_string(a0) + " packets dropped"); break;
            case kTraceStop: out->instant(group, t, "Recording stopped"); break;
            default:
                if (e.id >= 32) out->instant(here(), t, "Event " + std::to_string(e.id));  // (a module's API call: its description file names it)
                break;
        }
    };
    if (SysviewDecoder again(false); !decode(again, event)) return *why = "Stopped", false;
    // What was still under way when the recording ends: to its end.
    while (!isrs.empty()) {
        out->span(isr_track(), isrs.back().t, last, isr_name(isrs.back().n));
        isrs.pop_back();
        ++spans;
    }
    end_base(last);
    // The CPU's load: the share of each slice of time not idle (2,000 slices at most, a millisecond at least).
    if (!idle.empty() && last > 0) {
        const u32 load = out->track("CPU load %", static_cast<i32>(group), TraceKind::kCounter, 100002);
        const u64 step = std::max<u64>(1'000'000, last / 2000 + 1);
        size_t at = 0;
        for (u64 t0 = 0; t0 < last; t0 += step) {
            const u64 t1 = std::min(last, t0 + step);
            u64 idle_ns = 0;
            while (at < idle.size() && idle[at].second <= t0) ++at;
            for (size_t i = at; i < idle.size() && idle[i].first < t1; ++i) idle_ns += std::min(t1, idle[i].second) - std::max(t0, idle[i].first);
            out->counter(load, t0, 100.0 * (1.0 - static_cast<double>(idle_ns) / static_cast<double>(t1 - t0)));
        }
    }
    about->kind = "SystemView";
    about->program = system;
    about->spans = spans;
    if (!out->finish(stop)) return *why = "Stopped", false;
    if (!spans && dec.count() < 2) return *why = "no task, interrupt or idle time in it", false;
    return true;
}

}  // namespace blit
