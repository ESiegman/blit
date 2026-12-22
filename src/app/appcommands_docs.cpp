// The commands of the documentation (man pages, docsets, a PDF; a
// file's preview: apppreview.cpp) and of the data shown as such (a table, a tree,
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
#include "appnotes.hpp"
#include "applog.hpp"
#include "apppanel.hpp"
#include "appmarkdown.hpp"
#include "apppdf.hpp"
#include "appreport.hpp"
#include "apptable.hpp"

namespace blit {

BLIT_COMMANDS(Docs, 1500) {
    cmds.own("Go to page\xE2\x80\xA6", {}, [this] { pdfs().page_ask(); }).needs |= kNeedPdf;
    cmds.own("Search the documentation\xE2\x80\xA6", {}, [this] { docs().search(); });
    cmds.own("Search the document library\xE2\x80\xA6", {}, [this] { doc_library().search(); });
    cmds.own("Find in notes\xE2\x80\xA6", {}, [this] { notes().find(); });
    cmds.own("Open the notes", {}, [this] { notes().open(); });
    cmds.own("New note\xE2\x80\xA6", {}, [this] { notes().make(); });
    cmds.own("Open today's note", {}, [this] { notes().today(); });
    cmds.own("Open the daily note before", {}, [this] { notes().day_step(false); });
    cmds.own("Open the daily note after", {}, [this] { notes().day_step(true); });
    cmds.own("New note from a template\xE2\x80\xA6", {}, [this] { notes().make_from(); });
    cmds.own("Insert a link to a note\xE2\x80\xA6", {}, [this] { notes().link(); }).needs |= kNeedText;
    cmds.own("Show the open tasks in notes\xE2\x80\xA6", {}, [this] {
        if (opt_.notes) panel_show_named("Tasks");  // (the Notes window's; a code window's: a list to choose from)
        else notes().tasks();
    });
    cmds.own("Capture a note\xE2\x80\xA6", {}, [this] { notes().capture(); });
    cmds.own("Download a DevDocs set\xE2\x80\xA6", {}, [this] { dev_docs().choose(); });
    cmds.own("Search the docsets\xE2\x80\xA6", {}, [this] { docset_pages().search(); });
    cmds.own("Open a man page\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Man page", {}, [this](const std::string& name) { docs().man_open(name); });
    });
    cmds.own("Open documentation at an address\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Address", {}, [this](const std::string& url) { docs().url(url); });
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

// The Notes window's Tasks tab: the notes' tasks, what is overdue first (appnotetasks.cpp).
BLIT_PANEL(Tasks, 1000) {
    tab.icon = 0xF046;  // (a box with a tick)
    tab.mark = "T";
    tab.shown = [this] { notes().tasks_shown(); };
    tab.frame = [this] { notes().tasks_frame(); };
    tab.gen = [this] { return std::array<u64, 2>{notes().tasks_gen(), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return notes().tasks_key(k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        notes().tasks_click(row, col, b);
        return true;
    };
    tab.draw = [this](PanelDraw& d) { notes().tasks_draw(d.box, d.font, d.focus, d.name_at); };
}

}  // namespace blit
