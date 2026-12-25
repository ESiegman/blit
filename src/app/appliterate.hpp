#pragma once
// Literate code in notes (appliterate.cpp, over literate.hpp): the blocks of
// a Markdown file written out to the source files they name, and what was
// edited in those brought back to the note; the way between a line of the
// note and that line of its file, for the cursor and for what a build says
// of the file. A file someone has edited since is never written over without
// being asked about, and what is written can be undone ("Undo the last
// change to files").
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "buildscan.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "lspaccess.hpp"
#include "pathwatch.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;

class LiterateFeature {
public:
    LiterateFeature(BufferAccess& docs, Status& status, TaskRunner& tasks, InputAccess& input, LspAccess& code, SessionAccess& session, RefactorAccess& refactors, Workspace& workspace);
    ~LiterateFeature();
    LiterateFeature(const LiterateFeature&) = delete;
    LiterateFeature& operator=(const LiterateFeature&) = delete;

    void write();       // the note in front, to its files
    void bring_back();  // from its files, or from the one in front, to the note
    void go();          // from the note's line to its file's, or the other way

    // The <<name>> at a byte of the note in front followed, or peeked at. False: there is none.
    bool follow(u64 at, bool peek);

    // What a build says of files written out of notes said of the notes, each with where in the file it is.
    void problems(std::vector<BuildProblem>* found);
    void moved(const std::vector<std::pair<std::string, std::string>>& moves);

    void marks(FrameDesc& fd, Font& font);  // (each frame) beside a file's first block: how the two differ
    std::string note_of(const Doc& d);      // the note a file in a tab was written out of ("" none), for the status bar

    bool busy() const { return under_way_ > 0; }  // (the tests)
    std::string dump();

private:
    struct File;
    struct Read;
    struct Shown;
    enum Take : u8 { kAsk, kFiles, kNotes };  // where both changed the same lines
    struct Edits;
    Doc* front() const;
    std::string text_of(const std::string& path, bool* open = nullptr) const;
    bool may(const std::string& path);
    void read(const std::string& note, std::function<void(const Read&)> then);
    std::string in_the_way(const File& f) const;
    void write_out(const Read& r);
    std::string put(const Read& r, const std::vector<const File*>& files);
    void keep(const std::string& file, const std::string& note, const std::string& text, const std::string& before = {});
    void ask_next();
    void ask(const Read& r, const File& f);
    void look_over(const Read& r, const File& f);
    Edits edits_back(const Read& r, const std::vector<std::string>& names, Take take) const;
    void bring(const Read& r, const std::vector<std::string>& names, Take take, bool look);
    void look(const Doc& d, Shown& s);
    void watch(u64 doc, Shown& s, const Read& r);

    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    InputAccess& input_;
    LspAccess& code_;
    SessionAccess& session_;
    RefactorAccess& refactors_;
    Workspace& workspace_;

    // The files to be asked about, one after another, of a note.
    std::string asked_note_;
    std::vector<std::string> asked_;
    std::map<u64, std::unique_ptr<Shown>> shown_;  // by the document's id: the notes on show
    std::map<std::string, std::string> notes_;     // by the path of a file in a tab, as last looked up
    std::vector<GridNote> marks_[kMaxViews];
    u32 under_way_ = 0;
};

}  // namespace blit
