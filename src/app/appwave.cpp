// The wave tabs in the app (wavetabs.hpp has what they show and are asked):
// a dump opened in a tab, in place of another, or brought to the front;
// their views given to them in their tabs' order, each where its tab is;
// keys, the mouse and commands passed to the one they are for; and the
// find box, the clipboard, the watch and the looks lent to them (Waves,
// their Host).
#include <SDL3/SDL.h>
#include <sys/stat.h>

#include <algorithm>

#include "app.hpp"
#include "appcommands.hpp"
#include "appterm.hpp"
#include "applsp.hpp"
#include "apptable.hpp"
#include "apphdl.hpp"
#include "appbusregs.hpp"
#include "appcosim.hpp"
#include "appsimdebug.hpp"
#include "appsv.hpp"
#include "appsim.hpp"
#include "appwavesave.hpp"
#include "appwavescript.hpp"
#include "strutil.hpp"
#include "waveline.hpp"
#include "watch.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "table.hpp"
#include "tabletabs.hpp"
#include "vim.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"
#include "waveview.hpp"

namespace blit {

struct App::Waves final : WaveTabs::Host {
    App& app;
    WaveTabs tabs;

    explicit Waves(App& a) : app(a), tabs(*this, *a.gpu_) {}

    TabLooks looks() override { return app.tab_looks(); }
    void source_of(const std::string& path) override { app.hdl().hdl_go_path(path); }
    void source_at(const std::string& path, const std::string& file, u32 line) override { app.hdl().hdl_go_path(path, file, line); }
    void drivers_of(const std::string& path) override { app.hdl().hdl_drivers_path(path); }
    bool registers(std::shared_ptr<const RegSpace>* space) override { return app.bus_regs().registers(space); }
    void register_place(const std::string& name, bool firmware) override { app.bus_regs().go(name, firmware); }
    void why_of(const std::string& path) override { app.sv().why_failed(path); }
    WaveTabs::Settings settings() override {
        return {static_cast<u64>(app.cfg_.timeline_max_mb) << 20, static_cast<u64>(app.cfg_.wave_remote_fetch_mb) << 20, app.cfg_.scroll_lines};
    }
    bool window_shown() override {
        return !app.win_ || !(SDL_GetWindowFlags(app.win_) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED));
    }
    std::string watch_root() override { return app.watch_ ? app.watch_->root() : std::string(); }
    void hear(const std::string& path) override {
        if (app.watch_) app.watch_->file(path);
    }
    void redraw() override { app.dirty_ = true; }
    void notify(const std::string& text, int level) override { app.notify(text, level); }
    void copy(const std::string& text) override {
        app.clip_set(text);
    }
    void ask_choice(u64 doc, const std::string& title, std::vector<std::string> items, std::vector<std::array<float, 4>> swatches,
                    std::function<void(WaveView&, int)> answer) override {
        app.find_choose_item(title, std::move(items), [this, doc, answer = std::move(answer)](int i) {
            Doc* d = app.find_doc(doc);
            if (d && d->wave && i >= 0) answer(*d->wave, i);
        });
        if (!swatches.empty()) app.find_swatches(swatches);
    }
    void ask_choices(u64 doc, const std::string& title, std::vector<std::string> items, std::function<void(WaveView&, std::vector<int>)> answer) override {
        app.find_choose_item(title, std::move(items), [this, doc, answer](int i) {
            Doc* d = app.find_doc(doc);
            if (d && d->wave && i >= 0) answer(*d->wave, {i});
        });
        app.find_on_mark([this, doc, answer](std::vector<int> marked) {
            Doc* d = app.find_doc(doc);
            if (d && d->wave && !marked.empty()) answer(*d->wave, std::move(marked));
        });
    }
    // A signal's names for its values from the design's sources (the HDL
    // index, as the path map has it): its enum type's, or the localparams a
    // case on it is written with.
    std::map<std::string, std::shared_ptr<const WaveEnum>> source_names(const Wave& w) override {
        std::map<std::string, std::shared_ptr<const WaveEnum>> out;
        if (w.vars.empty() || w.samples || !app.pane_ || !app.pane_->doc) return out;
        const std::shared_ptr<const HdlIndex> ix = app.hdl().hdl_index_now();
        if (!ix || ix->modules.empty()) return out;
        std::map<std::pair<const HdlModule*, std::string>, std::shared_ptr<const WaveEnum>> made;
        for (u32 var = 0; var < w.vars.size(); ++var) {
            const WaveVar& wv = w.vars[var];
            if (wv.width < 2 || wv.width > 64 || w.lanes[wv.lane].kind() != LaneKind::kBits) continue;
            const std::string path = w.path(var);
            std::string signal;
            const HdlModule* m = hdl_path_signal(*ix, path, &signal);
            if (!m) continue;
            auto& e = made[{m, signal}];
            if (!e) {
                HdlEnum names;
                if (!hdl_signal_names(*ix, *m, signal, &names)) continue;
                auto we = std::make_shared<WaveEnum>();
                we->names = std::move(names);
                std::ranges::sort(we->names, {}, &std::pair<u64, std::string>::first);
                e = std::move(we);
            }
            out.emplace(path, e);
        }
        return out;
    }
    void open_rows(const std::string& name, std::string tsv) override {
        auto bytes = std::make_shared<std::string>(std::move(tsv));
        app.tables().open_source(name, [bytes](std::stop_token stop, std::function<void()>, std::string* no) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(*bytes, "rows.tsv", stop, [](u64, u64) {}, no);
        });
        if (app.pane_ && app.pane_->doc && app.pane_->doc->table) TableTabs::plot_when_read(*app.pane_->doc->table, 0, {1});
    }
    void line_ask(std::shared_ptr<WaveLineJob> job) override { app.wave_scripts().ask(std::move(job)); }
    u64 line_stamp(const WaveLine& l, const WaveLinePlace& at) override { return app.wave_scripts().stamp(l, at); }
    std::vector<WaveLineChoice> line_choices(const WaveLine& like, const WaveLinePlace& at) override { return app.wave_scripts().choices(like, at); }
    bool line_make(const std::string& name, const WaveLinePlace& at, std::string* what, std::string* why) override { return app.wave_scripts().make(name, at, what, why); }
    void ask_text(u64 doc, const std::string& title, const std::string& typed, std::function<void(WaveView&, const std::string&)> answer) override {
        app.find_choose(kFindInput, title, typed, [this, doc, answer = std::move(answer)](const std::string& s) {
            Doc* d = app.find_doc(doc);
            if (d && d->wave) answer(*d->wave, s);
        });
    }
};

// The design's names for values asked again of every open dump (the
// design's index has come since they were opened).
void App::waves_keep() {
    if (waves_) waves_->tabs.keep(wave_views(false));
}

void App::wave_names_again() {
    if (!waves_) return;
    for (WaveView* v : wave_views(false)) waves_->tabs.names_again(*v);
    dirty_ = true;
}

// The views open, in their tabs' order (`front`: only those in front of their splits).
std::vector<WaveView*> App::wave_views(bool front) const {
    std::vector<WaveView*> out;
    for (const std::unique_ptr<Pane>& pane : panes_) {
        if (front) {
            if (pane->doc && pane->doc->wave) out.push_back(pane->doc->wave.get());
            continue;
        }
        for (const std::shared_ptr<Doc>& d : pane->docs)
            if (d->wave) out.push_back(d->wave.get());
    }
    return out;
}

// A dump in a tab of its own (open_path() sends it here; the reading of
// another machine's file, its tab still empty, when it is a capture).
bool App::wave_open(const std::string& full, Pane* in, size_t in_at) {
    if (!waves_) waves_ = std::make_shared<Waves>(*this);
    auto fresh = std::make_shared<Doc>();
    fresh->ed.path = full;
    fresh->read_only = true;
    fresh->id = next_doc_id_++;
    // Kept beside the project (the folder worked in, if the dump is in it), else beside the dump.
    const std::string* root = panel_root();
    const bool inside = root && path_within(full, *root);
    fresh->wave = waves_->tabs.open(full, fresh->id, inside ? *root : parent_of(full));
    if (!is_remote(full)) {
        recent_add(full, false);
        // (The folder worked in watched, whether the tree has been read or
        // not: a rerun's dump is read again, or one still being written
        // read on, as it changes; and the dump heard as it is written, not
        // only once it is closed.)
        watch_follow();
        if (watch_) watch_->file(full);
    }
    if (in && in_at < in->docs.size()) return doc_in_place(in, in_at, std::move(fresh));
    const bool reuse = pane_->doc && pane_->doc->ed.path.empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;
    size_t at = pane_->doc ? pane_->tab + 1 : 0;  // (a split just made shows none yet)
    if (reuse) {
        lsp().stop_lsp();
        forget_doc(pane_->doc);  // (the empty file it takes the place of: nothing may still point at it)
        at = pane_->tab;
        pane_->docs[pane_->tab] = std::move(fresh);
        pane_->doc = pane_->docs[at].get();
        pane_->tab = at;
        pane_->scroll_x = pane_->scroll_y = pane_->target_x = pane_->target_y = 0;
        pane_->cache_rev = ~0ull;
    } else {
        pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
    }
    tab_show(at);
    pick_theme();
    dirty_ = true;
    return true;
}

// A dump in a wave tab. One open already is read again (`again`: a run
// that wrote it has ended; once it is on show), and brought to the front
// of its split with the keyboard (`front`). Else it is opened in a split
// that is not showing a terminal (a run's terminal stays on show beside
// it), and the keyboard stays where it was unless `front`.
void App::wave_changed(const std::string& full) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (WaveView* v = d->wave.get(); v && WaveTabs::path(*v) == full) {
                waves_->tabs.changed(*v);
                dirty_ = true;
            }
}

void App::wave_show(const std::string& full, bool front, bool again) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i) {
            WaveView* v = p->docs[i]->wave.get();
            if (!v || WaveTabs::path(*v) != full) continue;
            if (again) waves_->tabs.changed(*v);
            if (front) {
                focus_pane(p.get());
                tab_show(i);
            }
            dirty_ = true;
            return;
        }
    Pane* const keys = pane_;
    Pane* into = pane_->doc && pane_->doc->term ? nullptr : pane_;
    for (size_t i = 0; !into && i < panes_.size(); ++i)
        if (panes_[i]->doc && !panes_[i]->doc->term) into = panes_[i].get();
    focus_pane(into ? into : pane_);
    wave_open(full);
    if (front) return;
    bool still = false;
    for (const std::unique_ptr<Pane>& p : panes_) still |= p.get() == keys;
    if (still) focus_pane(keys);
}

void App::wave_read_if_changed(WaveView& v, bool known) {
    if (waves_) waves_->tabs.read_if_changed(v, known);
}

void App::wave_first_decoder(WaveView& v, const std::string& line) {
    if (waves_) waves_->tabs.first_decoder(v, line);
}

void App::wave_first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first) {
    if (waves_) waves_->tabs.first_rows(v, std::move(first));
}

// (A run with none leaves a dump that has no such row as it is; one that has, its row emptied.)
void App::wave_timing_log(const std::string& dump, const std::string& text) {
    bool any = false;
    for (WaveView* v : wave_views(false))
        if (WaveTabs::path(*v) == dump && wave_scripts().keep_log(WaveTabs::place(*v), text, WaveTabs::has_line(*v, "timing run"), &any)) waves_->tabs.timing_log(*v, "timing run", any);
}

void App::wave_recheck() {
    if (waves_) waves_->tabs.recheck(wave_views(false));
}

void App::wave_sync() {
    sim_runs().sync();  // (a simulation's dump found: opened, or read again)
    if (waves_) {
        wave_scripts().tick();  // (scripts asked since the last look begun, Lua's carried on)
        waves_->tabs.sync(wave_views(false));
    }
    cosim().waves_read();  // (a co-simulation's dump: its cursor where the firmware stopped)
    sim_debug().waves_read();  // (and a debugged simulation's)
}

void App::wave_layout(FrameDesc& fd) {
    if (!waves_) return;
    std::vector<WaveTabs::Placed> on_show;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->wave) on_show.push_back({pane->doc->wave.get(), pane->x0, pane->text_y, pane->x1 - pane->x0, pane->y1 - pane->text_y});
    waves_->tabs.layout(on_show, fd);
}

bool App::wave_hit(int px, int py, Pane** pane) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->wave || !WaveTabs::hit(*p->doc->wave, px, py)) continue;
        *pane = p.get();
        return true;
    }
    return false;
}

// "Copy as WaveDrom": the rows on show over the view, as WaveJSON.
void App::wave_copy_wavedrom() {
    if (!pane_->doc->wave) return notify("The tab in front shows no waves");
    size_t n = 0;
    const std::string json = WaveTabs::wavedrom(*pane_->doc->wave, &n);
    if (json.empty()) return notify("No signals on show to copy", 1);
    clip_put(json);
    notify("Copied " + std::to_string(n) + (n == 1 ? " signal" : " signals") + " as WaveDrom");
}

// "Waves: compare with another wave tab…": the run in front compared with the one chosen.
void App::wave_compare_pick() {
    if (!pane_->doc->wave) return notify("The tab in front shows no waves");
    WaveView* const here = pane_->doc->wave.get();
    std::vector<WaveView*> others;
    std::vector<std::string> names;
    for (WaveView* v : wave_views(false))
        if (v != here) others.push_back(v), names.push_back(WaveTabs::path(*v));
    if (others.empty()) return notify("No other wave tab to compare with", 1);
    find_choose_item("Compare with", std::move(names), [this, here, others](int i) {
        if (i < 0 || static_cast<size_t>(i) >= others.size()) return;
        // (Both still open: the tabs may have changed while it was chosen.)
        const std::vector<WaveView*> now = wave_views(false);
        if (std::ranges::find(now, here) == now.end() || std::ranges::find(now, others[static_cast<size_t>(i)]) == now.end()) return;
        WaveTabs::compare(*here, *others[static_cast<size_t>(i)]);
        dirty_ = true;
    });
}

void App::wave_run(int index) {
    if (!pane_->doc->wave) return notify("The tab in front shows no waves");
    waves_->tabs.run(*pane_->doc->wave, index);
}

bool App::wave_key(const SDL_KeyboardEvent& k) {
    if (!pane_->doc->wave) return false;
    if (cfg_.modal && vim_->mode() == Vim::kCommand) return false;  // (Vim's command line has the keys)
    // (`:` opens Vim's command line, :qa say, as in a file's tab.)
    if (cfg_.modal && k.key == SDLK_SEMICOLON && (k.mod & SDL_KMOD_SHIFT) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    const WaveTabs::Key took = waves_->tabs.key(*pane_->doc->wave, k, cfg_.modal);
    if (took == WaveTabs::Key::kNotMine) return false;
    terms().drop_text();  // (a key's text is not typed after it)
    dirty_ = true;
    if (took == WaveTabs::Key::kLastRun) sim_runs().last_waves();
    return true;
}

bool App::wave_wheel(const SDL_MouseWheelEvent& e) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!wave_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    waves_->tabs.wheel(*pane->doc->wave, e, mx, SDL_GetModState());
    dirty_ = true;
    return true;
}

bool App::wave_pinch(float by) {
    Pane* pane = nullptr;
    const float mx = mouse_x_ * density_, my = mouse_y_ * density_;
    if (!wave_hit(static_cast<int>(mx), static_cast<int>(my), &pane)) return false;
    waves_->tabs.pinch(*pane->doc->wave, by, mx);
    dirty_ = true;
    return true;
}

bool App::wave_mouse_down(const SDL_MouseButtonEvent& b) {
    Pane* pane = nullptr;
    const float px = b.x * density_, py = b.y * density_;
    if (!wave_hit(static_cast<int>(px), static_cast<int>(py), &pane)) return false;
    focus_pane(pane);
    waves_->tabs.mouse_down(*pane->doc->wave, b, px, py);
    dirty_ = true;
    return true;
}

bool App::wave_mouse_motion(const SDL_MouseMotionEvent& m) {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->wave || !WaveTabs::dragging(*p->doc->wave)) continue;
        waves_->tabs.mouse_motion(*p->doc->wave, m.x * density_);
        dirty_ = true;
        return true;
    }
    return false;
}

void App::wave_mouse_up() {
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc || !p->doc->wave || !WaveTabs::dragging(*p->doc->wave)) continue;
        waves_->tabs.mouse_up(*p->doc->wave);
        dirty_ = true;
    }
}

bool App::waves_busy() const { return waves_ && waves_->tabs.busy(wave_views(false), wave_views(true)); }

void App::wave_wait(bool rows) {
    // (rows: only until the tab in front has its rows, the dump maybe still being read)
    auto shown = [&] { return pane_->doc->wave && WaveTabs::shown(*pane_->doc->wave); };
    settle_until([&] { return rows ? shown() : !waves_busy() && !dirty_; }, 20'000);
    frame();
}

// (The tests: ms milliseconds of the main loop as it runs when idle, what
// changes on disk heard and settled as it hears them: how many frames it
// drew, and how far the first wave tab was read meanwhile.)
std::string App::wave_frames(int ms) {
    const u64 until = now_ns() + static_cast<u64>(std::max(0, ms)) * 1'000'000ull;
    const u64 before = frames_;
    auto bytes = [&] {
        const std::vector<WaveView*> all = wave_views(false);
        return all.empty() ? u64{0} : WaveTabs::bytes_read(*all.front());
    };
    const u64 read = bytes();
    while (now_ns() < until) loop_once(1);
    return std::to_string(frames_ - before) + " frames drawn, " + std::to_string(bytes() - read) + " bytes read";
}

// (The tests: the main loop run as when idle until the file at path is
// there, as a writer leaves it when it has written all it will, and then
// until it has drawn nothing for 300 ms, what that writer last wrote heard
// and settled; 20 s at most. Whether it came.)
bool App::wave_until(const std::string& path) {
    const u64 limit = now_ns() + 20'000'000'000ull;
    auto there = [&] { struct stat st{}; return ::stat(path.c_str(), &st) == 0; };
    while (!there() && now_ns() < limit) loop_once(1);
    if (!there()) return false;
    u64 drawn = frames_, quiet = now_ns();
    while (now_ns() - quiet < 300'000'000ull && now_ns() < limit) {
        loop_once(1);
        if (frames_ != drawn) drawn = frames_, quiet = now_ns();
    }
    return true;
}

// (The tests: the first wave tab in front, or with "load" the first open.)
std::string App::wave_dump(std::string_view what) {
    if (what == "load")
        for (const std::unique_ptr<Pane>& pane : panes_)
            for (const std::shared_ptr<Doc>& d : pane->docs)
                if (d->wave) return WaveTabs::dump_load(*d->wave, pane->doc == d.get());
    const std::vector<WaveView*> front = wave_views(true);
    return front.empty() ? "no wave tab" : waves_->tabs.dump(*front.front(), what);
}

void App::wave_bench_step(bool zoom, int i, bool page) {
    if (!pane_->doc->wave) return;
    waves_->tabs.bench_step(*pane_->doc->wave, zoom, i, page);
    dirty_ = true;
}

void App::wave_add_var(WaveView& v, u32 var) {
    if (waves_) waves_->tabs.add_var(v, var);
}

bool App::wave_any() const { return !wave_views(false).empty(); }

// A time Cmd+clicked in a terminal: the wave tab's cursor there (one in
// front of a split first, else the first open, which is brought to the
// front of its split).
bool App::wave_go_time(const TextPlace& time) {
    Pane* where = nullptr;
    size_t tab = 0;
    for (const std::unique_ptr<Pane>& pane : panes_)
        if (pane->doc && pane->doc->wave) {
            where = pane.get(), tab = pane->tab;
            break;
        }
    for (const std::unique_ptr<Pane>& pane : panes_)
        for (size_t i = 0; !where && i < pane->docs.size(); ++i)
            if (pane->docs[i]->wave) where = pane.get(), tab = i;
    if (!where) return false;
    const WaveTabs::GoTime went = waves_->tabs.go_time(*where->docs[tab]->wave, time);
    if (went == WaveTabs::GoTime::kNotHere) return false;
    if (went == WaveTabs::GoTime::kMoved && where->tab != tab) {
        focus_pane(where);
        tab_show(tab);
    }
    dirty_ = true;
    return true;
}

bool App::wave_sharp() const {
    return std::ranges::all_of(wave_views(true), [](const WaveView* v) { return WaveTabs::sharp(*v); });
}

BLIT_COMMANDS(Waves, 1100) {
    cmds.own("Copy as WaveDrom", {}, [this] { wave_copy_wavedrom(); }).needs |= kNeedHdl;
    cmds.own("Save the waves as CSV or a picture\xE2\x80\xA6", {}, [this] { wave_saves().save(); }).waves = true;
    cmds.own("Copy the waves as a table", {}, [this] { wave_saves().copy_table(); }).waves = true;
    cmds.own("Waves: compare with another wave tab\xE2\x80\xA6", {}, [this] { wave_compare_pick(); }).waves = true;  // (only with waves in front, as the wave tab's own)
    // The wave tab's (its keys are its own there: wavetabs.cpp).
    for (int i = 0; const WaveTabs::Command& w : WaveTabs::commands())
        cmds.push({w.title, w.key ? std::vector<Chord>{key(w.key, w.shift ? kS : 0)} : std::vector<Chord>{}, false, [this, at = i++] { wave_run(at); }, true});
}

}  // namespace blit
