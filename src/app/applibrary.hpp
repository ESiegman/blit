#pragma once
// The document library (applibrary.cpp, over doclib.hpp): docs.pdfs's
// folders' PDFs in a full-text index, "Search the document library…", K on
// a register's name, DOCID#page=N links: a feature of its own, through the
// parts of AppCore it takes.
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "jobqueue.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DocLibrary;  // (doclib.hpp)
class DocLibraryReader;

class LibraryFeature {
public:
    LibraryFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), tasks_(tasks) {}
    void sync(bool again = false);  // its folders as the settings and the working folder have them now (and blit's packs'); again: looked through again
    void search();
    bool k();
    bool link(const std::string& link);
    bool busy() const;  // its folders being read
    bool searching() const { return asks_.busy(); }  // what is typed being looked for
    // For a link whose file has moved (apphighlight.cpp): whether there is a
    // library, and DocLibrary's named and having.
    bool any() const;
    std::vector<std::string> named(const std::string& file) const;
    std::vector<std::pair<std::string, int>> having(const std::string& words) const;
    std::string dump(const std::string& what);

    // A document at a page (from 0), `find` ("" nothing) looked for there.
    void open(const std::string& path, int page, const std::string& find);
    // Its index's file ("": no folders are named, there is no library).
    std::string database() const;

private:
    struct Box;  // "Search the document library…", open
    void ask(const std::shared_ptr<Box>& box, const std::string& typed);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    std::shared_ptr<DocLibrary> library_;
    std::shared_ptr<const DocLibraryReader> reader_;  // the search's own, for asks_'s thread
    JobLane asks_{"document library"};
};

}  // namespace blit
