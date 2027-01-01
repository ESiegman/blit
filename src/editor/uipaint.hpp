#pragma once
// The chrome's own painter: the window's frame (the toolbar, the tool
// window strips and headers, the status bar, the welcome page) drawn in a
// proportional UI typeface and crisp vector icons, as pictures laid over
// the cell grids. The code keeps its monospace font; the frame round it
// reads as an application's (SF Pro on a Mac; Inter, Cantarell, Noto Sans
// or DejaVu Sans elsewhere, else the code font).
//
// Each frame the chrome asks for text, icons and filled boxes at pixel
// places; each is a picture (render.hpp's PictureDraw) made once and kept
// while it is asked for: a label, by its words, size, weight and colour; an
// icon, by its shape, size and colour; a box, a one-pixel picture of its
// colour stretched over it, its corners rounded by the shader.
#include <climits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common.hpp"
#include "paintsite.hpp"

namespace blit {

class Renderer;
struct FrameDesc;
enum class PaintKind : u8;

// The icons (a 16-unit grid, drawn as lines 1.4 units wide, or filled).
enum class UiIcon : u8 {
    kFolder, kFolderOpen, kFile, kBranch, kWarning, kError, kHammer, kPlay, kBug, kBolt, kStop, kTerminal, kPlug,
    kFlask, kChart, kSearch, kGear, kChevronDown, kChevronRight, kChevronUp, kList, kBell, kClose, kPlus, kMinus, kMore,
    kRefresh, kChip, kCube, kGpu, kMonitor, kCheck, kSidebar, kCollapse, kDownload, kServer, kDot, kLogo, kBook, kPanelBottom,
    kWave, kHistory, kPanelRight, kInspect, kKeyboard, kMenu, kLink, kTag, kBookmark, kCount
};
// One of them by its name ("server", "chart", "refresh"), for a plugin's button: -1 for none (appplugin.cpp).
int ui_icon_named(std::string_view name);

// The frame's colours, from the theme (rgba): what the chrome is drawn in
// (App::chrome, appstudio.cpp).
struct UiChrome {
    float bg[4], chrome[4], line[4], text[4], muted[4], faint[4], accent[4], on_accent[4], hover[4], active[4], sel[4], field[4],
        green[4], red[4], amber[4], shadow[4];
    float toolbar[4];  // a step off the strips and panels (chrome), as they are off the text's (bg)
    float wash[4];     // the accent, faint, over chrome: behind what is lit
    float blue[4], purple[4], key[4];  // the theme's information, hint and keyword colours (kinds of thing: icons)
    bool dark = true;
};

// The UI face's file (SF Pro on a Mac; Inter, Cantarell, Noto Sans, DejaVu
// Sans or the desktop's sans elsewhere); empty where there is none.
std::string ui_face_file();

class UiPaint {
public:
    UiPaint();
    ~UiPaint();
    UiPaint(const UiPaint&) = delete;
    UiPaint& operator=(const UiPaint&) = delete;

    // Opens the typeface (once): `code_font` is the editor's, the last resort.
    void open(const std::string& code_font);
    bool ok() const;
    const std::string& face_path() const { return path_; }

    // (Each of these takes, last, the line it paints for: the caller's, see paintsite.hpp.)

    // Each frame: where the pictures go, and pixels to a point.
    void begin(Renderer* gpu, FrameDesc* fd, float scale, int w, int h);
    void end();
    // The frame it paints into (after begin()): for what is told of beside a picture (paintnote.hpp).
    const FrameDesc& into() const { return *fd_; }
    // (The tests: what text() cut short with an ellipsis since begin(), as it was given.)
    const std::vector<std::string>& cut() const { return cut_; }
    // Later pictures are drawn over every popup added to the frame so far.
    void over_popups();
    // Later pictures are drawn after this many of the frame's popups (over them, under the rest).
    void after(u32 popups) { after_ = popups; }
    // Pictures from here on are kept inside this rectangle (x0 y0 x1 y1, px); none: the window.
    void clip(int x0, int y0, int x1, int y1);
    void unclip();

    // In pixels: how wide a line of text is at `pt` points.
    int text_w(std::string_view s, float pt, bool bold = false);
    // A line of text with its left edge at x, centred down a box (y, h);
    // cut with an ellipsis to `most` pixels. Returns its width.
    int text(int x, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold = false, int most = INT_MAX, PaintSite by = PaintSite::current());
    // The same, centred on cx, or ending at x1.
    int text_mid(int cx, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold = false, PaintSite by = PaintSite::current());
    int text_end(int x1, int y, int h, std::string_view s, float pt, const float rgba[4], bool bold = false, PaintSite by = PaintSite::current());
    // The same in the editor's monospace font (a signature, a value), and its width.
    int code(int x, int y, int h, std::string_view s, float pt, const float rgba[4], int most = INT_MAX, PaintSite by = PaintSite::current());
    int code_w(std::string_view s, float pt);
    // A box, rounded by `radius` px; `opacity` of its colour.
    void rect(int x, int y, int w, int h, const float rgba[4], float radius = 0, float opacity = 1, PaintSite by = PaintSite::current());
    // An outlined box (a field's rim): a box and, inside it by `line`, another.
    void frame(int x, int y, int w, int h, const float line_rgba[4], const float fill_rgba[4], float radius, int line, PaintSite by = PaintSite::current());
    // An icon `size` px square at x, y.
    void icon(UiIcon which, int x, int y, int size, const float rgba[4], PaintSite by = PaintSite::current());

private:
    std::vector<std::string> cut_;
    struct Face;
    struct Entry {
        u32 image = 0;
        int w = 0, h = 0;
        int base = 0;  // (text: its baseline, from the top)
        u64 used = 0;
    };
    // (A face by its place in faces_: 0 regular, 1 semibold, mono_ the code font's.)
    const Entry* text_entry(std::string_view s, float pt, int face, const float rgba[4]);
    int text_in(int face, int x, int y, int h, std::string_view s, float pt, const float rgba[4], int most, PaintSite by);
    int width_in(int face, std::string_view s, float pt);
    bool put(const Entry& e, float x, float y, float w, float h, float radius, float opacity, bool clear, PaintSite by);
    void told(PaintKind kind, const float rgba[4], std::string_view text = {}, int face = 0, int px = 0);
    // Its width, each character, and where each starts (the end of the last after them), in pixels.
    double shape(std::string_view s, int px, int face, std::vector<u32>* cps, std::vector<double>* xs);
    // How many bytes of s, with an ellipsis after them, are at most `most` pixels wide.
    size_t fit(int face, std::string_view s, float pt, int most);

    std::vector<std::unique_ptr<Face>> faces_;  // regular, semibold, then fallbacks for characters they lack
    static std::unique_ptr<Face> load(const std::string& file, int index, int weight);
    std::unordered_set<u32> lacked_;  // the characters none of them had, looked for already
    std::string path_;
    int mono_ = 0;  // (the code font's face; 0, the UI face, where it is the code font or has none)
    bool opened_ = false;
    Renderer* gpu_ = nullptr;
    FrameDesc* fd_ = nullptr;
    float scale_ = 1;
    int w_ = 0, h_ = 0;
    u32 after_ = 0;
    int clip_[4] = {0, 0, 0, 0};
    u64 frame_ = 0;
    std::unordered_map<u64, Entry> cache_;
    u32 device_gen_ = 0;  // (the renderer's device its pictures are on: one made again, they are made again)
    std::unordered_map<u64, int> widths_;
    std::unordered_map<u64, size_t> fits_;  // (fit's answers)
};

}  // namespace blit
