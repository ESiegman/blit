// The time bus in the app (timebus.hpp): each frame, every tab that shows
// time joins it (a wave tab, the PPK2's recording and bpftrace's plots
// among them, by its dump's unit and the wall clock its VCD states; a trace
// tab, by the wall clock where its times were the wall clock's; a serial,
// RTT or semihosting monitor, by its lines' wall-clock times; a board's
// clock heard through defmt or SWO), a cursor moved by hand is published,
// and the linked tabs are moved to the shared cursor. The commands that
// align, link, shift and clear a tab's time, and the page that shows it.
#include <cmath>
#include <cstdio>
#include <functional>

#include "amount.hpp"
#include "app.hpp"
#include "appcommands.hpp"
#include "appdocs.hpp"
#include "apppcap.hpp"
#include "appprofile.hpp"
#include "appterm.hpp"
#include "linktab.hpp"
#include "remote.hpp"
#include "streamtab.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "timebus.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

// A board's clock's id on the bus: its tab's, with this bit.
constexpr u64 kClockBit = 1ull << 62;

// How a tab's time cursor is read (false: it has none now) and moved.
struct TimeViewer {
    u64 id = 0;
    std::function<bool(i64*)> get;
    std::function<void(i64)> go;
};

// The wall-clock time a local dump's time 0 was, if its VCD's header says (vcd_time_origin).
bool dump_origin(const std::string& path, i64* unix_ns) {
    if (is_remote(path) || !path.ends_with(".vcd")) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string head(64 * 1024, '\0');
    head.resize(std::fread(head.data(), 1, head.size(), f));
    std::fclose(f);
    return vcd_time_origin(head, unix_ns);
}

}  // namespace

TimeBus& App::time_bus() {
    if (!time_bus_) time_bus_ = std::make_shared<TimeBus>();
    return *time_bus_;
}

// Each frame: the tabs that show time joined (and those gone let go of),
// each cursor moved by hand published, and the linked tabs moved to the
// shared cursor (each then noted as it shows it, so that none echoes).
void App::time_bus_sync() {
    TimeBus& bus = time_bus();
    std::vector<TimeViewer> viewers;
    std::vector<u64> alive;
    for (const std::unique_ptr<Pane>& pane : panes_)
        for (const std::shared_ptr<Doc>& sp : pane->docs) {
            Doc* const d = sp.get();
            if (WaveView* const v = d->wave.get()) {
                alive.push_back(d->id);
                double unit = 0;
                if (!WaveTabs::unit_ns(*v, &unit) || !(unit > 0)) continue;  // (not read far enough yet, or an ILA capture's samples)
                if (!bus.find(d->id)) {
                    TimeMap m;
                    if (i64 o = 0; dump_origin(WaveTabs::path(*v), &o)) m.offset = o, m.known = true;
                    bus.join(d->id, std::string(path_base(WaveTabs::path(*v))), TimeBus::Kind::kWave, m);
                }
                viewers.push_back({d->id, [v, unit](i64* ns) { return *ns = std::llround(static_cast<double>(WaveTabs::cursor_time(*v)) * unit), true; },
                                   [this, v, unit](i64 ns) {
                                       if (ns >= 0 && WaveTabs::set_cursor_time(*v, static_cast<u64>(std::llround(static_cast<double>(ns) / unit)))) dirty_ = true;
                                   }});
            } else if (d->trace) {
                alive.push_back(d->id);
                if (i64 at = 0; !ProfileFeature::trace_cursor(*d, &at)) continue;
                if (!bus.find(d->id)) {
                    TimeMap m;  // (unknown, but where its times were the wall clock's: strace's, fs_usage's)
                    if (i64 o = 0; ProfileFeature::trace_origin(*d, &o)) m.offset = o, m.known = true;
                    bus.join(d->id, d->title, TimeBus::Kind::kTrace, m);
                }
                viewers.push_back({d->id, [d](i64* ns) { return ProfileFeature::trace_cursor(*d, ns); }, [this, d](i64 ns) { ProfileFeature::trace_go(*d, ns), dirty_ = true; }});
            } else if (d->pcap) {
                alive.push_back(d->id);
                if (i64 at = 0; !PcapFeature::time(*d, &at)) continue;  // (nothing read yet, or its packets have no times)
                if (!bus.find(d->id)) bus.join(d->id, std::string(path_base(d->ed.path)), TimeBus::Kind::kLog, TimeMap{0, 0, PcapFeature::wall_clock(*d)});
                viewers.push_back({d->id, [d](i64* ns) { return PcapFeature::time(*d, ns); }, [this, d](i64 ns) { captures().go_time(*d, ns), dirty_ = true; }});
            }
        }
    for (Doc* const d : terms().all()) {
        const std::shared_ptr<StreamTab> st = TermTabs::stream(*d->term);
        if (!st) continue;
        alive.push_back(d->id);
        if (!bus.find(d->id)) bus.join(d->id, st->name(), TimeBus::Kind::kLog, TimeMap{0, 0, true});  // (its lines' times are the wall clock's)
        TermView* const tv = d->term.get();
        viewers.push_back({d->id,
                           [tv, st](i64* ns) {
                               u64 line = 0, t = 0;
                               if (!TermTabs::time_cursor_line(*tv, &line) || !st->line_time(line, &t)) return false;
                               return *ns = static_cast<i64>(t), true;
                           },
                           [this, tv, st](i64 ns) {
                               if (u64 line = 0; ns >= 0 && st->time_line(static_cast<u64>(ns), &line)) TermTabs::time_mark_line(*tv, line), dirty_ = true;
                           }});
        // The board's clock it hears (defmt's target timestamps, SWO's), fitted to the host's.
        if (const std::shared_ptr<LinkTab> link = TermTabs::link(*d->term); link && link->has_clock()) {
            const u64 id = d->id | kClockBit;
            alive.push_back(id);
            if (!bus.find(id)) bus.join(id, st->name() + ": the board's clock", TimeBus::Kind::kClock, {});
            std::vector<TimePair> pairs;
            if (link->clock_pairs(&time_bus_clock_gen_[id], &pairs)) bus.calibrate(id, std::move(pairs));
        }
    }
    std::vector<u64> gone;
    for (const TimeBus::Source& s : bus.sources())
        if (std::ranges::find(alive, s.id) == alive.end()) gone.push_back(s.id);
    for (const u64 id : gone) bus.leave(id), time_bus_clock_gen_.erase(id);
    for (const TimeViewer& v : viewers)
        if (i64 t = 0; v.get(&t)) bus.observe(v.id, t);
    for (const TimeViewer& v : viewers)
        if (const std::optional<i64> to = bus.follow(v.id)) {
            v.go(*to);
            if (i64 t = 0; v.get(&t)) bus.shown(v.id, t);
        }
}

namespace {

// The tab in front's time on the bus: its id, and its cursor's local time
// (false, why, where it shows none).
bool front_time(Doc* d, TimeBus& bus, u64* id, i64* local, std::string* why) {
    if (!d || !bus.find(d->id)) return *why = "The tab in front shows no time the bus knows: a wave tab, a trace, a packet capture, or a serial or RTT monitor", false;
    *id = d->id;
    if (d->wave) {
        double unit = 0;
        if (!WaveTabs::unit_ns(*d->wave, &unit)) return *why = "The dump is still being read", false;
        *local = std::llround(static_cast<double>(WaveTabs::cursor_time(*d->wave)) * unit);
        return true;
    }
    if (d->trace) return ProfileFeature::trace_cursor(*d, local) ? true : (*why = "The trace is still being read", false);
    if (d->pcap) return PcapFeature::time(*d, local) ? true : (*why = "The packet chosen has no time", false);
    if (d->term) {
        const std::shared_ptr<StreamTab> st = TermTabs::stream(*d->term);
        u64 line = 0, t = 0;
        if (!st || !TermTabs::time_cursor_line(*d->term, &line) || !st->line_time(line, &t))
            return *why = "Choose a line first (select it, or copy mode's cursor on it)", false;
        *local = static_cast<i64>(t);
        return true;
    }
    return *why = "The tab in front shows no time the bus knows", false;
}

std::string drift_said(const TimeBus::Source& s) {
    if (s.pairs.size() < 2) return {};
    char b[64];
    if (std::fabs(s.map.drift) >= 0.01) std::snprintf(b, sizeof b, ", %.6g ns a tick", 1 + s.map.drift);
    else std::snprintf(b, sizeof b, ", its clock %+.3f ppm", s.map.drift_ppm());
    return b;
}

}  // namespace

void App::time_bus_show() {
    time_bus_sync();
    docs().open("The time bus", time_bus().report());
}

// (The tests: the cursor, then each source a line, its numbers as they are.)
std::string App::time_bus_dump() {
    time_bus_sync();
    const TimeBus& bus = time_bus();
    std::string out = bus.has_cursor() ? "cursor " + std::to_string(bus.cursor()) + " from " + (bus.find(bus.cursor_from()) ? bus.find(bus.cursor_from())->name : "-") : "no cursor";
    for (const TimeBus::Source& s : bus.sources()) {
        char b[96];
        std::snprintf(b, sizeof b, "%.3f", s.map.drift_ppm());
        out += " ;; " + s.name + ": " + (s.linked ? "linked" : "unlinked") + (s.map.known ? ", known" : "") + ", offset " + std::to_string(s.map.offset) + ", drift " + b + " ppm, pairs " +
               std::to_string(s.pairs.size()) + (bus.has_cursor() ? ", at " + std::to_string(s.map.to_local(bus.cursor())) : "") +
               (s.has_last ? ", shows " + std::to_string(s.last) : "");
    }
    return out;
}

BLIT_COMMANDS(TimeBus, 1120) {
    cmds.own("Align this tab's time with the shared cursor", {}, [this] {
        time_bus_sync();
        TimeBus& bus = time_bus();
        u64 id = 0;
        i64 local = 0;
        std::string why;
        if (!front_time(pane_->doc, bus, &id, &local, &why) || !bus.align(id, local, &why)) return notify(why);
        const TimeBus::Source& s = *bus.find(id);
        notify("Lined up with the shared cursor (" + std::to_string(s.pairs.size()) + (s.pairs.size() == 1 ? " place: align again somewhere else to fit its drift too" : " places") + drift_said(s) + ")");
        dirty_ = true;
    });
    cmds.own("Link this tab's time cursor (on or off)", {}, [this] {
        time_bus_sync();
        TimeBus& bus = time_bus();
        u64 id = 0;
        i64 local = 0;
        std::string why;
        if (!front_time(pane_->doc, bus, &id, &local, &why) && !id) return notify(why);
        const bool on = !bus.find(id)->linked;
        bus.link(id, on);  // (on: to the shared cursor at the next frame)
        notify(on ? "This tab's time cursor follows the shared cursor, and moves it" : "This tab's time cursor goes its own way");
        dirty_ = true;
    }).state = [this] {
        const TimeBus::Source* s = time_bus_ && pane_->doc ? time_bus_->find(pane_->doc->id) : nullptr;
        return s && s->linked ? 1 : 0;
    };
    cmds.own("Shift this tab's time by\xE2\x80\xA6", {}, [this] {
        time_bus_sync();
        TimeBus& bus = time_bus();
        u64 id = 0;
        i64 local = 0;
        std::string why;
        if (!front_time(pane_->doc, bus, &id, &local, &why) && !id) return notify(why);
        find_choose(kFindInput, "Shift this tab's time by (later on the shared cursor: 1.5 ms, -20 us)", "", [this, id](const std::string& typed) {
            TimeBus& b = time_bus();
            i64 by = 0;
            if (!b.find(id)) return;
            if (!duration_parse(typed, &by)) return notify("Not a length of time: " + typed + " (1.5 ms, -20 us, 3 s)");
            b.nudge(id, by);
            if (b.find(id)->linked) b.link(id, true);  // (to the shared cursor again, where it is now in its time)
            notify("This tab's time shifted by " + moment_text(by));
            dirty_ = true;
        });
    });
    cmds.own("Clear this tab's time alignment", {}, [this] {
        time_bus_sync();
        TimeBus& bus = time_bus();
        if (!pane_->doc || !bus.find(pane_->doc->id)) return notify("The tab in front shows no time the bus knows");
        bus.clear(pane_->doc->id);
        notify("This tab's time is its own again");
        dirty_ = true;
    });
    cmds.own("Show the time bus", {}, [this] { time_bus_show(); });
}

}  // namespace blit
