// A file's preview: beside it, in a split to its right, or in place of it,
// over the file in its own split and gone again with the same key or Esc.
// What has one is the same either way: Markdown, a notebook, an SVG, a
// Graphviz file or a block design, JSON (as a tree), another markup, an
// FPGA tool's report (its tables).
//
// In place, the preview is a tab after the file's (Doc::over: the file it
// is over), closed on the way back. The file's own tab keeps its cursor,
// undo and unsaved text; its view comes back as it was, or, where the
// preview knows its lines (it begins at those the file showed) and has been
// read on, with the preview's first line at its top. The views themselves are made by the
// features that make them beside a file: they ask preview_here() where to.
#include <algorithm>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdiagramrun.hpp"
#include "appsyscanvas.hpp"
#include "appqueues.hpp"
#include "appdiagramview.hpp"
#include "appdocsets.hpp"
#include "appimage.hpp"
#include "appjson.hpp"
#include "appmarkdown.hpp"
#include "appreport.hpp"
#include "apppcap.hpp"
#include "apptable.hpp"
#include "diagramlang.hpp"
#include "imagetabs.hpp"
#include "vim.hpp"

namespace blit {

// Cmd+Shift+V, or in place: an SVG's picture, a notebook's view (shown or
// closed), or a Markdown preview (of a Markdown file, or a new one of no
// language yet)... Anything else is refused on the bottom line: a report or
// a log drawn as Markdown is mangled.
void App::preview_open() {
    const Doc& d = *pane_->doc;
    const bool here = preview_here();
    if ((d.image && ImageTabs::source(*d.image)) || (!d.image && !d.md && ImageTabs::is_svg_path(d.ed.path))) images().svg_preview();
    else if (d.nb || MarkdownFeature::notebook(d)) here ? markdown().open() : markdown().nb_view_toggle();
    else if (d.diagram || (d.has_own_text() && diagram_file(d.ed.path))) diagram_tabs().beside();
    else if (fpga_reports().here()) fpga_reports().tables();  // (an FPGA tool's report: its tables)
    else if (d.has_own_text() && !d.jtree && !d.nb && (d.ed.path.ends_with(".json") || d.ed.path.ends_with(".geojson") || file_language() == "json")) json_trees().tree_open();  // (JSON: as a tree)
    else if (d.has_own_text() && docset_pages().is_markup_path(d.ed.path)) docset_pages().markup_open();  // (reStructuredText, Org, AsciiDoc…: through their programs)
    else if (d.md || (d.has_own_text() && (file_language() == "markdown" || (d.ed.path.empty() && d.lang.empty() && d.title.empty() && !d.read_only)))) markdown().open();  // (a new file, not what a tool or a command said)
    else notify("No preview: " + (!d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1)) + " is not Markdown, another markup, a notebook or an SVG");
}

void App::preview_beside() {
    if (pane_->doc->over) preview_back();  // (from the one in place: beside its file instead)
    preview_over_ = {};
    preview_open();
}

// Whether a preview asked for now goes over the file in front.
bool App::preview_here() const { return preview_over_.file && pane_ && pane_->id == preview_over_.pane && pane_->doc && pane_->doc->id == preview_over_.file; }

void App::preview_in_place() {
    Doc& d = *pane_->doc;
    if (d.over) return preview_back();
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i]->over == d.id) return tab_show(i);  // (left by its tab: to it again)
    const bool preview = d.md || d.diagram || d.jtree || d.docs || (d.image && ImageTabs::source(*d.image));
    if (preview) return preview_open();  // (one beside its file: to the file)
    const u64 top = line_of_row(static_cast<u64>(std::max(0.0, pane_->target_y) / text_ch()));
    preview_over_ = {d.id, pane_->id, next_doc_id_, std::min<u64>(top, d.ed.buf.line_count() - 1)};
    preview_open();
    preview_claim();
}

// The view that has come over the file (at once, or once it was read: a
// JSON tree, a markup, the table chosen of a report): its preview from now on.
void App::preview_claim() {
    if (!preview_over_.file) return;
    if (!pane_ || pane_->id != preview_over_.pane || !pane_->doc) {
        preview_over_ = {};
        return;
    }
    Doc& d = *pane_->doc;
    if (d.id == preview_over_.file) {
        if (!find_open_ && !json_trees().busy() && !docset_pages().markup_busy()) preview_over_ = {};  // (nothing is on its way)
        return;
    }
    if (d.id >= preview_over_.first && (d.read_only || d.drawn_over())) {
        d.over = preview_over_.file;
        markdown().start_at(d, preview_over_.line);
        dirty_ = true;
    }
    preview_over_ = {};
}

// Back to the file, and the preview closed.
void App::preview_back() {
    const u64 view = pane_->doc->over;
    const u64 preview = pane_->doc->id;
    Pane* where = nullptr;
    size_t at = 0;
    if (!view || !find_doc(view, &where, &at)) {
        pane_->doc->over = 0;
        return notify("The file this is a preview of is closed", 1);
    }
    u64 line = 0;
    const bool read_on = markdown().read_to(*pane_->doc, &line);
    Pane* const from = pane_;
    if (where != from) focus_pane(where);
    tab_show(at);
    if (read_on) {  // (the same lines in the file; the cursor stays)
        line = std::min<u64>(line, pane_->doc->ed.buf.line_count() - 1);
        pane_->scroll_y = pane_->target_y = std::clamp(static_cast<double>(row_of_line(line)) * text_ch(), 0.0, std::max(max_scroll_y(), 0.0));
    }
    // (Its tab goes; the keyboard stays here.)
    Pane* const keep = pane_;
    if (Pane* p = nullptr; find_doc(preview, &p, &at)) {
        pane_ = p;
        tab_close(at, true);
        keys_back(keep);
        place_view(pane_);
    }
    dirty_ = true;
}

// Esc in a preview in place, unless something in it wants it.
bool App::preview_key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_ESCAPE || !pane_->doc || !pane_->doc->over || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (cfg_.modal && (vim_->mode() != Vim::kNormal || vim_->pending() || !vim_->showcmd().empty())) return false;
    if (pane_->doc->pcap && captures().key(k)) return true;  // (its fields or bytes: back to its packets)
    if (pane_->doc->table && tables().key(k)) return true;  // (a cell being edited, a filter typed)
    if (pane_->doc->diagram && sys_canvas().key(k)) return true;  // (a block chosen: let go of first)
    preview_back();
    return true;
}

BLIT_COMMANDS(Preview, 1545) {
    // (Where Ctrl+Shift+V pastes, as in a terminal: Ctrl+Alt+V.)
    cmds.own("Preview beside the file (Markdown, a notebook, or an SVG's picture)", {key(SDLK_V, !mac_keys() ? kP | kA : kP | kS)}, [this] { preview_beside(); });
    cmds.own("Run the state machine", {}, [this] { diagram_runs().run(); });
    cmds.own("Check the timing diagram", {}, [this] { diagram_runs().check(); });
    cmds.own("Open the block canvas", {}, [this] { sys_canvas().open(); });
    cmds.own("Open the queue model", {}, [this] { queue_models().open(); });
    cmds.own("Set a measured run beside the queue model\xE2\x80\xA6", {}, [this] { queue_models().measure(); });
    cmds.own("Save the diagram as a picture or text\xE2\x80\xA6", {}, [this] { diagram_tabs().save(); });
    cmds.own("Save the schematic as a picture\xE2\x80\xA6", {}, [this] { diagram_tabs().save_schematic(); }).needs |= kNeedHdl;
    cmds.own("Preview in place of the file (on or off)", {key(SDLK_V, !mac_keys() ? kP | kA | kS : kP | kA)}, [this] { preview_in_place(); }).state = [this] { return pane_->doc && pane_->doc->over ? 1 : 0; };
}

}  // namespace blit
