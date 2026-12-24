#pragma once
// "Export to PDF…" (appexport.cpp, over docpdf.hpp): the Markdown file or
// note in front set on pages on a worker, with its citations written out,
// its pictures, diagrams and math, written beside it as NAME.pdf and shown
// in a split. A feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class CiteFeature;
class MarkdownFeature;
class NoteLinksFeature;
class NotesFeature;
class PdfFeature;

class ExportFeature {
public:
    ExportFeature(CiteFeature& cites, NotesFeature& notes, NoteLinksFeature& links, MarkdownFeature& previews, PdfFeature& pdfs, BufferAccess& docs, Status& status, TaskRunner& tasks,
                  FrameAccess& frame, Workspace& workspace)
        : cites_(cites), notes_(notes), links_(links), previews_(previews), pdfs_(pdfs), docs_(docs), status_(status), tasks_(tasks), frame_(frame), workspace_(workspace) {}
    void to_pdf();
    bool busy() const { return under_way_; }  // (the tests)

private:
    struct Work;  // what the worker needs of the document and the settings
    struct Made;
    void ask(const std::shared_ptr<Work>& w);
    void write(const std::shared_ptr<Work>& w);
    void done(const std::string& pdf, const Made& made);
    void on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work);
    CiteFeature& cites_;
    NotesFeature& notes_;
    NoteLinksFeature& links_;
    MarkdownFeature& previews_;
    PdfFeature& pdfs_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    FrameAccess& frame_;
    Workspace& workspace_;
    bool under_way_ = false;
};

}  // namespace blit
