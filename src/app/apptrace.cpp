// The Trace tab (docs/research/blit/native-gpu.md 4): a rocpd database's or
// a Chrome trace's spans on a timeline, a tab of its own drawn over its
// pane's text area as the Profile tab is (traceview.hpp draws its cells;
// this puts them on the screen and sends them the keys and the mouse).
// "Open a trace…" reads the file on a thread (another machine's database
// asked there, through blit's agent), the tab saying how far it is.
//
// Keys, Vim's first: h l pan a tenth of the view, H L a view, Left Right
// the cursor a column; + - zoom about the cursor, 0 the whole trace; j k
// the tracks; w b the next and last span on the track; n N the next found,
// or the next of the same name; / find by name, field or source; f the span
// the correlation id joins (an API call's dispatch or copy, and back); K the span's fields;
// Enter or gd its source; z zoom to the span; Space folds a group; x hides
// a track, X shows them all; c the calls between modules as a sequence
// diagram (tracecalls.hpp); m and a letter sets a marker at the cursor, ' and
// the letter goes to it (as in a wave tab), M to the last one set; Esc lets
// go of the find, the fields. The view is kept for the file (tracekept.hpp)
// and there when it is opened again.
#include <cmath>
#include <memory>

#include <SDL3/SDL.h>

#include "appprofile.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "gpulinks.hpp"
#include "look.hpp"
#include "strutil.hpp"
#include "gitpanel.hpp"
#include "diagramtab.hpp"
#include "gpucopies.hpp"
#include "gpumemory.hpp"
#include "keptviews.hpp"
#include "uipaint.hpp"
#include "profile.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "tracecalls.hpp"
#include "tracekept.hpp"
#include "traceview.hpp"
#include "wake.hpp"

namespace blit {

struct TraceTab {
    TraceView v;
    TraceGrid grid;
    TextBox box;
    u64 key = 0, gen = 1;
    int x = 0, y = 0, pad_x = 0, pad_y = 0;
    u32 cols = 0, rows = 0;
    // The left button held since a press in the tracks or on the minimap.
    bool dragging = false;
    bool drag_range = false;  // the range is a drag's (a click then lets it go; one made with v, a click moves the end of)
    bool drag_moved = false;  // this press has moved off its cell
    double drag_from = 0;     // the time it began at
    u32 drag_row = 0, drag_col = 0;
    char pending = 0;         // (g typed: d next goes to the source; m or ': the letter of a marker next)
    std::vector<std::string> names;  // (its tracks', as its view is kept by them)
    std::string plain, kept;  // (its view as JSON: as a trace is first shown, and as last kept)
    bool loading = true;
    int percent = 0;          // (how much of it is read, where its reader says)
    std::string why;          // (it could not be read)
};

struct TraceUi {
    float tones[8][4] = {};
    KeptViews views{KeptTab::kTrace};

    // The trace just read shown as it was left, and what of that it has no more counted.
    u32 come_back(TraceTab& t, std::string* why) {
        t.names = trace_track_names(*t.v.ix);
        t.plain = t.kept = trace_kept_json(t.v, t.names);
        std::string text;
        u32 lost = 0;
        if (views.get(t.v.path, {}, &text, why) && trace_kept_parse(t.v, t.names, text, &lost)) t.kept = trace_kept_json(t.v, t.names);
        return lost;
    }
    // Its view kept, where it is another than the one last kept.
    void keep(TraceTab& t) {
        if (!t.v.ix) return;
        std::string now = trace_kept_json(t.v, t.names);
        if (now == t.kept) return;
        t.kept = now;
        views.put(t.v.path, {}, now == t.plain ? std::string() : std::move(now));
    }
};

namespace {

constexpr u32 kTraceMarkerInk = kInkDiagnostic + 3;  // the markers' (the hints' ink, as a wave tab's are)

std::string leaf(std::string_view path) { return std::string(path_base(path)); }

// Where a source file a trace names is: there; else, of one built in
// another folder or named from it, the longest end of its path that is in
// the folder open here; else as it was named.
std::string source_here(const std::string& file, const std::string& root) {
    if (root.empty() || is_remote(root) || (file.starts_with('/') && fs_kind(file) == 1)) return file;
    for (size_t at = file.starts_with('/') ? 1 : 0;;) {
        if (const std::string here = root + "/" + file.substr(at); fs_kind(here) == 1) return here;
        const size_t next = file.find('/', at);
        if (next == std::string::npos) return file;
        at = next + 1;
    }
}

// Spans' colours: hues mixed into the background, so that the text on them
// reads in a light theme and a dark one; 7 the accent's, for the span at the cursor.
void trace_tones(const Theme& t, float out[8][4]) {
    static const float kHue[8][3] = {
        {0, 0, 0}, {0.36f, 0.56f, 0.86f}, {0.93f, 0.55f, 0.25f}, {0.42f, 0.72f, 0.45f}, {0.80f, 0.40f, 0.60f}, {0.55f, 0.47f, 0.85f}, {0.40f, 0.70f, 0.75f}, {0, 0, 0},
    };
    const float* accent = t.palette[kInkAccent];
    for (u32 i = 1; i < 8; ++i) {
        const float* h = i == 7 ? accent : kHue[i];
        for (int c = 0; c < 3; ++c) out[i][c] = t.bg[c] + (h[c] - t.bg[c]) * (i == 7 ? 0.6f : 0.45f);
        out[i][3] = 1;
    }
}

}  // namespace

PerfAccess::TraceSeen ProfileFeature::trace_seen(u64 tab) {
    const Doc* d = tab ? docs_.find_doc(tab) : docs_.front_doc();
    if (!tab && (!d || !d->trace || !d->trace->v.ix))
        layout_.each_tab([&](Doc& other, bool) {
            const auto says = [](const Doc* x) { return x && x->trace && x->trace->v.ix && (!x->trace->v.about.use->events.empty() || !x->trace->v.about.use->copies.empty()); };
            if (says(&other)) d = &other;
        });
    if (!d || !d->trace || !d->trace->v.ix) return {};
    const TraceView& v = d->trace->v;
    return {d->id, leaf(v.path), v.ix, v.about.use, v.cursor};
}

void ProfileFeature::trace_cursor_to(u64 tab, double ns) {
    Doc* const d = docs_.find_doc(tab);
    if (!d || !d->trace || !d->trace->v.ix) return;
    d->trace->v.go_time(ns);
    traceui_->keep(*d->trace);  // (it may be behind another tab)
    ++d->trace->gen;
    status_.redraw();
}

// "Show the trace's GPU memory": the trace in front's (else the last
// opened's) allocations over time, plotted, with what was never freed
// (gpumemory.hpp).
void ProfileFeature::trace_memory() {
    const PerfAccess::TraceSeen t = trace_seen(0);
    if (!t.tab && trace_loading()) return status_.notify("The trace is still being read", 1);
    if (!t.tab) return status_.notify("No trace open that says what a GPU's memory was used for: open rocprofv3's (--memory-allocation-trace), Nsight Systems' (--cuda-memory-usage=true) or PyTorch's (profile_memory=True)", 1);
    if (t.use->events.empty()) return status_.notify("This trace has no memory allocations: rocprofv3 --memory-allocation-trace, nsys profile --cuda-memory-usage=true and PyTorch's profile_memory=True record them", 1);
    tasks_.job([this, t](std::stop_token) -> std::function<void()> {
        auto page = std::make_shared<DiagramPage>(gpu_memory_page(*t.ix, *t.use, gpu_memory(*t.ix, *t.use), t.name));
        return [this, page] { panels_.open_diagram(std::move(*page)); };
    });
}

// "Show the trace's copies that could overlap with work": where they are
// asked for, what could be saved the most first, each one gone to in the
// trace, or all of them as a page (gpucopies.hpp).
void ProfileFeature::trace_copies() {
    const PerfAccess::TraceSeen t = trace_seen(0);
    if (!t.tab && trace_loading()) return status_.notify("The trace is still being read", 1);
    if (!t.tab) return status_.notify("No trace open that has copies between a GPU and the host", 1);
    if (t.use->copies.empty()) return status_.notify("This trace has no copies between a GPU and the host: rocprofv3 --memory-copy-trace, nsys profile --trace=cuda and PyTorch's profiler record them", 1);
    tasks_.job([this, t](std::stop_token) -> std::function<void()> {
        auto r = std::make_shared<const CopyReport>(gpu_copies(*t.ix, *t.use));
        return [this, t, r] {
            const auto page = [this, t, r] {
                if (!panels_.view_open(&copies_doc_, "GPU copies")) return;
                DiagramText p = diagram_tables(gpu_copies_page(*t.use, *r, t.name));
                panels_.view_fill(copies_doc_, std::move(p.text), std::move(p.off), std::move(p.style), 0, 0);
            };
            if (r->groups.empty()) return page();
            u64 saved = 0;
            for (const CopyDevice& d : r->devices) saved += d.saved;
            std::vector<std::string> items{"All of them, why, and what to do: up to " + gpu_time(saved)};
            for (const CopyGroup& g : r->groups) items.push_back(copy_group_words(*t.use, g) + "  \xC2\xB7  " + copy_why(g.why));
            status_.choose("Copies that could overlap with work (Enter goes to the longest)", std::move(items), [this, t, r, page](int at) {
                if (at < 0) return;
                if (at == 0) return page();
                const i64 span = r->groups[static_cast<size_t>(at) - 1].longest;
                if (span < 0 || !trace_span_go(t.tab, static_cast<u32>(span))) status_.notify("The trace's tab is closed", 1);
            });
        };
    });
}

// "Show where the GPU's waves waited": an AMD profile's, the trace in front's
// (else the last opened's).
void ProfileFeature::trace_waits() {
    const TraceTab* t = docs_.front_doc() && docs_.front_doc()->trace ? docs_.front_doc()->trace.get() : nullptr;
    if (!t)
        layout_.each_tab([&](Doc& d, bool) {
            if (d.trace && !d.trace->v.about.waits.empty()) t = d.trace.get();
        });
    if (t ? t->loading : trace_loading()) return status_.notify("The trace is still being read", 1);
    if (!t || t->v.about.waits.empty()) return status_.notify("No AMD GPU profile is open: open an .rgp file, or a RenderDoc capture that has one", 1);
    panels_.open_page("GPU waits: " + leaf(t->v.path), t->v.about.waits);
}

// "Show what the trace's GPUs sent each other": who sent whom how much, over
// which link (gpulinks.hpp), of the trace in front, else the last opened.
void ProfileFeature::trace_traffic() {
    const Doc* on = docs_.front_doc() && docs_.front_doc()->trace ? docs_.front_doc() : nullptr;
    if (!on)
        layout_.each_tab([&](Doc& d, bool) {
            if (d.trace && d.trace->v.about.traffic) on = &d;
        });
    if (!on && trace_loading()) return status_.notify("The trace is still being read", 1);
    if (!on) return status_.notify("No trace open: open one of a program on several GPUs (Nsight Systems, rocprofv3, rocprof-sys)", 1);
    const TraceView& v = on->trace->v;
    if (!v.ix) return status_.notify(on->trace->loading ? "The trace is still being read" : "Cannot read " + leaf(v.path) + ": " + on->trace->why, 1);
    if (!v.about.traffic) return status_.notify("This trace has no copy from one GPU to another", 1);
    double a = 0, b = static_cast<double>(v.ix->length());
    v.range(&a, &b);
    tasks_.job([this, ix = v.ix, traffic = v.about.traffic, tab = on->id, name = leaf(v.path), a, b](std::stop_token) -> std::function<void()> {
        return [this, page = gpu_traffic_page(*ix, *traffic, tab, name, a, b)]() mutable { panels_.open_diagram(std::move(page)); };
    });
}

void ProfileFeature::trace_pick() {
    const std::string start = workspace_.build_root();
    status_.ask_file("Open a trace (uftrace.data folder, .fxt, rocpd, Nsight Systems, OTF2, AMD RGP, Perfetto, Chrome trace JSON, rocprofv3 CSV)", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
        if (!path.empty()) trace_open(full_path(path));
    });
}

void ProfileFeature::trace_open(const std::string& path) {
    if (!traceui_) traceui_ = std::make_shared<TraceUi>();
    Doc* d = docs_.new_doc();
    d->title = "Trace: " + leaf(path);
    d->read_only = true;
    d->trace = std::make_shared<TraceTab>();
    d->trace->v.path = path;
    docs_.show_doc(d->id);
    const u64 id = d->id;
    status_.redraw();
    JobFacts facts{.name = "Reading the trace " + leaf(path), .kind = "read"};
    facts.progress = [this, id] {
        const Doc* const tab = docs_.find_doc(id);
        return tab && tab->trace && tab->trace->percent ? std::to_string(tab->trace->percent) + "%" : std::string();
    };
    tasks_.telling_job(std::move(facts), [this, id, path](const std::stop_token& stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        auto ix = std::make_shared<TraceIndex>();
        TraceAbout about;
        std::string why;
        int told = 0;
        const bool ok = read_trace_file(path, stop, ix.get(), &about, &why, [&](double part) {
            const int percent = static_cast<int>(part * 100);
            if (percent <= told) return;
            told = percent;
            tell([this, id, percent] {
                if (Doc* tab = docs_.find_doc(id); tab && tab->trace) tab->trace->percent = percent, ++tab->trace->gen, status_.redraw();
            });
        });
        return [this, id, ok, ix = std::move(ix), about = std::move(about), why = std::move(why)]() mutable {
            Doc* tab = docs_.find_doc(id);
            if (!tab || !tab->trace) return;
            TraceTab& t = *tab->trace;
            t.loading = false;
            if (!ok) {
                t.why = why;
                status_.notify("Cannot read " + leaf(t.v.path) + ": " + why, 1);
            } else {
                t.v.ix = std::move(ix);
                t.v.about = std::move(about);
                t.v.init();
                std::string unread;
                const u32 lost = traceui_->come_back(t, &unread);
                if (!unread.empty()) status_.notify("The view kept of " + leaf(t.v.path) + " could not be read: " + unread, 1);
                if (lost) status_.notify(leaf(t.v.path) + " has changed: " + std::to_string(lost) + (lost == 1 ? " track or marker" : " tracks and markers") + " of the view kept of it " + (lost == 1 ? "is" : "are") + " no longer in it");
                if (!t.v.about.broken.empty()) status_.notify("Not all of " + leaf(t.v.path) + " could be read: " + t.v.about.broken, 1);
            }
            ++t.gen;
            status_.redraw();
        };
    });
}

bool ProfileFeature::trace_loading() const {
    bool any = false;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.trace && d.trace->loading) any = true;
    });
    return any;
}

void ProfileFeature::trace_layout(FrameDesc& fd) {
    if (!traceui_) return;
    const TabLooks lk = panels_.tab_looks();
    Font& font = *lk.font;
    const int cw = font.cell_w(), ch = font.cell_h();
    trace_tones(*lk.theme, traceui_->tones);
    if (const std::string why = traceui_->views.trouble(); !why.empty()) status_.notify("A trace's view could not be kept: " + why, 1);
    for (const auto& [pane, doc] : layout_.front_splits()) {
        if (!doc->trace || fd.popup_count >= std::size(fd.popups)) continue;
        TraceTab& t = *doc->trace;
        const SplitBox sb = layout_.split_box(pane);
        const int x = sb.x0, y = sb.text_y, w = sb.x1 - sb.x0, h = sb.y1 - sb.text_y;
        if (w < cw * 20 || h < ch * 8) continue;
        const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
        t.x = x, t.y = y, t.cols = cols, t.rows = rows;
        t.pad_x = (w - static_cast<int>(cols) * cw) / 2;
        t.pad_y = (h - static_cast<int>(rows) * ch) / 2;
        u64 key = kFnvStart;
        auto mix = [&](u64 k) { key = fnv1a_step(key, k); };
        mix(cols), mix(rows), mix(font.generation()), mix(t.gen);
        if (key != t.key) {
            t.key = key;
            if (t.v.ix) {
                t.v.render(t.grid, cols, rows);
                traceui_->keep(t);
            } else {
                t.grid.cols = cols, t.grid.rows = rows;
                t.grid.cells.assign(static_cast<size_t>(cols) * rows, TraceGridCell{});
                t.grid.put(1, 2, t.loading ? "Reading " + leaf(t.v.path) + "\xE2\x80\xA6" + (t.percent ? " " + std::to_string(t.percent) + "%" : "") : "Cannot read " + leaf(t.v.path) + ": " + t.why, t.loading ? 1 : 0);
            }
            t.box.resize(cols, rows);
            for (u32 r = 0; r < rows; ++r)
                for (u32 c = 0; c < cols; ++c) {
                    const TraceGridCell& g = t.grid.cells[static_cast<size_t>(r) * cols + c];
                    if (g.ch != " ") t.box.put(font, r, c, g.ch, g.ink == 1 ? kInkMuted : g.ink == 2 ? kInkAccent : g.ink == 4 ? kTraceMarkerInk : 0, g.ink == 3 ? Font::kBold : 0);
                    if (g.tone) t.box.cells[static_cast<size_t>(r) * cols + c] |= kCellSelected | (g.tone < 8 ? static_cast<u32>(g.tone) << kCellDecoShift : 0);
                }
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = x, q.y = y, q.w = w, q.h = h;
        q.pad_x = t.pad_x, q.pad_y = t.pad_y;
        q.cols = t.box.cols, q.rows = t.box.rows;
        q.cells = t.box.cells.data();
        q.border_px = 0;
        q.bg = lk.theme->bg;
        q.tones = &traceui_->tones[0][0];
        if (UiPaint* ui = frame_.painter(); ui && ui->ok() && t.v.ix && t.v.lane_rows) trace_paint(t, fd.popup_count, x + t.pad_x, y + t.pad_y);
    }
}

// The tracks in pixels, over their cells: each span a rounded box from where
// it starts to where it ends, its name in it where it fits; columns too busy
// to tell spans apart as bars as tall as they are busy; a counter as an area
// with a line along its top; an instant a dot; the cursor a line down them all.
void ProfileFeature::trace_paint(const TraceTab& t, u32 after, int left, int top) {
    UiPaint& ui = *frame_.painter();
    const TabLooks lk = panels_.tab_looks();
    const Theme& theme = *lk.theme;
    const float scale = lk.scale;
    const TraceView& v = t.v;
    const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
    const int px = std::max(1, static_cast<int>(std::lround(scale)));
    const int lx0 = left + static_cast<int>(v.lane_col) * cw, ly0 = top + static_cast<int>(v.lane_row) * ch;
    const int lw = static_cast<int>(v.lanes) * cw, lh = static_cast<int>(v.lane_rows) * ch;
    const float* muted = theme.palette[kInkMuted];
    const float* accent = theme.palette[kInkAccent];
    static const float kInkDark[4] = {0.09f, 0.09f, 0.11f, 1}, kInkLight[4] = {0.97f, 0.97f, 0.98f, 1};
    const float label_pt = std::clamp(lk.font->px() / std::max(scale, 0.5f) * 0.84f, 9.5f, 15.0f);
    ui.after(after);
    // (The minimap's row: its cells hidden too, then drawn as the tracks are.)
    const int my = top + static_cast<int>(v.mini_row) * ch;
    ui.rect(lx0, my, lw, ch, theme.bg);
    ui.rect(lx0, my + ch - 2 * px, lw, px, muted, 0, 0.3f);
    for (const TraceView::Shape& s : v.shapes)
        if (s.row == v.mini_row) {
            const int x0 = lx0 + static_cast<int>(std::lround(s.c0 * static_cast<float>(cw))), x1 = lx0 + static_cast<int>(std::lround(s.c1 * static_cast<float>(cw)));
            if (s.kind == TraceView::Shape::kWindow) {
                ui.rect(x0, my, std::max(2 * px, x1 - x0), ch, accent, 3.0f * scale, 0.16f);
            } else {  // (an area, a line along its top)
                const int most = ch - 4 * px, hgt = std::max(px, static_cast<int>(std::lround(std::clamp(s.level, 0.0f, 1.0f) * static_cast<float>(most))));
                ui.rect(x0, my + ch - 2 * px - hgt, std::max(px, x1 - x0), hgt, accent, 0, 0.30f);
                ui.rect(x0, my + ch - 2 * px - hgt, std::max(px, x1 - x0), 2 * px, accent);
            }
        }
    ui.clip(lx0, ly0, lx0 + lw, ly0 + lh);
    ui.rect(lx0, ly0, lw, lh, theme.bg);  // (the cells under it, hidden)
    if (v.line >= v.top && v.line < v.top + v.lane_rows) ui.rect(lx0, ly0 + static_cast<int>(v.line - v.top) * ch, lw, ch, muted, 0, 0.07f);
    bool busy_open = false;
    u32 busy_row = 0;
    int busy_x0 = 0, busy_x1 = 0;
    float busy_level = 0;
    auto flush_busy = [&] {
        if (!busy_open) return;
        busy_open = false;
        const int y = top + static_cast<int>(busy_row) * ch;
        const int most = ch - 3 * px, hgt = std::max(2 * px, static_cast<int>(std::lround(std::clamp(busy_level, 0.0f, 1.0f) * static_cast<float>(most))));
        const int w = std::max(px, busy_x1 - busy_x0 - (busy_x1 - busy_x0 > 3 * px ? px : 0));
        ui.rect(busy_x0, y + ch - px - hgt, w, hgt, muted, std::min(2.0f * scale, w / 2.0f), 0.38f);
    };
    for (const TraceView::Shape& s : v.shapes) {
        if (s.row == v.mini_row) continue;
        if (s.kind != TraceView::Shape::kBusy) flush_busy();
        const int y = top + static_cast<int>(s.row) * ch;
        const int x0 = lx0 + static_cast<int>(std::lround(s.c0 * static_cast<float>(cw)));
        const int x1 = lx0 + static_cast<int>(std::lround(s.c1 * static_cast<float>(cw)));
        switch (s.kind) {
            case TraceView::Shape::kSpan: {
                const int w = std::max(px, x1 - x0 - (x1 - x0 > 3 * px ? px : 0));
                const float* fill = traceui_->tones[std::min<u8>(s.tone, 7)];
                ui.rect(x0, y + px, w, ch - px, fill, std::min(2.5f * scale, w / 2.0f));
                if (w > cw * 4) {  // (room for a few letters and "…", or no name)
                    const float lum = 0.2126f * fill[0] + 0.7152f * fill[1] + 0.0722f * fill[2];
                    const int pad = 4 * px;
                    ui.text(x0 + pad, y + px, ch - px, s.name, label_pt, lum > 0.5f ? kInkDark : kInkLight, s.tone == 7, w - 2 * pad);
                }
                break;
            }
            case TraceView::Shape::kBusy: {  // (a run of busy columns side by side: one rounded block, as tall as its busiest)
                if (busy_open && busy_row == s.row && std::abs(busy_x1 - x0) <= px) {
                    busy_x1 = x1, busy_level = std::max(busy_level, s.level);
                    break;
                }
                flush_busy();
                busy_open = true, busy_row = s.row, busy_x0 = x0, busy_x1 = x1, busy_level = s.level;
                break;
            }
            case TraceView::Shape::kLevel: {
                const int most = ch - 3 * px, hgt = std::max(px, static_cast<int>(std::lround(std::clamp(s.level, 0.0f, 1.0f) * static_cast<float>(most))));
                ui.rect(x0, y + ch - px - hgt, std::max(px, x1 - x0), hgt, accent, 0, 0.25f);
                ui.rect(x0, y + ch - px - hgt, std::max(px, x1 - x0), 2 * px, accent);
                break;
            }
            case TraceView::Shape::kWindow: break;
            case TraceView::Shape::kInstant: {
                const int d = std::max(4 * px, ch * 2 / 5);
                ui.rect(x0 - d / 2, y + (ch - d) / 2, d, d, accent, d / 2.0f);
                break;
            }
        }
    }
    flush_busy();
    if (v.t1 > v.t0)  // (the markers)
        for (u32 k = 0; k < 26; ++k) {
            if (!(v.marked & (1u << k))) continue;
            const double at = (v.marks[k] - v.t0) / (v.t1 - v.t0);
            if (at >= 0 && at < 1) ui.rect(lx0 + static_cast<int>(std::lround(at * static_cast<double>(lw))), ly0, px, lh, theme.palette[kTraceMarkerInk], 0, 0.85f);
        }
    if (v.t1 > v.t0) {  // (the cursor)
        const int cx = lx0 + static_cast<int>(std::lround((v.cursor - v.t0) / (v.t1 - v.t0) * static_cast<double>(lw)));
        if (cx >= lx0 && cx < lx0 + lw) ui.rect(cx, ly0, px, lh, accent, 0, 0.85f);
    }
    ui.unclip();
}

void ProfileFeature::trace_go_source(TraceTab& t) {
    const TraceView& v = t.v;
    const i64 f = v.focus();
    if (f < 0) return status_.notify("No span at the cursor");
    const TraceIndex& ix = *v.ix;
    std::vector<u32> tries{static_cast<u32>(f)};
    for (const u32 o : ix.flow(static_cast<u32>(f))) tries.push_back(o);  // (a dispatch: the call that made it)
    for (const u32 s : tries) {
        const std::string place = ix.name_of(ix.spans()[s].place);
        if (place.empty()) continue;
        const size_t colon = place.rfind(':');
        std::string file = place.substr(0, colon);
        const u32 line = colon == std::string::npos ? 1 : static_cast<u32>(std::max(1L, std::strtol(place.c_str() + colon + 1, nullptr, 10)));
        if (std::string host, there; split_remote(v.path, &host, &there) && file.starts_with('/')) file = remote_prefix(host) + file;
        else if (!is_remote(file)) file = source_here(file, workspace_.build_root());
        docs_.go_to(file, line, 1);
        return;
    }
    status_.notify("No source recorded for " + trace_short_name(ix.name_of(ix.spans()[static_cast<size_t>(f)].name)) + (v.about.no_source.empty() ? std::string() : " (" + v.about.no_source + ")"));
}

// A range of the trace as a profile (Enter on a range): trace_profile, on a
// worker (a range of millions of calls takes seconds), in the Profile tab.
void ProfileFeature::trace_range_profile(TraceTab& t) {
    double a = 0, b = 0;
    if (!t.v.range(&a, &b) || !profui_) return;
    TraceAbout about = t.v.about;
    if (about.program.empty()) about.program = leaf(t.v.path);
    t.v.range0 = -1;
    ++t.gen;
    tasks_.job([this, ix = t.v.ix, about = std::move(about), a, b](std::stop_token stop) -> std::function<void()> {
        std::shared_ptr<Profile> p = trace_profile(*ix, about, a, b, stop);
        if (!p) return {};
        return [this, p = std::move(p)]() mutable {
            if (!p->samples) return status_.notify("Nothing ran in that range");
            prof_take_profile(std::move(p));
        };
    });
}

// The calls between a trace's modules (tracecalls.hpp): first which modules,
// counted on a worker; then the diagram, made there too.
void ProfileFeature::trace_calls_pick() {
    Doc* const d = docs_.front_doc();
    if (!d || !d->trace) return status_.notify("No trace in front (Open a trace\xE2\x80\xA6)", 1);
    const TraceView& v = d->trace->v;
    if (!v.ix) return status_.notify(d->trace->loading ? "The trace is still being read" : "Cannot read " + leaf(v.path) + ": " + d->trace->why, 1);
    double a = v.t0, b = v.t1;
    v.range(&a, &b);
    trace_calls_ask(d->id, -1, a <= 0 ? 0 : static_cast<u64>(a), b <= 0 ? 0 : static_cast<u64>(std::ceil(b)));
}

void ProfileFeature::trace_calls_ask(u64 tab, int by, u64 t0, u64 t1) {
    const Doc* const d = docs_.find_doc(tab);
    if (!d || !d->trace || !d->trace->v.ix) return;
    tasks_.job([this, tab, by, t0, t1, ix = d->trace->v.ix](std::stop_token) -> std::function<void()> {
        auto m = std::make_shared<const CallModules>(trace_modules(*ix, by < 0 ? calls_by_best(*ix) : static_cast<CallsBy>(by), t0, t1));
        return [this, tab, t0, t1, m] {
            std::vector<std::string> items;
            const std::vector<std::string> start = calls_start(*m);
            if (!start.empty()) {
                std::string all = m->modules.size() == start.size() ? "All of them: " : "Those with the most calls: ";
                for (size_t k = 0; k < start.size(); ++k) all += (k ? ", " : "") + start[k];
                items.push_back(std::move(all));
            }
            for (const CallModule& c : m->modules) items.push_back(c.name + "  \xC2\xB7  " + std::to_string(c.in) + " in, " + std::to_string(c.out) + " out");
            for (const CallsBy other : m->others) items.push_back("Modules by " + std::string(calls_by_word(other)) + "\xE2\x80\xA6");
            if (items.empty()) return status_.notify("No calls between modules in this part of the trace", 1);
            const std::string prompt = start.empty() ? "No calls between modules here (by " + std::string(calls_by_word(m->by)) + ")" : "Modules (Tab marks several)";
            status_.choose_some(prompt, std::move(items), [this, tab, t0, t1, m, start](const std::vector<int>& some) {
                const size_t first = start.empty() ? 0 : 1, count = m->modules.size();
                std::vector<std::string> modules;
                size_t one = 0;
                for (const int i : some) {
                    const size_t k = static_cast<size_t>(i);
                    if (k >= first && k < first + count) one = k - first, modules.push_back(m->modules[one].name);
                    else if (k >= first + count && some.size() == 1) return trace_calls_ask(tab, static_cast<int>(m->others[k - first - count]), t0, t1);
                }
                if (modules.empty()) modules = start;
                else if (modules.size() == 1) modules = calls_round(*m, one);
                trace_calls_draw(tab, static_cast<int>(m->by), std::move(modules), t0, t1);
            });
        };
    });
}

void ProfileFeature::trace_calls_draw(u64 tab, int by, std::vector<std::string> modules, u64 t0, u64 t1) {
    const Doc* const d = docs_.find_doc(tab);
    if (!d || !d->trace || !d->trace->v.ix) return;
    const TraceView& v = d->trace->v;
    CallsAsk ask;
    ask.by = static_cast<CallsBy>(by), ask.modules = std::move(modules), ask.t0 = t0, ask.t1 = t1, ask.tab = tab, ask.unit = v.about.unit;
    const std::string name = leaf(v.path), when = t0 == 0 && t1 >= v.ix->length() ? std::string() : trace_moment(static_cast<double>(t0), ask.unit) + " \xE2\x80\x93 " + trace_moment(static_cast<double>(t1), ask.unit) + " of the trace. ";
    // (A place as the trace has it: in full, or from the project's folder.)
    std::string host, there, root = workspace_.build_root();
    if (split_remote(v.path, &host, &there)) root.clear();
    static const char* const kUnderWay = "Following the trace's calls\xE2\x80\xA6";
    if (v.ix->spans().size() > 200'000) status_.notify(kUnderWay);  // (a second or more)
    tasks_.job([this, ask = std::move(ask), ix = v.ix, name, when, host, root](std::stop_token) -> std::function<void()> {
        CallsDrawn c = trace_calls(*ix, ask);
        for (DiagramNode& n : c.nodes) {
            if (n.file.starts_with('/')) {
                if (!host.empty()) n.file = remote_prefix(host) + n.file;
            } else if (!n.file.empty()) {
                n.file = root.empty() || fs_kind(root + "/" + n.file) != 1 ? std::string() : root + "/" + n.file;
            }
        }
        return [this, c = std::move(c), name, when]() mutable {
            status_.unnotify(kUnderWay);
            if (!c.calls) return status_.notify("No calls between those modules in this part of the trace", 1);
            DiagramPage p;
            p.title = "Calls: " + name;
            p.heading = "Calls between modules: " + name;
            p.diagrams.push_back({"", std::move(c.mermaid), {}, when + c.about});
            p.nodes = std::move(c.nodes);
            panels_.open_diagram(std::move(p));
        };
    });
}

bool ProfileFeature::trace_span_go(u64 tab, u32 span) {
    Doc* const d = docs_.find_doc(tab);
    if (!d || !d->trace || !d->trace->v.ix || span >= d->trace->v.ix->spans().size()) return false;
    input_.jump_record();
    layout_.tab_focus(tab);
    d->trace->v.select(span);
    ++d->trace->gen;
    status_.redraw();
    return true;
}

bool ProfileFeature::trace_time_go(u64 tab, u64 ns) {
    Doc* const d = docs_.find_doc(tab);
    if (!d || !d->trace || !d->trace->v.ix) return false;
    input_.jump_record();
    layout_.tab_focus(tab);
    d->trace->v.go_time(static_cast<double>(ns));
    ++d->trace->gen;
    status_.redraw();
    return true;
}

std::string ProfileFeature::trace_file(u64 tab) {
    const Doc* const d = docs_.find_doc(tab);
    return d && d->trace ? d->trace->v.path : std::string();
}

bool ProfileFeature::trace_key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !docs_.front_doc()->trace || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    TraceTab& t = *docs_.front_doc()->trace;
    if (!t.v.ix) return k.key != SDLK_ESCAPE && k.key != SDLK_TAB;  // (nothing to move in yet: its keys are not typed)
    TraceView& v = t.v;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const char pending = std::exchange(t.pending, 0);
    if (pending == 'm' || pending == '\'') {  // (the marker's letter)
        if (k.key < SDLK_A || k.key > SDLK_Z || shift) return true;
        const u32 letter = static_cast<u32>(k.key - SDLK_A);
        if (pending == 'm') v.set_mark(letter, v.cursor);
        else if (!(v.marked & (1u << letter))) return status_.notify(std::string("No marker ") + static_cast<char>('a' + letter)), true;
        else v.go_time(v.marks[letter]);
        traceui_->keep(t);
        ++t.gen;
        status_.redraw();
        return true;
    }
    const bool g = pending == 'g';
    switch (k.key) {
        case SDLK_H: v.pan(shift ? -1.0 : -0.1); break;
        case SDLK_L: v.pan(shift ? 1.0 : 0.1); break;
        case SDLK_LEFT: v.nudge(-1); break;
        case SDLK_RIGHT: v.nudge(1); break;
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: v.zoom(0.5); break;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: v.zoom(2.0); break;
        case SDLK_0:
        case SDLK_KP_0: v.fit(); break;
        case SDLK_J:
        case SDLK_DOWN: v.move_line(1); break;
        case SDLK_K:
            if (shift) v.details = !v.details;
            else v.move_line(-1);
            break;
        case SDLK_UP: v.move_line(-1); break;
        case SDLK_PAGEDOWN: v.move_line(static_cast<int>(std::max<u32>(1, v.lane_rows))); break;
        case SDLK_PAGEUP: v.move_line(-static_cast<int>(std::max<u32>(1, v.lane_rows))); break;
        case SDLK_W: v.step_span(true); break;
        case SDLK_B: v.step_span(false); break;
        case SDLK_N: v.step_same(!shift); break;
        case SDLK_F: v.follow(); break;
        case SDLK_Z: v.zoom_to_span(); break;
        case SDLK_SPACE: v.fold(); break;
        case SDLK_X:
            if (shift) v.show_all();
            else v.hide();
            break;
        case SDLK_C: trace_calls_pick(); return true;
        case SDLK_M:
            if (!shift) return t.pending = 'm', true;
            if (v.last_mark < 0) return status_.notify("No marker in this trace: m and a letter sets one"), true;
            v.go_time(v.marks[v.last_mark]);
            break;
        case SDLK_APOSTROPHE:
            if (shift) return false;
            t.pending = '\'';
            return true;
        case SDLK_V: v.range0 = v.range0 >= 0 ? -1 : v.cursor, t.drag_range = false; break;
        case SDLK_G: t.pending = shift ? 0 : 'g'; return true;
        case SDLK_D:
            if (!g) return true;
            trace_go_source(t);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (v.range0 >= 0) trace_range_profile(t);
            else trace_go_source(t);
            break;
        case SDLK_SLASH: {
            const u64 id = docs_.front_doc()->id;
            status_.ask("Find spans by name, field or source", v.find, [this, id](const std::string& s) -> std::string {
                Doc* d = docs_.find_doc(id);
                if (!d || !d->trace || !d->trace->v.ix) return {};
                d->trace->v.set_find(s);
                ++d->trace->gen;
                status_.redraw();
                return s.empty() || d->trace->v.hits ? std::string() : "No span has \"" + s + "\" in its name, fields or source";
            });
            return true;
        }
        case SDLK_ESCAPE:
            if (v.range0 >= 0) v.range0 = -1;
            else if (!v.find.empty()) v.set_find("");
            else if (v.details) v.details = false;
            else return false;
            break;
        default: return !(k.key >= SDLK_A && k.key <= SDLK_Z) ? false : true;  // (letters are its keys, not text)
    }
    traceui_->keep(t);
    ++t.gen;
    status_.redraw();
    return true;
}

bool ProfileFeature::trace_hit(int px, int py, Pane** pane, Doc** doc, u32* row, u32* col) {
    for (const auto& [p, d] : layout_.front_splits()) {
        if (!d->trace) continue;
        const TraceTab& t = *d->trace;
        const SplitBox sb = layout_.split_box(p);
        if (px < t.x || py < t.y || px >= sb.x1 || py >= sb.y1 || !t.cols) continue;
        Font& font = frame_.font();
        const int c = (px - t.x - t.pad_x) / font.cell_w(), r = (py - t.y - t.pad_y) / font.cell_h();
        if (c < 0 || r < 0 || static_cast<u32>(c) >= t.cols || static_cast<u32>(r) >= t.rows) return false;
        *pane = p;
        *doc = d;
        *row = static_cast<u32>(r);
        *col = static_cast<u32>(c);
        return true;
    }
    return false;
}

bool ProfileFeature::trace_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    Doc* doc = nullptr;
    u32 row = 0, col = 0;
    const float density = frame_.density();
    if (!trace_hit(static_cast<int>(b.x * density), static_cast<int>(b.y * density), &pane, &doc, &row, &col)) return false;
    input_.keys_back(pane);
    TraceTab& t = *doc->trace;
    if (b.button == SDL_BUTTON_LEFT && t.v.ix) {
        if (std::exchange(t.drag_range, false)) t.v.range0 = -1;
        t.v.at_cell(row, col);
        t.dragging = col >= t.v.lane_col && b.clicks < 2 && (row == t.v.mini_row || row + 1 >= t.v.lane_row) && row < t.v.lane_row + t.v.lane_rows;
        t.drag_moved = false, t.drag_from = t.v.cursor, t.drag_row = row, t.drag_col = col;
        if (b.clicks >= 2) trace_go_source(t);
        ++t.gen;
    }
    status_.redraw();
    return true;
}

bool ProfileFeature::trace_mouse_motion(const SDL_MouseMotionEvent& m) {
    for (const auto& [p, d] : layout_.front_splits()) {
        if (!d->trace || !d->trace->dragging) continue;
        TraceTab& t = *d->trace;
        if (!t.v.ix || !(m.state & SDL_BUTTON_LMASK)) {  // (let go where blit did not hear of it)
            t.dragging = false;
            continue;
        }
        // (Past either end of the tracks: that end. The line chosen stays the one pressed on.)
        const int cell = (static_cast<int>(m.x * frame_.density()) - t.x - t.pad_x) / std::max(1, frame_.font().cell_w());
        const u32 col = static_cast<u32>(std::clamp(cell, static_cast<int>(t.v.lane_col), static_cast<int>(t.v.lane_col + t.v.lanes) - 1));
        if (col == t.drag_col) return true;
        t.drag_col = col;
        const bool minimap = t.drag_row == t.v.mini_row;
        if (!std::exchange(t.drag_moved, true) && !minimap) t.v.range0 = std::clamp(t.drag_from, 0.0, t.v.length()), t.drag_range = true;
        t.v.at_cell(minimap ? t.v.mini_row : t.v.lane_row - 1, col);
        t.v.cursor = std::clamp(t.v.cursor, 0.0, t.v.length());  // (the window begins a little before the trace, and ends after it)
        ++t.gen;
        status_.redraw();
        return true;
    }
    return false;
}

void ProfileFeature::trace_mouse_up() {
    for (const auto& [p, d] : layout_.front_splits())
        if (d->trace) d->trace->dragging = false;
}

bool ProfileFeature::trace_wheel(const SDL_MouseWheelEvent& w) {
    Pane* pane = nullptr;
    Doc* doc = nullptr;
    u32 row = 0, col = 0;
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);  // (in pixels)
    if (!trace_hit(static_cast<int>(mx), static_cast<int>(my), &pane, &doc, &row, &col)) return false;
    TraceTab& t = *doc->trace;
    if (!t.v.ix) return true;
    const SDL_Keymod mod = SDL_GetModState();
    if (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) {  // zoom about the pointer
        if (col >= t.v.lane_col) t.v.cursor = t.v.col_time(col - t.v.lane_col);
        t.v.zoom(w.y > 0 ? 0.8 : 1.25);
    } else if (w.x != 0 || (mod & SDL_KMOD_SHIFT)) {
        t.v.pan((w.x != 0 ? w.x : -w.y) * 0.1);
    } else {
        t.v.move_line(-static_cast<int>(std::lround(w.y * 3)));
    }
    ++t.gen;
    status_.redraw();
    return true;
}

bool ProfileFeature::trace_opened(const Doc& d, TraceOpen* out) {
    if (!d.trace || d.trace->loading || !d.trace->v.ix || !d.trace->v.about.unit.empty()) return false;
    const TraceView& v = d.trace->v;
    out->path = v.path, out->ix = v.ix, out->t0 = 0, out->t1 = static_cast<double>(v.ix->length());
    (void)v.range(&out->t0, &out->t1);
    return true;
}

bool ProfileFeature::trace_cursor(const Doc& d, i64* ns) {
    if (!d.trace || d.trace->loading || !d.trace->v.ix) return false;
    *ns = std::llround(d.trace->v.cursor);
    return true;
}

bool ProfileFeature::trace_origin(const Doc& d, i64* unix_ns) {
    if (!d.trace || d.trace->loading || !d.trace->v.ix || !d.trace->v.about.wall_clock) return false;
    *unix_ns = static_cast<i64>(d.trace->v.ix->start());
    return true;
}

void ProfileFeature::trace_go(Doc& d, i64 ns) {
    if (!d.trace || d.trace->loading || !d.trace->v.ix) return;
    d.trace->v.go_time(static_cast<double>(ns));
    ++d.trace->gen;
}

std::string ProfileFeature::trace_dump(const std::string& what) {
    if (!docs_.front_doc() || !docs_.front_doc()->trace) return "no trace tab in front";
    TraceTab& t = *docs_.front_doc()->trace;
    if (t.loading) return "loading";
    if (!t.v.ix) return "failed: " + t.why;
    if (what == "status") return t.v.status();
    std::string out = docs_.front_doc()->title;
    for (u32 r = 0; r < t.grid.rows; ++r) {
        std::string line = t.grid.text(r);
        // The tones, as the tests see them: a span's cells' run marked [ ], the cursor's span { }.
        out += "\n" + line;
    }
    if (what == "tones") {
        out += "\n--";
        for (u32 r = 0; r < t.grid.rows; ++r) {
            std::string s;
            for (u32 c = 0; c < t.grid.cols; ++c) {
                const u8 tone = t.grid.cells[static_cast<size_t>(r) * t.grid.cols + c].tone;
                s += tone == 0 ? ' ' : tone == 7 ? '#' : tone == 8 ? '=' : static_cast<char>('0' + tone);
            }
            while (!s.empty() && s.back() == ' ') s.pop_back();
            out += "\n" + s;
        }
    }
    return out;
}

}  // namespace blit
