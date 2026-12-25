#pragma once
// LayoutAccess: the window's splits and tabs as a feature arranges them: a
// tab made, found, shown, focused or closed, splits beside and below, the
// side panel, the dock along the bottom and the right strip, a view's tab of
// a feature's own.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Doc;
struct Pane;  // (a split: a token here, kept and given back)

// Where a split is in the window, in pixels: its left and right, the top
// of its text (below its tabs) and its bottom.
struct SplitBox {
    int x0 = 0, text_y = 0, x1 = 0, y1 = 0;
    int text_x = 0;  // (where its text starts, right of the line numbers)
};

class LayoutAccess {
public:
    virtual ~LayoutAccess() = default;

    // The open tab of that title and kind brought to the front, the text given
    // the keyboard (null: none is open).
    virtual Doc* tab_titled(const std::string& title, const std::function<bool(const Doc&)>& kind) = 0;

    // A console's tab in the dock below the text (made there, read-only, if
    // *id is not open; its number kept in *id), titled `title`, brought to the
    // front with the keyboard.
    virtual Doc* dock_tab(u64* id, const std::string& title) = 0;

    // A tab's view scrolled to its cursor, if it is in front of its split.
    virtual void tab_cursor_shown(u64 id) = 0;

    // A file opened in a split of the text's, not the one of tab `away_from`
    // (a console's) nor the dock, the keyboard left where it is.
    virtual void open_file_aside(const std::string& path, u64 away_from) = 0;

    // `work` done, then the keyboard given back to the split that had it (if
    // it is still there).
    virtual void focus_kept(const std::function<void()>& work) = 0;

    // A tab brought to the front of its split, the keyboard left where it is.
    virtual void tab_to_front(u64 id) = 0;

    // A number of a feature's own for a set of problems, unique as tabs'
    // numbers are.
    virtual u64 new_id() = 0;

    // Each split's tab in front.
    virtual std::vector<Doc*> front_docs() = 0;

    // A tab of its own in a split made to the right of the one in front (in the
    // one in front, when there is no room), shown there; the keyboard stays.
    virtual Doc* new_doc_beside() = 0;

    // A tab brought to the front of its split, the keyboard left where it is.
    virtual void tab_shown_there(u64 id) = 0;

    // The pixels a tab's text has (its split's), or half the split in front's
    // when it is not open (0: neither).
    virtual void tab_room(u64 id, int* w, int* h) = 0;

    // The split a tab is in (null: it is not open).
    virtual Pane* tab_split(u64 id) = 0;

    // A split made to the right of one (null: no room for it); while a
    // preview in place of its file is being made (preview_here), that one.
    virtual bool preview_here() = 0;
    virtual Pane* split_beside(Pane* split) = 0;
    // The split made beside this one, and this one: the first's share of their room.
    virtual void split_share(Pane* split, float first) = 0;

    // What opens next opened in this split (new_doc, show_doc), as if it had the
    // keyboard, without focusing it: lent, and given back (split_lend again with
    // keys_split's, or keys_back).
    virtual void split_lend(Pane* split) = 0;    // A new tab right after a tab, in its split (null: it is not open); not shown.
    virtual Doc* new_doc_after(u64 id) = 0;

    // Where a split is in the window, in pixels: its left and right, the top of
    // its text (below its tabs) and its bottom.
    virtual SplitBox split_box(Pane* split) = 0;

    // Each split that shows a tab, with the tab in front of it.
    virtual std::vector<std::pair<Pane*, Doc*>> front_splits() = 0;

    // The view in front scrolled (its target) to have a line (from 0) a third of
    // the way down, as a function gone to is shown.
    virtual void scroll_line_third(u64 line) = 0;

    // Each split's tabs, in turn, with the split they are in.
    virtual void each_tab_split(const std::function<void(Pane* split, Doc& d, bool in_front)>& each) = 0;

    // Each split's tabs, in turn (in_front: the one its split shows).
    virtual void each_tab(const std::function<void(Doc& d, bool in_front)>& each) = 0;

    // A tab for a file of a view a feature draws, its view given by `fill`
    // before it is shown, in place of an empty untitled file in front, else
    // after it; each split's tab in front, with the room its view has (x, y,
    // w, h: pixels).
    virtual Doc* view_tab_open(const std::string& path, const std::function<void(Doc&)>& fill, Pane* in = nullptr, size_t in_at = 0) = 0;
    virtual void each_split(const std::function<void(Pane* split, Doc& front, int x, int y, int w, int h)>& each) = 0;

    // A link opened as a click on it opens it (beside: in the split beside).
    virtual void open_link(const std::string& url, bool beside) = 0;
    // One in the Docs tab's page on show, from that page's address, there
    // (outside: in the browser).
    virtual void docs_link(const Doc& tab, const std::string& link, bool outside) = 0;

    // The tab open on a file (its full path; the keyboard's split's first),
    // 0 for none; `work` done in another split (the first that is neither
    // the dock nor floating, else a new one to the right), the keyboard
    // given back after; the keyboard given to the first split whose tab in
    // front fits; a place in the tab in front gone to (from 0).
    virtual u64 open_id(const std::string& full) = 0;
    virtual void in_other_split(const std::function<void()>& work) = 0;
    virtual void focus_split_where(const std::function<bool(const Doc& front)>& fits) = 0;
    virtual void front_go(u64 line, u64 col) = 0;

    // (A view's tab given `in` a split, in the place of its tab `in_at`.) A
    // view's tab of no file, after the one in front; one in a new split below
    // (the keyboard staying where it is); the split and place of the first tab
    // that fits (false: none), and that tab shown with the keyboard.
    virtual Doc* view_tab_add(const std::function<void(Doc&)>& fill) = 0;
    virtual Doc* view_tab_below(const std::function<void(Doc&)>& fill) = 0;
    virtual bool tab_where(const std::function<bool(const Doc&)>& fits, Pane** in, size_t* at) = 0;
    virtual void tab_focus_at(Pane* in, size_t at) = 0;

    // A new tab, never saved, with this text in it.
    virtual void text_new(const std::string& text) = 0;

    // The split and place of a tab by its number, the keyboard's split
    // looked in first (false: it is closed).
    virtual bool tab_find(u64 id, Pane** in, size_t* at) = 0;
    // And brought to the front with the keyboard, the hidden terminals' split shown for one in it.
    virtual void tab_go(u64 id) = 0;

    // The line at the top of the view in front (where it is scrolling to); a
    // tab brought to the front with the keyboard (its split focused if it is
    // not, the tab shown if it is not), its view scrolled at once to have line
    // `top` (from 0) at its top (false: it is not open); a new tab at the end
    // of the keyboard's split, not shown.
    virtual u64 front_top_line() = 0;
    virtual bool tab_at_line(u64 id, u64 top) = 0;
    virtual Doc* new_doc_end() = 0;

    // A tab closed by its split and place: without asking, the keyboard left
    // where it is; or with the keyboard given to its split first, asking
    // about its changes unless `force` (false: it stays).
    virtual void tab_close_in(Pane* in, size_t at) = 0;
    virtual bool tab_close_at(Pane* in, size_t at, bool force) = 0;

    // The tree's folder at a point of the window ("": not on the Files tab);
    // the file or folder chosen in the tree while it has the keyboard ("":
    // none).
    virtual std::string panel_folder_at(float x, float y) = 0;
    virtual std::string panel_chosen() = 0;

    // A read-only tab of text (the one of that title made again, if it is
    // open).
    virtual void text_tab(const std::string& title, const std::string& text) = 0;

    // A tab shown in its split, the keyboard staying where it is (its place in
    // the tab bar shown even if it is in front already).
    virtual void tab_revealed(u64 id) = 0;

    // The view in front scrolled to its cursor as a jump's place is shown (out
    // of view: a third of the way down).
    virtual void cursor_shown_jump() = 0;

    // A split's text drawn again from the start (null: none); the tab a split
    // shows; the columns of text it shows, left of its minimap, less one (the
    // scroll bar's strip is over the last): what a diff in two columns or a
    // merge in three has room for; how far its text is scrolled down, in
    // pixels.
    virtual void split_stale(Pane* split) = 0;
    virtual Doc* split_doc(Pane* split) = 0;
    virtual u32 split_cols(Pane* split) = 0;
    virtual double split_scroll(Pane* split) = 0;

    // The side panel: how wide it is in pixels (0: shut), where the mouse is
    // over it in pixels from its corner (false: not over the window), whether
    // it has the keyboard; the top folder of the session's (the first, or
    // another) a path is in ("").
    virtual int panel_px() = 0;
    virtual bool panel_mouse(int* px, int* py) = 0;
    virtual bool panel_keys() = 0;
    virtual std::string folder_top(const std::string& path) = 0;

    // Whether the Inspector is shown (it says who last changed the cursor's
    // line).
    virtual bool inspector_shown() = 0;

    // A tab closed without asking where it is in the keyboard's split (false:
    // it is not).
    virtual bool tab_close_here(u64 id) = 0;

    // A tab made after the one in front of a split (its first, if it has
    // none), shown in front there, the keyboard left where it is; whether a
    // split floats; tabs closed without asking, the keyboard left where it was
    // if that split is still there.
    virtual Doc* new_doc_in(Pane* split) = 0;
    virtual bool split_floating(Pane* split) = 0;
    virtual void tabs_close(const std::vector<u64>& ids) = 0;

    // Whether the start page shows.
    virtual bool start_shown() = 0;

    // A tab shown in front of its split with the keyboard.
    virtual void tab_focus(u64 id) = 0;

    // The right strip's tool window given the keyboard or it taken back, shut;
    // the file tree's folder ("" when it is not rooted).
    virtual void right_focus(bool on) = 0;
    virtual void right_close() = 0;
    virtual std::string panel_root_dir() = 0;

    // A plugin's document opened in a tab ("tab": the split in front's,
    // "right", "below", "bottom": the dock) and shown; one shut, unsaved or
    // not.
    virtual u64 doc_open_where(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus) = 0;
    virtual bool doc_show_tab(u64 id, bool focus) = 0;
    virtual void doc_close_forced(u64 id) = 0;

    // The side panel's tab (and a plugin's tab of it), shown, toggled, a name
    // typed into its tree (1: a new file); the bottom panel (its split, what
    // it shows: 1 terminals, 2 a serial port, 3 the console), hidden; the
    // right strip's tool window (App's kRight*), toggled, the mouse over it
    // and a click; Settings.
    virtual u32 panel_tab() = 0;
    virtual std::string panel_tab_name(u32 tab) = 0;  // ("" for a plugin's)
    virtual void panel_show_tab(u32 tab) = 0;
    virtual void panel_toggle() = 0;
    virtual void panel_begin_input(u8 kind) = 0;
    virtual Pane* dock_pane() = 0;
    virtual bool dock_edges(int* x0, int* y0, int* x1) = 0;  // the bottom panel's split, if it is there
    virtual int dock_tool() = 0;
    virtual void dock_hide() = 0;
    virtual int right_tool() = 0;
    virtual void right_toggle(int tool) = 0;
    virtual bool right_hover(int px, int py) = 0;
    virtual bool right_mouse_down(int px, int py, int clicks) = 0;
    virtual void settings_open() = 0;

    // The front split's tab at a place (from 0) as Go to definition goes.
    virtual void show_place(u64 line, u64 col) = 0;

    // Whether the side panel has the keyboard; a tab's wrap width; the split
    // in front, one focused by its id.
    virtual bool panel_has_keyboard() = 0;
    virtual u32 tab_wrap_width(u64 doc) = 0;
    virtual u64 front_split_id() = 0;
    virtual void split_focus_id(u64 id) = 0;

    // Every tab and one by its id, the hidden terminals' split's too.
    virtual void each_tab_any(const std::function<void(Doc& d)>& each) = 0;
    virtual Doc* find_doc_any(u64 id) = 0;

    // The tab showing a file, if any (the focused split's first).
    virtual Doc* tab_of_file(const std::string& full, Pane** in) = 0;

    // A split's id and its tabs; a new split under the keyboard's, `share` of
    // the room left to it, with a new tab that is not shown yet, the keyboard
    // given to it (null: no room).
    virtual u64 split_id(Pane* split) = 0;
    virtual std::vector<Doc*> split_tabs(Pane* split) = 0;
    virtual Doc* split_under_new(float share) = 0;
};

}  // namespace blit
