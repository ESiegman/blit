#pragma once
// FrameAccess: the frame as a feature draws in it: the font and the theme,
// the frame's parts and their sizes, the view in front (its rows, lines and
// cells, its scrolling), popups and boxes floated over the text, the painter
// and the renderer.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

struct SDL_Window;

namespace blit {

struct SplitBox;  // (layoutaccess.hpp)
class Font;
struct Pane;  // (a split: a token here, kept and given back)
struct Look;
class UiPaint;    // (uipaint.hpp)
struct UiChrome;
class Renderer;
struct ThemeColors;
struct Theme;  // (frame.hpp)
struct Popup;    // (frame.hpp)
class UiPaint;

class FrameAccess {
public:
    virtual ~FrameAccess() = default;

    // Which of the frame's text views is the one in front's (a feature's
    // marks drawn in it); a frame drawn now (the tests: what is drawn asked
    // for); the popups over the text (completions, hover, signature) closed.
    virtual u32 front_view() = 0;
    virtual void frame_now() = 0;
    virtual void popups_close() = 0;

    // Whether the window is still to be drawn again (the tests: settled).
    virtual bool redraw_due() = 0;

    // The font text is drawn in (marks a feature makes in the text, as cells).
    virtual Font& font() = 0;

    // Lines in a box floated over the text in front (at its cursor, else in
    // the middle), titled, until Esc.
    virtual void float_box(std::string title, std::vector<std::string> lines, bool at_cursor) = 0;

    // Pixels per window coordinate.
    virtual float density() = 0;

    // The theme's colours taken again (a tab of a new kind is on show).
    virtual void theme_pick() = 0;

    // What draws in pixels over the cells (null: nothing yet, before the font).
    // Before drawing, ok() says whether it can.
    virtual UiPaint* painter() = 0;

    // The renderer the views a feature draws in tabs of their own (a PDF's
    // pages, a picture, a table) draw with; where the mouse is (pixels).
    virtual Renderer& renderer() = 0;
    virtual void mouse_at(float* x, float* y) = 0;

    // The frame's tool windows (appstudio.cpp), for a panel a feature docks
    // along the bottom (the serial picker): whether the frame is drawn in the
    // window drawn now (not distraction-free, not a second window); its
    // colours; a header's height; points in pixels at the interface's scale;
    // the room along the bottom of a window w by h pixels (0 by 0: blit's
    // window), above the command line and the status bar: its left (x0), its
    // right (x1) and its bottom (y1).
    virtual bool frame_drawn() = 0;
    virtual UiChrome chrome() = 0;
    virtual int head_px() = 0;
    virtual int pt(float points) = 0;
    virtual SplitBox bottom_room(int w, int h) = 0;

    // The cell of the keyboard's split's text (its own size, zoomed or not).
    virtual void text_cell(int* cw, int* ch) = 0;

    // The tab in front's view: the row a line is drawn on, folded and wrapped
    // lines counted (a line past the last: the rows there are); the line a
    // row shows (a row past the last: the lines there are); the cursor's line
    // as it was last laid out, and whether a selection was drawn.
    virtual u64 front_row(u64 line) = 0;
    virtual u64 front_line_at(u64 row) = 0;
    virtual void front_laid_out(u64* line, bool* selected) = 0;

    // The colours the theme has for indent lines (History's lanes take them).
    virtual u32 guide_inks() = 0;

    // The window's size in pixels; a box floated over the text drawn as a menu
    // is (its corners, its shadow, how it comes).
    virtual void window_px(int* w, int* h) = 0;
    virtual void float_menu(Popup& p) = 0;

    // For the pictures and the Markdown preview: the theme's colours and the
    // background drawn; a row's block characters drawn in pixels (bars,
    // sparklines); whether blit is presenting (focus mode "show").
    virtual const ThemeColors& theme_colors() = 0;
    virtual const float* theme_bg() = 0;
    virtual void glyph_line(std::string_view text, int x0, int y, int cw, int ch) = 0;
    virtual bool presenting() = 0;

    // The context menu shut. Where the frame's parts are: the splits' left
    // edge, the right strip's width, the status bar's, the toolbar's and Vim's
    // line's heights, the window's width (px).
    virtual void context_close() = 0;
    virtual int chrome_left_px() = 0;
    virtual int right_px() = 0;
    virtual int status_px() = 0;
    virtual int toolbar_px() = 0;
    virtual int vim_px() = 0;
    virtual int window_px_w() = 0;

    // The window (null: none); the frame's colours; pixels per point of text.
    virtual SDL_Window* sdl_window() = 0;
    virtual const Theme& frame_theme() = 0;
    virtual float text_scale() = 0;

    // There is a font yet.
    virtual bool font_ready() = 0;

    // For the studio frame (appstudio.hpp): its painter in the UI face, lent
    // to the rest of the window; the frame drawn (not in distraction free or
    // presentation mode); the strips' widths and where the side panel starts;
    // a split's tab bar's height (0: none); the mouse in the window.
    virtual void ui_painter_set(UiPaint* ui) = 0;
    virtual bool studio_on() = 0;
    virtual int strip_px() = 0;
    virtual int rstrip_px() = 0;
    virtual int panel_x0() = 0;
    virtual int tabs_px() = 0;  // a split's tab bar's height (0: none)
    virtual bool mouse_in_window() = 0;

    // The split with the keyboard as the popups and marks are placed by
    // it: its text view in the frame, the cursor's line, where its text
    // starts and its right and bottom edges, how far it is scrolled, the
    // text's left margin (px); where it is scrolling to, and that set.
    struct FrontSplit {
        u32 view = 0;
        u64 cur_line = 0;
        int x1 = 0, y1 = 0, text_x = 0, text_y = 0, pad_x = 0;
        double scroll_x = 0, scroll_y = 0;
    };
    virtual FrontSplit front_split() = 0;
    virtual double front_target_y() = 0;
    virtual void front_target_y_set(double y) = 0;

    // The frame's text view with the keyboard; pixels per window
    // coordinate; the window's height (px); a cell of the front split's
    // text (px); its height; its rows and lines, one from the other (a
    // wrapped line has several); how far it can scroll; a point (window
    // coordinates) as an offset in its file, and as a line and column; a
    // split's text view; every split's text laid out again (a change to
    // files).
    virtual u32 focus_view() = 0;
    virtual int window_w() = 0;
    virtual int window_h() = 0;
    virtual int text_cw() = 0;
    virtual int text_ch() = 0;
    virtual double view_h() = 0;
    virtual u64 row_of_line(u64 line) = 0;
    virtual u64 line_of_row(u64 row) = 0;
    virtual double max_scroll_y() = 0;
    virtual u64 offset_at_point(float x, float y) = 0;
    virtual void point_line_col(float x, float y, u64* line, u32* col) = 0;
    virtual u32 split_view(Pane* split) = 0;
    virtual u64 split_cursor_line(Pane* split) = 0;
    virtual void splits_relaid() = 0;

    // The line and the column of the text that a cell of a row shows, and
    // the row and the cell a place of the text is shown at (a line wrapped,
    // or drawn otherwise than it is written); a colour of the theme's
    // palette taken for an ink.
    virtual void cell_shows(u64 row, u32 cell, u64* line, u32* col) = 0;
    virtual void shown_at(u64 line, u32 col, u64* row, u32* cell) = 0;
    virtual void palette_set(u32 ink, const std::array<float, 4>& rgba) = 0;

    // The pointer dragging the text; the dark appearance; the look; a popup
    // placed and drawn as a float of its kind (LspFeature's kFx).
    virtual bool dragging() = 0;
    virtual bool dark() = 0;
    virtual Look look() = 0;
    virtual void float_popup(Popup& p, int kind) = 0;

    // A fold's mark in the gutter, the gutter on show.
    virtual bool fold_header(u64 line) = 0;
    virtual bool gutter_shown() = 0;

    // The rows the front split shows, and the cursor's column there; whether
    // this window draws the frame.
    virtual int visible_rows() = 0;
    virtual u32 front_cur_col() = 0;
    virtual bool chrome_here() = 0;
};

}  // namespace blit
