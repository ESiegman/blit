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
#include "appaudio.hpp"
#include "appdevdocs.hpp"
#include "appdocs.hpp"
#include "appdocsearch.hpp"
#include "appdocsets.hpp"
#include "appimage.hpp"
#include "appjson.hpp"
#include "applibrary.hpp"
#include "appcite.hpp"
#include "appcodenotes.hpp"
#include "appexport.hpp"
#include "appliterate.hpp"
#include "appnotenotebook.hpp"
#include "appnotehealth.hpp"
#include "appnotelinks.hpp"
#include "appnotelive.hpp"
#include "appnoteprops.hpp"
#include "appnotequeries.hpp"
#include "appnoteresults.hpp"
#include "appnoteshere.hpp"
#include "appnotemove.hpp"
#include "appnoteplan.hpp"
#include "appnotetable.hpp"
#include "apppicturelink.hpp"
#include "appnotecards.hpp"
#include "appnotes.hpp"
#include "appkanban.hpp"
#include "apprunbook.hpp"
#include "applog.hpp"
#include "appregexengines.hpp"
#include "appmessages.hpp"
#include "apppanel.hpp"
#include "appmarkdown.hpp"
#include "apppcap.hpp"
#include "apppdf.hpp"
#include "appreport.hpp"
#include "appscriptdocs.hpp"
#include "appnetpad.hpp"
#include "appsql.hpp"
#include "apptable.hpp"

namespace blit {

BLIT_COMMANDS(Docs, 1500) {
    cmds.own("Go to page\xE2\x80\xA6", {}, [this] { pdfs().page_ask(); }).needs |= kNeedPdf;
    cmds.own("Refresh the document a script provides", {}, [this] { script_docs().refresh_front(); });
    cmds.own("Show two PDF pages side by side", {}, [this] { pdfs().spread(); }).needs |= kNeedPdf;
    cmds.own("Pin the PDF page beside the others", {}, [this] { pdfs().pin(); }).needs |= kNeedPdf;
    cmds.own("Save the PDF passage to its note", {}, [this] { pdfs().save(false); }).needs |= kNeedPdf;
    cmds.own("Save the PDF passage to a note\xE2\x80\xA6", {}, [this] { pdfs().save(true); }).needs |= kNeedPdf;
    cmds.own("Search the documentation\xE2\x80\xA6", {}, [this] { doc_search().search(); });
    cmds.own("Search the document library\xE2\x80\xA6", {}, [this] { doc_library().search(); });
    cmds.own("Find in notes\xE2\x80\xA6", {}, [this] { notes().find(); });
    cmds.own("Open the notes", {}, [this] { notes().open(); });
    cmds.own("Notes folders\xE2\x80\xA6", {}, [this] { notes().folders_choose(); });
    cmds.own("Add a folder of notes\xE2\x80\xA6", {}, [this] { notes().folder_add(); });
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
    cmds.own("Show notes as a table\xE2\x80\xA6", {}, [this] { note_tables().choose(); });
    cmds.own("Show this note's outline as a table", {}, [this] { note_tables().outline(); }).needs |= kNeedText;
    cmds.own("Show the tasks on a time grid", {}, [this] { note_plan().open(); });
    cmds.own("Move the task or section to another note\xE2\x80\xA6", {}, [this] { note_moves().here(false); }).needs |= kNeedText;
    cmds.own("Archive the task or section", {}, [this] { note_moves().here(true); }).needs |= kNeedText;
    cmds.own("Show the project board", {}, [this] { kanban().open(); });
    cmds.own("Tick the task on this line", {}, [this] { notes().tick_here(); }).needs |= kNeedText;
    cmds.own("Live note editing (on or off)", {}, [this] { note_live().toggle(); }).state = [this] { return pane_->doc && note_live().on(*pane_->doc) ? 1 : 0; };
    using Live = NoteLiveFeature;
    for (const auto& [title, what] : {std::pair{"Indent the list item", Live::kItemIn}, {"Outdent the list item", Live::kItemOut}, {"Move the list item up", Live::kItemUp},
                                      {"Move the list item down", Live::kItemDown}, {"Go to the next table cell", Live::kCellNext}, {"Go to the table cell before", Live::kCellBefore}})
        cmds.own(title, {}, [this, what] { note_live().run(what); }).needs |= kNeedText;
    cmds.own("Review the cards in notes", {}, [this] { note_cards().review(); });
    cmds.own("Capture a note\xE2\x80\xA6", {}, [this] { notes().capture(); });
    cmds.own("Move this comment to a note\xE2\x80\xA6", {}, [this] { code_notes().put(true); }).needs |= kNeedText;
    cmds.own("Copy this comment to a note\xE2\x80\xA6", {}, [this] { code_notes().put(false); }).needs |= kNeedText;
    cmds.own("Follow the link to a note", {}, [this] {
        if (Doc* d = pane_->doc; !literate().follow(d->ed.cursor(), false) && !code_notes().follow(d->ed.cursor(), false, true)) note_links().follow_here();
    }).needs |= kNeedText;
    cmds.own("Peek at the linked note", {}, [this] {
        if (Doc* d = pane_->doc; !literate().follow(d->ed.cursor(), true) && !code_notes().follow(d->ed.cursor(), true, true)) note_links().peek_here();
    }).needs |= kNeedText;
    cmds.own("Write the note's code to its files", {}, [this] { literate().write(); }).needs |= kNeedText;
    cmds.own("Bring edits back to the note", {}, [this] { literate().bring_back(); }).needs |= kNeedText;
    cmds.own("Go between the note and its source file", {}, [this] { literate().go(); }).needs |= kNeedText;
    cmds.own("Copy a link to this block", {}, [this] { note_links().block_link(); }).needs |= kNeedText;
    cmds.own("Show the links to this note", {}, [this] { note_links().links_show(); });
    cmds.own("Show the notes' tags", {}, [this] { note_links().tags_show(); });
    cmds.own("Show the notes about this place", {}, [this] { panel_show_named("Notes"); });
    cmds.own("Check the notes for problems", {}, [this] { note_health().show(); });
    cmds.own("Rename or move this note\xE2\x80\xA6", {}, [this] { note_links().rename(); }).needs |= kNeedText;
    cmds.own("Download a DevDocs set\xE2\x80\xA6", {}, [this] { dev_docs().choose(); });
    cmds.own("Search the docsets\xE2\x80\xA6", {}, [this] { docset_pages().search(); });
    cmds.own("Open a man page\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Man page", {}, [this](const std::string& name) { docs().man_open(name); });
    });
    cmds.own("Open documentation at an address\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Address", {}, [this](const std::string& url) { docs().url(url); });
    });
    cmds.own("Insert or update the table of contents", {}, [this] { docs().contents_put(); }).needs |= kNeedText;
    cmds.own("Copy a link to this heading", {}, [this] { docs().heading_link(); }).needs |= kNeedText;
    cmds.own("Insert a citation\xE2\x80\xA6", {}, [this] { cites().insert(); }).needs |= kNeedText;
    cmds.own("Paste the picture and link it", {}, [this] { picture_links().paste_here(); }).needs |= kNeedText;
    cmds.own("Embed a live result\xE2\x80\xA6", {}, [this] { note_results().embed(); });
    cmds.own("Freeze a live result at a run\xE2\x80\xA6", {}, [this] { note_results().freeze_here(); }).needs |= kNeedText;
    cmds.own("Edit this note's properties\xE2\x80\xA6", {}, [this] { note_props().edit(); }).needs |= kNeedText;
    cmds.own("Insert a query of the notes\xE2\x80\xA6", {}, [this] { note_queries().insert(); }).needs |= kNeedText;
    cmds.own("Export to HTML", {}, [this] { exports().to_html(); });
    cmds.own("Export to PDF", {}, [this] { exports().to_pdf(); });
    cmds.own("Export the note as a Jupyter notebook\xE2\x80\xA6", {}, [this] { note_notebooks().give_out(); }).needs |= kNeedText;
    cmds.own("Import a Jupyter notebook as a note\xE2\x80\xA6", {}, [this] { note_notebooks().take_in(); });
    cmds.own("Export with a profile\xE2\x80\xA6", {}, [this] { exports().with_profile(); });
    cmds.own("Start or continue the runbook", {}, [this] { runbooks().start(); }).needs |= kNeedText;
    cmds.own("Do the runbook's next step", {}, [this] { runbooks().step(); }).needs |= kNeedText;
    cmds.own("Skip the runbook's step\xE2\x80\xA6", {}, [this] { runbooks().skip(); }).needs |= kNeedText;
    cmds.own("Mark the runbook's step as failed\xE2\x80\xA6", {}, [this] { runbooks().went_wrong(); }).needs |= kNeedText;
    cmds.own("Build the document (LaTeX or Typst)", {}, [this] { pdfs().tex_build(); });
    cmds.own("Show the place in the PDF (SyncTeX)", {}, [this] { pdfs().tex_forward(); });
}

BLIT_COMMANDS(Data, 1550) {
    cmds.own("Query this database in a buffer", {}, [this] { sql().buffer_open(); }).needs |= kNeedDb;
    cmds.own("Query a database\xE2\x80\xA6", {}, [this] { sql().choose(); });
    cmds.own_main("Run the SQL statement", {}, [this] { sql().run_statement(); }, kNeedSql);
    cmds.own("Run the SQL file", {}, [this] { sql().run_file(); }).needs |= kNeedSql;
    cmds.own("Stop the SQL that runs", {}, [this] { sql().stop(); }).needs |= kNeedSql;
    cmds.own("Open the request scratchpad", {}, [this] { requests().open_scratchpad(); });
    cmds.own("Send the request", {}, [this] { requests().send(); }).needs |= kNeedHttp;
    cmds.own("Stop the request", {}, [this] { requests().stop(); });
    cmds.own("Keep a secret for requests\xE2\x80\xA6", {}, [this] { requests().secret_keep(); }).needs |= kNeedHttp;
    cmds.own("Forget a secret for requests\xE2\x80\xA6", {}, [this] { requests().secret_forget(); }).needs |= kNeedHttp;
    cmds.own("Show as a tree", {}, [this] { json_trees().tree_open(); }).needs |= kNeedJson;
    cmds.own("Read the bytes as messages\xE2\x80\xA6", {}, [this] { messages().open(); });
    cmds.own("Show the system log", {}, [this] { system_log().open(); });
    cmds.own("Read the file as a log", {}, [this] { system_log().file_open(); });
    cmds.own("Try a regular expression in each engine\xE2\x80\xA6", {}, [this] { regex_engines().ask(); });
    cmds.own("Show the CSV or TSV file as a table, or as text", {}, [this] { tables().toggle(); }).needs |= kNeedCsv;
    cmds.own("Open a file as audio\xE2\x80\xA6", {}, [this] { audio().choose(); });
    cmds.own("Save the rows shown as CSV\xE2\x80\xA6", {}, [this] { tables().save_shown(); });
    cmds.own("Group the table's rows by this column", {}, [this] { tables().group(); });
    cmds.own("Open TensorBoard's logs\xE2\x80\xA6", {}, [this] { tables().tensorboard_pick(); });
    cmds.own("Open a folder of arrays (Zarr)\xE2\x80\xA6", {}, [this] { tables().arrays_pick(); });
    cmds.own("Show the array's chunks and compression", {}, [this] { tables().array_details(); }).needs |= kNeedArrays;
    cmds.own("Copy the picture", {}, [this] { images().copy(); }).needs |= kNeedPicture;
    cmds.own("Compare the picture with another\xE2\x80\xA6", {}, [this] { images().compare_pick(); }).needs |= kNeedPicture;
    cmds.own("Compare two arrays\xE2\x80\xA6", {}, [this] { array_cmp().compare_ask(); });
    cmds.own("Compare two live arrays\xE2\x80\xA6", {}, [this] { array_cmp().live_ask(); });
    cmds.own("Compare an array in lower precisions\xE2\x80\xA6", {}, [this] { array_cmp().formats_ask(); });
    cmds.own("Run a command in each number format\xE2\x80\xA6", {}, [this] { array_cmp().formats_run_ask(); });
    cmds.own("Stop the runs in each number format", {}, [this] { array_cmp().formats_stop(); });
}

// A packet capture, and its packets (apppcap.cpp).
BLIT_COMMANDS(Captures, 1560) {
    cmds.own("Open a packet capture\xE2\x80\xA6", {}, [this] { captures().open_ask(); });
    cmds.own("Filter the packets\xE2\x80\xA6", {}, [this] { captures().filter(); }).needs |= kNeedCapture;
    cmds.own("Show every packet", {}, [this] { captures().every_packet(); }).needs |= kNeedCapture;
    cmds.own("Follow the packet's conversation", {}, [this] { captures().follow(false); }).needs |= kNeedCapture;
    cmds.own("Follow the packet's conversation as bytes", {}, [this] { captures().follow(true); }).needs |= kNeedCapture;
    cmds.own("Go to a packet\xE2\x80\xA6", {}, [this] { captures().go_ask(); }).needs |= kNeedCapture;
    cmds.own("Show the packets' times another way", {}, [this] { captures().times(); }).needs |= kNeedCapture;
    cmds.own("Read the capture again", {}, [this] { captures().again(); }).needs |= kNeedCapture;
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

// The side panel's Links tab (the Notes window's): the note in front's
// outline, the notes that link to it, and those that only mention it.
BLIT_PANEL(Links, 910) {
    tab.icon = 0xF0C1;  // (a chain's links)
    tab.mark = "L";
    tab.gen = [this] { return std::array<u64, 2>{note_links().gen(NoteLinksFeature::kLinks), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return note_links().panel_key(NoteLinksFeature::kLinks, k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        note_links().panel_click(NoteLinksFeature::kLinks, row, col, b);
        return true;
    };
    tab.wheel = [this](float dy) { note_links().panel_wheel(NoteLinksFeature::kLinks, dy); };
    tab.draw = [this](PanelDraw& d) { note_links().panel_draw(NoteLinksFeature::kLinks, d.box, d.focus); };
}

// And its Tags tab: every note's tags, as a tree.
BLIT_PANEL(Tags, 920) {
    tab.icon = 0xF02C;  // (tags)
    tab.mark = "#";
    tab.gen = [this] { return std::array<u64, 2>{note_links().gen(NoteLinksFeature::kTags), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return note_links().panel_key(NoteLinksFeature::kTags, k); };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        note_links().panel_click(NoteLinksFeature::kTags, row, col, b);
        return true;
    };
    tab.wheel = [this](float dy) { note_links().panel_wheel(NoteLinksFeature::kTags, dy); };
    tab.draw = [this](PanelDraw& d) { note_links().panel_draw(NoteLinksFeature::kTags, d.box, d.focus); };
}

// The side panel's Notes tab: the notes about the file in front and what the
// cursor is in, and why (appnoteshere.cpp). In every window.
BLIT_PANEL(Notes, 1200) {
    tab.icon = 0xF02D;  // (a book)
    tab.mark = "N";
    tab.gen = [this] { return std::array<u64, 2>{notes_here().gen(), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return notes_here().key(k); };
    tab.click = [this](int row, int, const SDL_MouseButtonEvent& b) {
        notes_here().click(row, b);
        return true;
    };
    tab.wheel = [this](float dy) { notes_here().wheel(dy); };
    tab.draw = [this](PanelDraw& d) { notes_here().draw(d.box, d.focus); };
}

}  // namespace blit
