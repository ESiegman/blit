#pragma once
// Dash docsets and Zeal's, searched and opened in the Docs tab; markup
// files (AsciiDoc, reStructuredText, Org) read as pages (appdocsets.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class DocNames;

class DocsetsFeature {
public:
    DocsetsFeature(BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks) : docs_(docs), panels_(panels), status_(status), tasks_(tasks) {}
    // A page of the docset in the folder `dir` (its path there, with its #anchor).
    bool open_in(const std::string& dir, const std::string& path, const std::string& title = {});
    bool lookup(const std::string& name);
    // (Worker's calls, for "Search the documentation".) The docsets there
    // are, with when each last changed; and their entries, added (`wrong`:
    // those that cannot be read).
    static std::string names_stamp();
    static void names(DocNames* to, std::string* wrong);
    void search();
    bool searching() const { return searching_; }
    static bool is_markup_path(const std::string& path);
    void markup_open();
    bool markup_busy() const;
    void markup_done();
    const std::string& markup_engine() const { return markup_engine_; }  // (the tests: the program the last one was read through)

private:
    struct MarkupUi;
    void choose(const struct Docsets& ds);  // (its docsets' entries, to pick from)
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    std::shared_ptr<struct Docsets> docsets_;  // Dash's and Zeal's docsets, found the first time a name is looked up
    bool searching_ = false;
    std::shared_ptr<MarkupUi> markup_ui_;
    std::string markup_engine_;
};

}  // namespace blit
