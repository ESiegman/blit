#pragma once
// The document library (applibrary.cpp, over doclib.hpp): docs.pdfs's
// folders' PDFs in a full-text index, "Search the document library…", K on
// a register's name, DOCID#page=N links: a feature of its own, through
// AppCore.
#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class DocLibrary;  // (doclib.hpp)

class LibraryFeature {
public:
    explicit LibraryFeature(AppCore& core) : core_(core) {}
    void sync(bool again = false);  // its folders as the settings and the working folder have them now (and blit's packs'); again: looked through again
    void search();
    bool k();
    bool link(const std::string& link);
    bool busy() const;
    std::string dump(const std::string& what);

private:
    void open(const std::string& path, int page, const std::string& find);
    AppCore& core_;
    std::shared_ptr<DocLibrary> library_;
};

}  // namespace blit
