#pragma once
// The Docs tab (appdocs.cpp): documentation read in blit as Markdown in a
// tab of its own to the right, a history of pages (a server's hover, man
// pages, pydoc, MATLAB's help, a documentation host's pages, Sphinx's
// inventories), links followed into it, and Markdown's headings as an
// outline: a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "docsaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "sphinxinv.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

std::string docs_man_text(std::string_view text);  // a man page's (or pydoc's) plain text as Markdown

class DocsFeature {
public:
    DocsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, LspAccess& code, PythonAccess& python,
                MatlabAccess& matlab, DocsAccess& pages, LayoutAccess& layout, InputAccess& input, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), code_(code), python_(python), matlab_(matlab), pages_(pages),
          layout_(layout), input_(input), tasks_(tasks) {}
    Doc* tab(bool make);  // the Docs tab (null: none), made to the right of the split in front if `make`
    // A page opened there, after the one shown (the keyboard there); a page
    // open there made again, unfocused.
    // (`tables`: the rows of each table in it, which Enter on it opens in the table tab.)
    void open(const std::string& title, std::string markdown, const std::string& url = {}, PageTables tables = {});
    void replace(const std::string& title, std::string markdown, PageTables tables = {});
    bool key(const SDL_KeyboardEvent& k);  // Enter on a link or a table, Ctrl-O and Ctrl-I: its pages back and forth
    void from_hover(const std::string& word, const std::string& markdown);  // the hover shown there
    bool k();  // K in the Docs tab: the man page named under the cursor
    void man_open(const std::string& spec, const std::string& sections = {});  // (sections: where spec names none, those looked in in turn, "3 2")
    void url(const std::string& url, bool known_host = false);  // a documentation page by its address
    void follow(const Doc& tab, const std::string& link, bool outside);  // a link in the page the Docs tab shows, from its address
    void open_link(const std::string& url, bool shift = false);  // a link followed: a documentation page here, else (or with Shift) the browser
    bool lookup(u64 off);  // K with nothing from a server: the word's documentation by the file's language (false: none is looked for)
    bool busy() const { return !man_jobs_.empty(); }
    bool markdown_outline();  // gO in Markdown with no server's outline: its headings
    void cells_outline();     // "Go to a cell…": the cells of the script or notebook in front, and its Markdown cells' headings
    void contents_put();      // "Insert or update the table of contents" of the Markdown file in front
    void heading_link();      // "Copy a link to this heading"

private:
    struct ManJob;
    void show(Doc& d);
    bool open_table(const Doc& d, u64 line);  // the page's table on that line in the table tab (false: none)
    void run(const std::shared_ptr<ManJob>& job, const std::string& script);  // (a page's script run on its machine, on a worker)
    void fetch(const std::shared_ptr<ManJob>& job, std::function<void(ManJob& j, const std::stop_token& stop)> get);
    void man_done(ManJob& j);
    // A name's page in an inventory: found (and opened), not in it, on its
    // way (the lookup goes on once it is here: man_done), or not to be had.
    enum class Sphinx : u8 { kFound, kNone, kComing, kFailed };
    Doc* markdown_front();  // (null: another kind of file, and that is said)
    Sphinx sphinx_in(const std::string& base, const std::string& name, const std::string& lang);
    bool sphinx_lookup(const std::string& name);
    void c_lookup(const std::string& name, const std::string& lang);
    void pydoc_open(const std::string& name);
    void matlab_help(const std::string& name);

    BufferAccess& docs_;

    PanelHost& panels_;

    Status& status_;

    Workspace& workspace_;

    LspAccess& code_;

    PythonAccess& python_;

    MatlabAccess& matlab_;

    DocsAccess& pages_;

    LayoutAccess& layout_;

    InputAccess& input_;

    TaskRunner& tasks_;
    std::vector<std::shared_ptr<ManJob>> man_jobs_;
    std::map<std::string, SphinxNames> sphinx_;  // each inventory's entries, by its base address (read when first asked)
    std::map<std::string, u64> sphinx_failed_;   // (those that could not be fetched, and when: C's names, of any of them, do not ask again at once)
    std::string man_host_;  // (where the Docs tab's last man page came from)
};

}  // namespace blit
