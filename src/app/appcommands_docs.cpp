// The commands of the documentation (man pages, docsets, a PDF, the
// preview beside a file) and of the data shown as such (a table, a tree,
// a log, a picture).
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "imagetabs.hpp"
#include "apparraycmp.hpp"
#include "appdevdocs.hpp"
#include "appdocs.hpp"
#include "appdocsets.hpp"
#include "appimage.hpp"
#include "appjson.hpp"
#include "applibrary.hpp"
#include "applog.hpp"
#include "appmarkdown.hpp"
#include "apppdf.hpp"
#include "appreport.hpp"
#include "apptable.hpp"

namespace blit {

BLIT_COMMANDS(Docs, 1500) {
    cmds.own("Go to page\xE2\x80\xA6", {}, [this] { pdfs().page_ask(); }).needs |= kNeedPdf;
    cmds.own("Search the documentation\xE2\x80\xA6", {}, [this] { docs().search(); });
    cmds.own("Search the document library\xE2\x80\xA6", {}, [this] { doc_library().search(); });
    cmds.own("Download a DevDocs set\xE2\x80\xA6", {}, [this] { dev_docs().choose(); });
    cmds.own("Search the docsets\xE2\x80\xA6", {}, [this] { docset_pages().search(); });
    cmds.own("Open a man page\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Man page", {}, [this](const std::string& name) { docs().man_open(name); });
    });
    cmds.own("Open documentation at an address\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Address", {}, [this](const std::string& url) { docs().url(url); });
    });
    // (Where Ctrl+Shift+V pastes, as in a terminal: Ctrl+Alt+V.)
    cmds.own("Preview beside the file (Markdown, a notebook, or an SVG's picture)", {key(SDLK_V, kCtrlShared ? kP | kA : kP | kS)}, [this] {
        // Cmd+Shift+V: an SVG's picture, a notebook's view (shown or closed),
        // or a Markdown preview (of a Markdown file, or a new one of no
        // language yet). Anything else is refused on the bottom line: a
        // report or a log drawn as Markdown is mangled.
        const Doc& d = *pane_->doc;
        if ((d.image && ImageTabs::source(*d.image)) || (!d.image && !d.md && ImageTabs::is_svg_path(d.ed.path))) images().svg_preview();
        else if (d.nb || MarkdownFeature::notebook(d)) markdown().nb_view_toggle();
        else if (fpga_reports().here()) fpga_reports().tables();  // (an FPGA tool's report: its tables)
        else if (d.has_own_text() && !d.jtree && !d.nb && (d.ed.path.ends_with(".json") || d.ed.path.ends_with(".geojson") || file_language() == "json")) json_trees().tree_open();  // (JSON: as a tree)
        else if (d.has_own_text() && docset_pages().is_markup_path(d.ed.path)) docset_pages().markup_open();  // (reStructuredText, Org, AsciiDoc…: through their programs)
        else if (d.md || (d.has_own_text() && (file_language() == "markdown" || (d.ed.path.empty() && d.lang.empty())))) markdown().open();
        else notify("No preview: " + (!d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1)) + " is not Markdown, another markup, a notebook or an SVG");
    });
    cmds.own("Build the document (LaTeX or Typst)", {}, [this] { pdfs().tex_build(); });
    cmds.own("Show the place in the PDF (SyncTeX)", {}, [this] { pdfs().tex_forward(); });
}

BLIT_COMMANDS(Data, 1550) {
    cmds.own("Query this database in a buffer", {}, [this] { tables().sql_buffer_open(); }).needs |= kNeedDb;
    cmds.own("Show as a tree", {}, [this] { json_trees().tree_open(); }).needs |= kNeedJson;
    cmds.own("Show the system log", {}, [this] { system_log().open(); });
    cmds.own("Read the file as a log", {}, [this] { system_log().file_open(); });
    cmds.own("Show the CSV or TSV file as a table, or as text", {}, [this] { tables().toggle(); }).needs |= kNeedCsv;
    cmds.own("Open TensorBoard's logs\xE2\x80\xA6", {}, [this] { tables().tensorboard_pick(); });
    cmds.own("Compare the picture with another\xE2\x80\xA6", {}, [this] { images().compare_pick(); }).needs |= kNeedPicture;
    cmds.own("Compare two arrays\xE2\x80\xA6", {}, [this] { array_cmp().compare_ask(); });
}

}  // namespace blit
