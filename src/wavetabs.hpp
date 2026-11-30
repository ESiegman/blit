#pragma once
// The wave tabs: each a dump's waves in a tab of its own (wavetabs.cpp says
// how they are read, painted and kept). This is what they show and what
// they are asked; the app around them (appwave.cpp) has the tabs, the
// splits and the main loop, and is the Host: what they ask of it.
//
// A tab's view (WaveView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked. What changes wakes the
// main loop as Wake::kWave.
#include <SDL3/SDL.h>

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class Font;
class Renderer;
struct FrameDesc;
struct TextPlace;
struct Theme;
struct ThemeColors;
struct WaveView;

class WaveTabs {
public:
    // How the tabs are drawn: the font, the theme (its palette, and its
    // colours by name, which rows are given), and the spacing.
    struct Looks {
        Font* font = nullptr;
        const Theme* theme = nullptr;
        const ThemeColors* colours = nullptr;
        u64 theme_gen = 0;  // counts up each time the theme's colours change
        float scale = 1;    // pixels per point
        int edge = 0;       // from a tab's edge to its text, in pixels
    };
    struct Settings {
        u64 most = 0;         // the memory a dump's lanes may take
        u64 remote_most = 0;  // a dump on another machine fetched up to this
        float scroll_lines = 3;
    };
    struct Host {
        virtual ~Host() = default;
        virtual Looks looks() = 0;
        virtual Settings settings() = 0;
        virtual bool window_shown() = 0;  // (what changed on disk is read only for a tab on show in a window that is)
        // The folder watched ("" none), and a file in it heard as it is written.
        virtual std::string watch_root() = 0;
        virtual void hear(const std::string& path) = 0;
        virtual void redraw() = 0;
        virtual void notify(const std::string& text, int level = 0) = 0;
        virtual void copy(const std::string& text) = 0;  // into the system's clipboard
        // A question about tab `doc` (its view given to the answer, if the
        // tab is still there): one of `items` chosen (with `swatches`, the
        // colours drawn beside them, if any), or text typed.
        virtual void ask_choice(u64 doc, const std::string& title, std::vector<std::string> items, std::vector<std::array<float, 4>> swatches,
                                std::function<void(WaveView&, int)> answer) = 0;
        virtual void ask_text(u64 doc, const std::string& title, const std::string& typed, std::function<void(WaveView&, const std::string&)> answer) = 0;
    };

    WaveTabs(Host& host, Renderer& gpu);
    ~WaveTabs();
    WaveTabs(const WaveTabs&) = delete;
    WaveTabs& operator=(const WaveTabs&) = delete;

    // The tabs' keys, each a command (listed by appcommands.cpp).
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
    void changed(WaveView& v);  // to be read again once on show (a run that wrote it has ended)

    // The views open (`all`, in their tabs' order) looked at again: a file
    // changed on disk, or a run on another machine ended (read again, or
    // read on, once on show).
    void recheck(std::span<WaveView* const> all);
    // What the reading, the painters and the kept views' thread have done.
    void sync(std::span<WaveView* const> all);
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

    // (The tests and the benchmarks.)
    std::string dump(WaveView& v, std::string_view what);
    static std::string dump_load(const WaveView& v, bool on_show);
    void bench_step(WaveView& v, bool zoom, int i, bool page);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
