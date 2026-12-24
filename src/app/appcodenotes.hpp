#pragma once
// Comments in code put into notes (appcodenotes.cpp, over codenotes.hpp):
// the comment at the cursor moved or copied to a note with a link left in
// the code, those links followed both ways, and a sign beside the lines
// that have one: a feature of its own, through the parts of AppCore it takes.
#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "codenotes.hpp"
#include "inputaccess.hpp"
#include "lspaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class Font;
class NoteLinksFeature;
class NotesFeature;

class CodeNotesFeature {
public:
    CodeNotesFeature(NotesFeature& notes, NoteLinksFeature& links, BufferAccess& docs, Status& status, TaskRunner& tasks, InputAccess& input, LspAccess& code);
    ~CodeNotesFeature();
    CodeNotesFeature(const CodeNotesFeature&) = delete;
    CodeNotesFeature& operator=(const CodeNotesFeature&) = delete;

    void put(bool move);  // "Move this comment to a note…", and Copy: the note chosen, or named to be made

    // The link to a note at a byte of the code in front followed, or its
    // note peeked at (line: the first on that byte's line will do). False:
    // there is none.
    bool follow(u64 at, bool peek, bool line = false);

    void sync();  // (each frame: the links in files opened or edited since, and whether their notes are there)
    u64 gen() const { return gen_; }
    u32 gutter(const Doc& d, u64 line, Font& font) const;  // the sign beside a line (0: none)

    bool busy() const { return under_way_ > 0; }  // (the tests)
    std::string dump();

private:
    // A comment on its way to a note.
    struct Going {
        u64 doc = 0;
        std::string path, lang, was;  // (its file; its language; the comment as it was)
        CodeComment comment;
        u64 line = 0;
        bool move = false;
    };
    struct Seen {
        u64 revision = ~0ull, openings = ~0ull;
        std::vector<CodeNoteMark> marks;
    };
    struct At {
        std::string note;  // (its place)
        u32 line = 0;
    };
    void put_in(const Going& g, const std::string& file, const std::string& link);
    void leave_link(const Going& g, const std::string& file, const std::string& mark);
    void ask_known();
    void go_note(const CodeNoteMark& mark, bool peek);
    void go_code(const CodeNotePlace& to, bool peek, const std::string& from);
    void show(const std::string& path, u64 line, bool peek);

    NotesFeature& notes_;
    NoteLinksFeature& links_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    InputAccess& input_;
    LspAccess& code_;

    std::map<u64, Seen> seen_;        // by the document's id: those with text of code
    std::map<std::string, At> known_;  // where each id is in the notes
    u64 known_at_ = ~0ull;            // (NotesFeature::changes, when they were asked)
    bool asked_ = false;
    std::string last_;                // the note chosen last: the first offered
    u32 under_way_ = 0;
    u64 gen_ = 1;
};

}  // namespace blit
