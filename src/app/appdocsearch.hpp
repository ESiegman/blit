#pragma once
// "Search the documentation…" (appdocsearch.cpp, over docsearch.hpp and
// docsources.hpp): docsets, man pages, the PDF library, the project's own
// documents and the notes in one list, the best answers first, each with
// where it is from; a source left out with Option and its number. A feature
// of its own, through the parts of AppCore it takes and the features whose
// pages it opens.
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "docsearch.hpp"
#include "inputaccess.hpp"
#include "jobqueue.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DevDocsFeature;
class DocFinder;
class DocManFinder;
class DocPdfFinder;
class DocProjectFinder;
class DocSetFinder;
class DocsFeature;
class DocsetsFeature;
class LibraryFeature;
class NotesFeature;

class DocSearchFeature {
public:
    DocSearchFeature(DocsFeature& pages, DevDocsFeature& devdocs, DocsetsFeature& docsets, LibraryFeature& library, NotesFeature& notes, BufferAccess& docs, Status& status,
                     Workspace& workspace, TaskRunner& tasks, InputAccess& input);
    ~DocSearchFeature();
    DocSearchFeature(const DocSearchFeature&) = delete;
    DocSearchFeature& operator=(const DocSearchFeature&) = delete;

    void search();
    bool busy() const;  // (the tests: a source is being read, or asked)
    std::string dump() const;  // (the tests: how long the first answers to what was typed last took to be found, and to be listed)

private:
    // The box as it is open: gone once it is shut (its callbacks hold it).
    struct Box {
        std::string typed, lang, notes_folder;
        u64 asked = 0;    // (the question's number: an answer to another is dropped)
        u64 asked_ns = 0, found_ns = 0, shown_ns = 0;  // (when it was asked, and the first answer to it found and listed)
        std::array<std::vector<DocHit>, kDocSources> hits;
        std::array<bool, kDocSources> told{};  // (it has answered this question)
        std::vector<DocHit> rows;              // those listed
    };
    // A source: what finds in it, the thread of work that reads it and the
    // one that asks it (each a lane of its own: reading goes on while keys
    // are typed, each of which drops the question before).
    struct Source {
        std::shared_ptr<DocFinder> finder;
        JobLane reads, asks;
    };
    static constexpr size_t at(DocSource s) { return static_cast<size_t>(s); }
    bool without(DocSource s) const { return without_[at(s)]; }
    void sources(const std::shared_ptr<Box>& box);  // made, or made again for another machine or project
    void look(const std::shared_ptr<Box>& box, DocSource s);
    void ask(const std::shared_ptr<Box>& box);
    void ask_one(const std::shared_ptr<Box>& box, DocSource s);
    void told(const std::weak_ptr<Box>& box, u64 asked, DocSource s, bool read, u64 found_ns, std::vector<DocHit> hits);
    void list(Box& box);
    void footer(const Box& box);
    void open(const Box& box, const DocHit& h);

    DocsFeature& pages_;
    DevDocsFeature& devdocs_;
    DocsetsFeature& docsets_;
    LibraryFeature& library_;
    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    InputAccess& input_;
    std::weak_ptr<Box> box_;
    u64 asked_ = 0;
    std::vector<std::string> set_without_;    // (docs.search_without when without_ was taken from it)
    std::array<bool, kDocSources> without_{};  // left out: the setting's, then as Option and a number changed it
    bool taken_ = false;
    std::string said_;                         // (what was last said of a source that could not be read: once)
    std::shared_ptr<DocManFinder> man_;
    std::shared_ptr<DocProjectFinder> project_;
    std::string library_db_;
    std::array<Source, kDocSources> sources_;  // (the notes' is not used: their index is asked)
};

}  // namespace blit
