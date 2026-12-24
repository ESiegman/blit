#pragma once
// Pictures put into a Markdown document (apppicturelink.cpp, over
// picturelink.hpp): one on the clipboard, or a picture's file dropped on
// the text or copied, saved beside the document and linked where the
// cursor or the pointer is. In a note it is saved in the notes folder's
// attachments, and any other file is linked where it is. A feature of its
// own, through the parts of AppCore it takes.
#include <string>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class NotesFeature;

class PictureLinkFeature {
public:
    PictureLinkFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, InputAccess& input) : notes_(notes), docs_(docs), status_(status), tasks_(tasks), input_(input) {}

    // The clipboard's picture (or a picture's file copied) put into the
    // document in front, in place of what is selected (false: there is none
    // there, or this is not Markdown: what is pasted is text's).
    bool paste();
    void paste_here();  // "Paste the picture and link it": else said why not
    // Whether a file dropped on a document goes into it; and that, at a
    // byte of the document in front.
    bool takes(const Doc& d, const std::string& file) const;
    void drop(const std::string& file, u64 at);
    bool busy() const { return under_way_ > 0; }  // (the tests)

private:
    bool markdown(const Doc& d) const;
    std::string note_of(const Doc& d) const;  // its path from the notes folder ("": it is no note)
    void put_in_note(std::string bytes, const std::string& file, const std::string& note, u64 at, u64 to);
    void put(std::string bytes, const std::string& file, u64 at, u64 to);
    void link(u64 doc, u64 rev, u64 at, u64 to, const std::string& name, const std::string& said, const std::string& why);
    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    InputAccess& input_;
    u32 under_way_ = 0;
};

}  // namespace blit
