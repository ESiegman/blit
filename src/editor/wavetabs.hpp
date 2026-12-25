#pragma once
// The wave tabs: each a dump's waves in a tab of its own (wavetabs.cpp says
// how they are read, painted and kept). This is what they show and what
// they are asked; the app around them (appwave.cpp) has the tabs, the
// splits and the main loop, and is the Host: what they ask of it.
//
// A tab's view (WaveView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked. What changes wakes the
// main loop as Wake::kWave.
#include <SDL3/SDL_events.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "look.hpp"

namespace blit {

class RegSpace;
class Renderer;
struct FrameDesc;
struct TextPlace;
struct WaveFirst;
struct WaveExport;
struct WaveView;
struct Wave;
struct WaveEnum;
struct WaveLine;
struct WaveLineJob;

// Where a line is: the folder its paths are from (the project's, or the
// dump's), and the dump.
struct WaveLinePlace {
    std::string root, dump;
};

// What the app has to offer for a line: scripts, models, logs.
struct WaveLineChoice {
    std::string title;
    std::string what;  // (as the line names it; "": a new one is made)
};

class WaveTabs {
public:
    struct Settings {
        u64 most = 0;         // the memory a dump's lanes may take
        u64 remote_most = 0;  // a dump on another machine fetched up to this
        float scroll_lines = 3;
    };
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual Settings settings() = 0;
        virtual bool window_shown() = 0;  // (what changed on disk is read only for a tab on show in a window that is)
        // The folder watched ("" none), and a file in it heard as it is written.
        virtual std::string watch_root() = 0;
        virtual void hear(const std::string& path) = 0;
        virtual void redraw() = 0;
        virtual void notify(const std::string& text, int level = 0) = 0;
        virtual void copy(const std::string& text) = 0;  // into the system's clipboard
        virtual void source_of(const std::string& path) = 0;  // gd: a signal's place in the source, by its path in the dump (the HDL path map)
        // The same, with the place the dump itself gives ("": none), for where the design's sources say nothing of it.
        virtual void source_at(const std::string& path, const std::string& file, u32 line) {
            (void)file, (void)line;
            source_of(path);
        }
        virtual void drivers_of(const std::string& path) = 0;  // gD: what drives and reads it there
        virtual void why_of(const std::string& path) { (void)path; }  // w: why it has its value at the cursor
        // The project's registers, a decoded bus's transfers said by them
        // (false: still being read, and the tabs drawn again once they are;
        // another one once their files have changed); and gd and gD on such
        // a transfer: its register ("timer0.ctrl") in the hardware, or the
        // firmware that uses it.
        virtual bool registers(std::shared_ptr<const RegSpace>* space) { return *space = nullptr, true; }
        virtual void register_place(const std::string& name, bool firmware) { (void)name, (void)firmware; }
        // A question about tab `doc` (its view given to the answer, if the
        // tab is still there): one of `items` chosen (with `swatches`, the
        // colours drawn beside them, if any), or text typed.
        virtual void ask_choice(u64 doc, const std::string& title, std::vector<std::string> items, std::vector<std::array<float, 4>> swatches,
                                std::function<void(WaveView&, int)> answer) = 0;
        virtual void ask_text(u64 doc, const std::string& title, const std::string& typed, std::function<void(WaveView&, const std::string&)> answer) = 0;
        // The same, any number of `items` chosen at once (marked with Tab), in their order.
        virtual void ask_choices(u64 doc, const std::string& title, std::vector<std::string> items, std::function<void(WaveView&, std::vector<int>)> answer) {
            ask_choice(doc, title, std::move(items), {}, [answer = std::move(answer)](WaveView& v, int i) { answer(v, {i}); });
        }
        // Names for signals' values from the design's source, by path in the
        // dump (a signal of an enum type, a state machine's localparams);
        // asked once the dump's signals are known, its lock held.
        virtual std::map<std::string, std::shared_ptr<const WaveEnum>> source_names(const Wave&) { return {}; }
        // Rows worked out from a dump (a row's spectrum: its first column
        // frequencies), shown in a table tab of their own, plotted.
        virtual void open_rows(const std::string& name, std::string tsv) { (void)name, (void)tsv; }
        // The lines a script, a model or a log answers (waveline.hpp): one asked, to be answered on any thread; a
        // number that changes when what the line names does (0: not there);
        // what there is to choose for a line of `like`'s kind; a new script
        // made, by its name (false, and why).
        virtual void line_ask(std::shared_ptr<WaveLineJob> job) { (void)job; }
        virtual u64 line_stamp(const WaveLine& l, const WaveLinePlace& at) { return (void)l, (void)at, 0; }
        virtual std::vector<WaveLineChoice> line_choices(const WaveLine& like, const WaveLinePlace& at) { return (void)like, (void)at, std::vector<WaveLineChoice>{}; }
        virtual bool line_make(const std::string& name, const WaveLinePlace& at, std::string* what, std::string* why) { return (void)name, (void)at, (void)what, (void)why, false; }
    };

    WaveTabs(Host& host, Renderer& gpu);
    ~WaveTabs();
    WaveTabs(const WaveTabs&) = delete;
    WaveTabs& operator=(const WaveTabs&) = delete;

    // The tabs' keys, each a command (listed by appwave.cpp).
    struct Command {
        const char* title;
        SDL_Keycode key;  // (0: none of one key)
        bool shift;
    };
    static std::span<const Command> commands();
    static bool is_wave_path(std::string_view path);  // a .vcd, an .fst, or an ILA capture's .csv here
    static bool is_csv_path(std::string_view path);

    // A view of the dump at `full` for tab `doc`, being read from now; the
    // view kept beside `root` (the project, or the dump's folder) brought back.
    std::shared_ptr<WaveView> open(const std::string& full, u64 doc, const std::string& root);
    static const std::string& path(const WaveView& v);
    static WaveLinePlace place(const WaveView& v);
    void changed(WaveView& v);      // to be read again once on show (a run that wrote it has ended)
    void names_again(WaveView& v);  // the design's names for values asked again (its index came after the dump): now, or once the load lets go of it
    static void cursor_to_end(WaveView& v);  // the cursor at the end, once it is read (a counterexample's failing step)
    // What the dump's reader finds in it shown first (waveview.hpp), once it
    // is read, in place of the rows it has (undone as any change of them is).
    void first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first);
    // Compared with another tab's run (its marker a lined up with this one's).
    static void compare(WaveView& v, const WaveView& other);

    // The views open (`all`, in their tabs' order) looked at again: a file
    // changed on disk, or a run on another machine ended (read again, or
    // read on, once on show).
    void recheck(std::span<WaveView* const> all);
    // What the reading, the painters and the kept views' thread have done.
    void sync(std::span<WaveView* const> all);
    // The views changed by hand kept now (blit closing), without waiting
    // for a frame to draw them.
    void keep(std::span<WaveView* const> all);
    // The views on show, each where its tab is, drawn.
    struct Placed {
        WaveView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd);
    static bool hit(const WaveView& v, int px, int py);  // (in pixels: as last laid out)

    // What it is asked: a command, a key, the mouse (in pixels), a time.
    void run(WaveView& v, int command);  // commands()[command]
    enum class Key { kNotMine, kTook, kLastRun };  // (kLastRun: gW, the last run's waves, taken too)
    Key key(WaveView& v, const SDL_KeyboardEvent& k, bool modal);
    void wheel(WaveView& v, const SDL_MouseWheelEvent& e, float mx, SDL_Keymod mod);
    void pinch(WaveView& v, float by, float mx);
    void mouse_down(WaveView& v, const SDL_MouseButtonEvent& b, float px, float py);
    static bool dragging(const WaveView& v);
    void mouse_motion(WaveView& v, float px);
    void mouse_up(WaveView& v);
    enum class GoTime { kNotHere, kSaid, kMoved };  // (kSaid: not in the dump, and said)
    GoTime go_time(WaveView& v, const TextPlace& time);

    // Whether anything is still to come: a reading, a kept view, a tile on
    // show (`on_show`: the views in front of their splits).
    bool busy(std::span<WaveView* const> all, std::span<WaveView* const> on_show) const;
    static bool shown(const WaveView& v);  // its rows made, or why it cannot be shown said
    static bool sharp(const WaveView& v);  // every tile on show painted at its zoom
    static u64 bytes_read(const WaveView& v);

    // What the source asks of a dump (the HDL path map, apphdlwave.cpp):
    // each variable's path and name, by its number (none until its header
    // is read); a variable added to the rows (it chosen if it is listed);
    // the row chosen's variable (-1: none, or a group's heading); a key
    // that changes when the cursor, the row chosen or what is read does;
    // a variable's value at the cursor in the radix it starts in (false
    // while the reading has the dump).
    static size_t var_count(const WaveView& v);
    static std::vector<std::string> var_paths(const WaveView& v);
    void add_var(WaveView& v, u32 var);
    static i64 chosen_var(const WaveView& v);
    static u64 change_key(const WaveView& v);
    // A dump changed on disk read again, its tab on show or not (the source's
    // values are of it). `known`: it has, whether the folder's watch has said
    // so or not (a Mac's may not, for a file its writer still has open).
    void read_if_changed(WaveView& v, bool known = false);
    static bool value_at_cursor(const WaveView& v, u32 var, std::string* out);
    // The register that the transfer at the cursor touches, in a decoded bus's
    // row chosen ("": none is there); false: the row chosen is not one.
    static bool register_at_cursor(const WaveView& v, std::string* name);
    static bool bits_at_cursor(const WaveView& v, u32 var, std::string* out);
    // A variable's bits at time t, and since when it has had them (false
    // while the reading has the dump, or before its first value); the
    // cursor's time (none: the dump's end).
    static bool bits_at(const WaveView& v, u32 var, u64 t, std::string* out, u64* since);
    static u64 cursor_time(const WaveView& v);
    // The time bus's (timebus.hpp, apptimebus.cpp): ns a unit of the dump's
    // time (false: not read far enough to know, or an ILA capture's sample
    // numbers, no time); the cursor put at time t (false: outside the dump
    // once it is read to its end), the view brought to it.
    static bool unit_ns(const WaveView& v, double* ns);
    static bool set_cursor_time(WaveView& v, u64 t);
    // Where the run that writes the dump has stopped, which may be after the
    // last change written: the cursor can stand there.
    static void set_ran_to(WaveView& v, u64 t);
    // The stretch of time shown at first, in a dump with no view kept.
    static void first_stretch(WaveView& v, double from, double to);
    // The dump itself (hold its mu shared while reading it), and the
    // stretch of time a question is asked over: the one chosen with v,
    // else the whole run.
    static std::shared_ptr<const Wave> dump(const WaveView& v);
    // A decoder's line (wavedecode.hpp) given to a dump no view is kept for
    // and none was given to yet, as one typed is.
    void first_decoder(WaveView& v, const std::string& line);
    // A timing simulation's log marked on a dump ("timing run"): once, and
    // read again as it changes. Whether the dump has the line already.
    void timing_log(WaveView& v, const std::string& line, bool say);
    static bool has_line(const WaveView& v, const std::string& line);
    static std::pair<u64, u64> stretch(const WaveView& v);
    // Lanes something else reads (a replay), had as those on show are, where
    // they are not here yet (Wave::absent).
    static void want(WaveView& v, std::vector<u32> lanes);
    // What is on show, for it to be named elsewhere (a note's live result):
    // each signal by its path and how it is written ("tb.count (unsigned)",
    // "tb.y (signed, curve)", "tb.bus[3]"), over the view or the stretch
    // chosen with v. Nothing while the dump is still being read.
    struct OnShow {
        std::vector<std::string> signals;
        u64 from = 0, to = 0;
    };
    static OnShow on_show(const WaveView& v);
    // The rows on show over the view (or the stretch chosen with v) as
    // WaveDrom's WaveJSON: a cell a period of the first clock among them
    // (else 32 across), each value as it is in the middle of its cell.
    static std::string wavedrom(const WaveView& v, size_t* signals);  // (its bits, most significant first: "01", "0x")
    // The same rows and stretch, to be saved as CSV or drawn as a picture
    // (waveexport.hpp), on any thread. False, and why: nothing to save, or
    // another machine's signals not here yet (they are asked for).
    static bool to_export(WaveView& v, WaveExport* out, std::string* why);
    // Assertions' failures (appsv.cpp), drawn as lines in the errors' colour
    // and named on the ruler: each a time as the output wrote it, and a name.
    static void set_flags(WaveView& v, const std::vector<std::pair<std::string, std::string>>& flags);

    // (The tests and the benchmarks.)
    std::string dump(WaveView& v, std::string_view what);
    static std::string dump_load(const WaveView& v, bool on_show);
    void bench_step(WaveView& v, bool zoom, int i, bool page);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
