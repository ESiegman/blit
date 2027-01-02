#pragma once
// "Export to PDF" (appexport.cpp, over docpdf.hpp): the Markdown file or
// note in front set on pages on a worker, with its citations written out,
// its pictures, diagrams and math, written beside it as NAME.pdf and shown
// in a split, or as one of its own profiles says if it has any. "Export to
// HTML": all of it as one page beside it. "Export with a profile…": as one
// of those profiles (exportprofile.hpp) has it, to a PDF or to one file of
// HTML (dochtml.hpp), or all of them, or a new one. "Save the notebook as an
// HTML page": a notebook's cells and all they gave (notebookhtml.hpp),
// written the same way. A feature of its own, through the parts of AppCore
// it takes.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "exportprofile.hpp"
#include "frameaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class CiteFeature;
class MarkdownFeature;
class NotebookFeature;
class NoteLinksFeature;
class NotesFeature;
class PdfFeature;

class ExportFeature {
public:
    ExportFeature(CiteFeature& cites, NotesFeature& notes, NoteLinksFeature& links, MarkdownFeature& previews, NotebookFeature& notebooks, NotebookAccess& views, PdfFeature& pdfs, BufferAccess& docs, Status& status, TaskRunner& tasks,
                  FrameAccess& frame, Workspace& workspace, SessionAccess& session, PanelHost& panels, WriteAccess& writes)
        : cites_(cites), notes_(notes), links_(links), previews_(previews), notebooks_(notebooks), views_(views), pdfs_(pdfs), docs_(docs), status_(status), tasks_(tasks), frame_(frame), workspace_(workspace), session_(session), panels_(panels), writes_(writes) {}
    void to_pdf();
    void to_html();
    void with_profile();
    void notebook();
    bool busy() const { return under_way_; }  // (the tests)

private:
    struct Work;  // what the worker needs of the document and the settings
    struct Made;
    Doc* front();
    std::shared_ptr<Work> work_of(const Doc& d);
    std::shared_ptr<Work> work_of(const Doc& d, const ExportProfile& p);
    bool profiles_of(const Doc& d, std::vector<ExportProfile>* all);
    void go(std::vector<std::shared_ptr<Work>> all);
    void next();
    void ask(const std::shared_ptr<Work>& w);
    void write(const std::shared_ptr<Work>& w);
    static void make(Work& w, Made* made, std::stop_token stop);
    void done(const Work& w, const Made& made);
    void profile_new(u64 doc);
    void profile_format(u64 doc, ExportProfile p);
    void profile_parts(u64 doc, ExportProfile p);
    void profile_template(u64 doc, ExportProfile p);
    void profile_put(u64 doc, const ExportProfile& p);
    std::vector<std::string> template_folders(const std::string& path) const;
    void on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work);
    CiteFeature& cites_;
    NotesFeature& notes_;
    NoteLinksFeature& links_;
    MarkdownFeature& previews_;
    NotebookFeature& notebooks_;
    NotebookAccess& views_;
    PdfFeature& pdfs_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    FrameAccess& frame_;
    Workspace& workspace_;
    SessionAccess& session_;
    PanelHost& panels_;
    WriteAccess& writes_;
    std::vector<std::shared_ptr<Work>> queue_;  // the profiles still to be exported
    bool under_way_ = false;
};

}  // namespace blit
