#pragma once
// Passages of PDFs in notes (apphighlight.cpp, over pdfpassage.hpp): what
// is chosen in a PDF saved to a note as a quote with a link back to it; the
// passages the notes have shown on the PDF's pages; and such a link
// followed to its page and passage, wherever in the document library the
// file is by now. A feature of its own, through the parts of AppCore it
// takes.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "pdfpassage.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class LibraryFeature;
class NotesDb;
class NotesFeature;
class PdfFeature;

class HighlightFeature {
public:
    HighlightFeature(NotesFeature& notes, LibraryFeature& library, PdfFeature& pdfs, BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks);
    ~HighlightFeature();
    HighlightFeature(const HighlightFeature&) = delete;
    HighlightFeature& operator=(const HighlightFeature&) = delete;

    // A link to a page of a PDF's file (pdf_link): it opened there, the
    // passage chosen. False: it is no such link.
    bool follow(const std::string& link);
    void library_read();  // (Wake::kDocs: the library has read a document, or all there are)
    bool busy() const { return asked_ || saving_ > 0 || wanted_; }  // (the tests)

private:
    void save(const std::string& path, const PdfPassage& passage, const std::string& text, bool ask);
    void put(const std::string& path, const std::string& entry, const std::string& note);
    void refresh();  // the passages notes have of the PDFs open, asked for again
    bool ask_notes(std::function<std::function<void()>(NotesDb*)> ask);
    bool find_moved(bool last);

    NotesFeature& notes_;
    LibraryFeature& library_;
    PdfFeature& pdfs_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    std::function<void()> before_;              // (what the notes' index told of its changes before this did)
    std::map<std::string, std::string> note_;   // (the note chosen for a PDF's passages, by its file's name)
    bool asked_ = false, again_ = false;        // (a refresh under way; one more after it)
    u32 saving_ = 0;
    // A link whose file is not where it says, while the library is looked through for it.
    bool wanted_ = false;
    std::string want_path_;
    PdfPassage want_;
};

}  // namespace blit
