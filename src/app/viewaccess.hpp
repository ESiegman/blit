#pragma once
// ViewAccess: views of data a feature opens: tables (of a source, a file, a
// JSON tree), pictures and live plots, results tabs, files compared, and the
// time bus their time cursors share.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

struct SDL_MouseButtonEvent;  // (SDL_events.h)

namespace blit {

struct ResultHit;  // (panelhost.hpp)
struct StructLayout;  // (hexrows.hpp)
struct StructAbi;
struct HexLit;
class TableSource;
struct Doc;
struct Pane;  // (a split: a token here, kept and given back)
struct ImageView;
struct PictureInfo;
struct InspectRemote;   // (inspect.hpp)
class TimeBus;          // (timebus.hpp)

class ViewAccess {
public:
    virtual ~ViewAccess() = default;

    // A table tab named `name` of rows from elsewhere (made by `make` on a
    // worker); `enter` given a row's first cell when Enter is pressed on it.
    using TableMaker = std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)>;
    virtual void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;

    // Two files compared byte by byte in a tab (named as given), its number.
    virtual u64 hexdiff_files(const std::string& a, const std::string& b, std::string name_a = {}, std::string name_b = {}) = 0;

    // A file in the hex editor (apphex.cpp), the cursor at a byte of it; and a
    // C struct by its name (looked for in the tabs, then the project, else
    // `near`'s folder) or as typed, for laying over bytes: given to `then`,
    // at once, or once a worker has looked through the project (null: why not).
    // hex_edit's `then`, once the file's bytes are in the tab, at once or later
    // (a large file, another machine's: read on a worker); given false if they
    // are not (it could not be read, and that was said, or its tab was closed
    // first).
    virtual void hex_edit(const std::string& path, u64 offset, std::function<void(bool there)> then = {}) = 0;
    virtual void struct_layout(const std::string& spec, const std::string& near, const StructAbi& abi, std::function<void(const StructLayout* s, const std::string& why)> then) = 0;
    // A hex editor's tab: the one open on a file (0: none) and the file it is
    // of ("": it is none); its bytes as they are in the tab, edits and all
    // (false: why its rows can't be read); the byte its cursor is on; bytes
    // of it lit (none: `lit.len` 0), its cursor put on them and the view
    // brought to them if `go`, wherever the keyboard is.
    virtual u64 hex_tab(const std::string& path) = 0;
    virtual std::string hex_file(u64 tab) = 0;
    virtual bool hex_bytes(u64 tab, std::string* bytes, std::string* why) = 0;
    virtual u64 hex_cursor(u64 tab) = 0;
    virtual void hex_light(u64 tab, const HexLit& lit, bool go) = 0;
    // A JSON tree (appjson.cpp) of text `read` gives on a worker (false: why
    // not), in a tab named `name`, `key` its own.
    virtual void json_tree_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read) = 0;

    // A tab of a picture (a file, or one made) titled `title`, brought to
    // the front if one so titled is open.
    virtual void picture_tab(const std::string& title, const std::string& picture) = 0;

    // A TSV or CSV file as a table tab.
    virtual void open_table_file(const std::string& path, Pane* in = nullptr, size_t in_at = 0, std::string* bytes = nullptr) = 0;

    // Two texts compared line by line in the hex diff's tab titled `title`
    // (made again if it is open), each with its file and the name it is shown
    // by.
    virtual void text_compare(const std::string& title, const std::string& path_a, const std::string& name_a, std::string a, const std::string& path_b, const std::string& name_b, std::string b) = 0;

    // Pictures a feature made forgotten: those `named` says yes to (how many).
    virtual size_t pictures_unmade(const std::function<bool(const std::string&)>& named) = 0;

    // Hits listed in a results tab of their own under `title`.
    virtual void results_show(const std::string& title, std::vector<ResultHit> hits) = 0;

    // The pictures made and their tabs looked at again (one was drawn again
    // on disk).
    virtual void pictures_recheck() = 0;

    // A table from elsewhere put in that tab, in place of what it had.
    virtual void open_table_in(u64 doc, const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;

    // A remote kernel's array as a picture: its overview, its parts fetched as
    // they come on show (false: not opened).
    virtual bool picture_open_remote(const std::string& overview, InspectRemote remote) = 0;

    // A file opened as its text (a CSV's, though its table is open).
    virtual void open_as_text(const std::string& path) = 0;

    // A report table's cell's source gone to (gd: false, none); the program a
    // table's reader runs Python with, asked on the reader's thread (the
    // folder's, once it is known); a data file (an array) as a picture.
    virtual bool report_cell_source(u64 doc, const std::string& cell) = 0;
    virtual std::function<std::string()> python_for_reader(const std::string& dir) = 0;
    virtual void open_data_picture(const std::string& path) = 0;

    // A database's query buffer opened beside its tab (appsql.hpp).
    virtual void query_buffer(const std::string& db) = 0;

    // Git's difftool or mergetool ("diff" or "merge" of `files`) in a tab, its
    // number (0: none).
    virtual u64 compare_open(const std::string& how, const std::vector<std::string>& files) = 0;

    // Two pictures compared in a tab's view (empty: their files come later).
    virtual std::shared_ptr<ImageView> picture_compare(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) = 0;

    // The frames of the pictures drawn so far.
    virtual u64 frames() = 0;

    // A picture as far as it has been read (asked for if it was not), its
    // GPU image for the frame being drawn, whether one is still being read,
    // a count that goes up whenever one has been (appimage.hpp).
    virtual const PictureInfo* picture(const std::string& path) = 0;
    virtual u32 picture_gpu(const std::string& path, double w, double h) = 0;
    virtual bool pictures_busy() = 0;
    virtual u64 pictures_gen() = 0;

    // A live figure's (the Plots tab's) wheel and mouse, in an image tab.
    virtual bool plot_wheel(const Doc* doc, float y, float mx, float my) = 0;
    virtual bool plot_mouse_down(const Doc* doc, const SDL_MouseButtonEvent& b, float px, float py) = 0;
    virtual bool plot_mouse_motion(float px, float py, bool held) = 0;
    virtual bool plot_mouse_up() = 0;

    // The time bus (timebus.hpp): one shared time cursor for every tab that
    // shows time. A feature with a time cursor of its own joins it, observes
    // its cursor and follows the bus's as timebus.hpp's first comment says;
    // App does so for the wave, trace and log tabs each frame (apptimebus.cpp).
    virtual TimeBus& time_bus() = 0;
};

}  // namespace blit
