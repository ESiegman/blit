#pragma once
// Dash docsets and Zeal's, searched and opened in the Docs tab; markup
// files (AsciiDoc, reStructuredText, Org) read as pages (appdocsets.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class DocNames;

class DocsetsFeature {
public:
    DocsetsFeature(BufferAccess& docs, PanelHost& panels, Status& status) : docs_(docs), panels_(panels), status_(status) {}
    // A page of the docset in the folder `dir` (its path there, with its #anchor).
    bool open_in(const std::string& dir, const std::string& path, const std::string& title = {});
    bool lookup(const std::string& name);
    // (Worker's calls, for "Search the documentation".) The docsets there
    // are, with when each last changed; and their entries, added (`wrong`:
    // those that cannot be read).
    static std::string names_stamp();
    static void names(DocNames* to, std::string* wrong);
    void search();
    static bool is_markup_path(const std::string& path);
    void markup_open();
    bool markup_busy() const;
    void markup_done();
    const std::string& markup_engine() const { return markup_engine_; }  // (the tests: the program the last one was read through)

private:
    struct MarkupUi;
    struct Docsets& docsets();  // Dash's and Zeal's docsets: read where they keep them
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    std::shared_ptr<struct Docsets> docsets_;
    std::shared_ptr<MarkupUi> markup_ui_;
    std::string markup_engine_;
};

}  // namespace blit
