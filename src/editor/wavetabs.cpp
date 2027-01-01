// Waveforms in a tab of their own: a dump (.vcd, .fst, or an ILA capture's
// .vcd or .csv, whose triggers are drawn as markers) opened from Go to file,
// the tree or a link is read on a thread of its own (WaveLoad, wave.hpp), and
// what has arrived shows while the rest comes. Names, values at the cursor,
// the ruler and the bottom row are cells; the lanes are tiles painted on
// workers (wavetile.hpp) and placed as pictures. A tile painted at another
// zoom stands in, stretched, until its sharp one comes; panning moves tiles
// and asks for the next ones ahead. The cursor and markers are one-pixel
// pictures stretched, so moving them paints nothing. Nothing is drawn while
// nothing changes, and no timer is added.
//
// Its keys are the timeline's (evaluation 6.13), each a command
// (WaveTabs::commands, listed by appwave.cpp), so that Command search finds
// them; * and # find the value at the cursor again in the row's changes
// (Lane::same_next), as Vim's find the word. Rows take colours from the
// theme's own by name, as inks of the tab's palette and in the tiles'
// keys, so that a colour given paints again only its rows' tiles. The view
// (rows, groups, radix, colours, names of values, markers, cursor and the
// stretch on show) is kept for the project in its waves/ (fsio.hpp's project_state), data and
// not Lua, and comes back when the dump is opened again.
//
// A dump on another machine is read there by blit's agent and kept open
// (remote_source below, WaveLoad's WaveSource): its header first, then the
// lanes on show (WaveLoad::want, from layout), then the rest in order up to
// wave.remote_fetch_mb; a lane not here yet is Wave::absent, in the tiles'
// keys so that its rows are painted again once it comes. From an older
// agent, fetched whole (remote_dump). Its .csv is told to be a capture by
// its first bytes, fetched alone as it opens (appremote.cpp).
//
// The tabs, their splits and the main loop are the app's (appwave.cpp);
// what is asked of it is WaveTabs::Host (wavetabs.hpp).
#include "fnv.hpp"
#include "inflate.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wavetabs.hpp"
#include "wavevirtual.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>
#include <unordered_map>

#include "amount.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "hdlexpr.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "regspace.hpp"
#include "render.hpp"
#include "textbox.hpp"
#include "vfs.hpp"
#include "wake.hpp"
#include "wavecapture.hpp"
#include "wavecompare.hpp"
#include "wavedecode.hpp"
#include "waveline.hpp"
#include "waveexport.hpp"
#include "wavetile.hpp"
#include "waveview.hpp"

namespace blit {

namespace {

constexpr size_t kTileBudget = 128ull << 20;   // the tiles kept on the GPU, at most (the least lately drawn let go first)
constexpr double kMostZoom = 1.0 / 64;         // time a device pixel, at the closest: 64 pixels a unit
constexpr u64 kMostView = 64ull << 20;         // a kept view's file, at most (some hundred thousand rows)
constexpr size_t kUndo = 100;                  // changes to the rows that u can undo
constexpr u32 kRulerRows = 2, kBottomRows = 1;
constexpr u32 kNamesLeast = 8;  // cells of the names column, at the narrowest

constexpr Ink kMarkInk{kInkDiagnostic + 3, 0};  // markers and their deltas (the hints' ink: apart from the cursor's accent)
constexpr Ink kTriggerInk{kInkDiagnostic, 0};    // an ILA capture's triggers (the errors' ink, as Vivado draws them red)
// A row's colours (waveview.hpp) are inks of the tab's own palette, in
// place of the syntax colours it has no use for: colour c is ink c.
constexpr u32 kColourInk = 0;

void wake() {
    post_wake(Wake::kWave);
}

// Text cut in its middle to at most `cols` columns ("tb.u_soc…u_uart.rx"):
// a heading's two ends, both of which say which it is.
std::string fit_middle(std::string_view s, u32 cols) {
    if (width_of(s) <= cols || cols < 5) return fit_text(s, cols);
    std::string head = fit_text(s, cols - cols / 2);  // (its start, and an ellipsis)
    head.resize(head.size() - 3);
    return head + fit_text(s, cols / 2 + 1, true);  // (an ellipsis, and its end)
}

std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }

u64 mix(u64 h, u64 v) { return fnv1a_step(h, v); }
u64 mix_text(u64 h, std::string_view s) {
    for (const char c : s) h = mix(h, static_cast<u8>(c));
    return mix(h, s.size());
}

// What a row's tile paints, in a number: equal rows, equal pixels.
u64 row_key(u64 h, const WaveTileRow& r) {
    h = mix(h, r.lane);
    h = mix(h, static_cast<u64>(r.fmt.radix) | static_cast<u64>(static_cast<u32>(r.fmt.bit)) << 8 | static_cast<u64>(r.fmt.frac) << 40 | static_cast<u64>(r.fmt.sign) << 48);
    if (r.fmt.names) h = mix_text(h, r.fmt.names->text());
    if (r.fmt.analog) h = mix(mix(mix(h, static_cast<u64>(r.fmt.analog) << 8 | r.part), std::bit_cast<u64>(r.lo)), std::bit_cast<u64>(r.hi));
    if (r.over != ~0u) h = mix(mix(h, r.over), r.over_colour);
    return mix(h, r.colour);
}

// A plot's key among the view's scales: its lane, read in its format.
u64 plot_key(u32 lane, const WaveFormat& f) {
    return static_cast<u64>(lane) << 24 | static_cast<u64>(f.radix) << 16 | static_cast<u64>(f.frac) << 8 | static_cast<u64>(f.sign);
}

}  // namespace

// A virtual signal's line among the decoders' (wavevirtual.hpp).
constexpr std::string_view kVirtual = "virtual ";

// The actions of the tab's keys and commands.
enum WaveAct : u8 {
    kWavePanLeft, kWavePanRight, kWavePageLeft, kWavePageRight, kWaveZoomIn, kWaveZoomOut, kWaveFit,
    kWaveDown, kWaveUp, kWaveMoveDown, kWaveMoveUp, kWaveNext, kWavePrev, kWaveSameNext, kWaveSamePrev, kWaveAdd, kWaveMark, kWaveGoMark,
    kWaveRange, kWaveZoomRange, kWaveRadix, kWaveOpen, kWaveRows, kWaveGroup, kWaveRemove, kWaveUndo,
    kWaveCopyPath, kWaveCopyValue, kWaveSource, kWaveNames, kWaveFixed, kWaveRename, kWaveColour, kWaveDrivers, kWavePlot,
    kWaveKeep, kWaveUnkeep, kWaveDiffNext, kWaveDiffPrev, kWaveFindNext, kWaveFindPrev, kWaveFindAgain, kWaveFindBack,
    kWaveFailNext, kWaveFailPrev, kWaveDecode, kWaveSpectrum, kWaveVirtual, kWaveWhy, kWaveNarrow, kWaveWiden,
    kWaveTranslate, kWaveModel, kWaveTiming, kWaveTimingNext, kWaveTimingPrev, kWaveLinesAgain,
};

namespace {

// The commands, their keys (none: a key and a second, as Vim's, below) and what they do.
struct WaveKey {
    struct {
        const char* title;
        SDL_Keycode key;
        bool shift;
    } cmd;
    WaveAct act;
};
constexpr WaveKey kWaveKeys[] = {
    {{"Waves: pan left", SDLK_H, false}, kWavePanLeft},
    {{"Waves: pan right", SDLK_L, false}, kWavePanRight},
    {{"Waves: pan left a screen", SDLK_H, true}, kWavePageLeft},
    {{"Waves: pan right a screen", SDLK_L, true}, kWavePageRight},
    {{"Waves: zoom in about the cursor", SDLK_EQUALS, false}, kWaveZoomIn},
    {{"Waves: zoom out about the cursor", SDLK_MINUS, false}, kWaveZoomOut},
    {{"Waves: show the whole run", SDLK_0, false}, kWaveFit},
    {{"Waves: next row", SDLK_J, false}, kWaveDown},
    {{"Waves: previous row", SDLK_K, false}, kWaveUp},
    {{"Waves: move the row down", SDLK_J, true}, kWaveMoveDown},
    {{"Waves: move the row up", SDLK_K, true}, kWaveMoveUp},
    {{"Waves: next change of the row", SDLK_N, false}, kWaveNext},
    {{"Waves: previous change of the row", SDLK_N, true}, kWavePrev},
    {{"Waves: next time the row has the value at the cursor", SDLK_ASTERISK, false}, kWaveSameNext},       // * (Shift+8 too)
    {{"Waves: previous time the row had the value at the cursor", SDLK_HASH, false}, kWaveSamePrev},     // # (Shift+3 too)
    {{"Waves: add a signal\xE2\x80\xA6", SDLK_SLASH, false}, kWaveAdd},
    {{"Waves: set a marker at the cursor\xE2\x80\xA6", 0, false}, kWaveMark},      // m{a-z}
    {{"Waves: go to a marker\xE2\x80\xA6", 0, false}, kWaveGoMark},                // '{a-z}
    {{"Waves: choose a stretch of time from the cursor", SDLK_V, false}, kWaveRange},
    {{"Waves: zoom to the stretch chosen, or from the cursor to the last marker", SDLK_Z, false}, kWaveZoomRange},
    {{"Waves: the row's next radix", SDLK_R, false}, kWaveRadix},
    {{"Waves: the row as a plot, or as its values", SDLK_A, false}, kWavePlot},
    {{"Waves: open or close the bus or the group", SDLK_RETURN, false}, kWaveOpen},
    {{"Waves: choose rows", SDLK_V, true}, kWaveRows},
    {{"Waves: group the rows chosen", 0, false}, kWaveGroup},                     // gG
    {{"Waves: remove the row", 0, false}, kWaveRemove},                           // dd
    {{"Waves: undo the last change to the rows", SDLK_U, false}, kWaveUndo},
    {{"Waves: copy the signal's path", 0, false}, kWaveCopyPath},                 // yy
    {{"Waves: copy the value at the cursor", 0, false}, kWaveCopyValue},          // yv
    {{"Waves: go to the signal's declaration", 0, false}, kWaveSource},           // gd
    {{"Waves: the signal's drivers and loads in the source", 0, false}, kWaveDrivers},  // gD
    {{"Waves: name the row's values\xE2\x80\xA6", 0, false}, kWaveNames},
    {{"Waves: the row in fixed point\xE2\x80\xA6", 0, false}, kWaveFixed},
    {{"Waves: rename the group\xE2\x80\xA6", 0, false}, kWaveRename},
    {{"Waves: colour the rows\xE2\x80\xA6", SDLK_C, false}, kWaveColour},
    {{"Waves: keep this run to compare", 0, false}, kWaveKeep},
    {{"Waves: stop comparing", 0, false}, kWaveUnkeep},
    {{"Waves: next difference from the run kept", 0, false}, kWaveDiffNext},      // ]c
    {{"Waves: previous difference from the run kept", 0, false}, kWaveDiffPrev},  // [c
    {{"Waves: find the next time where\xE2\x80\xA6", SDLK_F, false}, kWaveFindNext},
    {{"Waves: find the previous time where\xE2\x80\xA6", SDLK_F, true}, kWaveFindPrev},
    {{"Waves: the next time where it holds again", SDLK_SEMICOLON, false}, kWaveFindAgain},
    {{"Waves: the previous time where it held", SDLK_COMMA, false}, kWaveFindBack},
    {{"Waves: next failed assertion", 0, false}, kWaveFailNext},      // ]a
    {{"Waves: previous failed assertion", 0, false}, kWaveFailPrev},  // [a
    {{"Waves: decode a protocol\xE2\x80\xA6", 0, false}, kWaveDecode},
    {{"Waves: spectrum of the row", 0, false}, kWaveSpectrum},
    {{"Waves: add a signal from an expression\xE2\x80\xA6", SDLK_E, false}, kWaveVirtual},
    {{"Waves: why the signal has its value at the cursor", SDLK_W, false}, kWaveWhy},
    {{"Waves: translate with a script\xE2\x80\xA6", 0, false}, kWaveTranslate},
    {{"Waves: compare with a model\xE2\x80\xA6", 0, false}, kWaveModel},
    {{"Waves: mark timing violations from a log\xE2\x80\xA6", 0, false}, kWaveTiming},
    {{"Waves: next timing violation", 0, false}, kWaveTimingNext},      // ]v
    {{"Waves: previous timing violation", 0, false}, kWaveTimingPrev},  // [v
    {{"Waves: run the tab's scripts and models again", 0, false}, kWaveLinesAgain},
    {{"Waves: narrow the names column", SDLK_LESS, false}, kWaveNarrow},   // < (Shift+, too)
    {{"Waves: widen the names column", SDLK_GREATER, false}, kWaveWiden},  // > (Shift+. too)
};

// One-pixel pictures of a colour, stretched for the cursor, markers, ticks and what is chosen.
u32 dot_of(Renderer& gpu, std::map<u32, u32>& dots, const float* rgb) {
    u8 px[4];
    for (int c = 0; c < 3; ++c) px[c] = static_cast<u8>(std::lround(std::clamp(rgb[c], 0.0f, 1.0f) * 255));
    px[3] = 255;
    const u32 key = static_cast<u32>(px[0]) << 16 | static_cast<u32>(px[1]) << 8 | px[2];
    auto it = dots.find(key);
    if (it == dots.end()) it = dots.emplace(key, gpu.image_add(px, 1, 1)).first;
    return it->second;
}

}  // namespace

std::span<const WaveTabs::Command> WaveTabs::commands() {
    static const std::vector<Command> all = [] {
        std::vector<Command> out;
        for (const WaveKey& k : kWaveKeys) out.push_back({k.cmd.title, k.cmd.key, k.cmd.shift});
        return out;
    }();
    return all;
}

// Why another machine's dump could not be had: said on the load's thread, read on the UI's.
class FetchError {
public:
    void set(const std::string& why) {
        std::lock_guard l(mu_);
        why_ = why;
    }
    std::string get() const {
        std::lock_guard l(mu_);
        return why_;
    }
    bool empty() const {
        std::lock_guard l(mu_);
        return why_.empty();
    }

private:
    mutable std::mutex mu_;
    std::string why_;
};

// A dump's tab.
struct WaveView {
    u64 doc = 0;
    std::string path, view_path, root;
    Renderer* gpu = nullptr;
    std::shared_ptr<Wave> wave = std::make_shared<Wave>();
    std::unique_ptr<WaveLoad> load;
    std::shared_ptr<FetchError> fetch_error = std::make_shared<FetchError>();  // (another machine's dump: why it could not be had)
    std::stop_source fetch_stop;
    std::string open_error;  // (it could not be opened at all)
    // How far it is read (as last seen: the load has the wave's lock now and then).
    struct Progress {
        bool header = false, done = false, settled = false, writing = false;
        u64 reached = 0, start = 0, end = 0, changes = 0, bytes = 0;
        std::string error;
        size_t notes = 0;
    } now;
    // Another machine's dump: its lanes not here yet (Wave::absent, as last
    // seen), shown as coming, and those on show asked for first.
    std::vector<u8> absent;
    std::vector<u32> asked;  // lanes wanted besides those on show (WaveTabs::want)
    // The file changing: which it is (here: its time stamp and its inode;
    // there: its time stamp, asked there), and that it has changed and is
    // to be looked at once the tab is on show.
    i64 stamp = 0;
    u64 dev = 0, ino = 0;
    bool changed = false;
    std::string heard_in;  // (the folder whose watch hears it as it is written)
    // Read again (a rerun): the new reading, put in place of this one once
    // it has its header (until then this one stays on show), or why it
    // could not be read (this one staying).
    struct Again {
        std::shared_ptr<Wave> wave;
        std::unique_ptr<WaveLoad> load;
        std::shared_ptr<FetchError> fetch_error = std::make_shared<FetchError>();
        std::stop_source fetch_stop;
        ~Again() {
            fetch_stop.request_stop();
            load.reset();
        }
    };
    std::unique_ptr<Again> again;
    std::string again_note;  // (what came of the last reading again, if it could not be put in place)
    u32 agains = 0;          // (times read again, for the tests)
    // The kept view: asked for, and come (found or not).
    bool view_come = false;
    std::string view_text;
    bool view_unread = false;  // (there is one that could not be read: left as it is)
    bool view_filed = true;    // (view_text is the file's, or rows that began as the file's: not only this tab's own, kept over a reading again)
    bool rows_kept = false;    // the rows are a kept view's, in the radixes it gives them
    bool started = false;  // the rows made (from the kept view, or the dump's scopes)
    u32 dropped = 0;       // (rows of the kept view the dump has no signal for)
    // The rows.
    std::vector<WaveItem> items;
    std::map<std::string, std::shared_ptr<const WaveEnum>> enums;  // by path
    std::set<std::string> source_named;  // (of those, the ones named from the design's source: not kept with the view)
    bool names_due = false;  // the design's names to be asked again (its index came after the dump), once the load lets go of the dump
    std::string find;                    // the expression last looked for (f)
    // Protocol decoders (wavedecode.hpp): each its line, kept with the view,
    // and what it added to this reading of the dump: a variable a row it
    // decoded, in a scope "decoded" (decoded again as a followed dump grows,
    // and when it is read again, on a thread of its own: Decoding); its rows
    // put at the end of the list the first time.
    struct Decoder {
        std::string text;
        const Wave* on = nullptr;  // (the reading its variables are in: null, none yet)
        u64 upto = ~0ull;          // (how far that reading was read when it was decoded)
        size_t here = 0;           // (and how many of its lanes were not here: another machine's come as they are wanted)
        size_t lanes = 0;          // (and how many it had: one that failed may be of a row made since)
        u64 asked = 0;             // (the question under way, Decoding::Job's number: 0, none)
        u64 made = 0;              // (a line's: WaveView::made as it was asked)
        std::shared_ptr<const RegSpace> regs;  // (the registers it named)
        bool names_registers() const { return !text.starts_with(kVirtual) && !line && text.find(" regs=") != std::string::npos; }
        // (A line a script, a model or a log answers, waveline.hpp: made by
        // lines_run, not by decode.)
        std::shared_ptr<WaveLineRun> line;
        u64 stamp = 0;                     // what it names, as last asked
        u64 kept = 0;                      // (and the run kept it was asked of: kept_gen)
        std::shared_ptr<WaveLineJob> job;  // the question under way (stopped as this is let go of)
        std::string failed;                // (why it had no answer)
        bool ready = false;                // its rows to be made (again)
        bool fresh = false;                // just typed: its row chosen, and what it came to said
        std::vector<u32> vars;
        bool rows = false;         // (its rows in the list)
        std::string error;
    };
    std::vector<Decoder> decoders;
    // The decoding thread: one decoder at a time run over the dump, its lock
    // held shared, and what it gave handed back for sync to put in the dump.
    // Run again as the dump grows, it waits first, in proportion to how long
    // the last run took. Let go of, it stops part way.
    struct Decoding {
        struct Job {
            u64 number = 0;
            std::shared_ptr<Wave> wave;
            std::string text;
            std::shared_ptr<const RegSpace> regs;
            size_t here = 0, lanes = 0;
            int wait_ms = 0;
        };
        struct Done {
            Job job;
            u64 upto = 0;  // (how far the dump was read)
            std::vector<WaveDecoded> got;
            std::string why;
        };
        std::mutex mu;
        std::condition_variable_any cv;
        std::optional<Job> job;
        std::optional<Done> done;
        bool working = false, waiting = false;
        int took_ms = 0;      // (the last run)
        std::jthread thread;  // (last: it stops first)
    };
    std::unique_ptr<Decoding> decoding;
    u64 decode_asked = 0, made = 0;  // (the questions asked of it, and the answers put in the dump)
    std::string decoded;  // (what the last decoding said, for the tests)
    std::vector<WaveRow> rows;
    // The scales of rows drawn as plots: each lane's (in each format) lowest
    // and highest, of the changes read so far.
    struct PlotRange {
        u64 upto = 0;
        bool any = false;
        double lo = 0, hi = 0;
    };
    std::map<u64, PlotRange> plots;
    u64 plots_gen = 0;
    // Their pyramids (by lane, sign and point: waveanalog.hpp), for a
    // column's lowest and highest over any number of changes.
    std::map<u64, std::shared_ptr<const WaveRange>> pyramids;
    // A run kept to compare this one with (this dump's before it was read
    // again, or another tab's), its marker a (lined up with this one's),
    // and each signal's counterpart in it and whether the two differ: worked
    // out on a thread of its own (Comparing) once both runs are read (or
    // read as far as a followed one has come), over the stretch both reach.
    std::shared_ptr<Wave> kept;
    std::string kept_name;
    u64 kept_a = 0;
    bool kept_has_a = false;
    u64 kept_gen = 1;  // (another number each time it is another run, or none)
    struct Counterpart {
        i64 var = -1;
        bool found = false;  // (var looked for)
        u64 key = 0;         // (the runs, lanes, offset and bit `differ` is of; 0: not known)
        u64 asked = 0;       // (the same, asked of the thread)
        bool differ = false;
    };
    std::map<std::pair<u32, i32>, Counterpart> counterparts;  // (by variable and bit)
    // The thread: the signals asked for, and what came of each, by key.
    struct Comparing {
        struct Job {
            std::pair<u32, i32> sig;
            u64 key = 0;
            std::shared_ptr<Wave> a, b;
            u32 la = 0, lb = 0;
            i64 offset = 0;
            WaveFormat f;
            u64 lo = 0, hi = 0;
        };
        struct Done {
            std::pair<u32, i32> sig;
            u64 key = 0;
            bool differ = false;
        };
        std::mutex mu;
        std::condition_variable_any cv;
        std::deque<Job> jobs;
        std::vector<Done> done;
        bool working = false;
        std::jthread thread;  // (last: it stops first)
    };
    std::unique_ptr<Comparing> comparing;
    std::shared_ptr<const WaveLooks> looks;  // (as last laid out: what its picture is saved with)
    std::deque<std::vector<WaveItem>> undo;
    u32 sel = 0, top = 0;
    WheelRows wheel;
    i64 vrow = -1;  // V: rows chosen, from this one to sel
    // Time: the cursor, markers, a stretch being chosen (v), and the view:
    // the time at the traces' left edge and a device pixel's.
    u64 ran_to = 0;  // (where the run writing it has stopped: a simulator writes a time's changes only once it is over)
    u64 cursor = 0;
    u64 marks[26] = {};
    u32 marked = 0;
    int last_mark = -1;
    bool ranging = false;
    u64 range_from = 0;
    bool fit = true;  // the whole run (and following it, as it is read)
    double left = 0, tpp = 1;
    double want_from = 0, want_to = 0;  // (the kept view's stretch, set once the traces' width is known)
    char pending = 0;  // m ' d g y: a key waiting for its second
    bool to_trigger = false;  // (an ILA capture's cursor: to its first trigger, once it is read)
    bool to_end = false;      // (a counterexample's: to its end, the step that failed, once it is read)
    std::function<WaveFirst(const Wave&)> first;  // (its rows and cursor, once it is read: first_rows)
    bool touched = false;  // changed by hand: kept from then on
    // Assertions' failures (appsv.cpp: a run's output read): each a time as
    // the output wrote it and the assertion's name, drawn as lines in the
    // errors' colour, named on the ruler's second row.
    std::vector<std::pair<TextPlace, std::string>> flags;
    u32 fail_row = 0;  // (1: they have a row of their own under the ruler, as laid out)
    std::string written;   // the view as last kept
    u64 kept_key = 0;      // (what it was made from then: keep_view)
    u64 gen = 1;           // counts up with every change to what is shown
    // As laid out: the tab, its cells, and where the traces and rows are.
    int x = 0, y = 0, w = 0, h = 0, pad_x = 0, pad_y = 0;
    int tx0 = 0, tx1 = 0, ty0 = 0, ty1 = 0, ry0 = 0;  // traces [tx0, tx1), rows from ty0 to ty1, the ruler from ry0
    u32 cols = 0, lane_rows = 0, name_cols = 0, value_cols = 0, trace_col = 0;
    // The names column: as wide as chosen (< > or its line dragged, kept
    // with the view; 0: none chosen), else as its longest name wants, once
    // the rows are made (no narrower than a fifth of the tab).
    u32 names_want = 0, names_fit = 0;
    int names_x = 0, names_cw = 1;  // (as laid out: where the column starts, in pixels, and a cell's width)
    TextBox box;
    u64 key = 0;
    // Dragging: the cursor across the traces, or a stretch on the ruler.
    int drag = 0;  // 1 the cursor, 2 the ruler
    u64 drag_from = 0;
    // The tiles: by key (rows, zoom, place, looks).
    struct Tile {
        u64 rows_key = 0;
        double tpp = 1, ta = 0, tb = 0;  // its zoom, and the times at its left and right edges
        i64 k = 0;
        u64 t1 = 0, upto = ~0ull;
        bool again = false;  // (painted again as more is read, though read past its end: wave_paint_tile)
        u32 image = 0;
        int w = 0, h = 0;
        u64 used = 0;
    };
    std::unordered_map<u64, Tile> tiles;
    size_t tile_bytes = 0;
    u32 device_gen = 0;  // (the renderer's device its tiles are on)
    u64 frames = 0;
    // For the tests: tiles painted, and in the last frame drawn sharp, stretched, still to come.
    u64 painted = 0, paint_ns = 0;
    u32 sharp = 0, stretched = 0, missing = 0;
    WaveTileStats last_stats;

    void drop(Tile& t) {
        if (t.image && gpu) gpu->image_drop(t.image);
        tile_bytes -= std::min<size_t>(tile_bytes, static_cast<size_t>(t.w) * static_cast<size_t>(t.h) * 4);
        t.image = 0;
    }
    ~WaveView() {
        comparing.reset();  // (its thread stopped, and waited for)
        for (auto& [k, t] : tiles) drop(t);
        fetch_stop.request_stop();
        again.reset();
        load.reset();  // (stops the reading and waits for it)
    }
    int trace_w() const { return std::max(1, tx1 - tx0); }
    double span_start() const { return static_cast<double>(now.start); }
    double span_end() const { return static_cast<double>(std::max(now.end, now.start + 1)); }
    double x_of(double t) const { return tx0 + (t - left) / tpp; }
    u64 time_at(double px) const { return static_cast<u64>(std::max(0.0, std::round(left + (px - tx0) * tpp))); }
    void fit_now() {
        left = span_start();
        tpp = std::max(kMostZoom, (span_end() - span_start()) / trace_w());
    }
    void clamp() {
        tpp = std::clamp(tpp, kMostZoom, std::max(kMostZoom, (span_end() - span_start()) * 4 / trace_w()));
        const double view = trace_w() * tpp;
        left = std::clamp(left, std::min(span_start(), span_end() - view), std::max(span_start(), span_end() - view / 2));
        left = std::max(0.0, left);
    }
    // Zoomed by `by` (above 1: in) about time t's place on the screen.
    void zoom(double by, double about) {
        const double px = (about - left) / tpp;
        tpp /= by;
        fit = false;
        clamp();
        left = about - px * tpp;
        clamp();
        ++gen;
    }
    void show_time(u64 t) {  // the view moved (by a screen's half) if t is not on it
        const double view = trace_w() * tpp;
        if (static_cast<double>(t) < left || static_cast<double>(t) > left + view) {
            left = static_cast<double>(t) - view / 2;
            fit = false;
            clamp();
        }
    }
    void zoom_to(double a, double b) {
        if (b <= a) return;
        const double margin = (b - a) * 0.05;
        tpp = (b - a + 2 * margin) / trace_w();
        left = a - margin;
        fit = false;
        clamp();
        ++gen;
    }
    void remember() {
        undo.push_back(items);
        if (undo.size() > kUndo) undo.pop_front();
    }
    void show_sel(u32 room) {
        if (rows.empty()) return void(sel = top = 0);
        sel = std::min<u32>(sel, static_cast<u32>(rows.size()) - 1);
        if (sel < top) top = sel;
        if (room && sel >= top + room) top = sel - room + 1;
    }
};

struct WaveTabs::Impl {
    Host& host;
    Renderer& gpu;
    std::string copied;  // what y copied last (the tests')
    std::unique_ptr<WavePainter> painter;
    std::shared_ptr<const WaveLooks> looks;
    std::map<u32, u32> dots;
    u32 device_gen = 0;  // (the renderer's device the dots are on)
    // The rows' colours as the theme has them (as of theme_gen), and the
    // tabs' palette: the theme's, with them in place of its first inks.
    u64 theme_gen = ~0ull;
    float colours[kWaveColours + 1][4] = {};
    float palette[32][4] = {};
    // The views kept beside the projects: read and written on a thread of
    // their own (another machine's over its connection); and the time
    // stamps of dumps on another machine, asked there.
    struct Op {
        u64 doc = 0;
        std::string path, text;
        bool write = false, stamp = false;
        std::string before = {};  // (read where there is none at `path`: a view as older blits kept it)
    };
    struct Read {
        u64 doc = 0;
        std::string text;
        bool stamp = false;
        i64 when = 0;
        std::string unread;  // (why a view that is there could not be read)
    };
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<Op> ops;
    std::vector<Read> reads;
    bool io_busy = false;
    std::jthread io;  // (last: it stops first)

    Impl(Host& h, Renderer& g) : host(h), gpu(g) {
        io = jthread_start([this](std::stop_token st) { run(st); });
    }
    ~Impl() {
        io.request_stop();
        cv.notify_all();
        if (io.joinable()) io.join();
    }
    void post(Op op) {
        {
            std::lock_guard l(mu);
            if (op.write) std::erase_if(ops, [&](const Op& o) { return o.write && o.path == op.path; });  // (only the newest of a view is written)
            ops.push_back(std::move(op));
        }
        cv.notify_all();
    }
    void run(std::stop_token st) {
        for (;;) {
            Op op;
            {
                std::unique_lock l(mu);
                // (Asked to stop, it still writes what it was given.)
                cv.wait(l, st, [&] { return !ops.empty(); });
                if (ops.empty()) return;
                op = std::move(ops.front());
                ops.pop_front();
                io_busy = true;
            }
            Read r;
            r.doc = op.doc;
            r.stamp = op.stamp;
            if (op.write) {
                std::string err;
                // (The view's state, kept as it changes for the next time the dump is opened: a failure
                // loses only that.)
                if (fs_mkdirs(parent_of(op.path), &err)) (void)fs_write(op.path, op.text, &err);
            } else if (op.stamp) {
                r.when = fs_remote_stamp(op.path);
            } else {
                std::string why;
                if (!fs_read_whole(op.path, &r.text, &why, kMostView, st)) {
                    if (!why.starts_with("there is no such file")) r.unread = why;
                    else if (!op.before.empty()) (void)fs_read_whole(op.before, &r.text, &why, kMostView, st);
                }
            }
            {
                std::lock_guard l(mu);
                io_busy = false;
                if (!op.write) reads.push_back(std::move(r));
            }
            if (!op.write) wake();
        }
    }

    void again(WaveView& v, bool whole);
    void keep_view(WaveView& v);  // (its view written, if changed by hand since)
    void layout(WaveView& v, int x, int y, int w, int h, FrameDesc& fd, std::vector<WaveTileJob>& want, std::vector<WaveTileJob>& later);
    void act(WaveView& v, int act);
    void add(WaveView& v, u32 var);
    void add_chosen(WaveView& v, u32 vars, const std::vector<std::pair<u32, bool>>& scopes, const std::vector<int>& chosen);
    void mark(WaveView& v, char letter, bool go);
    void difference(WaveView& v, bool back);
    std::string format(WaveView& v, bool names, const std::string& text);  // (why it will not do)
    void colour(WaveView& v, u8 colour);
    void choose_line(WaveView& v, const WaveLine& like, i64 var, const WaveFormat& f);
    void type_line(WaveView& v, const WaveLine& like, const std::string& what, i64 var, const WaveFormat& f);
};

WaveTabs::WaveTabs(Host& host, Renderer& gpu) : impl_(std::make_unique<Impl>(host, gpu)) {}
WaveTabs::~WaveTabs() = default;

namespace {

// The path's last four characters, in lower case: ".vcd".
std::string ext4(std::string_view path) {
    std::string ext(path.substr(path.size() < 4 ? 0 : path.size() - 4));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

}  // namespace

bool WaveTabs::is_csv_path(std::string_view path) { return ext4(path) == ".csv"; }

namespace {

// A VCD packed by gzip (.vcd.gz), as archived runs are.
bool is_vcd_gz(std::string_view path) {
    if (path.size() < 7) return false;
    std::string tail(path.substr(path.size() - 7));
    for (char& c : tail) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return tail == ".vcd.gz";
}

bool is_sr(std::string_view path) {
    const std::string ext = ext4(path);
    return ext.size() == 4 && ext.substr(1) == ".sr";
}

// A local CSV's first line: a Saleae export's?
bool saleae_file(std::string_view path) {
    char head[256];
    FILE* f = std::fopen(std::string(path).c_str(), "rb");
    if (!f) return false;
    const size_t n = std::fread(head, 1, sizeof head, f);
    std::fclose(f);
    return is_saleae_csv(std::string_view(head, n));
}

}  // namespace

bool WaveTabs::is_wave_path(std::string_view path) {
    const std::string ext = ext4(path);
    if (is_sr(path)) return true;  // (sigrok's session: a logic analyser's capture, wavecapture.hpp)
    if (is_vcd_gz(path) || ext == ".ghw") return true;  // (a gzipped VCD, an archived run's; GHDL's GHW, opened to say what to do instead)
    // (Questa's WLF, read through its wlf2vcd; Vivado's WDB, which nothing
    // outside Vivado reads, opened to say so and what to do instead.)
    if (ext == ".vcd" || ext == ".fst" || ext == ".wlf" || ext == ".wdb") return true;
    // An ILA capture's CSV, by its first line. (Another machine's opens as
    // text, and the worker reading it asks for its first bytes first: a
    // capture's wave tab then takes the text's place, appremote.cpp.)
    if (ext != ".csv" || is_remote(path)) return false;
    if (saleae_file(path)) return true;  // (a Saleae Logic export)
    char head[kDumpHead];
    FILE* f = std::fopen(std::string(path).c_str(), "rb");
    if (!f) return false;
    const size_t n = std::fread(head, 1, sizeof head, f);
    std::fclose(f);
    return dump_kind(std::string_view(head, n)) == DumpKind::kIlaCsv;
}

namespace {

// Another machine's dump: read there by blit's agent, and its lanes
// fetched here (in parts of about 1 MB, other traffic between them, its
// progress on the bottom row, where a click stops it); from an agent too
// old to read it, the dump itself. Up to fetch_most bytes of either cross,
// and the dump takes no more than `most` bytes of memory, as one here does.
WaveLoad::Fetch remote_dump(const std::string& path, u64 most, u64 fetch_most, std::stop_token clicked, std::shared_ptr<FetchError> said) {
    return [path, most, fetch_most, clicked, said](std::stop_token stop, std::string* bytes, std::string* why) {
        std::stop_source either;  // (the load's end, or a click on the bottom row)
        const auto end = [&] { either.request_stop(); };  // (one type for both: deduced apart, two lambdas differ)
        const std::stop_callback a(stop, end), b(clicked, end);
        const std::string too_big = "waves larger than " + std::to_string(fetch_most >> 20) + " MB on another machine are not shown (wave.remote_fetch_mb)";
        const int there = fs_remote_wave(path, most, fetch_most, bytes, why, either.get_token());
        if (there == 0) return true;
        if (there == 3) return said->set(*why = too_big), false;
        if (there == 2) return said->set(*why), false;
        std::string err;
        if (fs_read_range(path, 0, ~0ull, fetch_most, bytes, &err, either.get_token())) return true;
        *why = err.starts_with("the file is too big") ? too_big : err;
        said->set(*why);
        return false;
    };
}

// Another machine's dump, from an agent of level 12: read there and kept
// open, its header here first and then the lanes as they are wanted (those
// on show first: WaveLoad::want), followed there as it grows; from an older
// agent, all of it at once, as remote_dump has it.
WaveSource remote_source(const std::string& path, u64 most, u64 fetch_most, std::stop_token clicked, std::shared_ptr<FetchError> said) {
    struct Open {
        std::shared_ptr<Remote> r;
        u32 wave = 0;
        bool open = false;
    };
    auto o = std::make_shared<Open>();
    WaveSource s;
    s.open = [o, path, most, fetch_most, clicked, said](std::stop_token stop, std::string* bytes, bool* whole, std::string* why) {
        std::string there;
        for (int waited = 0; !o->r && waited < 30000 && !stop.stop_requested(); waited += 200) o->r = remote_for(path, &there, 200);
        if (!o->r) return said->set(*why = remote_error(path)), false;
        const int got = o->r->wave_open(there, most, &o->wave, bytes, why);
        if (got == 0) return o->open = true;
        if (got == 2) return said->set(*why), false;
        *whole = true;
        return remote_dump(path, most, fetch_most, clicked, said)(stop, bytes, why);
    };
    s.lanes = [o](std::stop_token, const std::vector<std::pair<u32, u64>>& ask, std::string* bytes, std::string* why) -> int {
        return o->r->wave_lanes(o->wave, ask, 1u << 20, bytes, why);
    };
    s.close = [o] {
        if (o->open) o->r->wave_close(o->wave);
    };
    return s;
}

std::string scratch_dir() {
    const std::string base = cache_dir();
    const std::string dir = (base.empty() ? private_tmp() : base) + "/waves";
    std::string made;
    (void)fs_mkdirs(dir, &made);  // (what is made in it says if this failed)
    return dir;
}

bool is_fst(const std::string& path) { return path.size() >= 4 && (path.ends_with(".fst") || path.ends_with(".FST")); }

// Questa's WLF: made a VCD by Questa's own wlf2vcd where the file is (here,
// or on its machine, through the agent), in a scratch file there, which is
// then read as a VCD is (up to fetch_most bytes) and removed. No wlf2vcd
// there (no Questa on the PATH): said, with what to do instead.
WaveLoad::Fetch wlf_dump(const std::string& path, u64 fetch_most) {
    return [path, fetch_most](std::stop_token stop, std::string* bytes, std::string* why) {
        static std::atomic<u32> seq{0};
        std::string host, there;
        const bool remote = split_remote(path, &host, &there);
        const std::string file = remote ? there : path;
        const std::string dir = path.substr(0, path.find_last_of('/') + 1);
        const std::string name = "blit-wlf-" + std::to_string(::getpid()) + "-" + std::to_string(seq++) + ".vcd";
        // (There: in a folder of its own that mktemp makes, not a name in a
        // /tmp of everyone's, which another account could put a file at first.)
        std::string out = remote ? std::string() : scratch_dir() + "/" + name, said;
        const std::string to = remote ? "\"$d\"/" + name : sh_word(out);
        // (The folder said before the conversion starts: a stop ends it, and there is still something to remove.)
        const bool made = fs_run(dir, "command -v wlf2vcd >/dev/null || { echo 'no wlf2vcd'; exit 3; }; " +
                                          std::string(remote ? "d=$(mktemp -d) || exit 4; echo \"@@blit-out $d\"; " : "") + "wlf2vcd " + sh_word(file) + " -o " + to + " 2>&1",
                                 &said, 600'000, stop);
        std::string folder;  // (there)
        if (const size_t at = said.find("@@blit-out "); remote && at != std::string::npos) {
            const size_t end = std::min(said.find('\n', at), said.size());
            folder = said.substr(at + 11, end - at - 11);
            while (!folder.empty() && folder.back() == '\r') folder.pop_back();
            said.erase(at, end + 1 - at);
            if (!folder.empty()) out = folder + "/" + name;
        }
        // (Another machine's on a thread of its own: the tab is being closed, and its machine may not answer.)
        const auto gone = [&] {
            if (!remote) std::remove(out.c_str());
            else if (!folder.empty()) thread_start([dir, folder] {
                std::string ignored;
                fs_run(dir, "rm -rf " + sh_word(folder), &ignored);
            }).detach();
        };
        if (stop.stop_requested()) return gone(), false;
        if (!made || out.empty()) {
            *why = said.find("no wlf2vcd") != std::string::npos
                       ? "a WLF is Questa's own format, read through Questa's wlf2vcd, which is not on the PATH " + std::string(remote ? "there" : "here") +
                             " (or write a VCD: vcd file waves.vcd; vcd add -r /*)"
                       : "wlf2vcd could not make it a VCD: " + said.substr(0, said.find('\n'));
            return gone(), false;
        }
        std::string err;
        const bool read = fs_read_range(remote ? path.substr(0, path.size() - there.size()) + out : out, 0, ~0ull, fetch_most, bytes, &err, stop);
        gone();
        if (!read) *why = err.starts_with("the file is too big") ? "its VCD is larger than " + std::to_string(fetch_most >> 20) + " MB (wave.remote_fetch_mb)" : err;
        return read;
    };
}

bool ext_is(const std::string& path, std::string_view ext) { return ext4(path) == ext; }

// A gzipped VCD, here or there: its bytes fetched (up to fetch_most) and
// unpacked (up to `most`, the dump's own budget's worth) on the load's
// thread, then read as a VCD is.
WaveLoad::Fetch gz_dump(const std::string& path, u64 most, u64 fetch_most) {
    return [path, most, fetch_most](std::stop_token stop, std::string* bytes, std::string* why) {
        std::string packed, err;
        if (!fs_read_range(path, 0, ~0ull, fetch_most, &packed, &err, stop)) {
            *why = err.starts_with("the file is too big") ? "gzipped dumps larger than " + std::to_string(fetch_most >> 20) + " MB are not shown" : err;
            return false;
        }
        bytes->clear();
        const Unpacked u = inflate_to(packed, Packed::kGzip, most ? most : ~u64{0}, bytes, stop);  // (cut short: what came is read)
        if (u == Unpacked::kLarge) return *why = "its VCD, unpacked, needs more memory than timeline.max_mb allows", false;
        if (u == Unpacked::kDamaged) return *why = "not a gzipped file, or a damaged one", false;
        return true;
    };
}

// A logic analyser's capture (sigrok's .sr, a Saleae export), here or
// there: its bytes fetched (up to fetch_most) and made a VCD
// (wavecapture.hpp), which is then read as one is.
WaveLoad::Fetch capture_dump(const std::string& path, u64 fetch_most, bool sr) {
    return [path, fetch_most, sr](std::stop_token stop, std::string* bytes, std::string* why) {
        std::string raw, err;
        if (!fs_read_range(path, 0, ~0ull, fetch_most, &raw, &err, stop)) {
            *why = err.starts_with("the file is too big") ? "captures larger than " + std::to_string(fetch_most >> 20) + " MB are not shown" : err;
            return false;
        }
        std::string no;
        const bool ok = sr ? sigrok_to_vcd(std::move(raw), bytes, &no) : saleae_to_vcd(raw, bytes, &no);
        if (!ok) *why = (sr ? "not a sigrok session: " : "not a Saleae export: ") + no;
        return ok;
    };
}

// The reading of a dump into `into`: another machine's read there and its
// lanes fetched (or, from an older agent, the dump itself), an FST here by its path (libfst
// reads it so), a VCD here from the file, followed as it is written while
// the tab is open (`follow`). Null, and why, if it cannot be opened.
std::unique_ptr<WaveLoad> load_of(const std::string& full, const std::shared_ptr<Wave>& into, u64 most, u64 fetch_most, std::stop_token fetch_stop,
                                  std::shared_ptr<FetchError> fetch_error, WaveLoad::Follow follow, std::string* why) {
    if (ext_is(full, ".wdb")) {
        *why = "a WDB is Vivado's own format, which nothing outside Vivado reads: have xsim write a VCD (open_vcd waves.vcd; log_vcd /*), as blit's own xsim runs do";
        return nullptr;
    }
    if (ext_is(full, ".ghw")) {
        *why = "a GHW is GHDL's own format, which blit does not read: have GHDL write an FST (ghdl -r TB --fst=waves.fst), which keeps std_logic's nine values, or a VCD";
        return nullptr;
    }
    if (is_vcd_gz(full)) return std::make_unique<WaveLoad>(into, gz_dump(full, most, std::max(fetch_most, most)), scratch_dir(), most, wake);
    if (ext_is(full, ".wlf")) return std::make_unique<WaveLoad>(into, wlf_dump(full, std::max(fetch_most, most)), scratch_dir(), most, wake);
    if (is_sr(full)) return std::make_unique<WaveLoad>(into, capture_dump(full, std::max(fetch_most, most), true), scratch_dir(), most, wake);
    if (ext_is(full, ".csv") && !is_remote(full) && saleae_file(full)) return std::make_unique<WaveLoad>(into, capture_dump(full, std::max(fetch_most, most), false), scratch_dir(), most, wake);
    if (is_remote(full)) return std::make_unique<WaveLoad>(into, remote_source(full, most, fetch_most, fetch_stop, std::move(fetch_error)), scratch_dir(), most, fetch_most, wake);
    if (is_fst(full)) {
        if (fs_kind(full) == 1) return std::make_unique<WaveLoad>(into, full, most, wake);
        *why = fs_kind(full) == 0 ? "No such file or directory" : "not a file";
        return nullptr;
    }
    WaveLoad::ReadAt read_at;
    u64 size = 0;
    if (!WaveLoad::local_file(full, &read_at, &size, why)) return nullptr;
    // (An empty one is a simulation's that has not written its header yet: waited for too.)
    if (size == 0 && follow == WaveLoad::Follow::kAfterHeader) follow = WaveLoad::Follow::kAlways;
    return std::make_unique<WaveLoad>(into, std::move(read_at), size, most, wake, follow);
}

// Which file a path is here now (its time stamp, device and inode); false if there is none.
bool file_id(const std::string& path, i64* stamp, u64* dev, u64* ino) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return false;
    *stamp = mtime_ns(st);
    *dev = static_cast<u64>(st.st_dev), *ino = static_cast<u64>(st.st_ino);
    return true;
}

}  // namespace

std::shared_ptr<WaveView> WaveTabs::open(const std::string& full, u64 doc, const std::string& root) {
    auto v = std::make_shared<WaveView>();
    v->doc = doc;
    v->path = full;
    v->gpu = &impl_->gpu;
    v->view_path = wave_view_path(root, full);
    v->root = root;
    impl_->post({doc, v->view_path, {}, false, false, wave_view_path_before(root, full)});
    // (Which file it is, to know when it changes: here, from the file; there, asked there.)
    if (is_remote(full)) impl_->post({doc, full, {}, false, true});
    else file_id(full, &v->stamp, &v->dev, &v->ino);
    const Settings s = impl_->host.settings();
    v->load = load_of(full, v->wave, s.most, s.remote_most, v->fetch_stop.get_token(), v->fetch_error, WaveLoad::Follow::kAfterHeader, &v->open_error);
    return v;
}

const std::string& WaveTabs::path(const WaveView& v) { return v.path; }
WaveLinePlace WaveTabs::place(const WaveView& v) { return {v.root, v.path}; }

// The assertions' failures in the dump's time, in order (those whose time
// it can say).
static std::vector<std::pair<u64, std::string>> fail_times(const WaveView& v) {
    std::vector<std::pair<u64, std::string>> out;
    if (!v.wave) return out;
    for (const auto& [tp, name] : v.flags)
        if (u64 t = 0; v.wave->time_of(tp.digits, tp.frac, tp.unit, tp.mult, tp.exp, &t)) out.emplace_back(t, name);
    std::ranges::stable_sort(out, {}, &std::pair<u64, std::string>::first);
    return out;
}

void WaveTabs::changed(WaveView& v) {
    v.changed = true;
    ++v.gen;
}

namespace {
void names_now(WaveView& v, WaveTabs::Host& host);
}

// (Not lost while the load has the dump, a piece at a time: kept due, and
// asked at the next sync or layout that finds it free. Before the rows are
// made, start asks the design itself.)
void WaveTabs::names_again(WaveView& v) {
    if (!v.wave) return;
    v.names_due = true;
    names_now(v, impl_->host);
}

namespace {

// How far the dump is read, as the load has it now; false if the load has
// the lock (a moment: it is taken again at its next news).
bool peek(WaveView& v) {
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    const Wave& w = *v.wave;
    WaveView::Progress& p = v.now;
    const WaveView::Progress was = p;
    p.header = w.header, p.done = w.done, p.settled = w.settled, p.writing = w.writing, p.reached = w.reached, p.start = w.start, p.end = w.changes ? std::max(w.end, v.ran_to) : w.end, p.changes = w.changes;
    p.error = w.error, p.notes = w.notes.size();
    p.bytes = v.load ? v.load->read() : 0;
    if (w.absent.size() != v.absent.size() || (!w.absent.empty() && p.bytes != was.bytes)) v.absent = w.absent;
    if (p.header != was.header || p.done != was.done || p.settled != was.settled || p.reached != was.reached || p.end != was.end || p.error != was.error ||
        p.bytes != was.bytes)
        ++v.gen;
    return true;
}

// Names for values from the design's source (a signal of an enum type,
// a state machine's localparams), where none were given by hand: its
// rows in them, unless the kept view has them in another radix. (Asked
// again when the design's index comes later: another machine's is read
// on a worker, and was not there yet when the dump was.)
bool source_name(WaveView& v, const Wave& w, WaveTabs::Host& host, bool kept) {
    bool any = false;
    for (auto& [path, e] : host.source_names(w))
        if (v.enums.try_emplace(path, e).second) v.source_named.insert(path);
    if (!v.source_named.empty()) {
        auto give = [&](WaveSignal& s) {
            if (s.fmt.names || s.var >= w.vars.size()) return;
            const auto it = v.enums.find(w.path(s.var));
            if (it == v.enums.end() || !v.source_named.contains(it->first)) return;
            s.fmt.names = it->second;
            if (!kept) s.fmt.radix = WaveRadix::kEnum;
            any = true;
        };
        for (WaveItem& it : v.items) {
            if (!it.group) give(it.sig);
            for (WaveSignal& m : it.members) give(m);
        }
    }
    return any;
}

// The design's names asked again (WaveTabs::names_again), where they are
// due, the rows made and the load not holding the dump.
void names_now(WaveView& v, WaveTabs::Host& host) {
    if (!v.names_due || !v.started) return;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return;
    v.names_due = false;
    if (!source_name(v, *v.wave, host, v.rows_kept)) return;
    v.rows = wave_rows(v.items, *v.wave);
    ++v.gen;
}

// The rows made, once the dump's header and the kept view (if there is one) are here.
void start(WaveView& v, WaveTabs::Host& host) {
    // (Not a dump that could not be had: the reader, given nothing, says it
    // has read a header of nothing; nor an FST not yet closed, whose rows
    // come once it has been.)
    if (v.started || !v.now.header || !v.view_come || !v.open_error.empty() || !v.fetch_error->empty() || v.now.writing) return;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return;
    const Wave& w = *v.wave;
    if (w.done && w.vars.empty() && !w.error.empty()) return;  // (nothing in it to show: the bottom row says why)
    WaveSaved saved;
    const bool kept = !v.view_text.empty() && wave_view_parse(w, v.view_text, &saved, &v.dropped) && (!saved.items.empty() || v.dropped == 0);
    v.rows_kept = kept && v.view_filed;
    if (kept) {
        v.items = std::move(saved.items);
        v.enums = std::move(saved.enums);
        std::copy(std::begin(saved.marks), std::end(saved.marks), v.marks);
        v.marked = saved.marked;
        if (saved.has_cursor) v.cursor = saved.cursor;
        v.names_want = saved.names;
        if (saved.to > saved.from) v.want_from = saved.from, v.want_to = saved.to, v.fit = false;
        v.decoders.clear();
        for (std::string& d : saved.decoders) {
            WaveView::Decoder dec;
            dec.text = std::move(d);
            if (wave_line_is(dec.text)) dec.line = std::make_shared<WaveLineRun>(dec.text);
            v.decoders.push_back(std::move(dec));
        }
        v.written = v.view_text;
    } else {
        v.items = wave_default_items(w);
        v.cursor = w.start;
        v.to_trigger = true;
    }
    if (w.version == "blit plot") {
        // (A device's numbers (streamplot.hpp), written again with a name
        // new since: its row added, a plot as the others are.)
        std::vector<u8> shown(w.vars.size(), 0);
        for (const WaveItem& it : v.items) {
            if (!it.group && it.sig.var < shown.size()) shown[it.sig.var] = 1;
            for (const WaveSignal& m : it.members)
                if (m.var < shown.size()) shown[m.var] = 1;
        }
        for (WaveItem& d : wave_default_items(w)) {
            WaveItem* into = nullptr;
            for (WaveItem& it : v.items)
                if (it.group && it.name == d.name) into = &it;
            if (!d.group) d.members.push_back(d.sig);  // (one scope's: its signals alone)
            for (const WaveSignal& m : d.members) {
                if (m.var >= shown.size() || shown[m.var]) continue;
                if (into) into->members.push_back(m);
                else {
                    WaveItem one;
                    one.sig = m;
                    v.items.push_back(std::move(one));
                }
            }
        }
    }
    v.source_named.clear();
    // (The dump's own names first, an FST's enum tables: then the design's,
    // for the rest, by source_name.)
    std::vector<std::shared_ptr<const WaveEnum>> tables(w.names.size());
    for (u32 var = 0; var < w.vars.size(); ++var)
        if (const u32 t = w.vars[var].names; t && t <= w.names.size()) {
            if (!tables[t - 1]) {
                auto e = std::make_shared<WaveEnum>();
                e->names = w.names[t - 1];
                tables[t - 1] = std::move(e);
            }
            if (v.enums.try_emplace(w.path(var), tables[t - 1]).second) v.source_named.insert(w.path(var));
        }
    source_name(v, w, host, kept);
    v.rows = wave_rows(v.items, w);
    v.started = true;
    ++v.gen;
}

// The rows and the cursor the dump's opener finds in it (first_rows), once
// it is read, and not in a reading that another is to take the place of.
void to_first(WaveView& v) {
    if (!v.first || !v.started || v.changed || v.again || !(v.now.done || v.now.settled)) return;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return;
    const Wave& w = *v.wave;
    const WaveFirst f = std::exchange(v.first, nullptr)(w);
    v.to_end = v.to_trigger = false;
    v.cursor = f.at;
    v.touched = true;
    ++v.gen;
    if (f.vars.empty()) return;
    v.remember();
    std::set<u32> decoded;  // (a decoder's rows stay: they are its)
    for (const WaveView::Decoder& d : v.decoders)
        if (d.on == v.wave.get()) decoded.insert(d.vars.begin(), d.vars.end());
    std::erase_if(v.items, [&](const WaveItem& it) { return it.group || !decoded.contains(it.sig.var); });
    std::vector<WaveItem> items;
    for (const u32 var : f.vars) {
        if (var >= w.vars.size()) continue;
        WaveItem it;
        it.sig.var = var;
        it.sig.fmt.radix = wave_radix_default(w.vars[var]);
        if (const auto e = v.enums.find(w.path(var)); e != v.enums.end()) {
            it.sig.fmt.names = e->second;
            it.sig.fmt.radix = WaveRadix::kEnum;
        }
        items.push_back(std::move(it));
    }
    v.items.insert(v.items.begin(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
    v.rows = wave_rows(v.items, w);
    v.sel = v.top = 0;
    v.names_fit = 0;  // (as wide as these names want)
}

// An ILA capture's cursor at its first trigger, once it is read (unless it was moved by then).
void to_trigger(WaveView& v) {
    if (v.first) return to_first(v);
    if (v.to_end && v.started && (v.now.done || v.now.settled)) {  // (settled: a dump just written is followed, read to its end so far)
        std::shared_lock lock(v.wave->mu, std::try_to_lock);
        if (!lock.owns_lock()) return;
        v.to_end = v.to_trigger = false;
        v.cursor = v.wave->end;
        v.touched = true;
        ++v.gen;
        return;
    }
    if (!v.to_trigger || !v.started || !v.now.done) return;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return;
    v.to_trigger = false;
    if (v.touched || v.wave->triggers.empty()) return;
    v.cursor = v.wave->triggers.front();
    ++v.gen;
}

// The view as it is kept: rows, names of values, markers, the cursor and
// the stretch on show (none while it shows the whole run).
WaveSaved saved_of(const WaveView& v) {
    WaveSaved s;
    s.items = v.items;
    s.enums = v.enums;
    for (const std::string& p : v.source_named) s.enums.erase(p);  // (the source's: named from it again when opened)
    std::copy(std::begin(v.marks), std::end(v.marks), s.marks);
    s.marked = v.marked;
    s.cursor = v.cursor, s.has_cursor = true;
    s.names = v.names_want;
    s.from = v.left, s.to = v.left + v.trace_w() * v.tpp;
    if (v.want_to > v.want_from) s.from = v.want_from, s.to = v.want_to;  // (not drawn yet)
    else if (v.fit || v.tx1 <= v.tx0) s.from = s.to = 0;  // (or a pane with no room for the traces: no stretch to keep)
    // (Decoders' rows are made again from their lines, the rows put back as they were then.)
    std::set<u32> decoded;
    for (const WaveView::Decoder& d : v.decoders) {
        s.decoders.push_back(d.text);
        if (d.on == v.wave.get()) decoded.insert(d.vars.begin(), d.vars.end());
    }
    if (!decoded.empty()) {
        std::erase_if(s.items, [&](const WaveItem& it) { return !it.group && decoded.contains(it.sig.var); });
        for (WaveItem& it : s.items) std::erase_if(it.members, [&](const WaveSignal& m) { return decoded.contains(m.var); });
    }
    return s;
}

void rows_again(WaveView& v);

// What a decoder made put in the dump (its lock held): each lane a variable
// in the scope `scope_name` at the top, made the first time and given its
// new lane after that. How many changes they count.
u64 put_lanes(Wave& w, std::vector<u32>* vars, const char* scope_name, std::vector<WaveDecoded>& got) {
    u32 scope = 0;
    for (const u32 sc : w.scopes[0].scopes)
        if (w.scopes[sc].name == scope_name) scope = sc;
    if (!scope) {
        scope = static_cast<u32>(w.scopes.size());
        w.scopes.push_back({scope_name, ScopeKind::kModule, 0, {}, {}});
        w.scopes[0].scopes.push_back(scope);
    }
    u64 count = 0;
    for (size_t k = 0; k < got.size(); ++k) {
        count += got[k].count;
        got[k].lane.shrink();
        const LaneKind kind = got[k].lane.kind();
        const bool bits = kind == LaneKind::kBits;
        if (k >= vars->size()) {
            // (A name of its own: a second decoder of the same signal is "uart:tx#2".)
            std::string name = got[k].name;
            for (int n = 2;; ++n) {
                bool taken = false;
                for (const u32 o : w.scopes[scope].vars) taken |= w.vars[o].name == name;
                if (!taken) break;
                name = got[k].name + "#" + std::to_string(n);
            }
            WaveVar var;
            var.name = name;
            var.code = std::string(scope_name) + ":" + name;
            var.scope = scope;
            var.lane = static_cast<u32>(w.lanes.size());
            w.lanes.emplace_back(kind, got[k].lane.width());
            vars->push_back(static_cast<u32>(w.vars.size()));
            w.scopes[scope].vars.push_back(static_cast<u32>(w.vars.size()));
            w.vars.push_back(std::move(var));
        }
        WaveVar& var = w.vars[(*vars)[k]];
        var.kind = bits ? VarKind::kLogic : kind == LaneKind::kReal ? VarKind::kReal : VarKind::kString;
        var.width = bits ? got[k].lane.width() : kind == LaneKind::kReal ? 64 : 0;
        var.ranged = bits && var.width > 1;
        var.msb = bits ? static_cast<i32>(var.width) - 1 : 0;
        w.lanes[var.lane] = std::move(got[k].lane);
    }
    return count;
}

// The decoding thread (WaveView::Decoding).
void decode_work(WaveView::Decoding& c, std::stop_token st) {
    for (;;) {
        WaveView::Decoding::Done r;
        {
            std::unique_lock l(c.mu);
            c.cv.wait(l, st, [&] { return c.job.has_value(); });
            if (st.stop_requested()) return;
            if (const int ms = c.job->wait_ms) {
                c.waiting = true;
                l.unlock();
                wake();  // (the lines that waited for it are asked meanwhile)
                l.lock();
                c.cv.wait_for(l, st, std::chrono::milliseconds(ms), [&] { return c.job->wait_ms == 0; });  // (0: another put in its place)
                if (st.stop_requested()) return;
                c.waiting = false;
            }
            r.job = std::move(*c.job);
            c.job.reset();
            c.working = true;
        }
        const u64 from = now_ns();
        {
            std::shared_lock lock(r.job.wave->mu);
            const Wave& w = *r.job.wave;
            r.upto = w.reached;
            // (A virtual signal's line, "virtual name = expression": made from the dump's signals, wavevirtual.hpp.)
            if (const std::string_view text = r.job.text; text.starts_with(kVirtual)) {
                WaveVirtual vs;
                r.got.emplace_back();
                if (!wave_virtual_parse(text.substr(kVirtual.size()), &vs, &r.why) || !wave_virtual_run(w, vs, {}, &r.got.back(), &r.why, st)) r.got.clear();
            } else {
                WaveDecode spec;
                if (wave_decode_parse(text, &spec, &r.why)) {
                    spec.stop = st;
                    if (wave_decode_run(w, spec, &r.got, &r.why, r.job.regs.get())) r.why.clear();
                }
            }
        }
        if (st.stop_requested()) return;
        {
            std::lock_guard l(c.mu);
            c.took_ms = static_cast<int>(std::min<u64>((now_ns() - from) / 1'000'000, 3'600'000));
            c.done = std::move(r);
            c.working = false;
        }
        wake();
    }
}

// What the decoding thread gave put in the dump under its lock (false: the
// load or a painter has the lock, next time): the decoder's lanes made, or
// made again, its rows added to the list the first time. What could not be
// decoded is said once.
bool decode_take(WaveView& v, WaveTabs::Host& host) {
    if (!v.decoding) return true;
    std::optional<WaveView::Decoding::Done> done;
    std::unique_lock lock(v.wave->mu, std::defer_lock);
    {
        std::lock_guard l(v.decoding->mu);
        if (!v.decoding->done) return true;
        if (!lock.try_lock()) return false;
        done.swap(v.decoding->done);
    }
    const auto at = std::ranges::find(v.decoders, done->job.number, &WaveView::Decoder::asked);
    if (at == v.decoders.end() || done->job.wave != v.wave) return true;  // (taken away meanwhile)
    WaveView::Decoder& d = *at;
    Wave& w = *v.wave;
    if (d.on != &w) d.vars.clear(), d.rows = false;
    d.on = &w;
    d.asked = 0;
    d.upto = done->upto;
    d.here = done->job.here;
    d.lanes = done->job.lanes;
    d.regs = std::move(done->job.regs);
    const bool virt = d.text.starts_with(kVirtual);
    ++v.made;
    ++v.gen;
    if (!done->why.empty()) {
        lock.unlock();
        if (done->why != d.error) host.notify((virt ? "Not made: " : "Not decoded: ") + done->why, 1);
        d.error = v.decoded = done->why;
        host.redraw();
        return true;
    }
    d.error.clear();
    const u64 count = put_lanes(w, &d.vars, virt ? "virtual" : "decoded", done->got);
    v.decoded = d.text + ": " + std::to_string(count) + (virt ? (count == 1 ? " change" : " changes") : count == 1 ? " transaction" : " transactions");
    // (Their plots' scales and pyramids were of the lanes before.)
    std::erase_if(v.plots, [&](const auto& p) { return std::ranges::any_of(d.vars, [&](u32 var) { return p.first >> 24 == w.vars[var].lane; }); });
    v.pyramids.clear();
    const bool added = !d.rows;
    if (added)
        for (const u32 var : d.vars) {
            WaveItem it;
            it.sig.var = var;
            it.sig.fmt.radix = virt && w.vars[var].width == 1 ? WaveRadix::kBinary : WaveRadix::kHex;
            it.sig.colour = virt ? 4 : 0;  // (a virtual signal in a colour of its own: the theme's accent)
            v.items.push_back(std::move(it));
        }
    d.rows = true;
    lock.unlock();
    for (auto& [k, t] : v.tiles) t.upto = 0;  // (painted again: a decoded lane may have changed)
    if (added) rows_again(v);
    host.redraw();
    return true;
}

// Whether a decoder is being run on the dump (not: waiting to be run again on a longer one).
bool decode_busy(const WaveView& v) {
    if (!v.decoding) return false;
    std::lock_guard l(v.decoding->mu);
    return (v.decoding->job && !v.decoding->waiting) || v.decoding->working || v.decoding->done;
}

// The decoders run, one after the other (one may be of another's row),
// where the dump is read to its end (or as far as it is written, followed)
// and they have not been on it as it is now.
void decode(WaveView& v, WaveTabs::Host& host) {
    if (!decode_take(v, host)) return;
    if (!v.started || v.decoders.empty() || !(v.now.done || v.now.settled)) return;
    bool waiting = false;
    if (v.decoding) {
        std::lock_guard l(v.decoding->mu);
        if (v.decoding->working || v.decoding->done || (v.decoding->job && !v.decoding->waiting)) return;
        waiting = v.decoding->job.has_value();
    }
    const Wave* w = v.wave.get();
    const size_t here = static_cast<size_t>(std::count(v.absent.begin(), v.absent.end(), u8{1})), lanes = w->lanes.size();
    // (One that names registers waits for them to be read, and has them again when they are other ones.)
    std::shared_ptr<const RegSpace> regs;
    const bool ready = std::ranges::none_of(v.decoders, &WaveView::Decoder::names_registers) || host.registers(&regs);
    // (The one furthest behind first, so that a dump growing fast leaves none out.)
    WaveView::Decoder* next = nullptr;
    for (WaveView::Decoder& d : v.decoders) {
        if (d.line || (!ready && d.names_registers())) continue;
        const bool due = d.on != w || d.upto < v.now.reached || d.here != here || (!d.error.empty() && d.lanes != lanes) || (d.names_registers() && d.regs != regs);
        if (due && (!next || (next->on == w && (d.on != w || d.upto < next->upto)))) next = &d;
    }
    if (!next || (waiting && next->on == w)) return;  // (a decoder just added goes before one that waits to be run again)
    if (!v.decoding) {
        v.decoding = std::make_unique<WaveView::Decoding>();
        WaveView::Decoding* cp = v.decoding.get();
        cp->thread = jthread_start([cp](std::stop_token st) { decode_work(*cp, st); });
    }
    next->asked = ++v.decode_asked;
    {
        std::lock_guard l(v.decoding->mu);
        const int wait = next->on == w && next->upto < v.now.reached && v.decoding->took_ms > 50 ? std::min(3 * v.decoding->took_ms, 5000) : 0;
        v.decoding->job = {next->asked, v.wave, next->text, next->names_registers() ? regs : nullptr, here, lanes, wait};
    }
    v.decoding->cv.notify_one();
}

// A decoder none of whose rows are left goes with its last (`lines`: only
// those a script, a model or a log answers, which undoing takes away).
void rowless_gone(WaveView& v, bool lines) {
    std::erase_if(v.decoders, [&](const WaveView::Decoder& d) {
        if ((lines && !d.line) || d.on != v.wave.get() || !d.rows || d.vars.empty()) return false;
        for (const WaveItem& it : v.items) {
            if (!it.group && std::ranges::find(d.vars, it.sig.var) != d.vars.end()) return false;
            for (const WaveSignal& m : it.members)
                if (std::ranges::find(d.vars, m.var) != d.vars.end()) return false;
        }
        return true;
    });
}

// The row of a variable (its plot's first), or -1.
i64 row_of(const WaveView& v, u32 var) {
    for (u32 r = 0; r < v.rows.size(); ++r)
        if (const WaveSignal* s = wave_row_signal(v.items, v.rows[r]); s && s->var == var && v.rows[r].kind == WaveRow::kSignal) return r;
    return -1;
}

// A line's rows put in the list: under the signal it is of (in its group),
// or first of all. One just typed can be undone, its row chosen; a model
// just typed has its signal drawn as it reads it, a plot the model is drawn
// behind.
void line_items(WaveView& v, WaveView::Decoder& d, const std::vector<WaveLineRow>& made, i64 beside) {
    const auto find = [&](u32 var, WaveItem** item, size_t* member) {
        for (WaveItem& it : v.items) {
            if (!it.group && it.sig.var == var) return *item = &it, *member = ~size_t{0}, true;
            for (size_t m = 0; m < it.members.size(); ++m)
                if (it.members[m].var == var) return *item = &it, *member = m, true;
        }
        return false;
    };
    const WaveSignal* was = v.sel < v.rows.size() ? wave_row_signal(v.items, v.rows[v.sel]) : nullptr;
    const i64 chosen = was ? static_cast<i64>(was->var) : -1;
    if (d.fresh) v.remember();
    WaveItem* item = nullptr;
    size_t member = 0;
    const WaveModelTaken* model = d.line->taken();
    if (d.fresh && model) {
        if (!find(model->out_var, &item, &member)) {
            WaveItem it;
            it.sig.var = model->out_var;
            v.items.insert(v.items.begin(), std::move(it));
            find(model->out_var, &item, &member);
        }
        WaveSignal& s = member == ~size_t{0} ? item->sig : item->members[member];
        s.fmt.radix = model->format.radix, s.fmt.frac = model->format.frac, s.fmt.sign = model->format.sign;
        if (!s.fmt.analog) s.fmt.analog = kWavePlotRows;
    }
    std::vector<WaveSignal> put;
    for (size_t k = 0; k < d.vars.size() && k < made.size(); ++k) {
        WaveSignal s;
        s.var = d.vars[k];
        s.colour = made[k].colour;
        s.fmt.analog = made[k].plot;
        put.push_back(s);
    }
    if (beside >= 0 && find(static_cast<u32>(beside), &item, &member) && member != ~size_t{0}) {
        item->members.insert(item->members.begin() + static_cast<std::ptrdiff_t>(member) + 1, put.begin(), put.end());
    } else {
        auto at = beside < 0 ? v.items.begin() : v.items.end();
        if (beside >= 0 && item && !item->group && item->sig.var == static_cast<u32>(beside)) at = v.items.begin() + (item - v.items.data()) + 1;
        for (const WaveSignal& s : put) {
            WaveItem it;
            it.sig = s;
            at = v.items.insert(at, std::move(it)) + 1;
        }
    }
    rows_again(v);
    if (const i64 r = d.fresh && !d.vars.empty() ? row_of(v, d.vars[0]) : chosen >= 0 ? row_of(v, static_cast<u32>(chosen)) : -1; r >= 0) v.sel = static_cast<u32>(r);
    v.show_sel(v.lane_rows);
}

// What a line names as it is now: a script's file, or the run kept (none
// other, and read no further, since it was asked).
u64 stamp_of(const WaveView& v, const WaveView::Decoder& d, WaveTabs::Host& host) {
    if (d.line->line().kind != WaveLine::kRun) return host.line_stamp(d.line->line(), {v.root, v.path});
    u64 h = fnv1a_step(kFnvStart, v.kept_gen);
    if (v.kept && v.kept != v.wave) {
        std::shared_lock lock(v.kept->mu, std::try_to_lock);
        if (!lock.owns_lock()) return d.stamp;  // (being read: at the next look)
        h = fnv1a_step(fnv1a_step(h, v.kept->reached), v.kept->done || v.kept->settled ? 1 : 0);
        h = fnv1a_step(h, static_cast<u64>(std::ranges::count(v.kept->absent, u8{1})));
    }
    return h;
}

// Why a line has no run to be compared with ("" it has one).
std::string no_run_kept(const WaveView& v, const WaveView::Decoder& d) {
    if (d.line->line().kind != WaveLine::kRun) return {};
    return !v.kept ? "no run is kept to compare with" : v.kept == v.wave ? "the run kept is this one: run the design again" : "";
}

// Whether a line compared with the run kept has to wait: for that run to be
// read, for its signals in this one (asked for: a large dump's, or another
// machine's, come as they are wanted), or for its last answer where a run
// has only grown since (else one growing fast would never have any).
bool run_waits(WaveView& v, const WaveView::Decoder& d) {
    if (d.line->line().kind != WaveLine::kRun || !no_run_kept(v, d).empty()) return false;
    if (d.job && d.on == v.wave.get() && d.kept == v.kept_gen) return true;
    {
        std::shared_lock lock(v.kept->mu, std::try_to_lock);
        if (!lock.owns_lock() || !(v.kept->done || v.kept->settled)) return true;
    }
    std::vector<u32> lanes;
    {
        std::shared_lock lock(v.wave->mu, std::try_to_lock);
        if (!lock.owns_lock()) return true;
        for (const std::string_view key : {"out", "clk", "out_valid"}) {
            std::vector<u32> vars;
            std::string why;
            if (wave_line_vars(*v.wave, d.line->line(), key, &vars, &why))
                for (const u32 var : vars)
                    if (const u32 lane = v.wave->vars[var].lane; lane < v.wave->absent.size() && v.wave->absent[lane]) lanes.push_back(lane);
        }
    }
    if (lanes.empty()) return false;
    WaveTabs::want(v, std::move(lanes));
    return true;
}

// The lines that a script, a model or a log answers: each asked as the dump
// is read to its end (as far as it is written, followed), and again as the
// dump or what the line names changes; its rows made once the answer is
// here. What failed is said once, and in its row.
void lines_run(WaveView& v, WaveTabs::Host& host) {
    if (!v.started || !(v.now.done || v.now.settled)) return;
    const size_t here = static_cast<size_t>(std::count(v.absent.begin(), v.absent.end(), u8{1}));  // (another machine's lanes still to come)
    // (They may be of a decoder's row, or a virtual signal: those first. And one of another's, after it.)
    if (decode_busy(v) || std::ranges::any_of(v.decoders, [&](const WaveView::Decoder& d) { return !d.line && d.on != v.wave.get(); })) return;
    bool waits = false;
    for (size_t k = 0; k < v.decoders.size(); ++k) {
        WaveView::Decoder& d = v.decoders[k];
        if (!d.line) continue;
        if (waits && (d.text.find("=translated.") != std::string::npos || d.text.find("=model.") != std::string::npos || d.text.find("=timing.") != std::string::npos || d.text.find("=compared.") != std::string::npos)) return;
        const u64 stamp = stamp_of(v, d, host);
        std::string why;
        if ((d.on != v.wave.get() || d.upto != v.now.reached || d.here != here || d.made != v.made || d.stamp != stamp) && !run_waits(v, d)) {
            std::shared_lock lock(v.wave->mu, std::try_to_lock);
            if (!lock.owns_lock()) return;
            if (d.stamp != stamp) d.line->forget();
            if (d.on != v.wave.get()) d.vars.clear(), d.rows = false;
            d.on = v.wave.get(), d.upto = v.now.reached, d.here = here, d.made = v.made, d.stamp = stamp, d.kept = v.kept_gen;
            d.job = nullptr;
            why = no_run_kept(v, d);
            if (const std::shared_ptr<WaveLineJob> job = why.empty() ? d.line->ask(*v.wave, &why) : nullptr) {
                if (d.line->line().kind == WaveLine::kRun) job->wave = v.wave, job->kept = v.kept, job->kept_name = v.kept_name == leaf_of(v.path) ? "the run kept" : "the run kept (" + v.kept_name + ")";
                struct Stops {
                    std::shared_ptr<WaveLineJob> job;
                    ~Stops() { job->stop.request_stop(); }
                };
                d.job = std::shared_ptr<WaveLineJob>(std::shared_ptr<Stops>(new Stops{job}), job.get());
                job->place = {v.root, v.path};
                job->by_hand = d.fresh;
                host.line_ask(job);
                ++v.gen;
            } else {
                d.ready = true;
                d.failed = why;
            }
        }
        if (d.job && d.job->done) {
            d.line->take(std::move(d.job->answer), &why);
            d.job = nullptr;
            d.ready = true;
            d.failed = why;
        }
        waits |= d.job != nullptr;
        if (!d.ready) continue;
        std::unique_lock lock(v.wave->mu, std::try_to_lock);
        if (!lock.owns_lock()) return;
        d.ready = false;
        std::vector<WaveLineRow> made = d.line->rows(*v.wave, &d.failed);
        std::vector<WaveDecoded> lanes;
        for (WaveLineRow& r : made) lanes.push_back(std::move(r.made));
        put_lanes(*v.wave, &d.vars, d.line->scope(), lanes);
        // (Their plots' scales and pyramids were of the lanes before.)
        std::erase_if(v.plots, [&](const auto& p) { return std::ranges::any_of(d.vars, [&](u32 var) { return p.first >> 24 == v.wave->vars[var].lane; }); });
        v.pyramids.clear();
        const i64 beside = d.line->beside(*v.wave);
        lock.unlock();
        for (auto& [key, t] : v.tiles) t.upto = 0;  // (painted again)
        if (!d.rows) line_items(v, d, made, beside);
        else rows_again(v);  // (a row of numbers may be text now, and the other way round)
        d.rows = true;
        v.decoded = d.line->said();
        const std::string& warning = d.line->warning();
        if (!d.failed.empty() && d.line->line().kind == WaveLine::kRun) {
            if (d.failed != d.error && (d.fresh || no_run_kept(v, d).empty())) host.notify("Not compared: " + d.failed, 1);  // (opened again with none kept, its row says so, and waits)
        } else if (!d.failed.empty()) {
            if (d.failed != d.error) host.notify(d.failed.starts_with(leaf_of(d.line->line().file()) + ":") || d.failed.starts_with(leaf_of(d.line->line().file()) + " ") ? d.failed : d.line->line().what + ": " + d.failed, 1);
        } else if (!warning.empty()) {
            if (warning != d.error) host.notify("Some values were not translated: " + warning, 1);
        } else if (d.fresh) {
            host.notify(d.line->said());
        }
        d.error = !d.failed.empty() ? d.failed : warning;
        d.fresh = false;
        if (d.line->line().kind == WaveLine::kRun) wake();  // (a run may have grown while it was compared: looked at again)
        ++v.gen;
        host.redraw();
    }
}

// A line added to the view, or (it has it) asked again; `say`: what comes of it is said.
void line_again(WaveView& v, const std::string& text, bool say) {
    const auto had = std::ranges::find(v.decoders, text, &WaveView::Decoder::text);
    WaveView::Decoder& d = had == v.decoders.end() ? v.decoders.emplace_back() : *had;
    if (!d.line) d.text = text, d.line = std::make_shared<WaveLineRun>(text);
    d.line->forget();
    d.upto = ~0ull - 1;
    d.fresh = say;
    if (const i64 r = say && !d.vars.empty() ? row_of(v, d.vars[0]) : -1; r >= 0) v.sel = static_cast<u32>(r);
    ++v.gen;
}

// The line whose model is drawn behind a signal's plot: the last one of
// that signal whose format reads the same numbers (null: none).
const WaveView::Decoder* model_behind(const WaveView& v, u32 lane, const WaveFormat& f) {
    for (size_t k = v.decoders.size(); k-- > 0;) {
        const WaveView::Decoder& d = v.decoders[k];
        if (!d.line || d.on != v.wave.get() || !d.rows || d.vars.empty() || !d.line->got()) continue;
        const WaveModelTaken* t = d.line->taken();
        if (!t || t->out_var >= v.wave->vars.size() || v.wave->vars[t->out_var].lane != lane) continue;
        if (v.wave->lanes[lane].kind() == LaneKind::kReal || wave_same_numbers(t->format, f)) return &d;
    }
    return nullptr;
}

// The rows again, after the list changed.
void rows_again(WaveView& v) {
    std::shared_lock lock(v.wave->mu);  // (the lanes' kinds and widths: fixed once the header is read, and the lock is a moment's)
    v.rows = wave_rows(v.items, *v.wave);
    if (v.sel >= v.rows.size()) v.sel = v.rows.empty() ? 0 : static_cast<u32>(v.rows.size()) - 1;
    ++v.gen;
}

// The scales of the plots in the rows, brought up to the changes read
// since (under the wave's lock, if the load does not have it: else next
// time). Counts plots_gen up if one changed.
void plots_again(WaveView& v) {
    const Wave& w = *v.wave;
    std::shared_lock<std::shared_mutex> lock;
    bool changed = false;
    for (const WaveRow& r : v.rows) {
        if (r.kind != WaveRow::kSignal) continue;
        const WaveSignal* s = wave_row_signal(v.items, r);
        if (!s || !s->fmt.analog || s->var >= w.vars.size()) continue;
        if (!lock.owns_lock()) {
            lock = std::shared_lock(v.wave->mu, std::try_to_lock);
            if (!lock.owns_lock()) return;
        }
        const u32 ln = w.vars[s->var].lane;
        if (ln >= w.lanes.size() || !wave_plottable(w.lanes[ln])) continue;
        const Lane& lane = w.lanes[ln];
        WaveView::PlotRange& pr = v.plots[plot_key(ln, s->fmt)];
        if (pr.upto > lane.size()) pr = {};  // (read again from the start)
        if (pr.upto == lane.size()) continue;
        const WaveView::PlotRange was = pr;
        for (double x; pr.upto < lane.size(); ++pr.upto) {
            if (!wave_number(lane, pr.upto, s->fmt, &x)) continue;
            if (!pr.any) pr.lo = pr.hi = x, pr.any = true;
            else pr.lo = std::min(pr.lo, x), pr.hi = std::max(pr.hi, x);
        }
        changed |= pr.any != was.any || pr.lo != was.lo || pr.hi != was.hi;
    }
    if (changed) ++v.plots_gen;
}

// A plot's scale, from lo at its foot to hi at its head (one value alone in
// the middle of some room).
void plot_scale(const WaveView& v, u32 lane, const WaveFormat& f, double* lo, double* hi) {
    const auto it = v.plots.find(plot_key(lane, f));
    if (it == v.plots.end() || !it->second.any) return void((*lo = 0, *hi = 1));
    *lo = it->second.lo, *hi = it->second.hi;
    if (const WaveView::Decoder* d = model_behind(v, lane, f)) *lo = std::min(*lo, d->line->got()->lo), *hi = std::max(*hi, d->line->got()->hi);
    if (*hi <= *lo) {
        const double room = *lo == 0 ? 1 : std::abs(*lo) * 0.1;
        *lo -= room, *hi += room;
    }
}

// A plot's scale as its labels write it.
std::string plot_label(double x) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", x);
    return buf;
}

// The time in a unit of 10^unit seconds (-15 fs to 0 s), as the ruler writes it.
std::string ruler_text(const Wave& w, u64 t, int unit) {
    if (w.samples) return std::to_string(t);
    static constexpr std::string_view kUnits[] = {"fs", "ps", "ns", "us", "ms", "s"};
    long double v = static_cast<long double>(t) * w.unit_mult;
    for (int e = w.unit_exp - unit; e > 0; --e) v *= 10;
    for (int e = w.unit_exp - unit; e < 0; ++e) v /= 10;
    char b[48];
    if (std::fabs(v - std::roundl(v)) < 1e-6L) std::snprintf(b, sizeof b, "%.0Lf", v);
    else std::snprintf(b, sizeof b, "%.3Lg", v);
    return std::string(b) + " " + std::string(kUnits[std::clamp((unit + 15) / 3, 0, 5)]);
}

// A time exactly, in the largest unit it has a whole one of: "1.4135 us"
// (for the tests: time_text's three decimals round a half one way on one
// system and the other on another).
std::string exact_text(const Wave& w, u64 t) {
    if (w.samples) return std::to_string(t);
    static constexpr std::string_view kUnits[] = {"fs", "ps", "ns", "us", "ms", "s"};
    // t * mult in units of 10^e seconds (e a multiple of 3, from fs to s), then a unit up while it has a whole one.
    unsigned __int128 v = static_cast<unsigned __int128>(t) * w.unit_mult;
    int e = w.unit_exp;
    while (e > -15 && e % 3 != 0) v *= 10, --e;
    while (e > 0) v *= 10, --e;
    int u = (e + 15) / 3, frac = 0;  // (frac: how many of v's digits are after the point)
    for (unsigned __int128 next = 1000; u < 5 && frac < 30 && v >= next; next *= 1000) frac += 3, ++u;
    std::string digits;
    for (unsigned __int128 x = v; x || digits.size() <= static_cast<size_t>(frac); x /= 10) digits.insert(digits.begin(), static_cast<char>('0' + static_cast<int>(x % 10)));
    std::string out = digits.substr(0, digits.size() - static_cast<size_t>(frac));
    std::string after = digits.substr(digits.size() - static_cast<size_t>(frac));
    while (!after.empty() && after.back() == '0') after.pop_back();
    if (!after.empty()) out += "." + after;
    return out + " " + std::string(kUnits[std::clamp(u, 0, 5)]);
}

std::string exact_delta(const Wave& w, u64 from, u64 to) { return (to >= from ? "+" : "-") + exact_text(w, to >= from ? to - from : from - to); }

std::string delta_text(const Wave& w, u64 from, u64 to) { return (to >= from ? "+" : "-") + w.time_text(to >= from ? to - from : from - to); }

// How far it is read, for the bottom row.
std::string reading(const WaveView& v) {
    if (!v.load || !v.load->size()) return "Reading\xE2\x80\xA6";
    return "Reading " + std::to_string(v.load->read() * 100 / v.load->size()) + "%" + (v.load->in_parts() ? ", in " + std::to_string(v.load->parts()) + " parts" : "");
}

// Whether two readings of a dump have the same signals (a rerun of the same design).
bool same_signals(const Wave& a, const Wave& b) {
    if (a.vars.size() != b.vars.size() || a.scopes.size() != b.scopes.size()) return false;
    for (size_t i = 0; i < a.scopes.size(); ++i)
        if (a.scopes[i].name != b.scopes[i].name || a.scopes[i].parent != b.scopes[i].parent) return false;
    for (size_t i = 0; i < a.vars.size(); ++i)
        if (a.vars[i].name != b.vars[i].name || a.vars[i].scope != b.vars[i].scope || a.vars[i].lane != b.vars[i].lane || a.vars[i].width != b.vars[i].width) return false;
    return true;
}

// A reading again put in place of the one on show. The view is kept as
// the kept view brings it back (rows by their paths, with their radixes
// and groups, names of values, markers, the cursor, the stretch on show
// or the whole run): rows whose signals the dump has not got now are left
// out, and said. Undoing goes on as before for a dump with the same
// signals. Its tiles stay on show until they are painted again.
// The kept run's offset: this run's marker a less the kept one's, where both have one.
i64 kept_offset(const WaveView& v) {
    return v.kept && v.kept_has_a && (v.marked & 1u) ? static_cast<i64>(v.marks[0]) - static_cast<i64>(v.kept_a) : 0;
}

// The stretch both runs reach, in this run's time (both runs' locks held,
// shared); false if they have none in common.
bool kept_overlap(const WaveView& v, u64* lo, u64* hi) {
    return v.kept && wave_overlap(v.wave->start, v.wave->end, v.kept->start, v.kept->end, kept_offset(v), lo, hi);
}

// Where the comparison stops short of this run's end (the kept run ended
// sooner: a failing run kept, a passing one now), said: ", compared up to
// 410 ns (where run.vcd ends)"; "" where it does not. Both locks held.
std::string compared_upto(const WaveView& v, const std::function<std::string(u64)>& time) {
    u64 lo = 0, hi = 0;
    if (!v.kept || v.kept == v.wave || !v.kept->header) return {};
    if (!kept_overlap(v, &lo, &hi)) return ", which has no time in common with this run";
    if (hi >= v.wave->end) return {};
    return ", compared up to " + time(hi) + " (where " + v.kept_name + " ends)";
}

// The comparing thread: each signal asked for compared over the stretch
// both runs reach, its runs' locks held shared (a load holds them only a
// piece at a time), and what came of it handed back for sync to take.
void compare_work(WaveView::Comparing& c, std::stop_token st) {
    for (;;) {
        WaveView::Comparing::Job job;
        {
            std::unique_lock l(c.mu);
            c.cv.wait(l, st, [&] { return !c.jobs.empty(); });
            if (st.stop_requested()) return;
            job = std::move(c.jobs.front());
            c.jobs.pop_front();
            c.working = true;
        }
        bool differ = false;
        {
            std::shared_lock la(job.a->mu), lb(job.b->mu);
            if (job.la < job.a->lanes.size() && job.lb < job.b->lanes.size())
                differ = wave_lanes_differ(job.a->lanes[job.la], job.b->lanes[job.lb], job.offset, job.f, job.lo, job.hi);
        }
        {
            std::lock_guard l(c.mu);
            c.done.push_back({job.sig, job.key, differ});
            c.working = false;
        }
        wake();
    }
}

// Whether a row says how this run and the one kept differ: itself of neither.
bool says_difference(const WaveView& v, u32 var) {
    return std::ranges::any_of(v.decoders, [&](const WaveView::Decoder& d) { return d.line && d.line->line().kind == WaveLine::kRun && d.on == v.wave.get() && std::ranges::find(d.vars, var) != d.vars.end(); });
}

// A row's signal in the kept run (both runs' locks held, shared), and whether
// the two differ anywhere both runs reach: null where the kept run has no
// signal of its path. Worked out on the comparing thread once both runs are
// read (`differ` false until then); `now`, here and at once, as far as they
// are read (a question that waits for no frame: the tests', ]c).
const WaveView::Counterpart* counterpart(WaveView& v, const WaveRow& row, const Lane** a, const Lane** b, bool now = false) {
    const WaveSignal* s = wave_row_signal(v.items, row);
    if (!v.kept || !s || s->var >= v.wave->vars.size() || !v.kept->header) return nullptr;
    if (says_difference(v, s->var)) return nullptr;
    const Wave& w = *v.wave;
    const Wave& k = *v.kept;
    const WaveFormat f = wave_row_format(v.items, row);
    const std::pair<u32, i32> sig{s->var, f.bit};
    WaveView::Counterpart& c = v.counterparts[sig];
    if (!c.found) {
        c.var = k.find(w.path(s->var));
        c.found = true;
    }
    if (c.var < 0 || static_cast<size_t>(c.var) >= k.vars.size()) return nullptr;
    const u32 la = w.vars[s->var].lane, lb = k.vars[static_cast<size_t>(c.var)].lane;
    *a = &w.lanes[la];
    *b = &k.lanes[lb];
    const i64 off = kept_offset(v);
    // (Which runs, which lanes, lined up how, which bit: not their sizes, so
    // that a run being read is not compared again at every frame. How far
    // a followed one has come, as it grows.)
    u64 key = kFnvStart;
    for (const u64 x : {static_cast<u64>(reinterpret_cast<uintptr_t>(&w)), static_cast<u64>(reinterpret_cast<uintptr_t>(&k)), static_cast<u64>(la), static_cast<u64>(lb),
                        static_cast<u64>(off), static_cast<u64>(static_cast<i64>(f.bit)), w.done ? 0 : w.reached, k.done ? 0 : k.reached})
        key = fnv1a_step(key, x);
    key |= 1;  // (0 is "not known")
    if (c.key == key) return &c;
    u64 lo = 0, hi = 0;
    const bool both = kept_overlap(v, &lo, &hi);
    if (now) {
        c.differ = both && wave_lanes_differ(**a, **b, off, f, lo, hi);
        c.key = key;
        return &c;
    }
    // (Not yet read, either of them: nothing said until both are.)
    const bool read = (w.done || w.settled) && (k.done || k.settled);
    if (!read || c.asked == key) return &c;
    if (!both) {
        c.differ = false, c.key = c.asked = key;
        return &c;
    }
    if (!v.comparing) {
        v.comparing = std::make_unique<WaveView::Comparing>();
        WaveView::Comparing* cp = v.comparing.get();
        cp->thread = jthread_start([cp](std::stop_token st) { compare_work(*cp, st); });
    }
    c.asked = key;
    {
        std::lock_guard l(v.comparing->mu);
        v.comparing->jobs.push_back({sig, key, v.wave, v.kept, la, lb, off, f, lo, hi});
    }
    v.comparing->cv.notify_one();
    return &c;
}

// What the comparing thread worked out, taken (true if any came).
bool compare_take(WaveView& v) {
    if (!v.comparing) return false;
    std::vector<WaveView::Comparing::Done> done;
    {
        std::lock_guard l(v.comparing->mu);
        done.swap(v.comparing->done);
    }
    bool any = false;
    for (const WaveView::Comparing::Done& d : done)
        if (const auto it = v.counterparts.find(d.sig); it != v.counterparts.end() && it->second.asked == d.key) {
            it->second.differ = d.differ, it->second.key = d.key;
            any = true;
        }
    if (any) ++v.gen;
    return any;
}

// Signals still being compared (asked, and not yet come back).
bool comparing(const WaveView& v) {
    if (!v.comparing) return false;
    std::lock_guard l(v.comparing->mu);
    return !v.comparing->jobs.empty() || v.comparing->working || !v.comparing->done.empty();
}

// The comparing thread's questions dropped (the kept run, or this one, has changed).
void compare_forget(WaveView& v) {
    v.counterparts.clear();
    ++v.kept_gen;
    if (!v.comparing) return;
    std::lock_guard l(v.comparing->mu);
    v.comparing->jobs.clear();
    v.comparing->done.clear();
}

void put_in_place(WaveView& v) {
    std::unique_ptr<WaveView::Again> a = std::move(v.again);
    bool same = false;
    {
        std::shared_lock lock(v.wave->mu), next(a->wave->mu);
        if (v.started) v.view_text = wave_view_json(*v.wave, saved_of(v));  // (else the kept view, as it was read)
        same = v.started && same_signals(*v.wave, *a->wave);
    }
    if (!same) v.undo.clear();
    if (v.started) v.view_filed = v.rows_kept;
    std::swap(v.fetch_stop, a->fetch_stop);  // (the last reading's fetch, if it is still going, stopped with `a`)
    v.wave = std::move(a->wave);
    v.load = std::move(a->load);
    v.fetch_error = std::move(a->fetch_error);
    v.open_error.clear();
    v.now = {};
    v.view_come = true;
    v.started = false;
    v.items.clear();
    v.rows.clear();
    v.dropped = 0;
    v.names_fit = 0;
    v.pyramids.clear();      // (the new reading's lanes)
    v.decoding.reset();      // (and its decoders, run on it)
    compare_forget(v);
    for (auto& [k, t] : v.tiles) t.upto = 0;  // (painted again, from the new reading)
    v.again_note.clear();
    ++v.agains;
    ++v.gen;
}

}  // namespace

// The dumps open looked at again (a file changed on disk, or a run on
// another machine ended): one that has changed is read again, or read on
// (again), once its tab is on show.
void WaveTabs::recheck(std::span<WaveView* const> all) {
    for (WaveView* const vp : all) {
        WaveView& v = *vp;
        if (std::ranges::any_of(v.decoders, [&](const WaveView::Decoder& d) { return d.line && d.stamp != stamp_of(v, d, impl_->host); })) wake();
        if (is_remote(v.path)) {  // (asked there, on the views' thread: sync hears)
            impl_->post({v.doc, v.path, {}, false, true});
            continue;
        }
        i64 stamp = 0;
        u64 dev = 0, ino = 0;
        if (!file_id(v.path, &stamp, &dev, &ino) || (stamp == v.stamp && dev == v.dev && ino == v.ino)) continue;
        v.changed = true;
        ++v.gen;
        impl_->host.redraw();
    }
}

// A dump on show that has changed: a VCD being followed, still the same
// file, is read on from where its reading got to (which sees for itself
// whether the file was written again from its start); else, or `whole`,
// it is read again, beside what is on show, which the new reading takes
// the place of once it has its header (sync).
void WaveTabs::Impl::again(WaveView& v, bool whole) {
    v.changed = false;
    const bool here = !is_remote(v.path);
    i64 stamp = 0;
    u64 dev = 0, ino = 0;
    if (here && !file_id(v.path, &stamp, &dev, &ino)) return;  // (gone: what was read stays on show)
    const bool same_file = here && dev == v.dev && ino == v.ino;
    if (here) v.stamp = stamp, v.dev = dev, v.ino = ino;
    WaveLoad* on = v.again ? v.again->load.get() : v.load.get();
    if (!whole && same_file && !is_fst(v.path) && on && !on->finished()) return on->more();
    auto a = std::make_unique<WaveView::Again>();
    a->wave = std::make_shared<Wave>();
    std::string why;
    const Settings s = host.settings();
    a->load = load_of(v.path, a->wave, s.most, s.remote_most, a->fetch_stop.get_token(), a->fetch_error, WaveLoad::Follow::kAlways, &why);
    v.again.reset();
    if (a->load) v.again = std::move(a);
    else v.again_note = "Not read again: " + why;
    if (here) host.hear(v.path);  // (a file put in its place is another to hear)
    ++v.gen;
    host.redraw();
}

// What the load, the painters and the view's reader have done.
void WaveTabs::sync(std::span<WaveView* const> all) {
    Impl& m = *impl_;
    auto find = [&](u64 doc) -> WaveView* {
        for (WaveView* const v : all)
            if (v->doc == doc) return v;
        return nullptr;
    };
    std::vector<Impl::Read> reads;
    {
        std::lock_guard l(m.mu);
        reads.swap(m.reads);
    }
    bool changed = !reads.empty();
    u64 gens = 0;
    for (WaveView* const v : all) gens += v->gen;
    for (Impl::Read& r : reads)
        if (WaveView* const vp = find(r.doc)) {
            WaveView& v = *vp;
            if (r.stamp) {  // (another machine's dump's time stamp: the first, or one that has changed)
                if (r.when && v.stamp && r.when != v.stamp) v.changed = true;
                if (r.when) v.stamp = r.when;
            } else {
                v.view_text = std::move(r.text);
                v.view_come = true;
                v.view_unread = !r.unread.empty();
                if (v.view_unread) m.host.notify("The view kept of " + leaf_of(v.path) + " could not be read (" + r.unread + "): it is left as it is, and changes to the rows are not kept", 1);
            }
            ++v.gen;
        }
    for (WaveView* const vp : all) {
        WaveView& v = *vp;
        // Read again: put in place once it has its header; if it could
        // not be read, what is on show stays (and the bottom row says
        // why), unless nothing is.
        if (v.again) {
            const Wave& n = *v.again->wave;
            const WaveLoad& l = *v.again->load;
            bool ready = false, failed = false, writing = false;
            std::string why;
            {
                std::shared_lock lock(n.mu, std::try_to_lock);
                if (lock.owns_lock()) {
                    ready = n.header && n.error.empty() && !n.writing;
                    failed = l.finished() && !ready;
                    writing = n.writing;
                    why = !v.again->fetch_error->empty() ? v.again->fetch_error->get() : n.error;
                }
            }
            if (ready || (failed && !v.started)) {
                put_in_place(v);
            } else if (failed) {
                v.again_note = writing ? "Its new run is still being written" : "Not read again: " + why;
                v.again.reset();
                ++v.gen;
            }
        }
        // (A followed VCD written again from its start: read again whole.)
        if (!v.again && v.load && v.load->rewritten()) m.again(v, true);
        peek(v);
        compare_take(v);
        start(v, m.host);
        names_now(v, m.host);
        decode(v, m.host);
        lines_run(v, m.host);
        to_trigger(v);
    }
    if (m.painter)
        for (WavePainter::Done& t : m.painter->take()) {
            WaveView* const vp = find(t.job.owner);
            if (!vp || t.job.wave != vp->wave) continue;  // (not a tile of a reading put in another's place)
            WaveView& v = *vp;
            const u32 id = m.gpu.image_add(t.rgba.data(), t.w, t.h);
            if (!id) continue;
            WaveView::Tile& tile = v.tiles[t.job.key];
            v.drop(tile);
            tile.rows_key = t.job.rows_key;
            tile.tpp = t.job.tpp, tile.k = t.job.k, tile.t1 = t.job.t1;
            tile.ta = t.job.tpp >= 1 ? static_cast<double>(t.job.t0) : static_cast<double>(t.job.k) * kWaveTile * t.job.tpp;
            tile.tb = t.job.tpp >= 1 ? static_cast<double>(t.job.t1) : static_cast<double>(t.job.k + 1) * kWaveTile * t.job.tpp;
            tile.upto = t.upto;
            tile.again = t.again;
            tile.image = id;
            tile.w = t.w, tile.h = t.h;
            tile.used = v.frames;
            v.tile_bytes += static_cast<size_t>(t.w) * static_cast<size_t>(t.h) * 4;
            ++v.painted;
            v.paint_ns += t.ns;
            v.last_stats = t.stats;
            changed |= tile.ta < v.left + v.trace_w() * v.tpp && tile.tb > v.left;  // (one painted ahead, off the view, draws nothing yet)
        }
    // (Drawn again only if something on show has changed: a dump followed
    // as it grows wakes this often, and draws no more than it must.)
    for (WaveView* const v : all) gens -= v->gen;
    if (changed || gens != 0) m.host.redraw();
}

void WaveTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    Impl& m = *impl_;
    if (m.device_gen != m.gpu.device_generation()) {  // (the GPU's device made again: every picture is of the one gone)
        m.device_gen = m.gpu.device_generation();
        m.dots.clear();
    }
    for (const Placed& p : on_show)
        if (p.view->device_gen != m.gpu.device_generation()) {  // (its tiles painted again, for the new device)
            p.view->device_gen = m.gpu.device_generation();
            for (auto& [k, t] : p.view->tiles) p.view->drop(t);
            p.view->tiles.clear();
        }
    const TabLooks lk = m.host.looks();
    Font& font = *lk.font;
    const Theme& theme = *lk.theme;
    // The colours rows can be given, the theme's of those names; and the
    // tabs' palette, the theme's with them as inks 1 to kWaveColours.
    if (m.theme_gen != lk.theme_gen) {
        m.theme_gen = lk.theme_gen;
        const ThemeColors& tc = *lk.colours;
        const Rgb named[kWaveColours] = {tc.error, tc.warning, tc.hint, tc.accent, tc.syntax_color("keyword")};
        for (u32 c = 1; c <= kWaveColours; ++c) {
            const Rgb& x = named[c - 1];
            m.colours[c][0] = x.r, m.colours[c][1] = x.g, m.colours[c][2] = x.b, m.colours[c][3] = 1;
        }
    }
    std::memcpy(m.palette, theme.palette, sizeof m.palette);
    for (u32 c = 1; c <= kWaveColours; ++c) std::copy(m.colours[c], m.colours[c] + 4, m.palette[kColourInk + c]);
    // How tiles look (made again when the theme, the font or the density change).
    {
        u64 h = mix(mix(kFnvStart, font.generation()), static_cast<u64>(lk.scale * 1000));
        for (const u32 ink : {static_cast<u32>(kInkAdded), kInkDiagnostic + 1, kInkDiagnostic + 2, static_cast<u32>(kInkChanged), 0u})
            for (int c = 0; c < 4; ++c) h = mix(h, static_cast<u64>(theme.palette[ink][c] * 1000));
        for (u32 k = 1; k <= kWaveColours; ++k)
            for (int c = 0; c < 4; ++c) h = mix(h, static_cast<u64>(m.colours[k][c] * 1000));
        if (!m.looks || m.looks->key != h) {
            auto l = std::make_shared<WaveLooks>();
            std::copy(theme.palette[kInkAdded], theme.palette[kInkAdded] + 4, l->line);
            std::copy(theme.palette[kInkDiagnostic + 1], theme.palette[kInkDiagnostic + 1] + 4, l->x);
            std::copy(theme.palette[kInkDiagnostic + 2], theme.palette[kInkDiagnostic + 2] + 4, l->z);
            std::copy(theme.palette[kInkChanged], theme.palette[kInkChanged] + 4, l->event);
            std::copy(theme.palette[0], theme.palette[0] + 4, l->text);
            std::memcpy(l->colours, m.colours, sizeof l->colours);
            l->line[3] = l->x[3] = l->z[3] = l->event[3] = l->text[3] = 1;
            l->font_path = font.path();
            l->font_index = font.index();
            l->fallbacks = font_fallbacks();
            l->font_px = font.px();
            l->scale = lk.scale;
            l->key = h;
            m.looks = std::move(l);
        }
    }
    std::vector<WaveTileJob> want, later;
    for (const Placed& p : on_show)
        if (fd.popup_count + 2 < std::size(fd.popups)) m.layout(*p.view, p.x, p.y, p.w, p.h, fd, want, later);
    if (!want.empty() || !later.empty() || m.painter) {
        if (!m.painter) m.painter = std::make_unique<WavePainter>(wake);
        want.insert(want.end(), std::make_move_iterator(later.begin()), std::make_move_iterator(later.end()));
        m.painter->want(std::move(want));
    }
}

void WaveTabs::read_if_changed(WaveView& v, bool known) {
    if (v.changed || known) impl_->again(v, false);
}

void WaveTabs::Impl::layout(WaveView& v, int x, int y, int w, int h, FrameDesc& fd, std::vector<WaveTileJob>& want, std::vector<WaveTileJob>& later) {
    const TabLooks lk = host.looks();
    Font& font = *lk.font;
    const Theme& theme = *lk.theme;
    const int cw = font.cell_w(), ch = font.cell_h();
    if (w < cw * 24 || h < ch * 6) return;
    if (v.changed && host.window_shown()) again(v, false);
    if (const std::string root = host.watch_root(); !root.empty() && v.heard_in != root && !is_remote(v.path)) {  // (watched since: heard as it is written too)
        host.hear(v.path);
        v.heard_in = root;
    }
    ++v.frames;
    v.looks = looks;
    v.x = x, v.y = y, v.w = w, v.h = h;
    const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
    const int pad_x = (w - static_cast<int>(cols) * cw) / 2, pad_y = (h - static_cast<int>(rows) * ch) / 2;
    v.pad_x = pad_x, v.pad_y = pad_y, v.cols = cols;
    // Columns: names, values at the cursor, then the traces to the right edge.
    const u32 edge = static_cast<u32>(std::max(1, (lk.look.edge - pad_x + cw - 1) / cw));
    if (v.started && !v.names_fit) {  // (the longest name, as the column says it: once, as the rows are first made)
        u32 longest = 0;
        for (size_t r = 0; r < v.rows.size() && r < 4096; ++r) {
            const WaveRow& row = v.rows[r];
            if (row.kind == WaveRow::kPlot) continue;
            std::string name = wave_row_name(v.items, row, *v.wave);
            if (row.kind == WaveRow::kSignal && row.member != ~0u && row.item < v.items.size())
                if (const std::string& g = v.items[row.item].name; !g.empty() && name.size() > g.size() + 1 && name.starts_with(g) && name[g.size()] == '.') name = name.substr(g.size() + 1);
            longest = std::max<u32>(longest, width_of(name) + row.depth * 2u + (row.kind == WaveRow::kGroup ? 2 : 0) + 2);
        }
        v.names_fit = std::max<u32>(longest, 1);
    }
    const u32 names_auto = std::clamp<u32>(cols / 5, 12, 40);
    v.name_cols = v.names_want ? std::clamp<u32>(v.names_want, kNamesLeast, std::max(kNamesLeast, cols / 2))
                               : std::max(names_auto, std::min<u32>(v.names_fit, std::max(names_auto, cols / 3)));
    v.names_x = x + pad_x + static_cast<int>(edge) * cw, v.names_cw = cw;
    v.value_cols = std::clamp<u32>(cols / 9, 8, 24);
    v.trace_col = edge + v.name_cols + 1 + v.value_cols + 1;
    // (A row of the assertions' failures under the ruler, once any are known.)
    v.fail_row = !v.flags.empty() && v.started && (v.now.done || v.now.settled) && rows > kRulerRows + kBottomRows + 2 ? 1 : 0;
    const u32 above = kRulerRows + v.fail_row;
    v.lane_rows = rows > above + kBottomRows ? rows - above - kBottomRows : 0;
    v.tx0 = x + pad_x + static_cast<int>(v.trace_col) * cw;
    v.tx1 = x + pad_x + static_cast<int>(cols - edge) * cw;
    v.ry0 = y + pad_y;
    v.ty0 = v.ry0 + static_cast<int>(above) * ch;
    v.ty1 = v.ty0 + static_cast<int>(v.lane_rows) * ch;
    if (v.tx1 <= v.tx0 + cw) return;
    peek(v);
    start(v, host);
    names_now(v, host);
    to_trigger(v);
    if (v.started) {
        if (v.want_to > v.want_from) {  // (the kept view's stretch, now that the width is known)
            v.left = v.want_from, v.tpp = (v.want_to - v.want_from) / v.trace_w();
            v.clamp();
            v.want_from = v.want_to = 0;
            ++v.gen;
        }
        if (v.fit) {
            const double was_l = v.left, was_t = v.tpp;
            v.fit_now();
            if (was_l != v.left || was_t != v.tpp) ++v.gen;
        }
        v.show_sel(v.lane_rows);
    }
    const Wave& wv = *v.wave;
    plots_again(v);
    // The cells: made again only when something they show has changed.
    u64 key = kFnvStart;
    key = mix(key, v.gen), key = mix(key, v.plots_gen), key = mix(key, cols), key = mix(key, rows), key = mix(key, font.generation());
    key = mix(key, std::bit_cast<u64>(v.left)), key = mix(key, std::bit_cast<u64>(v.tpp)), key = mix(key, v.fail_row);
    if (key != v.key) {
        std::shared_lock lock(v.wave->mu, std::try_to_lock);  // (the values at the cursor: if the load has the lock, next time)
        if (lock.owns_lock() || !v.started) {
            v.key = key;
            v.box.resize(cols, rows);
            const u32 bottom = rows - 1;
            const u32 vc = edge + v.name_cols + 1;
            u32 c = put(v.box, font, bottom, edge, leaf_of(v.path), ink::kStrong);
            std::string err = !v.open_error.empty() ? v.open_error : !v.fetch_error->empty() ? v.fetch_error->get() : v.now.error;
            const u32 room = cols > c + 3 + edge ? cols - c - 3 - edge : 1;
            if (v.now.writing && v.open_error.empty() && v.fetch_error->empty()) {
                c = put(v.box, font, bottom, c + 3, fit_text("Still being written: shown once its writer closes it", room), ink::kMuted);
            } else if (!v.now.header || !v.open_error.empty() || !v.fetch_error->empty() || (v.now.done && wv.vars.empty() && !err.empty())) {
                if (!err.empty()) c = put(v.box, font, bottom, c + 3, fit_text("Cannot show it: " + err, room), ink::kError);
                else c = put(v.box, font, bottom, c + 3, v.now.settled ? std::string("Nothing in it yet") : reading(v), ink::kMuted);
            } else {
                // (each part as long as it fits: none cut off at the tab's edge, the later ones dropped first)
                bool full = false;
                auto part = [&](const std::string& t, const Ink& in) {
                    if (full || c + 3 + width_of(t) + edge > cols) return void(full = true);
                    c = put(v.box, font, bottom, c + 3, t, in);
                };
                // (What a script, a model or a log is being asked; and what came of the one whose row is chosen.)
                const WaveSignal* on = v.sel < v.rows.size() ? wave_row_signal(v.items, v.rows[v.sel]) : nullptr;
                for (const WaveView::Decoder& d : v.decoders) {
                    if (d.line && d.job && d.line->line().kind == WaveLine::kRun) part("Comparing with " + v.kept_name + "\xE2\x80\xA6", ink::kAccent);
                    else if (d.line && d.job) part((d.line->line().kind == WaveLine::kTiming ? "Reading " : "Running ") + leaf_of(d.line->line().what) + "\xE2\x80\xA6", ink::kAccent);
                    else if (on && d.line && !d.line->said().empty() && std::ranges::find(d.vars, on->var) != d.vars.end())
                        c = put(v.box, font, bottom, c + 3, fit_text(d.line->said(), room), d.failed.empty() ? ink::kText : ink::kError);
                }
                part((wv.samples ? "samples " : "") + wv.time_text(v.now.start) + " to " + wv.time_text(v.now.end), ink::kMuted);
                if (wv.samples && v.now.done && !wv.windows.empty()) part(std::to_string(wv.windows.size() + 1) + " windows", ink::kMuted);
                // (Aliases, a module's port and the wire it is tied to, are one
                // lane and one row, under the name the dump gave it first:
                // said, so the rows are not counted short.)
                part(std::to_string(wv.lanes.size()) + (wv.lanes.size() == 1 ? " signal" : " signals") +
                         (wv.vars.size() > wv.lanes.size() ? " (+" + std::to_string(wv.vars.size() - wv.lanes.size()) + " aliases)" : std::string()),
                     ink::kMuted);
                if (v.load && v.load->size()) part(size_text(v.load->size()), ink::kMuted);
                if (!v.now.done && !v.now.settled) part(reading(v), ink::kMuted);
                else if (v.now.settled && v.load && v.load->grown()) part("Following it as it grows", ink::kMuted);
                if (!err.empty() && err != "stopped") c = put(v.box, font, bottom, c + 3, fit_text("Stopped: " + err, cols > c + 3 + edge ? cols - c - 3 - edge : 1), ink::kError);
                if (v.dropped) c = put(v.box, font, bottom, c + 3, std::to_string(v.dropped) + " kept rows not in the dump", ink::kWarning);
                if (!v.again_note.empty()) c = put(v.box, font, bottom, c + 3, fit_text(v.again_note, cols > c + 3 + edge ? cols - c - 3 - edge : 1), ink::kWarning);
                if (v.kept && v.kept != v.wave) {  // (compared with a run kept: how far, and whether it is still being worked out)
                    std::shared_lock klock(v.kept->mu, std::try_to_lock);
                    if (klock.owns_lock()) {
                        const std::string upto = compared_upto(v, [&](u64 t) { return wv.time_text(t); });
                        if (upto.starts_with(", which")) part(v.kept_name + " has no time in common with this run", ink::kWarning);
                        else if (!upto.empty()) part("Compared" + upto.substr(std::string_view(", compared").size()), ink::kWarning);
                    }
                    if (comparing(v)) part("Comparing with " + v.kept_name + "\xE2\x80\xA6", ink::kMuted);
                }
                const std::string across = wv.time_text(static_cast<u64>(std::llround(v.trace_w() * v.tpp))) + (wv.samples ? " samples across" : " across");
                if (c + 3 + width_of(across) + edge <= cols) put(v.box, font, bottom, cols - edge - width_of(across), across, ink::kMuted);
            }
            if (v.started) {
                // The cursor's time (and what is chosen), over the names and values.
                put(v.box, font, 0, edge, "Cursor", ink::kHeading);
                put(v.box, font, 0, vc, fit_text(wv.time_text(v.cursor), v.value_cols), ink::kAccent);
                if (v.ranging) {
                    put(v.box, font, 1, edge, "Chosen", ink::kHeading);
                    put(v.box, font, 1, vc, fit_text(wv.time_text(v.cursor > v.range_from ? v.cursor - v.range_from : v.range_from - v.cursor), v.value_cols), ink::kText);
                }
                // The ruler: times at steps of 1, 2 or 5, at least 12 cells apart.
                const double least = 12.0 * cw * v.tpp;
                u64 step = 1;
                for (u64 p = 1; step < least && p < (1ull << 62) / 10; p *= 10)
                    for (const u64 m : {1ull, 2ull, 5ull})
                        if (step < least) step = p * m;
                const long double step_s = static_cast<long double>(step) * wv.unit_mult * std::pow(10.0L, wv.unit_exp);
                int unit = -15;
                while (unit < 0 && step_s >= std::pow(10.0L, unit + 3)) unit += 3;
                const u64 first = static_cast<u64>(std::ceil(std::max(0.0, v.left) / static_cast<double>(step))) * step;
                u32 free_col = v.trace_col;
                for (u64 t = first; v.x_of(static_cast<double>(t)) < v.tx1 && t >= first; t += step) {
                    const double px = v.x_of(static_cast<double>(t));
                    const u32 col = static_cast<u32>(std::max(0.0, std::ceil((px - x - pad_x + 0.4 * cw) / cw)));  // (just after its tick)
                    const std::string label = ruler_text(wv, t, unit);
                    if (col < free_col || col + width_of(label) > cols - edge) continue;
                    free_col = put(v.box, font, 0, col, label, ink::kMuted) + 2;
                }
                // Along the second row: an ILA capture's triggers (T), markers and the
                // windows after a capture's first (w2, w3...), each where it falls if
                // there is room for it, a trigger and a marker with how far it is from
                // the cursor.
                std::vector<u8> used(cols, 0);
                auto along = [&](u64 t, std::string label, Ink in) {
                    const double px = v.x_of(static_cast<double>(t));
                    if (px < v.tx0 || px >= v.tx1) return;
                    const u32 col = static_cast<u32>(std::max(0.0, std::ceil((px - x - pad_x) / cw)));
                    if (col >= cols - edge) return;
                    label = fit_text(label, cols - edge - col);
                    const u32 end = std::min<u32>(cols, col + width_of(label) + 2);
                    for (u32 u = col > 0 ? col - 1 : 0; u < end; ++u)
                        if (used[u]) return;
                    put(v.box, font, 1, col, label, in);
                    std::fill(used.begin() + col, used.begin() + end, 1);
                };
                if (v.now.done)
                    for (const u64 t : wv.triggers) along(t, t == v.cursor ? std::string("T") : "T " + delta_text(wv, v.cursor, t), kTriggerInk);
                if (v.now.done || v.now.settled)  // (a dump read to its end, or as far as it has been written)
                    for (const auto& [tp, name] : v.flags)
                        if (u64 t = 0; wv.time_of(tp.digits, tp.frac, tp.unit, tp.mult, tp.exp, &t)) along(t, "!" + name, kTriggerInk);
                for (u32 k = 0; k < 26; ++k)
                    if (v.marked & (1u << k)) along(v.marks[k], std::string(1, static_cast<char>('a' + k)) + (v.marks[k] != v.cursor ? " " + delta_text(wv, v.cursor, v.marks[k]) : ""), kMarkInk);
                if (v.now.done)
                    for (size_t i = 0; i < wv.windows.size(); ++i) along(wv.windows[i], "w" + std::to_string(i + 2), ink::kMuted);
                // The assertions' row: how many failed, the last at or before
                // the cursor, and each one's name after its mark, where it fits.
                if (v.fail_row) {
                    const u32 at = kRulerRows;
                    const std::vector<std::pair<u64, std::string>> fails = fail_times(v);
                    put(v.box, font, at, edge, fit_text("Assertions (" + std::to_string(fails.size()) + " failed)", v.name_cols), ink::kError);
                    std::string last = "none yet";
                    for (const auto& [t, name] : fails)
                        if (t <= v.cursor) last = name;
                    put(v.box, font, at, vc, fit_text(last, v.value_cols), last == "none yet" ? ink::kMuted : ink::kError);
                    u32 open_col = v.trace_col;
                    for (const auto& [t, name] : fails) {
                        const double px = v.x_of(static_cast<double>(t));
                        if (px < v.tx0 || px >= v.tx1) continue;
                        const u32 col = static_cast<u32>(std::max(0.0, std::ceil((px - x - pad_x) / cw))) + 1;  // (after its mark)
                        if (col < open_col || col >= cols - edge) continue;
                        open_col = put(v.box, font, at, col, fit_text(name, cols - edge - col), ink::kError) + 2;
                    }
                }
                // A row each: its name (indented), and its value at the cursor.
                std::string value;
                const char* open_mark = font.can_draw(0x25BE) ? "\xE2\x96\xBE " : "v ";
                const char* shut_mark = font.can_draw(0x25B8) ? "\xE2\x96\xB8 " : "> ";
                for (u32 r = 0; r < v.lane_rows && v.top + r < v.rows.size(); ++r) {
                    const WaveRow& row = v.rows[v.top + r];
                    const u32 at = above + r;
                    const u32 indent = std::min<u32>(row.depth * 2u, v.name_cols / 2);
                    if (row.kind == WaveRow::kPlot) {
                        // (Under a plot: its scale, its head on its first row and its foot on its last.)
                        const WaveSignal* s = wave_row_signal(v.items, row);
                        if (s && s->var < wv.vars.size() && (row.bit == 1 || row.bit + 1u == s->fmt.analog)) {
                            double lo, hi;
                            plot_scale(v, wv.vars[s->var].lane, s->fmt, &lo, &hi);
                            const std::string label = (row.bit == 1 ? "\xE2\x86\x91 " : "\xE2\x86\x93 ") + plot_label(row.bit == 1 ? hi : lo);
                            put(v.box, font, at, vc, fit_text(font.can_draw(0x2191) ? label : label.substr(4), v.value_cols), ink::kMuted);
                            // (The model drawn behind it, in its colour.)
                            if (const WaveView::Decoder* d = row.bit == 1 ? model_behind(v, wv.vars[s->var].lane, s->fmt) : nullptr)
                                put(v.box, font, at, edge + indent, fit_text("and " + wv.vars[d->vars[0]].name, v.name_cols - indent), Ink{kColourInk + 5, 0});
                        }
                        const bool chosen = v.vrow >= 0 && static_cast<i64>(v.top + r) >= std::min<i64>(v.vrow, v.sel) && static_cast<i64>(v.top + r) <= std::max<i64>(v.vrow, v.sel);
                        if (v.top + r == v.sel || chosen) v.box.select_row(at);
                        continue;
                    }
                    std::string name = wave_row_name(v.items, row, wv);
                    // (A group's signal in the scope the group is named for:
                    // its name under it without the scope's, "q[3:0]" under
                    // counter_tb, as the column has the room for the rest.)
                    if (row.kind == WaveRow::kSignal && row.member != ~0u && row.item < v.items.size())
                        if (const std::string& g = v.items[row.item].name; !g.empty() && name.size() > g.size() + 1 && name.starts_with(g) && name[g.size()] == '.')
                            name = name.substr(g.size() + 1);
                    Ink ink = ink::kText;
                    if (row.kind == WaveRow::kGroup) {
                        const WaveItem& it = v.items[row.item];
                        name = (it.open ? open_mark : shut_mark) + name + (it.open ? "" : " (" + std::to_string(it.members.size()) + ")");
                        ink = ink::kHeading;
                    } else if (row.kind == WaveRow::kBit) {
                        ink = ink::kMuted;
                    }
                    if (const u8 colour = wave_row_colour(v.items, row); colour && colour <= kWaveColours) ink.ink = kColourInk + colour;  // (its colour, as bold as it was)
                    // (Compared with a run kept: a mark before a signal that differs from it.)
                    if (v.kept && v.kept != v.wave && row.kind != WaveRow::kGroup && lock.owns_lock()) {
                        std::shared_lock klock(v.kept->mu, std::try_to_lock);
                        const Lane *la = nullptr, *lb = nullptr;
                        if (klock.owns_lock())
                            if (const WaveView::Counterpart* pair = counterpart(v, row, &la, &lb); pair && pair->differ) {
                                name = (font.can_draw(0x2260) ? "\xE2\x89\xA0 " : "~ ") + name;
                                ink = ink::kWarning;
                            }
                    }
                    put(v.box, font, at, edge + indent, row.kind == WaveRow::kGroup ? fit_middle(name, v.name_cols - indent) : fit_text(name, v.name_cols - indent, row.kind == WaveRow::kSignal), ink);
                    if (const WaveSignal* s = wave_row_signal(v.items, row); s && s->var < wv.vars.size() && wv.vars[s->var].lane < v.absent.size() && v.absent[wv.vars[s->var].lane]) {
                        put(v.box, font, at, vc, fit_text("\xE2\x80\xA6", v.value_cols), ink::kMuted);  // (another machine's, coming)
                    } else if (s && s->var < wv.vars.size() && lock.owns_lock()) {
                        const Lane& lane = wv.lanes[wv.vars[s->var].lane];
                        const u64 i = lane.at(v.cursor);
                        const WaveFormat f = wave_row_format(v.items, row);
                        wave_value(lane, i, f, &value);
                        const bool odd = i != ~0ull && lane.kind() == LaneKind::kBits && lane.has_xz() && (f.bit >= 0 ? lane.xz(i, static_cast<u32>(f.bit), 1) != 0 : [&] {
                            for (u32 b = 0; b < lane.width(); b += 64)
                                if (lane.xz(i, b, std::min<u32>(64, lane.width() - b))) return true;
                            return false;
                        }());
                        put(v.box, font, at, vc, fit_text(value, v.value_cols), odd ? ink::kWarning : ink::kText);
                    }
                    const bool chosen = v.vrow >= 0 && static_cast<i64>(v.top + r) >= std::min<i64>(v.vrow, v.sel) && static_cast<i64>(v.top + r) <= std::max<i64>(v.vrow, v.sel);
                    if (v.top + r == v.sel || chosen) v.box.select_row(at);
                }
                // A key waiting for its second: said where Vim says it.
                if (v.pending) put(v.box, font, bottom, cols - edge - 1, std::string(1, v.pending), ink::kAccent);
            }
        }
    }
    Popup& q = fd.popups[fd.popup_count++];
    q = Popup{};
    q.x = x, q.y = y, q.w = w, q.h = h;
    q.pad_x = pad_x, q.pad_y = pad_y;
    q.cols = v.box.cols, q.rows = v.box.rows;
    q.cells = v.box.cells.data();
    q.border_px = 0;
    q.bg = theme.bg;
    q.palette = &palette[0][0];
    if (!v.started) return;
    // Pictures over the cells: tiles (or stand-ins), then the lines.
    const int clip[4] = {v.tx0, v.ty0, v.tx1, v.ty1};
    auto picture = [&](u32 image, double x0, double y0, double x1, double y1, const int* cut, float opacity = 1) {
        if (!image || fd.picture_count >= std::size(fd.pictures)) return;
        PictureDraw& d = fd.pictures[fd.picture_count++];
        d = PictureDraw{};
        d.image = image;
        d.rect[0] = static_cast<float>(x0), d.rect[1] = static_cast<float>(y0), d.rect[2] = static_cast<float>(x1), d.rect[3] = static_cast<float>(y1);
        std::copy(cut, cut + 4, d.clip);
        d.after = fd.popup_count;
        d.opacity = opacity;
        d.clear = true;  // (a tile is see-through where nothing is drawn)
    };
    v.sharp = v.stretched = v.missing = 0;
    const double tpp_bits = v.tpp;
    const i64 kmin = static_cast<i64>(std::floor(v.left / v.tpp / kWaveTile)), kmax = static_cast<i64>(std::floor((v.left + v.trace_w() * v.tpp) / v.tpp / kWaveTile));
    const u32 b0 = v.top / kWaveTileRows, b1 = v.lane_rows ? (v.top + v.lane_rows - 1) / kWaveTileRows : b0;
    const bool progressed_done = v.now.done;
    std::shared_lock pyramid_lock(v.wave->mu, std::defer_lock);  // (the plots' pyramids carried on: if the load has the lock, next time)
    std::vector<u32> lanes_on_show;  // (another machine's dump: the lanes on show, had first)
    // (A plot's pyramid, carried on to the lane's changes now.)
    auto pyramid = [&](u32 lane, const WaveFormat& f) -> std::shared_ptr<const WaveRange> {
        const bool real = f.radix == WaveRadix::kFloat;
        const bool sign = f.radix == WaveRadix::kSigned || (f.radix == WaveRadix::kFixed && f.sign);
        const u8 frac = f.radix == WaveRadix::kFixed ? f.frac : 0;
        std::shared_ptr<const WaveRange>& py = v.pyramids[mix(mix(lane, real ? 3 : sign ? 1 : 2), frac)];
        if (!py) py = std::make_shared<const WaveRange>(sign, frac, real);
        if (pyramid_lock.owns_lock() || pyramid_lock.try_lock())
            if (py->size() < wv.lanes[lane].size()) py = py->extended(py, wv.lanes[lane]);
        return py;
    };
    for (u32 b = b0; b <= b1 && b * kWaveTileRows < v.rows.size(); ++b) {
        const u32 r0 = b * kWaveTileRows, r1 = std::min<u32>(r0 + kWaveTileRows, static_cast<u32>(v.rows.size()));
        std::vector<WaveTileRow> trows(r1 - r0);
        u64 rows_key = mix(looks->key, static_cast<u64>(ch));
        for (u32 r = r0; r < r1; ++r) {
            WaveTileRow& tr = trows[r - r0];
            if (const WaveSignal* s = wave_row_signal(v.items, v.rows[r]); s && s->var < wv.vars.size()) {
                tr.lane = wv.vars[s->var].lane;
                tr.fmt = wave_row_format(v.items, v.rows[r]);
                tr.colour = wave_row_colour(v.items, v.rows[r]);
                if (tr.fmt.analog) {
                    tr.part = v.rows[r].kind == WaveRow::kPlot ? static_cast<u8>(v.rows[r].bit) : 0;
                    plot_scale(v, tr.lane, tr.fmt, &tr.lo, &tr.hi);
                    tr.range = pyramid(tr.lane, tr.fmt);
                    if (const WaveView::Decoder* d = model_behind(v, tr.lane, tr.fmt)) {
                        tr.over = wv.vars[d->vars[0]].lane;
                        tr.over_colour = 5;
                        tr.over_range = pyramid(tr.over, {});
                    }
                }
            }
            rows_key = row_key(rows_key, tr);
            if (tr.lane < v.absent.size() && wave_row_signal(v.items, v.rows[r])) {
                if (v.absent[tr.lane]) rows_key = mix(rows_key, 0xab5e47);  // (painted again once it comes)
                lanes_on_show.push_back(tr.lane);
            }
        }
        const double by0 = v.ty0 + (static_cast<double>(r0) - v.top) * ch, by1 = by0 + static_cast<double>(r1 - r0) * ch;
        for (i64 k = std::max<i64>(0, kmin - 1); k <= kmax + 1; ++k) {
            const bool on_show = k >= kmin && k <= kmax;
            const u64 tkey = mix(mix(rows_key, std::bit_cast<u64>(tpp_bits)), static_cast<u64>(k));
            auto job = [&] {
                WaveTileJob j;
                j.key = tkey, j.rows_key = rows_key, j.owner = v.doc;
                j.wave = v.wave, j.looks = looks, j.rows = trows;
                j.tpp = v.tpp, j.k = k, j.row_h = ch;
                wave_tile_times(v.tpp, k, &j.t0, &j.t1);
                return j;
            };
            const double sx0 = std::round(v.tx0 + static_cast<double>(k) * kWaveTile - v.left / v.tpp);
            const auto it = v.tiles.find(tkey);
            if (it != v.tiles.end()) {
                WaveView::Tile& t = it->second;
                t.used = v.frames;
                // (Painted while the dump was being read: again, once more of it has come.)
                const bool stale = t.upto != ~0ull && (t.upto < t.t1 || t.again) && (progressed_done || v.now.reached > t.upto);
                if (stale) (on_show ? want : later).push_back(job());
                if (on_show) {
                    picture(t.image, sx0, by0, sx0 + t.w, by0 + t.h, clip);
                    ++v.sharp;
                }
                continue;
            }
            (on_show ? want : later).push_back(job());
            if (!on_show) continue;
            ++v.missing;
            // Stand-ins: tiles of these rows at other zooms, over this one's place, stretched.
            const int cut[4] = {std::max(v.tx0, static_cast<int>(sx0)), std::max(v.ty0, static_cast<int>(by0)), std::min(v.tx1, static_cast<int>(sx0) + kWaveTile),
                                std::min(v.ty1, static_cast<int>(by1))};
            if (cut[2] <= cut[0] || cut[3] <= cut[1]) continue;
            const double ta = v.left + (cut[0] - v.tx0) * v.tpp, tb = v.left + (cut[2] - v.tx0) * v.tpp;
            std::vector<WaveView::Tile*> under;
            for (auto& [kk, t] : v.tiles)
                if (t.rows_key == rows_key && t.tb > ta && t.ta < tb) under.push_back(&t);
            std::ranges::sort(under, [&](const WaveView::Tile* a, const WaveView::Tile* c) { return std::fabs(std::log(a->tpp / v.tpp)) > std::fabs(std::log(c->tpp / v.tpp)); });
            if (under.size() > 4) under.erase(under.begin(), under.end() - 4);
            for (WaveView::Tile* t : under) {
                picture(t->image, v.x_of(t->ta), by0, v.x_of(t->tb), by0 + t->h, cut);
                t->used = v.frames;
                ++v.stretched;
            }
        }
    }
    if (v.load && !v.absent.empty()) {
        lanes_on_show.insert(lanes_on_show.end(), v.asked.begin(), v.asked.end());
        v.load->want(std::move(lanes_on_show));
    }
    // Timing violations: a band over each signal they are of, from the first
    // of the two changes to the second (some pixels wide at least, those
    // that touch drawn as one).
    for (const WaveView::Decoder& d : v.decoders) {
        if (!d.line || d.on != v.wave.get() || d.line->bands().empty()) continue;
        const u32 bad = dot_of(gpu, dots, theme.palette[kInkDiagnostic]);
        const double least = std::max(3.0, std::round(3.0 * static_cast<double>(lk.scale)));
        for (u32 r = 0; r < v.lane_rows && v.top + r < v.rows.size(); ++r) {
            const WaveRow& row = v.rows[v.top + r];
            const WaveSignal* s = wave_row_signal(v.items, row);
            const auto of = s && s->var < wv.vars.size() ? d.line->bands().find(wv.vars[s->var].lane) : d.line->bands().end();
            if (of == d.line->bands().end()) continue;
            const double top = v.ty0 + static_cast<double>(r) * ch;
            double from = 0, to = -1;
            const auto flush = [&] {
                if (to >= from && to > v.tx0 && from < v.tx1) picture(bad, from, top, to, top + ch, clip, 0.4f);
            };
            for (const WaveLineRun::Band& b : of->second) {
                if (row.kind == WaveRow::kBit && b.bit >= 0 && static_cast<u32>(b.bit) != row.bit) continue;
                const double x0 = std::round(v.x_of(static_cast<double>(b.from))), x1 = std::max(x0 + least, std::round(v.x_of(static_cast<double>(b.to))));
                if (x0 >= v.tx1) break;
                if (to >= from && x0 <= to + 1) to = std::max(to, x1);
                else flush(), from = x0, to = x1;
            }
            flush();
        }
    }
    // The ruler's ticks, the markers, a stretch chosen and the cursor: one-pixel pictures stretched.
    const int lw = std::max(1, static_cast<int>(std::lround(lk.scale)));
    const int all[4] = {v.tx0, v.ry0, v.tx1, v.ty1};
    {
        const double least = 12.0 * cw * v.tpp;
        u64 step = 1;
        for (u64 p = 1; step < least && p < (1ull << 62) / 10; p *= 10)
            for (const u64 m : {1ull, 2ull, 5ull})
                if (step < least) step = p * m;
        const u64 first = static_cast<u64>(std::ceil(std::max(0.0, v.left) / static_cast<double>(step))) * step;
        const u32 tick = dot_of(gpu, dots, theme.palette[kInkMuted]);
        for (u64 t = first; v.x_of(static_cast<double>(t)) < v.tx1 && t >= first; t += step) {
            const double px = std::round(v.x_of(static_cast<double>(t)));
            picture(tick, px, v.ry0 + ch / 4.0, px + lw, v.ry0 + ch, all, 0.7f);
        }
    }
    if (v.ranging) {
        const double a = std::round(v.x_of(static_cast<double>(std::min(v.cursor, v.range_from)))), b = std::round(v.x_of(static_cast<double>(std::max(v.cursor, v.range_from))));
        picture(dot_of(gpu, dots, theme.sel), a, v.ry0, std::max(a + lw, b), v.ty1, all, 0.35f);
    }
    // (A line down the traces at a time: one out of view, or where the last
    // one is, takes no picture; nor do any the last few, the markers' and the
    // cursor's.)
    double last_px = -1;
    const auto in_view = [&](double px) { return px + lw > v.tx0 && px < v.tx1; };
    const auto line_at = [&](u32 ink, u64 t, float opacity) {
        const double px = std::round(v.x_of(static_cast<double>(t)));
        if (!in_view(px) || px == last_px || fd.picture_count + 32 > std::size(fd.pictures)) return;
        picture(ink, last_px = px, v.ry0 + ch, px + lw, v.ty1, all, opacity);
    };
    if (v.now.done) {  // (an ILA capture's windows, then its triggers)
        const u32 win = dot_of(gpu, dots, theme.palette[kInkMuted]), trig = dot_of(gpu, dots, theme.palette[kTriggerInk.ink]);
        for (const u64 t : wv.windows) line_at(win, t, 0.6f);
        last_px = -1;
        for (const u64 t : wv.triggers) line_at(trig, t, 1);
    }
    if (v.now.done || v.now.settled) {  // (the assertions' failures: a dump read to its end, or as far as it has been written)
        const u32 trig = dot_of(gpu, dots, theme.palette[kTriggerInk.ink]);
        last_px = -1;
        for (const auto& [tp, name] : v.flags) {
            u64 t = 0;
            if (!wv.time_of(tp.digits, tp.frac, tp.unit, tp.mult, tp.exp, &t)) continue;
            const double px = std::round(v.x_of(static_cast<double>(t)));
            if (!in_view(px) || px == last_px || fd.picture_count + 32 > std::size(fd.pictures)) continue;
            last_px = px;
            picture(trig, px, v.ry0 + ch, px + lw, v.ty1, all, 0.7f);
            if (v.fail_row && px >= v.tx0) {  // (and a block on the assertions' row, as wide as half a cell)
                const double top = v.ry0 + static_cast<double>(kRulerRows) * ch;
                picture(trig, px - cw / 4.0, top + ch / 5.0, px + cw / 4.0 + lw, top + ch - ch / 5.0, all);
            }
        }
    }
    const u32 mark = dot_of(gpu, dots, theme.palette[kMarkInk.ink]);
    for (u32 k = 0; k < 26; ++k)
        if (v.marked & (1u << k)) {
            const double px = std::round(v.x_of(static_cast<double>(v.marks[k])));
            picture(mark, px, v.ry0 + ch, px + lw, v.ty1, all);
        }
    const double cx = std::round(v.x_of(static_cast<double>(v.cursor)));
    picture(dot_of(gpu, dots, theme.palette[kInkAccent]), cx, v.ry0, cx + lw, v.ty1, all);
    // The tiles least lately drawn let go, past the budget.
    if (v.tile_bytes > kTileBudget) {
        std::vector<std::pair<u64, u64>> by_use;
        for (const auto& [kk, t] : v.tiles) by_use.emplace_back(t.used, kk);
        std::ranges::sort(by_use);
        for (const auto& [used, kk] : by_use) {
            if (v.tile_bytes <= kTileBudget || used >= v.frames) break;
            v.drop(v.tiles[kk]);
            v.tiles.erase(kk);
        }
    }
    // The view kept, once it has been changed by hand.
    keep_view(v);
}

void WaveTabs::Impl::keep_view(WaveView& v) {
    if (!v.touched || !v.started || !v.wave || v.view_unread) return;
    // (Made only when something it says may have changed: `gen` counts the
    // rows', the marks' and the names' changes, as it does for the cells.)
    u64 key = mix(mix(mix(kFnvStart, v.gen), v.cursor), v.names_want);
    key = mix(mix(key, std::bit_cast<u64>(v.left)), std::bit_cast<u64>(v.tpp));
    key = mix(mix(key, static_cast<u64>(v.tx1 - v.tx0)), v.fit);
    if (key == v.kept_key) return;
    v.kept_key = key;
    std::string text = wave_view_json(*v.wave, saved_of(v));
    if (text != v.written) {
        v.written = text;
        post({v.doc, v.view_path, std::move(text), true});
    }
}

void WaveTabs::keep(std::span<WaveView* const> all) {
    for (WaveView* v : all) impl_->keep_view(*v);
}

bool WaveTabs::hit(const WaveView& v, int px, int py) { return px >= v.x && py >= v.y && px < v.x + v.w && py < v.y + v.h; }

namespace {

// The change after (or before) the cursor of a row: a bus's next value, a
// bit's next level (a bit of a bus opened: where that bit changes).
bool next_change(const Wave& w, const std::vector<WaveItem>& items, const WaveRow& row, u64 from, bool forward, u64* out) {
    const WaveSignal* s = wave_row_signal(items, row);
    if (!s || s->var >= w.vars.size()) return false;
    const Lane& lane = w.lanes[w.vars[s->var].lane];
    if (row.kind != WaveRow::kBit) return forward ? lane.next_change(from, out) : lane.prev_change(from, out);
    const u64 here = lane.at(from);
    const Bit level = here == ~0ull ? Bit::kX : lane.bit(here, row.bit);
    if (forward) {
        for (u64 i = here == ~0ull ? 0 : here + 1; i < lane.size(); ++i)
            if (lane.bit(i, row.bit) != level || here == ~0ull) return *out = lane.time(i), true;
        return false;
    }
    // Back: to the start of the level the cursor is in, or (at it) of the one before.
    if (here == ~0ull) return false;
    u64 i = here;
    while (i > 0 && lane.bit(i - 1, row.bit) == level) --i;
    if (lane.time(i) < from) return *out = lane.time(i), true;
    if (i == 0) return false;
    const Bit before = lane.bit(i - 1, row.bit);
    u64 j = i - 1;
    while (j > 0 && lane.bit(j - 1, row.bit) == before) --j;
    return *out = lane.time(j), true;
}

// * and #: the start of the next run of the value at the cursor on a row,
// after the run the cursor is in (or of the last run of it before that
// one), as Vim's * and # find the word under the cursor. The value is the
// row's bits, x and z among them (x matches x alone, z z alone, a value
// partly x the same bits x), or a real's, or a string; a bit of a bus
// opened, that bit. False, with why in `why`, if there is none, or nothing
// to look for (a group's heading, an event, before the row's first change).
bool same_value(const Wave& w, const std::vector<WaveItem>& items, const WaveRow& row, u64 from, bool forward, u64* out, std::string* why) {
    const WaveSignal* s = wave_row_signal(items, row);
    if (!s || s->var >= w.vars.size()) return *why = "A group has no value of its own to look for", false;
    const Lane& lane = w.lanes[w.vars[s->var].lane];
    if (lane.kind() == LaneKind::kEvent) return *why = "An event has no value to look for", false;
    const u64 i = lane.at(from);
    if (i == ~0ull) return *why = "The row has no value at the cursor yet", false;
    const u32 bit = row.kind == WaveRow::kBit ? row.bit : 0, n = row.kind == WaveRow::kBit ? 1 : lane.stride();
    const u64 j = forward ? lane.same_next(i, bit, n) : lane.same_prev(i, bit, n);
    if (j == ~0ull) {
        std::string value;
        wave_value(lane, i, wave_row_format(items, row), &value);
        if (value.empty() || value.find(' ') != std::string::npos) value = "\"" + value + "\"";
        *why = std::string(forward ? "No later time with " : "No earlier time with ") + value;
        return false;
    }
    *out = lane.time(j);
    return true;
}

// f and F: the next time (or the last before the cursor) where an
// expression of the dump's signals becomes true, from false: `state ==
// IDLE`, `data > 'h10 && valid`. A name is a signal's path, or its path
// from the scope of the row chosen (or a scope around it), or the end of
// any signal's path (those on the rows first); else one of the names given
// to a signal's values (IDLE). Each signal's value is all its bits,
// unsigned; one with x or z in them makes what uses it unknown, which is
// not true. A walk through the changes of the signals it names, from the
// cursor. False, with why, if it is not an expression, names nothing the
// dump has, or is never true there.
bool find_where(const WaveView& v, const std::string& text, bool forward, u64* out, std::string* why) {
    const Wave& w = *v.wave;
    HdlExpr e;
    std::string err;
    if (!e.parse(text, &err)) return *why = "Not an expression (" + err + "): " + text, false;
    std::string scope;  // (the row chosen's scope)
    if (v.sel < v.rows.size())
        if (const WaveSignal* s = wave_row_signal(v.items, v.rows[v.sel]); s && s->var < w.vars.size()) {
            scope = w.path(s->var);
            scope.resize(scope.rfind('.') == std::string::npos ? 0 : scope.rfind('.'));
        }
    std::vector<u32> listed;
    for (const WaveItem& it : v.items) {
        if (!it.group) listed.push_back(it.sig.var);
        for (const WaveSignal& m : it.members) listed.push_back(m.var);
    }
    struct Name {
        i64 var = -1;   // a signal's, or
        u64 value = 0;  // a constant's (a name given to a value)
    };
    std::map<std::string, Name> named;
    for (const std::string& n : e.names()) {
        i64 var = w.find(n);
        for (std::string at = scope; var < 0 && !at.empty();) {
            var = w.find(at + "." + n);
            const size_t dot = at.rfind('.');
            at.resize(dot == std::string::npos ? 0 : dot);
        }
        auto ends = [&](u32 x) {
            const std::string p = w.path(x);
            return p.size() > n.size() && p.ends_with(n) && p[p.size() - n.size() - 1] == '.';
        };
        for (const u32 x : listed)
            if (var < 0 && x < w.vars.size() && ends(x)) var = x;
        for (u32 x = 0; var < 0 && x < w.vars.size(); ++x)
            if (ends(x)) var = x;
        if (var >= 0) {
            const Lane& lane = w.lanes[w.vars[static_cast<size_t>(var)].lane];
            if (lane.kind() != LaneKind::kBits) return *why = n + " is not a signal of bits (a real, a string or an event): it cannot be compared", false;
            named[n].var = var;
            continue;
        }
        bool found = false;
        for (const auto& [path, en] : v.enums)
            for (const auto& [value, name] : en->names)
                if (!found && name == n) named[n].value = value, found = true;
        if (!found) return *why = "No signal or name of a value " + n + " in the dump", false;
    }
    std::vector<const Lane*> lanes;
    for (const auto& [n, x] : named)
        if (x.var >= 0)
            if (const Lane* l = &w.lanes[w.vars[static_cast<size_t>(x.var)].lane]; std::ranges::find(lanes, l) == lanes.end()) lanes.push_back(l);
    if (lanes.empty()) return *why = "It names no signal: " + text, false;
    auto value_of = [&](const std::string& n, u64 i, HdlBits* x) {
        const Name& nm = named.at(n);
        return nm.var >= 0 ? wave_bits(w, static_cast<u32>(nm.var), i, x) : (x->low = nm.value, true);
    };
    if (!e.selects_there([&](const std::string& n, HdlBits* x) { return value_of(n, ~0ull, x); }, why)) return false;
    auto truth = [&](u64 t) {
        HdlBits r;
        return e.eval_bits([&](const std::string& n, HdlBits* x) {
            const i64 var = named.at(n).var;
            return value_of(n, var < 0 ? 0 : w.lanes[w.vars[static_cast<size_t>(var)].lane].at(t), x);
        }, &r) && r.any();
    };
    constexpr u64 kMost = 4'000'000;  // (changes looked through)
    if (forward) {
        u64 t = v.cursor;
        bool before = truth(t);
        for (u64 n = 0; n < kMost; ++n) {
            u64 next = ~0ull;
            for (const Lane* l : lanes)
                if (u64 x = 0; l->next_change(t, &x)) next = std::min(next, x);
            if (next == ~0ull) return *why = "No later time where " + text, false;
            const bool now = truth(next);
            if (now && !before) return *out = next, true;
            before = now, t = next;
        }
        return *why = "Not found where " + text + " in " + std::to_string(kMost) + " changes, to " + w.time_text(t), false;
    }
    // (back: the stretch the cursor is in, then each before it, to one where it becomes true)
    u64 seg = 0;
    bool any = false;
    for (const Lane* l : lanes)
        if (const u64 i = l->at(v.cursor); i != ~0ull) seg = std::max(seg, l->time(i)), any = true;
    if (!any) return *why = "No earlier time where " + text, false;
    bool in = truth(seg);
    for (u64 n = 0; n < kMost; ++n) {
        u64 prev = 0;
        bool has = false;
        for (const Lane* l : lanes)
            if (u64 x = 0; l->prev_change(seg, &x)) prev = has ? std::max(prev, x) : x, has = true;
        if (!has) {
            if (in && seg < v.cursor) return *out = seg, true;
            return *why = "No earlier time where " + text, false;
        }
        const bool then = truth(prev);
        if (in && !then && seg < v.cursor) return *out = seg, true;
        seg = prev, in = then;
    }
    return *why = "Not found where " + text + " in " + std::to_string(kMost) + " changes, back to " + w.time_text(seg), false;
}

}  // namespace

// What a key or a command does to a wave tab.
void WaveTabs::Impl::act(WaveView& v, int act) {
    if (!v.started) return;
    const Wave& w = *v.wave;
    const double view = v.trace_w() * v.tpp;
    const double about = static_cast<double>(v.cursor) >= v.left && static_cast<double>(v.cursor) <= v.left + view ? static_cast<double>(v.cursor) : v.left + view / 2;
    const WaveRow* row = v.sel < v.rows.size() ? &v.rows[v.sel] : nullptr;
    WaveSignal* sig = row ? wave_row_signal(v.items, *row) : nullptr;
    auto edited = [&] {
        rows_again(v);
        v.touched = true;
    };
    switch (act) {
        case kWavePanLeft: case kWavePanRight: case kWavePageLeft: case kWavePageRight:
            v.left += (act == kWavePanLeft || act == kWavePageLeft ? -1 : 1) * (act == kWavePanLeft || act == kWavePanRight ? 0.1 : 1.0) * view;
            v.fit = false;
            v.clamp();
            break;
        case kWaveZoomIn: v.zoom(2, about); break;
        case kWaveZoomOut: v.zoom(0.5, about); break;
        case kWaveFit: v.fit = true; v.fit_now(); break;
        // (A plot's rows under it are its own: stepped over.)
        case kWaveDown: {
            u32 to = v.sel + 1;
            while (to < v.rows.size() && v.rows[to].kind == WaveRow::kPlot) ++to;
            if (to < v.rows.size()) v.sel = to;
            break;
        }
        case kWaveUp:
            if (v.sel > 0) --v.sel;
            while (v.sel > 0 && v.rows[v.sel].kind == WaveRow::kPlot) --v.sel;
            break;
        case kWaveMoveDown: case kWaveMoveUp: {
            if (!row || row->kind == WaveRow::kBit) break;
            const int by = act == kWaveMoveDown ? 1 : -1;
            v.remember();
            if (row->member != ~0u) {  // within its group
                std::vector<WaveSignal>& m = v.items[row->item].members;
                const i64 to = static_cast<i64>(row->member) + by;
                if (to < 0 || to >= static_cast<i64>(m.size())) return v.undo.pop_back();
                std::swap(m[row->member], m[static_cast<size_t>(to)]);
            } else {
                const i64 to = static_cast<i64>(row->item) + by;
                if (to < 0 || to >= static_cast<i64>(v.items.size())) return v.undo.pop_back();
                std::swap(v.items[row->item], v.items[static_cast<size_t>(to)]);
            }
            const WaveRow was = *row;
            edited();
            // (The same row chosen, where it is now.)
            for (u32 r = 0; r < v.rows.size(); ++r) {
                const WaveRow& n = v.rows[r];
                const bool same = was.member != ~0u ? n.item == was.item && n.member == static_cast<u32>(static_cast<i64>(was.member) + by) && n.kind == was.kind
                                                     : n.item == static_cast<u32>(static_cast<i64>(was.item) + by) && n.member == ~0u && n.kind == was.kind;
                if (same) {
                    v.sel = r;
                    break;
                }
            }
            break;
        }
        case kWaveNext: case kWavePrev: {
            if (!row) break;
            u64 t = 0;
            std::shared_lock lock(v.wave->mu);
            if (next_change(w, v.items, *row, v.cursor, act == kWaveNext, &t)) {
                v.cursor = t;
                v.show_time(t);
                v.touched = true;
            }
            break;
        }
        case kWaveSameNext: case kWaveSamePrev: {
            if (!row) break;
            u64 t = 0;
            std::string why;
            bool found = false;
            {
                std::shared_lock lock(v.wave->mu);
                found = same_value(w, v.items, *row, v.cursor, act == kWaveSameNext, &t, &why);
            }
            if (!found) {
                host.notify(why);
                break;
            }
            v.cursor = t;
            v.show_time(t);
            v.touched = true;
            break;
        }
        case kWaveFindNext: case kWaveFindPrev: {
            const bool forward = act == kWaveFindNext;
            host.ask_text(v.doc, std::string(forward ? "The next" : "The previous") + " time where (state == IDLE, data > 'h10 && valid)", v.find, [this, forward](WaveView& d, const std::string& s) -> std::string {
                if (s.find_first_not_of(" \t") == std::string::npos) return {};
                u64 t = 0;
                std::string why;
                {
                    std::shared_lock lock(d.wave->mu);
                    if (!find_where(d, s, forward, &t, &why)) return why;
                }
                d.find = s;
                this->act(d, forward ? kWaveFindAgain : kWaveFindBack);
                return {};
            });
            return;
        }
        case kWaveFindAgain: case kWaveFindBack: {
            if (v.find.empty()) {
                host.notify("Nothing looked for yet: f types what to look for");
                break;
            }
            u64 t = 0;
            std::string why;
            bool found = false;
            {
                std::shared_lock lock(v.wave->mu);
                found = find_where(v, v.find, act == kWaveFindAgain, &t, &why);
            }
            if (!found) {
                host.notify(why);
                break;
            }
            v.cursor = t;
            v.show_time(t);
            v.touched = true;
            break;
        }
        case kWaveColour: {
            if (!row) break;
            std::vector<std::string> names;
            for (u8 c = 1; c <= kWaveColours; ++c) names.emplace_back(wave_colour_name(c));
            names.emplace_back(wave_colour_name(0));
            // (Each in its colour, before its name; none, none.)
            std::vector<std::array<float, 4>> swatches(kWaveColours + 1);
            for (u32 c = 1; c <= kWaveColours; ++c) std::copy(colours[c], colours[c] + 4, swatches[c - 1].begin());
            host.ask_choice(v.doc, v.vrow >= 0 && v.vrow != static_cast<i64>(v.sel) ? "Colour the rows chosen" : "Colour the row", std::move(names), std::move(swatches),
                            [this](WaveView& d, int i) { colour(d, i < kWaveColours ? static_cast<u8>(i + 1) : 0); });
            return;
        }
        case kWaveDecode: {
            std::vector<std::string> names;
            for (const WaveProtocol& p : kWaveProtocols) names.emplace_back(p.title);
            const i64 var = sig ? static_cast<i64>(sig->var) : -1;
            std::shared_ptr<const RegSpace> ahead;
            host.registers(&ahead);  // (being read while the protocol is chosen)
            host.ask_choice(v.doc, "Decode a protocol", std::move(names), {}, [this, var](WaveView& d, int i) {
                if (i < 0 || static_cast<size_t>(i) >= std::size(kWaveProtocols)) return;
                std::string guess;
                std::shared_ptr<const RegSpace> regs;
                host.registers(&regs);
                {
                    std::shared_lock lock(d.wave->mu);
                    guess = wave_decode_guess(*d.wave, kWaveProtocols[i].word, var < static_cast<i64>(d.wave->vars.size()) ? var : -1, regs.get());
                }
                host.ask_text(d.doc, "Decode (the protocol, then key=value: signals by their paths)", guess, [this](WaveView& e, const std::string& text) -> std::string {
                    WaveDecode spec;
                    std::string why;
                    if (!wave_decode_parse(text, &spec, &why)) {
                        e.decoded = why;
                        return "Not decoded: " + why;
                    }
                    WaveView::Decoder dec;
                    dec.text = wave_decode_text(spec);
                    e.decoders.push_back(std::move(dec));
                    e.touched = true;
                    ++e.gen;
                    wake();  // (run on the main loop's next look at the tabs: sync)
                    host.redraw();
                    return {};
                });
            });
            return;
        }
        case kWaveVirtual: {
            // (Its scope, for names written short: the row chosen's.)
            std::string at;
            if (sig && sig->var < w.vars.size()) {
                at = w.path(sig->var);
                at.resize(at.rfind('.') == std::string::npos ? 0 : at.rfind('.'));
            }
            host.ask_text(v.doc, "A signal from an expression (name = expression, @ posedge clk to sample; prev(sig) a sample before)", {}, [this, at](WaveView& d, const std::string& text) -> std::string {
                WaveVirtual vs;
                std::string why;
                if (!wave_virtual_parse(text, &vs, &why)) {
                    d.decoded = why;
                    return "Not made: " + why;
                }
                // (Names written short made whole, so that the line means the same wherever it is read again.)
                {
                    std::shared_lock lock(d.wave->mu);
                    if (!wave_virtual_run(*d.wave, vs, at, nullptr, &why)) {
                        d.decoded = why;
                        return "Not made: " + why;
                    }
                    wave_virtual_whole(*d.wave, &vs, at);
                }
                WaveView::Decoder dec;
                dec.text = std::string(kVirtual) + wave_virtual_text(vs);
                d.decoders.push_back(std::move(dec));
                d.touched = true;
                ++d.gen;
                wake();
                host.redraw();
                return {};
            });
            return;
        }
        case kWaveTranslate: case kWaveModel: case kWaveTiming: {
            WaveLine like;
            like.kind = act == kWaveTranslate ? WaveLine::kTranslate : act == kWaveModel ? WaveLine::kModel : WaveLine::kTiming;
            // (The signal the row chosen is of; of one of these lines' own rows, none.)
            const i64 var = sig && std::ranges::none_of(v.decoders, [&](const WaveView::Decoder& d) { return d.line && d.on == v.wave.get() && std::ranges::find(d.vars, sig->var) != d.vars.end(); })
                                ? static_cast<i64>(sig->var)
                                : -1;
            const WaveFormat f = sig ? sig->fmt : WaveFormat{};
            choose_line(v, like, var, f);
            return;
        }
        case kWaveTimingNext: case kWaveTimingPrev: {
            const TimingMark* best = nullptr;
            const bool back = act == kWaveTimingPrev;
            bool any = false;
            for (const WaveView::Decoder& d : v.decoders) {
                if (!d.line || d.on != v.wave.get()) continue;
                for (const TimingMark& m : d.line->marks()) {
                    any = true;
                    if (back ? m.from < v.cursor && (!best || m.from > best->from) : m.from > v.cursor && (!best || m.from < best->from)) best = &m;
                }
            }
            if (!best) {
                host.notify(!any ? "No timing violations marked (\"Waves: mark timing violations from a log\xE2\x80\xA6\")" : back ? "No timing violation before the cursor" : "No timing violation after the cursor");
                break;
            }
            v.cursor = best->from;
            v.show_time(best->from);
            for (const TimingMark::On& on : best->on)
                if (const i64 r = row_of(v, on.var); r >= 0) {
                    v.sel = static_cast<u32>(r);
                    break;
                }
            v.touched = true;
            host.notify(best->text);
            break;
        }
        case kWaveLinesAgain: {
            size_t n = 0;
            for (WaveView::Decoder& d : v.decoders)
                if (d.line) d.line->forget(), d.upto = ~0ull - 1, d.fresh = true, ++n;
            if (!n) host.notify("No row of this tab is made by a script, a model or a log");
            wake();
            break;
        }
        case kWaveSpectrum: {
            if (!sig || row->kind == WaveRow::kBit) break;
            const WaveFormat fmt = wave_row_format(v.items, *row);
            const auto number = [](const Lane& l, u64 i, const void* f, double* out) { return wave_number(l, i, *static_cast<const WaveFormat*>(f), out); };
            WaveSpectrum sp;
            WaveTone tone;  // (an ADC's figures, where the changes are samples evenly spaced)
            std::string why, no_tone;
            bool plots = false, ok = false, toned = false;
            {
                std::shared_lock lock(v.wave->mu);  // (the load may be adding to the lane)
                const Lane& lane = w.lanes[w.vars[sig->var].lane];
                plots = wave_plottable(lane);
                // The stretch chosen (v), else the view's.
                u64 t0 = static_cast<u64>(std::max(0.0, v.left)), t1 = static_cast<u64>(std::max(0.0, v.left + view));
                if (v.ranging) t0 = std::min(v.range_from, v.cursor), t1 = std::max(v.range_from, v.cursor);
                t0 = std::max(t0, w.start), t1 = std::min(t1, w.end);
                ok = plots && wave_spectrum(w, lane, number, &fmt, t0, t1, &sp, &why);
                toned = ok && wave_tone(w, lane, number, &fmt, t0, t1, &tone, &no_tone);
            }
            if (!plots) {
                host.notify("A spectrum is of a real, or a bus", 1);
                break;
            }
            if (!ok) {
                v.decoded = why;
                host.notify("No spectrum: " + why, 1);
                break;
            }
            const std::string unit = sp.per_sample ? "cycles a sample" : "Hz";
            std::string tsv = std::string(sp.per_sample ? "cycles/sample" : "Hz") + "\tdB\n";
            char buf[160];
            for (size_t k = 0; k < sp.hz.size(); ++k) {
                std::snprintf(buf, sizeof buf, "%.6g\t%.2f\n", sp.hz[k], sp.db[k]);
                tsv += buf;
            }
            std::snprintf(buf, sizeof buf, "%.6g %s at %.1f dB, %llu points", sp.peak_hz, unit.c_str(), sp.peak_db, static_cast<unsigned long long>(sp.points));
            v.decoded = std::string("Spectrum of ") + wave_var_name(w, sig->var) + ": peak " + buf;
            if (toned) {
                std::snprintf(buf, sizeof buf, "; SNR %.1f dB, THD %.1f dB, SINAD %.1f dB, SFDR %.1f dB, ENOB %.2f bits", tone.snr, tone.thd, tone.sinad, tone.sfdr,
                              tone.enob);
                v.decoded += buf;
                if (sp.per_sample)
                    std::snprintf(buf, sizeof buf, " (a tone of %.4g cycles a sample, %llu samples)", tone.hz, static_cast<unsigned long long>(tone.points));
                else
                    std::snprintf(buf, sizeof buf, " (a tone of %.6g Hz, %llu samples at %.6g Hz)", tone.hz, static_cast<unsigned long long>(tone.points), tone.rate_hz);
                v.decoded += buf;
            }
            host.open_rows("Spectrum: " + w.vars[sig->var].name, std::move(tsv));
            host.notify(v.decoded);
            return;
        }
        case kWaveAdd: {
            // (Each signal, then each scope's: its own signals (.*), and those of
            // the scopes inside it too (.**), each scope a group. Tab marks several.)
            std::vector<std::string> items;
            const u32 nv = static_cast<u32>(w.vars.size());
            items.reserve(nv + w.scopes.size());
            for (u32 i = 0; i < nv; ++i) items.push_back(wave_var_name(w, i));
            std::vector<std::pair<u32, bool>> scopes;
            for (u32 sc = 1; sc < w.scopes.size(); ++sc) {
                const u32 own = static_cast<u32>(w.scopes[sc].vars.size()), all = wave_scope_count(w, sc, true);
                const std::string p = wave_scope_path(w, sc);
                if (own) items.push_back(p + ".*  (its " + std::to_string(own) + (own == 1 ? " signal)" : " signals)")), scopes.push_back({sc, false});
                if (all > own) items.push_back(p + ".**  (" + std::to_string(all) + " signals, with the scopes inside it)"), scopes.push_back({sc, true});
            }
            host.ask_choices(v.doc, "Add a signal, or a scope's (.*)", std::move(items), [this, nv, scopes = std::move(scopes)](WaveView& d, std::vector<int> chosen) { add_chosen(d, nv, scopes, chosen); });
            return;
        }
        case kWaveMark: case kWaveGoMark: {
            const bool go = act == kWaveGoMark;
            host.ask_text(v.doc, go ? "Go to the marker (a to z)" : "Set a marker at the cursor (a to z)", {}, [this, go](WaveView& d, const std::string& s) -> std::string {
                if (s.empty()) return {};
                if (s.size() != 1 || s[0] < 'a' || s[0] > 'z') return "A marker is one letter, a to z: " + s;
                if (go && !(d.marked & (1u << (s[0] - 'a')))) return "No marker " + s;
                mark(d, s[0], go);
                return {};
            });
            return;
        }
        case kWaveRange:
            v.ranging = !v.ranging;
            v.range_from = v.cursor;
            break;
        case kWaveZoomRange:
            if (v.ranging) {
                v.zoom_to(static_cast<double>(std::min(v.cursor, v.range_from)), static_cast<double>(std::max(v.cursor, v.range_from)));
                v.ranging = false;
            } else if (v.last_mark >= 0 && v.marks[v.last_mark] != v.cursor) {
                v.zoom_to(static_cast<double>(std::min(v.cursor, v.marks[v.last_mark])), static_cast<double>(std::max(v.cursor, v.marks[v.last_mark])));
            }
            v.touched = true;
            break;
        case kWaveRadix: {
            if (!sig || row->kind == WaveRow::kBit) break;
            const WaveVar& var = w.vars[sig->var];
            const Lane& lane = w.lanes[var.lane];
            if (lane.kind() != LaneKind::kBits || lane.width() < 2) break;
            v.remember();
            WaveRadix r = sig->fmt.radix;
            for (u32 n = 0; n < kWaveRadixCount; ++n) {
                r = static_cast<WaveRadix>((static_cast<u32>(r) + 1) % kWaveRadixCount);
                // (Names only where the view names its values; fixed point once its Qm.n is given; floats of 16, 32 or 64 bits.)
                if (r == WaveRadix::kEnum && !sig->fmt.names) continue;
                if (r == WaveRadix::kFixed && sig->fmt.frac == 0 && sig->fmt.sign) continue;
                if (r == WaveRadix::kFloat && lane.width() != 16 && lane.width() != 32 && lane.width() != 64) continue;
                break;
            }
            sig->fmt.radix = r;
            edited();
            break;
        }
        case kWaveKeep:
            v.kept = v.wave;
            v.kept_name = leaf_of(v.path);
            v.kept_has_a = (v.marked & 1u) != 0, v.kept_a = v.marks[0];
            compare_forget(v);
            wake();
            host.notify("Kept this run to compare");
            break;
        case kWaveUnkeep:
            v.kept.reset();
            compare_forget(v);
            wake();
            break;
        case kWaveDiffNext: case kWaveDiffPrev: difference(v, act == kWaveDiffPrev); break;
        case kWaveFailNext: case kWaveFailPrev: {
            // (The failures in time order: the first after the cursor, or the last before it.)
            std::vector<std::pair<u64, std::string>> at = fail_times(v);
            if (at.empty()) {
                host.notify("No assertion failed in this run");
                break;
            }
            const bool fwd = act == kWaveFailNext;
            const auto it = fwd ? std::ranges::upper_bound(at, v.cursor, {}, &std::pair<u64, std::string>::first)
                                : std::ranges::lower_bound(at, v.cursor, {}, &std::pair<u64, std::string>::first);
            if (fwd ? it == at.end() : it == at.begin()) {
                host.notify(fwd ? "No failed assertion after the cursor" : "No failed assertion before the cursor");
                break;
            }
            const auto& [t, name] = fwd ? *it : *std::prev(it);
            v.cursor = t;
            v.show_time(t);
            v.touched = true;
            host.notify("Assertion failed: " + name + " at " + w.time_text(t));
            break;
        }
        case kWavePlot: {
            if (!sig || row->kind == WaveRow::kBit) break;
            if (!wave_plottable(w.lanes[w.vars[sig->var].lane])) break;
            v.remember();
            sig->fmt.analog = sig->fmt.analog ? 0 : kWavePlotRows;
            sig->open = false;
            while (v.sel > 0 && v.rows[v.sel].kind == WaveRow::kPlot) --v.sel;  // (on the plot's first row)
            edited();
            break;
        }
        case kWaveOpen: {
            if (!row) break;
            v.remember();
            if (row->kind == WaveRow::kGroup) {
                v.items[row->item].open = !v.items[row->item].open;
            } else if (sig && (row->kind == WaveRow::kBit || (w.lanes[w.vars[sig->var].lane].kind() == LaneKind::kBits && w.lanes[w.vars[sig->var].lane].width() > 1))) {
                sig->open = row->kind == WaveRow::kBit ? false : !sig->open;
                if (row->kind == WaveRow::kBit)  // (closed from one of its bits: the bus chosen)
                    while (v.sel > 0 && v.rows[v.sel].kind == WaveRow::kBit) --v.sel;
            } else {
                v.undo.pop_back();
                break;
            }
            edited();
            break;
        }
        case kWaveRows: v.vrow = v.vrow >= 0 ? -1 : static_cast<i64>(v.sel); break;
        case kWaveGroup: {
            // The signals of the rows chosen (or the row), out of where they were, into a group where the first was.
            const u32 a = v.vrow >= 0 ? static_cast<u32>(std::min<i64>(v.vrow, v.sel)) : v.sel, b = v.vrow >= 0 ? static_cast<u32>(std::max<i64>(v.vrow, v.sel)) : v.sel;
            std::vector<std::pair<u32, u32>> take;  // (item, member)
            for (u32 r = a; r <= b && r < v.rows.size(); ++r)
                if (v.rows[r].kind == WaveRow::kSignal) take.emplace_back(v.rows[r].item, v.rows[r].member);
            if (take.empty()) break;
            v.remember();
            WaveItem g;
            g.group = true;
            u32 number = 1;  // (the first "Group N" not taken)
            while (std::ranges::any_of(v.items, [&](const WaveItem& it) { return it.group && it.name == "Group " + std::to_string(number); })) ++number;
            g.name = "Group " + std::to_string(number);
            for (const auto& [i, m] : take) g.members.push_back(m == ~0u ? v.items[i].sig : v.items[i].members[m]);
            const u32 at = take.front().second == ~0u ? take.front().first : take.front().first + 1;
            for (auto it = take.rbegin(); it != take.rend(); ++it) {
                if (it->second == ~0u) v.items[it->first].group = true, v.items[it->first].name = "\x01";  // (marked to go)
                else v.items[it->first].members.erase(v.items[it->first].members.begin() + it->second);
            }
            v.items.insert(v.items.begin() + std::min<u32>(at, static_cast<u32>(v.items.size())), std::move(g));
            std::erase_if(v.items, [](const WaveItem& it) { return it.group && (it.name == "\x01" || it.members.empty()); });
            v.vrow = -1;
            edited();
            for (u32 r = 0; r < v.rows.size(); ++r)
                if (v.rows[r].kind == WaveRow::kGroup && v.items[v.rows[r].item].name == "Group " + std::to_string(number)) v.sel = r;
            break;
        }
        case kWaveRemove: {
            if (!row) break;
            v.remember();
            if (row->kind == WaveRow::kBit) {
                if (sig) sig->open = false;
                while (v.sel > 0 && v.rows[v.sel].kind == WaveRow::kBit) --v.sel;
            } else if (row->member != ~0u) {
                v.items[row->item].members.erase(v.items[row->item].members.begin() + row->member);
            } else {
                v.items.erase(v.items.begin() + row->item);
            }
            rowless_gone(v, false);
            edited();
            break;
        }
        case kWaveUndo:
            if (v.undo.empty()) break;
            v.items = std::move(v.undo.back());
            v.undo.pop_back();
            rowless_gone(v, true);
            edited();
            break;
        case kWaveSource: case kWaveDrivers:
            if (std::string reg; WaveTabs::register_at_cursor(v, &reg)) {
                if (reg.empty()) host.notify("No register at the cursor: a transfer that names one is boxed in the row", 1);
                else host.register_place(reg, act == kWaveDrivers);
                break;
            }
            if (sig && act == kWaveDrivers) {
                host.drivers_of(w.path(sig->var));
            } else if (sig) {  // (with where the dump says the source declares it, an FST's source stem, for a design blit has no index of)
                const WaveVar& var = w.vars[sig->var];
                host.source_at(w.path(sig->var), var.src && var.src <= w.sources.size() ? w.sources[var.src - 1] : std::string(), var.line);
            }
            break;
        case kWaveWhy:
            if (sig) host.why_of(w.path(sig->var));
            break;
        case kWaveNarrow: case kWaveWiden:  // (kept with the view; dragging the line after the names does the same)
            v.names_want = std::clamp<u32>((v.names_want ? v.names_want : v.name_cols) + (act == kWaveWiden ? 4 : 0) - (act == kWaveNarrow ? 4 : 0), kNamesLeast, std::max(kNamesLeast, v.cols / 2));
            v.touched = true;
            break;
        case kWaveCopyPath: case kWaveCopyValue: {
            if (!sig) break;
            std::string text;
            if (act == kWaveCopyPath) {
                text = w.path(sig->var);
            } else {
                std::shared_lock lock(v.wave->mu);
                const Lane& lane = w.lanes[w.vars[sig->var].lane];
                wave_value(lane, lane.at(v.cursor), wave_row_format(v.items, *row), &text);
            }
            copied = text;
            host.copy(text);
            break;
        }
        case kWaveNames: case kWaveFixed: {
            if (!sig || row->kind == WaveRow::kBit || w.lanes[w.vars[sig->var].lane].kind() != LaneKind::kBits) break;
            const bool names = act == kWaveNames;
            const u32 width = w.vars[sig->var].width;
            const auto known = v.enums.find(w.path(sig->var));
            const std::string typed = names ? (known != v.enums.end() ? known->second->text() : std::string()) : (sig->fmt.frac ? sig->fmt.q_text(width) : std::string());
            const u32 after = std::min(width - width / 2, kWaveMostFrac);
            host.ask_text(v.doc, names ? "Names of its values (IDLE START, or 0=IDLE 4=DATA)" : "Fixed point (Q" + std::to_string(width - after) + "." + std::to_string(after) + ", UQ for unsigned)",
                          typed, [this, names](WaveView& d, const std::string& s) { return format(d, names, s); });
            return;
        }
        case kWaveRename: {
            if (!row || row->kind != WaveRow::kGroup) break;
            const u32 item = row->item;
            host.ask_text(v.doc, "Name of the group", v.items[item].name, [this, item](WaveView& d, const std::string& s) {
                if (item >= d.items.size() || !d.items[item].group || s.empty()) return;
                d.remember();
                d.items[item].name = s;
                rows_again(d);
                d.touched = true;
                host.redraw();
            });
            return;
        }
        default: break;
    }
    if (act == kWaveFit || act == kWavePanLeft || act == kWavePanRight || act == kWavePageLeft || act == kWavePageRight || act == kWaveZoomIn || act == kWaveZoomOut || act == kWaveMark)
        v.touched = true;
    v.show_sel(v.lane_rows);
    ++v.gen;
    host.redraw();
}

void WaveTabs::run(WaveView& v, int command) {
    if (command >= 0 && static_cast<size_t>(command) < std::size(kWaveKeys)) impl_->act(v, kWaveKeys[command].act);
}

// "Waves: translate with a script…", "compare with a model…", "mark timing
// violations from a log…": which one, then the line it is said in, to be
// changed before it is run.
void WaveTabs::Impl::choose_line(WaveView& v, const WaveLine& like, i64 var, const WaveFormat& f) {
    const std::vector<WaveLineChoice> all = host.line_choices(like, {v.root, v.path});
    std::vector<std::string> titles;
    for (const WaveLineChoice& c : all) titles.push_back(c.title);
    // (A run kept can be compared with as a model is: first, in its place.)
    const size_t run = like.kind == WaveLine::kModel && v.kept && v.kept != v.wave ? 1 : 0;
    if (run) titles.insert(titles.begin(), "The run kept, " + v.kept_name + "  lined up, within a tolerance");
    titles.emplace_back(like.kind == WaveLine::kTranslate ? "Another script\xE2\x80\xA6" : like.kind == WaveLine::kModel ? "Another model\xE2\x80\xA6" : "Another log\xE2\x80\xA6");
    const char* title = like.kind == WaveLine::kTranslate ? "Translate with" : like.kind == WaveLine::kModel ? "Compare with (Python, MATLAB, or a file of numbers)" : "Mark the timing violations of";
    host.ask_choice(v.doc, title, std::move(titles), {}, [this, like, var, f, all, run](WaveView& d, int chosen) {
        if (chosen < 0) return;
        if (run && chosen == 0) {
            WaveLine kept = like;
            kept.kind = WaveLine::kRun;
            return type_line(d, kept, "kept", var, f);
        }
        const size_t i = static_cast<size_t>(chosen) - run;
        const bool listed = i < all.size();  // (else its name is typed)
        if (!listed || !all[i].what.empty()) return type_line(d, like, listed ? all[i].what : std::string(), var, f);
        host.ask_text(d.doc, "Name of the new translator (Python)", {}, [this, like, var, f](WaveView& e, const std::string& name) -> std::string {
            std::string what, why;
            if (!host.line_make(name, {e.root, e.path}, &what, &why)) return "Not made: " + why;
            type_line(e, like, what, var, f);
            return {};
        });
    });
}

void WaveTabs::Impl::type_line(WaveView& v, const WaveLine& like, const std::string& what, i64 var, const WaveFormat& f) {
    WaveLine l = like;
    l.what = what;
    std::string at;  // (the scope names are written short from: the row chosen's)
    {
        std::shared_lock lock(v.wave->mu);
        const Wave& w = *v.wave;
        if (var >= static_cast<i64>(w.vars.size())) var = -1;
        if (var >= 0) {
            at = w.path(static_cast<u32>(var));
            at.resize(at.rfind('.') == std::string::npos ? 0 : at.rfind('.'));
        }
        if (l.kind == WaveLine::kModel) l = wave_model_guess(w, what, var, f);
        else if (l.kind == WaveLine::kRun) l = wave_run_guess(w, var, f);
        else if (l.kind == WaveLine::kTranslate) l.set("sig", var >= 0 ? w.path(static_cast<u32>(var)) : std::string());
    }
    const auto add = [this, at](WaveView& d, const std::string& text) -> std::string {
        WaveLine typed;
        std::string why;
        bool ok = wave_line_parse(text, &typed, &why);
        if (ok) {
            std::shared_lock lock(d.wave->mu);
            ok = wave_line_whole(*d.wave, &typed, at, &why);
        }
        if (!ok) {
            d.decoded = why;
            return "Not added: " + why;
        }
        line_again(d, wave_line_text(typed), true);
        d.touched = true;
        ++d.gen;
        wake();
        host.redraw();
        return {};
    };
    // (A log has no signals to name: it is read at once.)
    if (l.kind == WaveLine::kTiming && !what.empty()) {
        if (const std::string why = add(v, wave_line_text(l)); !why.empty()) host.notify(why, 1);
        return;
    }
    std::string text = wave_line_text(l);
    if (what.empty()) text = text.replace(text.find("\"\""), 2, "");
    host.ask_text(v.doc,
                  l.kind == WaveLine::kModel       ? "Compare (model FILE, then key=value: in= out= clk= format=, delay= tol= in_valid= out_valid=)"
                  : l.kind == WaveLine::kRun       ? "Compare in both runs (also: delay= tol= out_valid=)"
                  : l.kind == WaveLine::kTranslate ? "Translate (translate SCRIPT, or SCRIPT:function, then sig= and the signals)"
                                                   : "Mark timing violations (timing, then the log's path)",
                  text, add);
}

// A signal added after the row chosen (into its group, if it is in one); if it is listed already, that row chosen.
void WaveTabs::Impl::add(WaveView& v, u32 var) {
    if (!v.started || var >= v.wave->vars.size()) return;
    for (u32 r = 0; r < v.rows.size(); ++r)
        if (const WaveSignal* s = wave_row_signal(v.items, v.rows[r]); s && s->var == var && v.rows[r].kind == WaveRow::kSignal) {
            v.sel = r;
            ++v.gen;
            host.redraw();
            return;
        }
    v.remember();
    WaveSignal s;
    s.var = var;
    s.fmt.radix = wave_radix_default(v.wave->vars[var]);
    if (const auto it = v.enums.find(v.wave->path(var)); it != v.enums.end()) s.fmt.names = it->second;
    const WaveRow* row = v.sel < v.rows.size() ? &v.rows[v.sel] : nullptr;
    if (row && row->kind != WaveRow::kGroup && row->member != ~0u) {
        auto& m = v.items[row->item].members;
        m.insert(m.begin() + row->member + 1, s);
    } else if (row && row->kind == WaveRow::kGroup && v.items[row->item].open) {
        v.items[row->item].members.insert(v.items[row->item].members.begin(), s);
    } else {
        WaveItem it;
        it.sig = s;
        v.items.insert(v.items.begin() + (row ? row->item + 1 : static_cast<u32>(v.items.size())), std::move(it));
    }
    rows_again(v);
    for (u32 r = 0; r < v.rows.size(); ++r)
        if (const WaveSignal* t = wave_row_signal(v.items, v.rows[r]); t && t->var == var && v.rows[r].kind == WaveRow::kSignal) v.sel = r;
    v.show_sel(v.lane_rows);
    v.touched = true;
    host.redraw();
}

// What the add picker gave (`vars` signals, then `scopes`' rows): one
// signal as add() adds it; else each signal chosen a row of its own and
// each scope its groups, after the row chosen, none on show already.
void WaveTabs::Impl::add_chosen(WaveView& v, u32 vars, const std::vector<std::pair<u32, bool>>& scopes, const std::vector<int>& chosen) {
    if (!v.started || v.wave->vars.size() != vars) return;
    if (chosen.size() == 1 && chosen[0] >= 0 && static_cast<u32>(chosen[0]) < vars) return add(v, static_cast<u32>(chosen[0]));
    std::vector<WaveItem> more;
    {
        std::shared_lock lock(v.wave->mu);
        const Wave& w = *v.wave;
        std::vector<u8> shown(w.lanes.size(), 0);
        for (const WaveRow& r : v.rows)
            if (const WaveSignal* s = wave_row_signal(v.items, r); s && s->var < w.vars.size() && w.vars[s->var].lane < shown.size()) shown[w.vars[s->var].lane] = 1;
        for (const int c : chosen) {
            if (c < 0) continue;
            if (static_cast<u32>(c) < vars) {
                const WaveVar& var = w.vars[static_cast<u32>(c)];
                if (var.lane < shown.size() && shown[var.lane]) continue;
                if (var.lane < shown.size()) shown[var.lane] = 1;
                WaveItem it;
                it.sig.var = static_cast<u32>(c);
                it.sig.fmt.radix = wave_radix_default(var);
                more.push_back(std::move(it));
            } else if (const size_t k = static_cast<u32>(c) - vars; k < scopes.size()) {
                for (WaveItem& g : wave_scope_items(w, scopes[k].first, scopes[k].second, shown)) {
                    for (const WaveSignal& m : g.members) shown[w.vars[m.var].lane] = 1;
                    more.push_back(std::move(g));
                }
            }
        }
        for (WaveItem& it : more) {  // (names for values, as the view has them)
            auto give = [&](WaveSignal& s) {
                if (const auto e = v.enums.find(w.path(s.var)); e != v.enums.end()) s.fmt.names = e->second;
            };
            if (it.group)
                for (WaveSignal& m : it.members) give(m);
            else
                give(it.sig);
        }
    }
    if (more.empty()) return host.notify("All of those are on show already");
    v.remember();
    const WaveRow* row = v.sel < v.rows.size() ? &v.rows[v.sel] : nullptr;
    const u32 at = row ? row->item + 1 : static_cast<u32>(v.items.size());
    const size_t n = more.size();
    v.items.insert(v.items.begin() + std::min<size_t>(at, v.items.size()), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    rows_again(v);
    for (u32 r = 0; r < v.rows.size(); ++r)
        if (v.rows[r].item == std::min<size_t>(at, v.items.size() - n)) {
            v.sel = r;
            break;
        }
    v.show_sel(v.lane_rows);
    v.touched = true;
    host.redraw();
}

// m{a-z}: a marker at the cursor; '{a-z}: the cursor to it.
void WaveTabs::Impl::mark(WaveView& v, char letter, bool go) {
    const u32 k = static_cast<u32>(letter - 'a');
    if (k >= 26) return;
    if (go) {
        if (!(v.marked & (1u << k))) return host.notify(std::string("No marker ") + letter);
        v.cursor = v.marks[k];
        v.show_time(v.cursor);
    } else {
        v.marks[k] = v.cursor;
        v.marked |= 1u << k;
        v.last_mark = static_cast<int>(k);
    }
    v.touched = true;
    ++v.gen;
    host.redraw();
}

// ]c [c: the cursor to where the rows on the list next start to differ
// from the run kept (the nearest of them), and that row chosen.
void WaveTabs::Impl::difference(WaveView& v, bool back) {
    if (!v.kept) return host.notify("No run kept to compare with");
    if (v.kept == v.wave) return host.notify("The run kept is this one");
    std::shared_lock lock(v.wave->mu), klock(v.kept->mu);
    const i64 off = kept_offset(v);
    bool found = false;
    u64 best = 0;
    u32 best_row = v.sel;
    for (u32 r = 0; r < v.rows.size(); ++r) {
        if (v.rows[r].kind == WaveRow::kGroup) continue;
        const Lane *la = nullptr, *lb = nullptr;
        const WaveView::Counterpart* c = counterpart(v, v.rows[r], &la, &lb, true);
        if (!c || !c->differ) continue;
        u64 t = 0, lo = 0, hi = 0;
        if (!kept_overlap(v, &lo, &hi) || !wave_next_difference(*la, *lb, off, wave_row_format(v.items, v.rows[r]), v.cursor, back, lo, hi, &t)) continue;
        if (!found || (back ? t > best : t < best)) found = true, best = t, best_row = r;
    }
    if (!found) return host.notify(back ? "No difference from the run kept before the cursor" : "No difference from the run kept after the cursor");
    v.cursor = best;
    v.sel = best_row;
    v.show_time(best);
    v.touched = true;
    ++v.gen;
    host.redraw();
}

// Names for the row's values, or its fixed point, as typed.
std::string WaveTabs::Impl::format(WaveView& v, bool names, const std::string& text) {
    const WaveRow* row = v.sel < v.rows.size() ? &v.rows[v.sel] : nullptr;
    WaveSignal* sig = row ? wave_row_signal(v.items, *row) : nullptr;
    if (!sig) return {};
    const std::string path = v.wave->path(sig->var);
    const u32 width = v.wave->vars[sig->var].width;
    if (names) {
        auto e = std::make_shared<WaveEnum>();
        if (!WaveEnum::parse(text, e.get())) return "Not names of values: " + text;
        v.remember();
        v.enums[path] = e;
        v.source_named.erase(path);
        // (Every row of that signal names them.)
        auto give = [&](WaveSignal& s) {
            if (s.var == sig->var) s.fmt.names = e;
        };
        for (WaveItem& it : v.items) {
            if (!it.group) give(it.sig);
            for (WaveSignal& m : it.members) give(m);
        }
        sig->fmt.radix = WaveRadix::kEnum;
    } else {
        WaveFormat f = sig->fmt;
        if (!WaveFormat::parse_q(text, width, &f)) return "Not a fixed point for " + std::to_string(width) + " bits: " + text + " (Qm.n, m + n = " + std::to_string(width) + (width > kWaveMostFrac ? ", n at most " + std::to_string(kWaveMostFrac) : "") + ")";
        v.remember();
        sig->fmt.frac = f.frac, sig->fmt.sign = f.sign;
        sig->fmt.radix = WaveRadix::kFixed;
    }
    rows_again(v);
    v.touched = true;
    host.redraw();
    return {};
}

// The rows chosen (V), or the row, given a colour (0: none): a signal's
// own (a bit's, its bus's), a group's heading the group's (its signals
// with none of their own drawn in it).
void WaveTabs::Impl::colour(WaveView& v, u8 colour) {
    if (!v.started || v.rows.empty()) return;
    const u32 a = v.vrow >= 0 ? static_cast<u32>(std::min<i64>(v.vrow, v.sel)) : v.sel, b = v.vrow >= 0 ? static_cast<u32>(std::max<i64>(v.vrow, v.sel)) : v.sel;
    v.remember();
    for (u32 r = a; r <= b && r < v.rows.size(); ++r) {
        const WaveRow& row = v.rows[r];
        if (row.kind == WaveRow::kGroup) v.items[row.item].colour = colour;
        else if (WaveSignal* s = wave_row_signal(v.items, row)) s->colour = colour;
    }
    v.vrow = -1;
    rows_again(v);
    v.show_sel(v.lane_rows);
    v.touched = true;
    host.redraw();
}

WaveTabs::Key WaveTabs::key(WaveView& v, const SDL_KeyboardEvent& k, bool modal) {
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return Key::kNotMine;
    Impl& m = *impl_;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    auto took = [&](Key how = Key::kTook) {
        ++v.gen;
        return how;
    };
    if (k.key == SDLK_ESCAPE) {
        if (!v.pending && !v.ranging && v.vrow < 0) return Key::kNotMine;
        v.pending = 0, v.ranging = false, v.vrow = -1;
        if (v.drag == 2) v.drag = 0;  // (a stretch being dragged on the ruler: let go of, not zoomed to)
        return took();
    }
    // The second key of two: m{a-z} '{a-z} dd gG yy yv.
    if (const char first = v.pending) {
        v.pending = 0;
        const bool letter = k.key >= SDLK_A && k.key <= SDLK_Z;
        const char c = letter ? static_cast<char>('a' + (k.key - SDLK_A)) : 0;
        if ((first == 'm' || first == '\'') && letter && !shift) m.mark(v, c, first == '\'');
        else if (first == 'd' && c == 'd' && !shift) m.act(v, kWaveRemove);
        else if (first == 'g' && c == 'g' && shift) m.act(v, kWaveGroup);
        else if (first == 'g' && c == 'd' && !shift) m.act(v, kWaveSource);
        else if (first == 'g' && c == 'd' && shift) m.act(v, kWaveDrivers);
        else if (first == 'g' && c == 'w' && shift && modal) return took(Key::kLastRun);  // (gW, as in a file)
        else if (first == 'y' && c == 'y' && !shift) m.act(v, kWaveCopyPath);
        else if (first == 'y' && c == 'v' && !shift) m.act(v, kWaveCopyValue);
        else if ((first == ']' || first == '[') && c == 'c' && !shift) m.act(v, first == ']' ? kWaveDiffNext : kWaveDiffPrev);
        else if ((first == ']' || first == '[') && c == 'a' && !shift) m.act(v, first == ']' ? kWaveFailNext : kWaveFailPrev);
        else if ((first == ']' || first == '[') && c == 'v' && !shift) m.act(v, first == ']' ? kWaveTimingNext : kWaveTimingPrev);
        return took();
    }
    switch (k.key) {
        case SDLK_M: case SDLK_D: case SDLK_G: case SDLK_Y:
            if (shift) break;
            v.pending = static_cast<char>('a' + (k.key - SDLK_A));
            return took();
        case SDLK_APOSTROPHE:
            if (shift) break;
            v.pending = '\'';
            return took();
        case SDLK_RIGHTBRACKET: case SDLK_LEFTBRACKET:
            if (shift) break;
            v.pending = k.key == SDLK_RIGHTBRACKET ? ']' : '[';
            return took();
        case SDLK_PLUS: case SDLK_KP_PLUS: m.act(v, kWaveZoomIn); return took();
        case SDLK_KP_MINUS: m.act(v, kWaveZoomOut); return took();
        case SDLK_LEFT: m.act(v, shift ? kWavePageLeft : kWavePanLeft); return took();
        case SDLK_RIGHT: m.act(v, shift ? kWavePageRight : kWavePanRight); return took();
        case SDLK_DOWN: m.act(v, kWaveDown); return took();
        case SDLK_UP: m.act(v, kWaveUp); return took();
        case SDLK_KP_ENTER: m.act(v, kWaveOpen); return took();
        // (* and # as the layout gives them: their own keys, or Shift and 8 and 3.)
        case SDLK_ASTERISK: case SDLK_KP_MULTIPLY: m.act(v, kWaveSameNext); return took();
        case SDLK_HASH: m.act(v, kWaveSamePrev); return took();
        case SDLK_8: case SDLK_3:
            if (!shift) break;
            m.act(v, k.key == SDLK_8 ? kWaveSameNext : kWaveSamePrev);
            return took();
        case SDLK_LESS: m.act(v, kWaveNarrow); return took();
        case SDLK_GREATER: m.act(v, kWaveWiden); return took();
        case SDLK_COMMA: case SDLK_PERIOD:
            if (!shift) break;
            m.act(v, k.key == SDLK_COMMA ? kWaveNarrow : kWaveWiden);
            return took();
        default: break;
    }
    for (const WaveKey& w : kWaveKeys)
        if (w.cmd.key && w.cmd.key == k.key && (w.cmd.shift == shift || (w.act == kWaveZoomIn))) {
            m.act(v, w.act);
            return took();
        }
    // (Other letters are nobody's here: not typed into the empty text behind the tab.)
    if (k.key >= SDLK_A && k.key <= SDLK_Z) return took();
    return Key::kNotMine;
}

void WaveTabs::wheel(WaveView& v, const SDL_MouseWheelEvent& e, float mx, SDL_Keymod mod) {
    if (!v.started) return;
    const TabLooks lk = impl_->host.looks();
    const int ch = lk.font->cell_h();
    const bool precise = e.y != std::floor(e.y) || e.x != std::floor(e.x);
    if (mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {  // zoomed about the mouse
        const double about = mx >= v.tx0 && mx < v.tx1 ? v.left + (mx - v.tx0) * v.tpp : v.left + v.trace_w() * v.tpp / 2;
        v.zoom(std::pow(1.1, e.y), about);
    } else {
        // Sideways (or with Shift) the time; up and down the rows.
        const double step = precise ? 10.0 * lk.scale : impl_->host.settings().scroll_lines * ch;
        const bool across = mod & SDL_KMOD_SHIFT;
        const double dx = across ? -e.y : e.x;
        if (dx != 0) {
            v.left += dx * step * v.tpp;
            v.fit = false;
            v.clamp();
        }
        if (!across && e.y != 0) {
            const i64 by = v.wheel.turn(precise ? -e.y * 10.0 * lk.scale / ch : -e.y * static_cast<double>(impl_->host.settings().scroll_lines));
            const i64 most = std::max<i64>(0, static_cast<i64>(v.rows.size()) - static_cast<i64>(v.lane_rows));
            v.top = static_cast<u32>(std::clamp<i64>(static_cast<i64>(v.top) + by, 0, most));
            if (v.sel < v.top) v.sel = v.top;
            if (v.lane_rows && v.sel >= v.top + v.lane_rows) v.sel = v.top + v.lane_rows - 1;
        }
    }
    v.touched = true;
    ++v.gen;
}

void WaveTabs::pinch(WaveView& v, float by, float mx) {
    if (!v.started || by <= 0) return;
    v.zoom(by, mx >= v.tx0 && mx < v.tx1 ? v.left + (mx - v.tx0) * v.tpp : v.left + v.trace_w() * v.tpp / 2);
    v.touched = true;
}

// A click: on the traces, the cursor there and the row under it chosen
// (dragging moves the cursor); on the ruler, a drag zooms to the stretch.
void WaveTabs::mouse_down(WaveView& v, const SDL_MouseButtonEvent& b, float px, float py) {
    if (b.button != SDL_BUTTON_LEFT || !v.started) return;
    const int ch = impl_->host.looks().font->cell_h();
    // (The line after the names column, the cell between it and the values: dragged, the column as wide as it is left.)
    if (const int line = v.names_x + static_cast<int>(v.name_cols) * v.names_cw; px >= line - v.names_cw / 2 && px < line + v.names_cw + v.names_cw / 2 && py >= v.ry0 && py < v.ty1) {
        v.drag = 3;
        return;
    }
    if (py >= v.ty0 && py < v.ty1) {
        const u32 r = v.top + static_cast<u32>((py - v.ty0) / ch);
        if (r < v.rows.size()) v.sel = r;
        while (v.sel > 0 && v.sel < v.rows.size() && v.rows[v.sel].kind == WaveRow::kPlot) --v.sel;  // (a plot's: its signal's)
    }
    // A click on the assertions' row: the cursor to the failure nearest it,
    // and its name said.
    if (v.fail_row && py >= v.ry0 + static_cast<int>(kRulerRows) * ch && py < v.ty0) {
        const std::vector<std::pair<u64, std::string>> fails = fail_times(v);
        double best = 1e300;
        const std::pair<u64, std::string>* hit = nullptr;
        for (const auto& f : fails)
            if (const double d = std::fabs(v.x_of(static_cast<double>(f.first)) - px); d < best) best = d, hit = &f;
        if (hit) {
            v.cursor = hit->first;
            v.show_time(hit->first);
            v.touched = true;
            impl_->host.notify("Assertion failed: " + hit->second + " at " + v.wave->time_text(hit->first));
        }
        ++v.gen;
        return;
    }
    if (px >= v.tx0 && px < v.tx1 && py >= v.ry0 && py < v.ty1) {
        const u64 t = v.time_at(px);
        if (py < v.ty0) {
            v.drag = 2, v.drag_from = t;
            v.ranging = true, v.range_from = t;
        } else {
            v.drag = 1;
        }
        v.cursor = t;
        v.touched = true;
    }
    ++v.gen;
}

bool WaveTabs::dragging(const WaveView& v) { return v.drag != 0; }

void WaveTabs::mouse_motion(WaveView& v, float px) {
    if (v.drag == 3) {
        const double cells = std::round((px - v.names_x) / std::max(1, v.names_cw));
        v.names_want = std::clamp<u32>(static_cast<u32>(std::max(0.0, cells)), kNamesLeast, std::max(kNamesLeast, v.cols / 2));
        v.touched = true;
        ++v.gen;
        return;
    }
    v.cursor = v.time_at(std::clamp<double>(px, v.tx0, v.tx1 - 1));
    ++v.gen;
}

void WaveTabs::mouse_up(WaveView& v) {
    if (v.drag == 2) {
        v.ranging = false;
        if (std::fabs(static_cast<double>(v.cursor) - static_cast<double>(v.drag_from)) / v.tpp >= 4)
            v.zoom_to(static_cast<double>(std::min(v.cursor, v.drag_from)), static_cast<double>(std::max(v.cursor, v.drag_from)));
    }
    v.drag = 0;
    ++v.gen;
}

bool WaveTabs::busy(std::span<WaveView* const> all, std::span<WaveView* const> on_show) const {
    for (const WaveView* const vp : all) {
        const WaveView& v = *vp;
        // (Read, and its end seen by the tab too: a load that ends between a frame and this would leave the rows unmade. A followed
        // one at the end of what is there, waiting for more, is read, once the tab has seen all it read.)
        const bool read = !v.load || (v.load->finished() && v.now.done) || (v.load->waiting() && v.now.settled && v.now.bytes == v.load->read());
        if (!read || !v.view_come || (v.again && !v.again->load->waiting())) return true;
        if (v.again) {  // (one waiting with its header: put in place at the next look)
            std::shared_lock lock(v.again->wave->mu, std::try_to_lock);
            if (!lock.owns_lock() || v.again->wave->header) return true;
        }
        // (A decoder not yet run on the dump as it is read now.)
        if (v.decoding && decode_busy(v)) return true;
        if (v.started && (v.now.done || v.now.settled))
            for (const WaveView::Decoder& d : v.decoders)
                if (d.on != v.wave.get() || d.upto != v.now.reached || d.job || d.ready || (d.line && d.made != v.made) || (d.line && d.stamp != stamp_of(v, d, impl_->host))) return true;
    }
    for (const WaveView* const v : on_show)
        if (v->changed || (v->started && v->missing) || comparing(*v)) return true;
    {
        std::lock_guard l(impl_->mu);
        if (!impl_->ops.empty() || impl_->io_busy || !impl_->reads.empty()) return true;
    }
    return impl_->painter && impl_->painter->busy();
}

size_t WaveTabs::var_count(const WaveView& v) {
    if (!v.started) return 0;
    std::shared_lock lock(v.wave->mu);
    return v.wave->vars.size();
}

std::vector<std::string> WaveTabs::var_paths(const WaveView& v) {
    std::vector<std::string> out;
    if (!v.started) return out;
    std::shared_lock lock(v.wave->mu);
    out.reserve(v.wave->vars.size());
    for (u32 i = 0; i < v.wave->vars.size(); ++i) out.push_back(v.wave->path(i));
    return out;
}

void WaveTabs::add_var(WaveView& v, u32 var) { impl_->add(v, var); }

i64 WaveTabs::chosen_var(const WaveView& v) {
    if (!v.started || v.sel >= v.rows.size()) return -1;
    const WaveSignal* s = wave_row_signal(v.items, v.rows[v.sel]);
    return s ? static_cast<i64>(s->var) : -1;
}

u64 WaveTabs::change_key(const WaveView& v) {
    u64 h = kFnvStart;
    for (const u64 x : {v.cursor, static_cast<u64>(v.sel), static_cast<u64>(v.rows.size()), v.now.changes, v.now.reached, static_cast<u64>(v.now.done), static_cast<u64>(v.started)})
        h = fnv1a_step(h, x);
    return h;
}

bool WaveTabs::value_at_cursor(const WaveView& v, u32 var, std::string* out) {
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock() || var >= v.wave->vars.size()) return false;
    const WaveVar& wv = v.wave->vars[var];
    const Lane& lane = v.wave->lanes[wv.lane];
    WaveFormat f;
    f.radix = wave_radix_default(wv);
    if (const auto it = v.enums.find(v.wave->path(var)); it != v.enums.end()) f.radix = WaveRadix::kEnum, f.names = it->second;
    for (const WaveRow& r : v.rows)  // (listed: as its row writes it)
        if (const WaveSignal* sig = wave_row_signal(v.items, r); sig && sig->var == var && r.kind == WaveRow::kSignal) {
            f = sig->fmt;
            break;
        }
    out->clear();
    wave_value(lane, lane.at(v.cursor), f, out);
    return true;
}

bool WaveTabs::register_at_cursor(const WaveView& v, std::string* name) {
    const i64 var = chosen_var(v);
    const auto d = std::ranges::find_if(v.decoders, [&](const WaveView::Decoder& x) { return x.on == v.wave.get() && x.names_registers() && std::ranges::find(x.vars, var) != x.vars.end(); });
    if (var < 0 || d == v.decoders.end()) return false;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    const Lane& lane = v.wave->lanes[v.wave->vars[static_cast<size_t>(var)].lane];
    const u64 i = lane.at(v.cursor);
    *name = i < lane.size() ? bus_words_register(lane.text(i)) : std::string();
    return true;
}

bool WaveTabs::bits_at_cursor(const WaveView& v, u32 var, std::string* out) {
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock() || var >= v.wave->vars.size()) return false;
    const Lane& lane = v.wave->lanes[v.wave->vars[var].lane];
    WaveFormat f;
    f.radix = WaveRadix::kBinary;
    out->clear();
    wave_value(lane, lane.at(v.cursor), f, out);
    return true;
}

bool WaveTabs::bits_at(const WaveView& v, u32 var, u64 t, std::string* out, u64* since) {
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock() || var >= v.wave->vars.size()) return false;
    const Lane& lane = v.wave->lanes[v.wave->vars[var].lane];
    if (!lane.size()) return false;
    const u64 i = lane.at(t);
    if (i >= lane.size()) return false;  // (before its first change)
    WaveFormat f;
    f.radix = WaveRadix::kBinary;
    out->clear();
    wave_value(lane, i, f, out);
    if (since) *since = lane.time(i);
    return true;
}

u64 WaveTabs::cursor_time(const WaveView& v) { return v.cursor; }

bool WaveTabs::unit_ns(const WaveView& v, double* ns) {
    if (!v.started) return false;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock() || v.wave->samples) return false;
    *ns = static_cast<double>(v.wave->unit_mult) * std::pow(10.0, v.wave->unit_exp + 9);
    return true;
}

bool WaveTabs::set_cursor_time(WaveView& v, u64 t) {
    if (!v.started) return false;
    {
        std::shared_lock lock(v.wave->mu);
        const Wave& w = *v.wave;
        if ((w.done || w.settled) && (t < w.start || t > std::max(w.end, v.ran_to))) return false;
    }
    v.cursor = t;
    v.show_time(t);
    v.touched = true;
    ++v.gen;
    return true;
}

void WaveTabs::set_ran_to(WaveView& v, u64 t) {
    if (std::exchange(v.ran_to, t) != t) peek(v);
}

std::shared_ptr<const Wave> WaveTabs::dump(const WaveView& v) { return v.wave; }

void WaveTabs::first_stretch(WaveView& v, double from, double to) {
    if (!v.view_text.empty() || to <= from) return;
    v.want_from = std::max(0.0, from), v.want_to = to;
    v.fit = false;
    ++v.gen;
}

void WaveTabs::first_decoder(WaveView& v, const std::string& line) {
    if (!v.view_text.empty() || !v.decoders.empty()) return;
    WaveView::Decoder d;
    d.text = line;
    v.decoders.push_back(std::move(d));
    v.touched = true;
    ++v.gen;
    wake();
    impl_->host.redraw();
}

bool WaveTabs::has_line(const WaveView& v, const std::string& line) { return std::ranges::any_of(v.decoders, [&](const WaveView::Decoder& d) { return d.text == line; }); }

void WaveTabs::timing_log(WaveView& v, const std::string& line, bool say) {
    line_again(v, line, say);
    wake();
    impl_->host.redraw();
}

std::pair<u64, u64> WaveTabs::stretch(const WaveView& v) {
    if (v.vrow < 0 && v.ranging && v.range_from != v.cursor) return {std::min(v.range_from, v.cursor), std::max(v.range_from, v.cursor)};
    return {v.wave->start, v.wave->end};
}

void WaveTabs::want(WaveView& v, std::vector<u32> lanes) {
    v.asked = std::move(lanes);
    if (v.load) v.load->want(v.asked);
}

WaveTabs::OnShow WaveTabs::on_show(const WaveView& v) {
    OnShow out;
    if (!v.wave) return out;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return out;
    const Wave& w = *v.wave;
    double t0 = v.left, t1 = v.left + v.tpp * std::max(1, v.tx1 - v.tx0);
    if (v.vrow < 0 && v.ranging && v.range_from != v.cursor) t0 = static_cast<double>(std::min(v.range_from, v.cursor)), t1 = static_cast<double>(std::max(v.range_from, v.cursor));
    t0 = std::max(t0, static_cast<double>(w.start)), t1 = std::min(t1, static_cast<double>(w.end));
    if (t1 <= t0) return out;
    out.from = static_cast<u64>(t0), out.to = static_cast<u64>(std::ceil(t1));
    for (const WaveRow& r : v.rows) {
        const WaveSignal* s = wave_row_signal(v.items, r);
        if (!s || (r.kind != WaveRow::kSignal && r.kind != WaveRow::kBit) || s->var >= w.vars.size()) continue;
        const WaveVar& var = w.vars[s->var];
        const Lane& lane = w.lanes[var.lane];
        if (lane.kind() == LaneKind::kEvent) continue;
        std::string name = w.path(s->var), how;
        const WaveFormat f = wave_row_format(v.items, r);
        if (r.kind == WaveRow::kBit) {
            name += "[" + std::to_string((var.ranged ? std::min(var.msb, var.lsb) : 0) + static_cast<i32>(r.bit)) + "]";
        } else if (lane.kind() == LaneKind::kBits && lane.width() > 1) {
            if (f.radix == WaveRadix::kFixed) how = f.q_text(lane.width());
            else if (f.radix != WaveRadix::kEnum && f.radix != wave_radix_default(var)) how = wave_radix_name(f.radix);
            if (f.analog) how += how.empty() ? "curve" : ", curve";
        }
        out.signals.push_back(how.empty() ? name : name + " (" + how + ")");
    }
    return out;
}

bool WaveTabs::to_export(WaveView& v, WaveExport* out, std::string* why) {
    if (!v.wave || !v.looks) return *why = "The waves are not on show yet", false;
    std::shared_lock lock(v.wave->mu);
    const Wave& w = *v.wave;
    double t0 = v.left, t1 = v.left + v.tpp * std::max(1, v.tx1 - v.tx0);
    if (v.vrow < 0 && v.ranging && v.range_from != v.cursor)  // (a stretch chosen: it)
        t0 = static_cast<double>(std::min(v.range_from, v.cursor)), t1 = static_cast<double>(std::max(v.range_from, v.cursor));
    t0 = std::max(t0, static_cast<double>(w.start)), t1 = std::min(t1, static_cast<double>(w.end));
    if (t1 <= t0) return *why = "Nothing of the dump is on show", false;
    out->wave = v.wave, out->looks = v.looks;
    out->from = static_cast<u64>(t0), out->to = std::min(w.end, static_cast<u64>(std::ceil(t1)));
    std::vector<u32> coming;
    for (const WaveRow& r : v.rows) {
        if (r.kind == WaveRow::kPlot) continue;  // (its signal's row says how tall it is)
        WaveExportRow row;
        row.name = wave_row_name(v.items, r, w), row.depth = r.depth, row.colour = wave_row_colour(v.items, r);
        if (r.kind != WaveRow::kGroup) {
            const WaveSignal* s = wave_row_signal(v.items, r);
            if (!s || s->var >= w.vars.size()) continue;
            const WaveVar& var = w.vars[s->var];
            row.lane = var.lane, row.fmt = wave_row_format(v.items, r);
            row.path = r.kind == WaveRow::kBit ? w.path(s->var) + "[" + std::to_string((var.ranged ? std::min(var.msb, var.lsb) : 0) + static_cast<i32>(r.bit)) + "]" : wave_var_name(w, s->var);
            if (var.lane < w.absent.size() && w.absent[var.lane]) coming.push_back(var.lane);
        }
        out->rows.push_back(std::move(row));
    }
    if (v.cursor >= out->from && v.cursor <= out->to) out->marks.emplace_back(v.cursor, "");
    for (u32 k = 0; k < 26; ++k)
        if ((v.marked & (1u << k)) && v.marks[k] >= out->from && v.marks[k] <= out->to) out->marks.emplace_back(v.marks[k], std::string(1, static_cast<char>('a' + k)));
    lock.unlock();
    if (!out->signals()) return *why = "No signals on show to save", false;
    if (!coming.empty()) {
        *why = std::to_string(coming.size()) + (coming.size() == 1 ? " signal is" : " signals are") + " still coming from the other machine: try again in a moment";
        want(v, std::move(coming));
        return false;
    }
    return true;
}

std::string WaveTabs::wavedrom(const WaveView& v, size_t* signals) {
    *signals = 0;
    std::shared_lock lock(v.wave->mu, std::try_to_lock);
    if (!lock.owns_lock()) return {};
    const Wave& w = *v.wave;
    double t0 = v.left, t1 = v.left + v.tpp * std::max(1, v.tx1 - v.tx0);
    if (v.vrow < 0 && v.ranging && v.range_from != v.cursor)  // (a stretch chosen: it)
        t0 = static_cast<double>(std::min(v.range_from, v.cursor)), t1 = static_cast<double>(std::max(v.range_from, v.cursor));
    t0 = std::max(t0, static_cast<double>(w.start)), t1 = std::min(t1, static_cast<double>(w.end));
    if (t1 <= t0) return {};
    struct Sig {
        std::string name;
        const Lane* lane;
        WaveFormat f;
        bool bit;
    };
    std::vector<Sig> sigs;
    for (const WaveRow& r : v.rows) {
        const WaveSignal* s = wave_row_signal(v.items, r);
        if (!s || r.kind == WaveRow::kGroup || s->var >= w.vars.size()) continue;
        const WaveVar& var = w.vars[s->var];
        const Lane& lane = w.lanes[var.lane];
        if (lane.kind() == LaneKind::kEvent) continue;
        std::string name = var.name;
        if (r.kind == WaveRow::kBit) name += "[" + std::to_string((var.ranged ? std::min(var.msb, var.lsb) : 0) + static_cast<i32>(r.bit)) + "]";
        const WaveFormat f = wave_row_format(v.items, r);
        sigs.push_back({std::move(name), &lane, f, lane.kind() == LaneKind::kBits && (lane.width() == 1 || r.kind == WaveRow::kBit)});
    }
    if (sigs.empty()) return {};
    auto text_at = [](const Sig& s, u64 t) {
        std::string out;
        const u64 i = s.lane->at(t);
        if (i == ~0ull) return std::string("x");
        wave_value(*s.lane, i, s.f, &out);
        return out;
    };
    // (the clock: the first one-bit signal that rises twice in it)
    size_t clock = sigs.size();
    u64 start = static_cast<u64>(t0), step = 0;
    for (size_t k = 0; k < sigs.size() && clock == sigs.size(); ++k) {
        if (!sigs[k].bit) continue;
        WaveRises rises(*sigs[k].lane, sigs[k].f, start);
        u64 a = 0, b = 0;
        if (rises.next(&a) && rises.next(&b) && static_cast<double>(b) < t1) clock = k, start = a, step = b - a;
    }
    size_t n = 32;
    if (clock < sigs.size()) n = std::clamp<size_t>(static_cast<size_t>((t1 - static_cast<double>(start)) / static_cast<double>(step)), 1, 128);
    else step = std::max<u64>(1, static_cast<u64>((t1 - t0) / 32));
    auto quote = [](std::string_view s) {
        std::string q = "\"";
        for (const char c : s) q += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
        return q + "\"";
    };
    std::string out = "{\"signal\": [\n";
    for (size_t k = 0; k < sigs.size(); ++k) {
        const Sig& s = sigs[k];
        std::string wave, prev;
        std::vector<std::string> data;
        for (size_t c = 0; c < n; ++c) {
            if (k == clock) {
                wave += c == 0 ? 'p' : '.';
                continue;
            }
            const std::string now = text_at(s, start + c * step + step / 2);
            if (c > 0 && now == prev) {
                wave += '.';
                continue;
            }
            prev = now;
            const bool x = now.find_first_of("xX") != std::string::npos, z = !now.empty() && now.find_first_not_of("zZ") == std::string::npos;
            if (s.bit && now.size() == 1 && std::string_view("01").find(now[0]) != std::string_view::npos) wave += now[0];
            else if (x) wave += 'x';
            else if (z) wave += 'z';
            else wave += '=', data.push_back(now);
        }
        out += "  {\"name\": " + quote(s.name) + ", \"wave\": " + quote(wave);
        if (!data.empty()) {
            out += ", \"data\": [";
            for (size_t d = 0; d < data.size(); ++d) out += (d ? ", " : "") + quote(data[d]);
            out += "]";
        }
        out += k + 1 < sigs.size() ? "},\n" : "}\n";
    }
    *signals = sigs.size();
    return out + "]}\n";
}

bool WaveTabs::shown(const WaveView& v) {
    return v.started || !v.open_error.empty() || !v.fetch_error->empty() || (v.now.done && !v.now.error.empty() && v.wave->vars.empty());
}

bool WaveTabs::sharp(const WaveView& v) { return !(v.started && v.missing); }

u64 WaveTabs::bytes_read(const WaveView& v) { return v.load ? v.load->read() : 0; }

// The first wave tab, on show or not: how far it is read, and how often again.
std::string WaveTabs::dump_load(const WaveView& v, bool on_show) {
    const WaveLoad* l = v.load.get();
    return "load: " + leaf_of(v.path) + (on_show ? " on show" : " behind another tab") + ", " + std::to_string(l ? l->read() : 0) + " bytes read, grown " +
           std::to_string(l ? l->grown() : 0) + " times, read again " + std::to_string(v.agains) + " times" + (v.changed ? ", changed" : "") +
           (!l ? "" : l->waiting() ? ", waiting for more" : l->finished() ? ", finished" : ", reading") + (l && l->parts() ? ", in " + std::to_string(l->parts()) + " parts" : "");
}

// A wave tab (the first in front), as the tests see it:
//   (none)   what it shows: rows (name = value at the cursor, radix; > the
//            one chosen), the cursor, the stretch on show, markers
//   tiles    tiles painted, and in the last frame drawn sharp and stretched
//   at:R,T[,DX,DY,N]  where time T is on row R (from 0) in the window, in
//            pixels (the middle of the row); and the colours of N pixels
//            running rightwards from DX, DY away from there
//   clip     what y copied last
std::string WaveTabs::dump(WaveView& v, std::string_view what) {
    const int ch = impl_->host.looks().font->cell_h();
    const Wave& w = *v.wave;
    std::shared_lock lock(v.wave->mu);
    if (what.starts_with("tiles")) {
        char b[200];
        std::snprintf(b, sizeof b, "tiles: %llu painted, %u sharp, %u stretched, %u to come, last %u busy %u edges %u values", static_cast<unsigned long long>(v.painted), v.sharp, v.stretched,
                      v.missing, v.last_stats.busy, v.last_stats.edges, v.last_stats.labels);
        std::string out = b;
        if (what == "tiles:time" && v.painted) {  // (for the benchmarks: how long a tile took, on average)
            std::snprintf(b, sizeof b, ", %.2f ms a tile on %u workers", static_cast<double>(v.paint_ns) * 1e-6 / static_cast<double>(v.painted), impl_->painter ? impl_->painter->threads() : 0);
            out += b;
        }
        return out;
    }
    if (what == "clip") return "copied: " + impl_->copied;
    if (what == "fails") {  // the assertions' row: where it is (in pixels), and where each failure's mark is on it
        if (!v.fail_row) return "fails: no row";
        const int y = v.ry0 + static_cast<int>(kRulerRows) * ch + ch / 2;
        std::string out = "fails: row at y " + std::to_string(y);
        for (const auto& [t, name] : fail_times(v)) out += " | " + name + "@" + exact_text(w, t) + " x " + std::to_string(static_cast<int>(std::lround(v.x_of(static_cast<double>(t)))));
        return out;
    }
    if (what.starts_with("at:")) {
        const std::string arg(what.substr(3));
        unsigned long long row = 0, t = 0;
        int dx = 0, dy = 0, n = 0;
        std::sscanf(arg.c_str(), "%llu,%llu,%d,%d,%d", &row, &t, &dx, &dy, &n);
        const int px = static_cast<int>(std::floor(v.x_of(static_cast<double>(t))));
        const int py = v.ty0 + (static_cast<int>(row) - static_cast<int>(v.top)) * ch + ch / 2;
        std::string out = "at " + std::to_string(px) + "," + std::to_string(py);
        // (And the colours of n pixels running rightwards from dx, dy away, in the last frame.)
        std::vector<u8> rgba;
        int fw = 0, fh = 0;
        if (n > 0 && impl_->gpu.read_pixels(rgba, &fw, &fh))
            for (int k = 0; k < n; ++k) {
                const int x = px + dx + k, y = py + dy;
                if (x < 0 || y < 0 || x >= fw || y >= fh) {
                    out += " | none";
                    continue;
                }
                const u8* c = rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(fw) + static_cast<size_t>(x)) * 4;
                out += " | " + std::to_string(c[0]) + " " + std::to_string(c[1]) + " " + std::to_string(c[2]);
            }
        return out;
    }
    // (And whether rows were made all the same: a ruler and a cursor over nothing.)
    if (!v.open_error.empty()) return leaf_of(v.path) + ": cannot show it: " + v.open_error + (v.started ? ", rows made" : "");
    if (!v.fetch_error->empty()) return leaf_of(v.path) + ": cannot show it: " + v.fetch_error->get() + (v.started ? ", rows made" : "");
    if (w.writing) return leaf_of(v.path) + ": still being written" + (v.started ? ", rows made" : "");
    if (w.done && w.vars.empty() && !w.error.empty()) return leaf_of(v.path) + ": cannot show it: " + w.error + (v.started ? ", rows made" : "");
    if (!w.header && w.settled) return leaf_of(v.path) + ": nothing in it yet";
    if (!v.started) return leaf_of(v.path) + ": reading";
    std::string out = leaf_of(v.path) + ": " + (w.done || w.settled ? "read" : "reading") + (w.settled && v.load && v.load->grown() ? ", following" : "") + ", cursor " +
                      exact_text(w, v.cursor) + ", view " + exact_text(w, static_cast<u64>(std::llround(std::max(0.0, v.left)))) + " to " +
                      exact_text(w, static_cast<u64>(std::llround(v.left + v.trace_w() * v.tpp)));
    if (!w.error.empty()) out += ", stopped: " + w.error;
    if (v.dropped) out += ", " + std::to_string(v.dropped) + " kept rows dropped";
    if (!v.again_note.empty()) out += ", " + v.again_note;
    if (v.ranging) out += ", chosen from " + exact_text(w, v.range_from);
    std::string marks;
    for (u32 k = 0; k < 26; ++k)
        if (v.marked & (1u << k)) marks += std::string(marks.empty() ? "" : " ") + static_cast<char>('a' + k) + "=" + exact_text(w, v.marks[k]) + "(" + exact_delta(w, v.cursor, v.marks[k]) + ")";
    if (!marks.empty()) out += ", markers " + marks;
    auto list = [&](const std::vector<u64>& ts) {
        std::string l;
        for (const u64 t : ts) l += (l.empty() ? "" : " ") + exact_text(w, t);
        return l;
    };
    if (v.kept) out += ", compared with " + v.kept_name + (v.kept == v.wave ? " as kept" : "") + (kept_offset(v) ? ", lined up at marker a (" + std::string(kept_offset(v) > 0 ? "+" : "-") + exact_text(w, static_cast<u64>(std::llabs(kept_offset(v)))) + ")" : "");
    if (v.kept && v.kept != v.wave) {
        std::shared_lock klock(v.kept->mu);
        out += compared_upto(v, [&](u64 t) { return exact_text(w, t); });
    }
    if (!w.triggers.empty()) out += ", triggers at " + list(w.triggers);
    if (!v.flags.empty()) {
        std::string f;
        for (const auto& [tp, name] : v.flags)
            if (u64 t = 0; w.time_of(tp.digits, tp.frac, tp.unit, tp.mult, tp.exp, &t)) f += (f.empty() ? "" : " ") + name + "@" + exact_text(w, t);
        out += ", assertions failed " + f;
    }
    if (!w.windows.empty()) out += ", windows from " + list(w.windows);
    for (const WaveView::Decoder& d : v.decoders) {
        if (!d.line || d.on != v.wave.get()) continue;
        if (d.job || d.ready) out += ", asking " + d.text;
        if (!d.line->marks().empty()) out += ", violations";
        for (const TimingMark& m : d.line->marks()) out += (&m == d.line->marks().data() ? " " : "; ") + m.text + " (" + exact_text(w, m.from) + " to " + exact_text(w, m.to) + ")";
    }
    std::string value;
    for (u32 r = 0; r < v.rows.size(); ++r) {
        const WaveRow& row = v.rows[r];
        if (row.kind == WaveRow::kPlot) continue;  // (said on its signal's row)
        out += "\n" + std::string(r == v.sel ? ">" : " ") + std::string(row.depth * 2u, ' ') + wave_row_name(v.items, row, w);
        const u8 colour = wave_row_colour(v.items, row);
        if (row.kind == WaveRow::kGroup) {
            out += v.items[row.item].open ? " (open)" : " (shut)";
            if (colour) out += " in " + std::string(wave_colour_name(colour));
            continue;
        }
        const WaveSignal* s = wave_row_signal(v.items, row);
        if (!s) continue;
        if (const u32 l = w.vars[s->var].lane; l < w.absent.size() && w.absent[l]) {  // (another machine's, not here yet)
            out += " coming";
            continue;
        }
        const Lane& lane = w.lanes[w.vars[s->var].lane];
        const WaveFormat f = wave_row_format(v.items, row);
        wave_value(lane, lane.at(v.cursor), f, &value);
        out += " = " + value;
        if (lane.kind() == LaneKind::kBits && lane.width() > 1 && row.kind == WaveRow::kSignal) out += " " + std::string(wave_radix_name(f.radix));
        if (f.analog && row.kind == WaveRow::kSignal && wave_plottable(lane)) {
            double lo, hi;
            plot_scale(v, w.vars[s->var].lane, f, &lo, &hi);
            out += ", a plot " + std::to_string(f.analog) + " rows tall from " + plot_label(lo) + " to " + plot_label(hi);
            if (const WaveView::Decoder* d = model_behind(v, w.vars[s->var].lane, f)) out += ", " + (d->line->line().kind == WaveLine::kRun ? "the run kept" : d->line->line().what) + " behind it";
        }
        if (colour) out += " in " + std::string(wave_colour_name(colour));
        if (v.kept && v.kept != v.wave && !says_difference(v, s->var)) {  // (and the kept run's value, where it differs)
            std::shared_lock klock(v.kept->mu);
            const Lane *la = nullptr, *lb = nullptr;
            if (const WaveView::Counterpart* c = counterpart(v, row, &la, &lb, true)) {
                if (wave_differ_at(*la, *lb, kept_offset(v), f, v.cursor)) {
                    const i64 kt = static_cast<i64>(v.cursor) - kept_offset(v);
                    const u64 ki = kt < 0 ? ~0ull : lb->at(static_cast<u64>(kt));
                    std::string kv;
                    if (ki != ~0ull) wave_value(*lb, ki, f, &kv);
                    out += " (kept " + (kv.empty() ? std::string("none") : kv) + ")";
                }
                if (c->differ) out += " differs";
            } else {
                out += " (not in the run kept)";
            }
        }
    }
    return out;
}

// (The benchmarks: step i of zooming about the middle, in by an eighth
// twenty times, then out by a tenth twenty times, never back to a zoom
// it was at; or of panning, a twentieth of the view (a page: all of it),
// forty times one way, then back.)
void WaveTabs::bench_step(WaveView& v, bool zoom, int i, bool page) {
    if (!v.started) return;
    if (zoom) v.zoom((i / 20) % 2 ? 0.9 : 1.125, v.left + v.trace_w() * v.tpp / 2);
    else {
        v.left += ((i / 40) % 2 ? -1 : 1) * (page ? 1 : 0.05) * v.trace_w() * v.tpp;
        v.fit = false;
        v.clamp();
        ++v.gen;
    }
}

void WaveTabs::compare(WaveView& v, const WaveView& other) {
    v.kept = other.wave;
    v.kept_name = leaf_of(other.path);
    v.kept_has_a = (other.marked & 1u) != 0, v.kept_a = other.marks[0];
    compare_forget(v);
    wake();
    ++v.gen;
}

void WaveTabs::cursor_to_end(WaveView& v) {
    v.to_end = true;
    to_trigger(v);
}

void WaveTabs::first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first) {
    v.first = std::move(first);
    if (v.changed) impl_->again(v, true);  // (written again: whole, not what the last reading has of it)
    to_trigger(v);
}

// A time Cmd+clicked in a terminal: the cursor there, in the dump's unit
// (a bare number is in it already).
WaveTabs::GoTime WaveTabs::go_time(WaveView& v, const TextPlace& time) {
    if (!v.started) return GoTime::kNotHere;
    u64 t = 0;
    {
        std::shared_lock lock(v.wave->mu);
        const Wave& w = *v.wave;
        if (!w.time_of(time.digits, time.frac, time.unit, time.mult, time.exp, &t)) return GoTime::kNotHere;  // (a time with a unit, in a capture's samples: the click is a click)
        // (Just past the end, as a simulation's failure is: Verilator writes a
        // step as the next begins, so the step $stop or $fatal ends in never
        // is. The cursor at the end, and that said.)
        if (w.done && t > w.end && w.end > w.start && t - w.end <= std::max<u64>(1, (w.end - w.start) / 10)) {
            impl_->host.notify("The dump ends " + exact_text(w, t - w.end) + " before " + exact_text(w, t) + ": its last step, where it stopped, was not written (the cursor is at its end)");
            t = w.end;
        } else if ((w.done || w.settled) && (t < w.start || t > w.end)) {  // (read to its end, or to where it has got, followed)
            impl_->host.notify(exact_text(w, t) + " is not in " + leaf_of(v.path) + " (" + exact_text(w, w.start) + " to " + exact_text(w, w.end) + ")");
            return GoTime::kSaid;
        }
    }
    v.cursor = t;
    v.show_time(t);
    v.touched = true;
    ++v.gen;
    return GoTime::kMoved;
}

// Assertions' failures drawn over the waves: each a time as a simulator
// wrote it ("50 ns", a bare number in the dump's unit) and a name.
void WaveTabs::set_flags(WaveView& v, const std::vector<std::pair<std::string, std::string>>& flags) {
    v.flags.clear();
    for (const auto& [time, name] : flags) {
        TextPlace tp;
        if (!place_in_text(time, 0, &tp, true) || !tp.time) {  // (a bare number)
            char* end = nullptr;
            const unsigned long long n = std::strtoull(time.c_str(), &end, 10);
            if (end == time.c_str()) continue;
            tp = {};
            tp.time = true, tp.digits = n;
        }
        v.flags.push_back({tp, name});
        if (v.flags.size() >= 4096) break;
    }
    ++v.gen;
}

}  // namespace blit
