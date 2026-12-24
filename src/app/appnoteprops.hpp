#pragma once
// A note's properties as fields (appnoteprops.cpp, over noteprops.hpp):
// "Edit this note's properties…" lists them, each with what it is, and one
// chosen is changed by its type: a date by a word, a choice from its list,
// a link from the notes, another value from those other notes have. Each
// change is one of the note's text, undone as any other. A property's type
// is kept in Properties.md, at the top of the notes folder.
#include <functional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "common.hpp"
#include "noteprops.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class NotesAll;
class NotesFeature;
struct NotePropUse;

class NotePropsFeature {
public:
    NotePropsFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks);

    void edit();               // "Edit this note's properties…"
    void field(u32 line);      // the one on a line of the note in front (from 0), as a click on its name asks
    void turn(u32 line);       // a yes there made a no, a no a yes

    bool busy() const { return asking_; }  // (the tests)

private:
    // The note in front as it is now.
    struct Front {
        u64 doc = 0;
        std::string in, text;
        std::vector<NoteProp> props;
        NotePropTypes types;
        const NoteProp* prop(const std::string& name) const;
        NotePropType type(const std::string& name) const;
    };
    bool front(Front* out, bool say);
    bool same(u64 doc);  // whether it is still that one
    void add(u64 doc);
    void open(u64 doc, const std::string& name);
    void field_shown(const Front& f, const std::string& name, const std::vector<NotePropUse>& used);
    void typed(u64 doc, const std::string& name, const std::string& text);
    void put(u64 doc, const std::string& name, const std::vector<std::string>& values);
    void drop(u64 doc, const std::string& name);
    void type(u64 doc, const std::string& name, const std::vector<std::string>& used);
    void type_put(u64 doc, const std::string& name, const NotePropType& t);
    void change(const NotePropEdit& e);
    void ask(u64 doc, std::function<std::vector<NotePropUse>(NotesAll*, size_t own)> what, std::function<void(std::vector<NotePropUse>)> then);

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    bool asking_ = false;
};

}  // namespace blit
