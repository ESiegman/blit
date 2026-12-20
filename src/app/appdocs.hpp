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
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

std::string docs_man_text(std::string_view text);  // a man page's (or pydoc's) plain text as Markdown

class DocsFeature {
public:
    DocsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, LspAccess& code, PythonAccess& python,
                MatlabAccess& matlab, DocsAccess& pages, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), code_(code), python_(python), matlab_(matlab), pages_(pages),
          layout_(layout), input_(input) {}
    Doc* tab(bool make);  // the Docs tab (null: none), made to the right of the split in front if `make`
    // A page opened there, after the one shown (the keyboard there); a page
    // open there made again, unfocused.
    void open(const std::string& title, std::string markdown, const std::string& url = {});
    void replace(const std::string& title, std::string markdown);
    bool key(const SDL_KeyboardEvent& k);  // Enter on a link, Ctrl-O and Ctrl-I: its pages back and forth
    void from_hover(const std::string& word, const std::string& markdown);  // the hover shown there
    bool k();  // K in the Docs tab: the man page named under the cursor
    void man_open(const std::string& spec, const std::string& sections = {});  // (sections: where spec names none, those looked in in turn, "3 2")
    void search();  // "Search the documentation"
    void url(const std::string& url, bool known_host = false);  // a documentation page by its address
    void open_link(const std::string& url, bool shift = false);  // a link followed: a documentation page here, else (or with Shift) the browser
    bool lookup(u64 off);  // K with nothing from a server: the word's documentation by the file's language (false: none is looked for)
    void man_done();       // (Wake::kDocs)
    bool busy() const { return !man_jobs_.empty(); }
    bool markdown_outline();  // gO in Markdown with no server's outline: its headings

private:
    struct ManJob;
    void show(Doc& d);
    void run(const std::shared_ptr<ManJob>& job, const std::string& script);  // (a page's script run on its machine, on a thread: man_done takes what it wrote)
    bool sphinx_lookup(const std::string& name);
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
    std::vector<std::shared_ptr<ManJob>> man_jobs_;
    std::map<std::string, std::map<std::string, std::string>> sphinx_;  // each inventory's entries, by its base address (read when first asked)
    // "Search the documentation": what each row of its list opens (the
    // DevDocs sets', the docsets' entries, then the man pages), once read.
    struct Choice {
        std::vector<std::string> names;
        std::vector<std::pair<std::string, std::string>> sets;
        std::vector<std::pair<size_t, std::string>> docsets;
    };
    std::shared_ptr<Choice> choice_;
    std::string man_host_;  // (where the Docs tab's last man page came from)
};

}  // namespace blit
