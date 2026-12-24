#pragma once
// The document library (applibrary.cpp, over doclib.hpp): docs.pdfs's
// folders' PDFs in a full-text index, "Search the document library…", K on
// a register's name, DOCID#page=N links: a feature of its own, through the
// parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class DocLibrary;  // (doclib.hpp)

class LibraryFeature {
public:
    LibraryFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace) {}
    void sync(bool again = false);  // its folders as the settings and the working folder have them now (and blit's packs'); again: looked through again
    void search();
    bool k();
    bool link(const std::string& link);
    bool busy() const;
    std::string dump(const std::string& what);

    // A document at a page (from 0), `find` ("" nothing) looked for there.
    void open(const std::string& path, int page, const std::string& find);
    // Its index's file ("": no folders are named, there is no library).
    std::string database() const;

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<DocLibrary> library_;
};

}  // namespace blit
