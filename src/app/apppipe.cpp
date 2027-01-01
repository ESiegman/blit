// "Pipe the selection to…": the text selected (in Vim, Visual mode's) sent
// on to another of blit's tools, picked from a list or by a command each:
// the terminal (run there, as "Send the lines to the terminal" does), a
// plot of its numbers (its columns as a CSV in blit's cache, opened in the
// table view and plotted), the struct decoder (its hex bytes with a C
// struct laid over them, hexrows.hpp; a hex view's where they are), a Python or a MATLAB scratch tab
// (an untitled tab in that language, the same one again while it is open,
// the text added at its end), or a comparison: with the clipboard, the
// whole file with the clipboard, or two selections (the first marked, then
// the second compared with it). What is read from the text is
// selpipe.hpp's.
#include <unistd.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "apphex.hpp"
#include "applua.hpp"
#include "apppipeline.hpp"
#include "fsio.hpp"
#include "bytevalues.hpp"
#include "hexrows.hpp"
#include "selpipe.hpp"
#include "tabletabs.hpp"
#include "vim.hpp"

namespace blit {

// Where what is selected is (Visual mode then ends); with nothing selected,
// the file's whole text when `whole`, else false (and why, said).
bool App::pipe_place(u64* lo, u64* hi, bool* chosen, bool whole) {
    Doc& d = *pane_->doc;
    if (d.term || (!d.has_own_text() && !d.hex)) {
        notify("Piping a selection is a file's: the tab in front has no text of its own");
        return false;
    }
    Editor& ed = d.ed;
    *lo = ed.sel_min(), *hi = ed.sel_max();
    *chosen = cfg_.modal ? vim_selection(lo, hi) : ed.has_selection();
    if (!*chosen) {
        if (!whole) {
            notify("Nothing is selected");
            return false;
        }
        *lo = 0, *hi = ed.buf.size();
    }
    if (*chosen && cfg_.modal) vim_->keys(ed, "<Esc>");  // (Visual mode ends)
    if (std::min<u64>(*hi, ed.buf.size()) <= *lo) {
        notify(*chosen ? "The selection is empty" : "The file is empty");
        return false;
    }
    return true;
}

// Its text.
bool App::pipe_take(std::string* text, bool whole) {
    u64 lo = 0, hi = 0;
    bool chosen = false;
    if (!pipe_place(&lo, &hi, &chosen, whole)) return false;
    *text = pane_->doc->ed.buf.text(lo, hi - lo);
    return true;
}

// The list: what the selection (else the whole file) goes to.
void App::pipe_pick() {
    if (pane_->doc->term) return notify("Piping a selection is a file's: a terminal is in front");
    u64 lo = 0, hi = 0;
    bool chosen = false;
    if (!pipe_place(&lo, &hi, &chosen, true)) return;
    std::vector<std::string> items = {
        "The terminal (run there)",
        "A plot of its numbers",
        "The struct decoder (its hex bytes as a C struct)\xE2\x80\xA6",
        "A Python scratch tab",
        "A MATLAB scratch tab",
        "Compare it with the clipboard",
        "Compare the whole file with the clipboard",
        "Mark it, to compare with another selection",
    };
    if (!pipe_mark_.empty()) items.push_back("Compare it with the selection marked (" + pipe_mark_from_ + ")");
    const std::string from = pane_->doc->title.empty() ? std::string(base_name(pane_->doc->ed.path)) : pane_->doc->title;
    // (The pipes scripts offer there: blit.pipe.offer.)
    const size_t own = items.size();
    if (script_)
        for (const ScriptUi::PipeOffer& p : script_->pipe_offers) items.push_back(p.title);
    find_choose_item(chosen ? "Pipe the selection to" : "Pipe the file (nothing is selected) to", std::move(items), [this, doc = pane_->doc->id, rev = pane_->doc->ed.revision(), chosen, from, own, lo, hi](int i) mutable {
        if (i < 0) return;
        // (Its text read now that it is wanted: a large file's is not copied for a list only looked at.)
        const Doc* const d = find_doc(doc);
        if (!d) return;
        if (!chosen) hi = d->ed.buf.size();
        else if (d->ed.revision() != rev) return notify("The text has changed since: select it again", 1);
        std::string text = d->ed.buf.text(i == 6 ? 0 : lo, i == 6 ? d->ed.buf.size() : hi - lo);  // (6: the whole file)
        if (static_cast<size_t>(i) >= own) return pipe_offered(static_cast<size_t>(i) - own, text, lo, hi);
        switch (i) {
        case 0: {
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
            if (text.empty()) return notify("Nothing to send: the selection is blank");
            return term_send_text(text);
        }
        case 1: return pipe_plot(std::move(text));
        case 2: {
            std::string bytes, why;
            if (!pipe_hex_bytes(text, &bytes, &why)) return notify("The struct decoder: " + why, 1);
            return find_choose(kFindInput, "Struct over " + std::to_string(bytes.size()) + " bytes (its name, or struct { u32 magic; u16 ver; })", pipe_struct_last_,
                               [this, bytes, doc, lo](const std::string& typed) {
                                   if (!typed.empty()) pipe_struct(bytes, typed, doc, lo);
                               });
        }
        case 3: return pipe_scratch(text, "python");
        case 4: return pipe_scratch(text, "matlab");
        case 5: return pipe_diff(clip_get(), text, "Selection (against the clipboard)");
        case 6: return pipe_diff(clip_get(), text, (from.empty() ? std::string("File") : from) + " (against the clipboard)");
        case 7:
            pipe_mark_ = std::move(text), pipe_mark_from_ = from.empty() ? std::string("untitled") : from;
            return notify("Marked " + std::to_string(pipe_mark_.size()) + " bytes to compare: select the other and Compare the selection with the one marked");
        case 8: return pipe_diff(pipe_mark_, text, "Two selections");
        default: return;
        }
    });
}

void App::pipe_offered(size_t which, const std::string& text, u64 lo, u64 hi) {
    if (!script_ || !script_->L || which >= script_->pipe_offers.size() || !script_lib("pipe", "_offered")) return;
    const ScriptUi::PipeOffer offer = script_->pipe_offers[which];
    const Doc& d = *pane_->doc;
    lua_State* L = script_->L;
    for (const std::string& s : {offer.pipe, offer.to, offer.title, text}) lua_pushlstring(L, s.data(), s.size());
    script_pipe_about(d);
    for (const u64 n : {d.ed.revision(), lo, hi}) lua_pushinteger(L, static_cast<lua_Integer>(n));
    script_call(8, 0, "blit.pipe");
}

void App::pipe_result(const std::string& to, const std::string& title, const std::string& text, u64 doc, u64 revision, u64 lo, u64 hi) {
    if (to == "plot") return pipe_plot(text);
    if (to == "tab") {
        Doc* tab = pipe_view(title);
        view_tab_fill(*tab, text, {0}, {0}, 0, 0);
        pick_theme();
        dirty_ = true;
        return;
    }
    Doc* d = find_doc(doc);
    if (!d) return;
    if (d->ed.revision() != revision) return notify(title + ": the text has changed since, so it was left as it is", 1);
    if (d->read_only) return notify(title + ": this tab is for reading, so nothing was put in it", 1);
    script_put(*d, lo, hi, text);
}

// Its numbers as columns, in a CSV in blit's cache opened in the table
// view, every column plotted against the rows' places. (Read and written on
// a worker: a large file's take seconds.)
void App::pipe_plot(std::string text) {
    std::string dir = cache_dir();
    if (dir.empty()) return notify("No folder to keep the plot in (no HOME)", 1);
    dir += "/numbers";  // (with the device plots', appserial.cpp)
    if (std::string why; !fs_mkdirs(dir, &why)) return notify("Cannot make " + dir + ": " + why, 1);
    static u32 made = 0;
    const std::string path = dir + "/selection " + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".csv";
    if (text.size() >= (8u << 20)) notify("Reading the numbers to plot\xE2\x80\xA6");
    ++pipe_plotting_;
    cpp_job([text = std::move(text), path](std::stop_token stop) -> std::function<void(App&)> {
        PipeNumbers n;
        std::string why;
        if (!pipe_numbers(text, &n, &why, stop)) why = "Nothing to plot: " + why;
        else if (!fs_write(path, pipe_numbers_csv(n), &why)) why = "Cannot write " + path + ": " + why;
        else why.clear();
        return [path, why, rows = n.rows.size(), columns = n.names.size()](App& app) { app.pipe_plotted(path, why, rows, columns); };
    });
}

void App::pipe_plotted(const std::string& path, const std::string& why, size_t rows, size_t columns) {
    --pipe_plotting_;
    if (!why.empty()) return notify(why, 1);
    if (!open_path(path.c_str(), true)) return;
    Doc& d = *pane_->doc;
    d.title = "Plot: the selection";
    std::vector<u32> ys;
    for (u32 c = 0; c < columns; ++c) ys.push_back(c);
    if (d.table) TableTabs::plot_when_read(*d.table, -1, std::move(ys));
    notify("Plotting " + std::to_string(rows) + " rows of " + std::to_string(columns) + (columns == 1 ? " column" : " columns"));
    dirty_ = true;
}

// The bytes with a struct laid over them from their start: where they are, if
// they were selected (at `from`) in a hex view; else in a tab beside.
void App::pipe_struct(const std::string& bytes, const std::string& spec, u64 doc, u64 from) {
    pipe_struct_last_ = spec;
    const Doc* const d = find_doc(doc);
    const std::string file = !d ? std::string() : d->hex ? hex_file(doc) : d->ed.path;
    struct_layout(spec, file.empty() ? std::string() : parent_of(file), d && d->hex ? hex_abi(*d) : struct_abi(bytes), [this, refuse = find_ask_again(), bytes, doc, from](const StructLayout* s, const std::string& why) {
        if (!s) return refuse(why);
        if (hex_struct_over(doc, from, bytes, *s)) return;
        Doc* tab = pipe_view("Struct over the selection");
        tab->fields = std::make_shared<StructTab>(StructTab{0, *s, bytes});
        pipe_struct_list(*tab, 0);
        pick_theme();
    });
}

void App::pipe_struct_list(Doc& tab, i64 line) {
    StructPage p = pipe_struct_page(tab.fields->layout, tab.fields->bytes);
    view_tab_fill(tab, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
}

// The text at the end of the language's scratch tab (an untitled one in it
// that is open, else a new one), shown with the cursor after it.
void App::pipe_scratch(const std::string& text, const std::string& lang) {
    Pane* where = nullptr;
    size_t at = 0;
    Doc* tab = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size() && !tab; ++i) {
            Doc& o = *p->docs[i];
            if (o.lang == lang && o.ed.path.empty() && o.title.empty() && !o.read_only && o.has_own_text()) tab = &o, where = p.get(), at = i;
        }
    if (tab) {
        focus_pane(where);
        tab_show(at);
    } else {
        tab_new();
        tab = pane_->doc;
        set_language(*tab, lang);
    }
    Editor& ed = tab->ed;
    ed.move_to(ed.buf.size(), false);
    std::string add = text;
    if (ed.buf.size() > 0 && ed.buf.text(ed.buf.size() - 1, 1) != "\n") add.insert(0, "\n");
    if (!add.ends_with('\n')) add += '\n';
    ed.insert(add);
    if (cfg_.modal) vim_attach();
    scroll_to_cursor();
    notify(std::string(lang == "matlab" ? "MATLAB" : "Python") + " scratch tab: the selection added at its end");
    dirty_ = true;
}

// A read-only tab after the one in front, titled `title` (that tab again, if it is there), shown.
Doc* App::pipe_view(const std::string& title) {
    Doc* tab = nullptr;
    size_t at = pane_->tab;
    for (size_t i = 0; i < pane_->docs.size() && !tab; ++i)
        if (pane_->docs[i]->read_only && pane_->docs[i]->title == title) tab = pane_->docs[i].get(), at = i;
    if (!tab) {
        tab = add_doc(++at);
        tab->title = title;
        tab->read_only = true;
    }
    tab_show(at);
    return tab;
}

// `was` against `now`, as "Compare with disk" shows a file against its disk.
void App::pipe_diff(std::string_view was, std::string_view now, const std::string& title) {
    if (was.empty()) return notify(title.find("clipboard") != std::string::npos ? "The clipboard is empty: nothing to compare with" : "Nothing to compare with", 1);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    diff_text(was, now, &text, &off, &style, &first);
    Doc* tab = pipe_view(title);
    view_tab_fill(*tab, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    pick_theme();
    dirty_ = true;
}

void App::pipe_mark() {
    std::string text;
    if (!pipe_take(&text, false)) return;
    const Doc& d = *pane_->doc;
    pipe_mark_ = std::move(text);
    pipe_mark_from_ = !d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : std::string(base_name(d.ed.path));
    notify("Marked " + std::to_string(pipe_mark_.size()) + " bytes to compare: select the other and Compare the selection with the one marked");
}

void App::pipe_against_mark() {
    if (pipe_mark_.empty()) return notify("No selection is marked: Mark the selection to compare first");
    std::string text;
    if (!pipe_take(&text, false)) return;
    pipe_diff(pipe_mark_, text, "Two selections");
}

BLIT_COMMANDS(Pipe, 435) {
    cmds.own("Pipe the selection to\xE2\x80\xA6", {}, [this] { pipe_pick(); });
    cmds.own("Build a pipeline step by step", {}, [this] { pipelines().open(); });
    cmds.own("Run the pipeline's next step", {}, [this] { pipelines().run_step(); });
    cmds.own("Run the pipeline again from its start", {}, [this] { pipelines().run_all(); });
    cmds.own("Show the pipeline step's whole output", {}, [this] { pipelines().show_output(); });
    cmds.own("Stop the pipeline's step", {}, [this] { pipelines().stop(); });
    cmds.own("Plot the selected numbers", {}, [this] {
        if (std::string t; pipe_take(&t, true)) pipe_plot(std::move(t));
    });
    cmds.own("Decode the selected bytes as a C struct\xE2\x80\xA6", {}, [this] {
        std::string bytes, why;
        u64 lo = 0, hi = 0;
        bool chosen = false;
        if (!pipe_place(&lo, &hi, &chosen, true)) return;
        if (!pipe_hex_bytes(pane_->doc->ed.buf.text(lo, hi - lo), &bytes, &why)) return notify("The struct decoder: " + why, 1);
        find_choose(kFindInput, "Struct over " + std::to_string(bytes.size()) + " bytes (its name, or struct { u32 magic; u16 ver; })", pipe_struct_last_, [this, bytes, doc = pane_->doc->id, lo](const std::string& typed) {
            if (!typed.empty()) pipe_struct(bytes, typed, doc, lo);
        });
    });
    cmds.own("Send the selection to a Python scratch tab", {}, [this] {
        if (std::string t; pipe_take(&t, false)) pipe_scratch(t, "python");
    });
    cmds.own("Send the selection to a MATLAB scratch tab", {}, [this] {
        if (std::string t; pipe_take(&t, false)) pipe_scratch(t, "matlab");
    });
    cmds.own("Compare the selection with the clipboard", {}, [this] {
        if (std::string t; pipe_take(&t, false)) pipe_diff(clip_get(), t, "Selection (against the clipboard)");
    });
    cmds.own("Compare the file with the clipboard", {}, [this] {
        const Doc& d = *pane_->doc;
        if (d.term || !d.has_own_text()) return notify("Comparing with the clipboard is a file's: the tab in front has no text of its own");
        const std::string name = !d.title.empty() ? d.title : d.ed.path.empty() ? std::string("File") : std::string(base_name(d.ed.path));
        pipe_diff(clip_get(), d.ed.buf.text(0, d.ed.buf.size()), name + " (against the clipboard)");
    });
    cmds.own("Mark the selection to compare", {}, [this] { pipe_mark(); });
    cmds.own("Compare the selection with the one marked", {}, [this] { pipe_against_mark(); });
}

}  // namespace blit
