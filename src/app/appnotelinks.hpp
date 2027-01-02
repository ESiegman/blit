#pragma once
// Links between notes in the app (appnotelinks.cpp, over notelinks.hpp and
// the index appnotes.hpp keeps): the names offered as a [[link]] is typed,
// a link followed (its note made, if there is none) or peeked at, the links
// to a note listed, a note renamed or moved with every link to it, and the
// side panel's Links and Tags tabs: a feature of its own, through the parts
// of AppCore it takes.
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

class NoteNames;
class NotesFiles;
class NotesFeature;
struct CodeNotePlace;
struct NoteHeading;
struct NoteHit;
struct NoteLink;
struct NoteMoved;
struct NotePart;
struct NoteRow;
struct NoteSources;
struct NoteTagAt;
struct NoteTyping;
struct TextBox;

class NoteLinksFeature {
public:
    NoteLinksFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, LspAccess& code, SessionAccess& session,
                     RefactorAccess& refactors, InputAccess& input, LayoutAccess& layout, PanelHost& panels, FrameAccess& frame);
    ~NoteLinksFeature();
    NoteLinksFeature(const NoteLinksFeature&) = delete;
    NoteLinksFeature& operator=(const NoteLinksFeature&) = delete;

    // A link to a comment's place in code, followed or peeked at (appcodenotes.cpp).
    std::function<void(const CodeNotePlace& to, bool peek, const std::string& from)> on_code;

    // (These five: LspAccess's note_... say what they do.)
    bool follow(u64 at);
    bool peek(u64 at);
    bool uses(u64 at);
    bool complete(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out);
    void moved(const std::vector<std::pair<std::string, std::string>>& moves);

    void follow_here();  // "Follow the link to a note": the one at the cursor, else said
    void peek_here();
    void block_link();   // "Copy a link to this block": named first, if it has no name yet
    void rename();       // "Rename or move this note…"
    void links_show();   // "Show the links to this note": the Links tab, in a code window a list
    void tags_show();    // "Show the notes' tags": the Tags tab, in a code window a list to choose from
    void index_changed();  // (the notes read again: what is on show asked again)

    // A note as the preview and the pages show it (noteembed.hpp), with what
    // it embeds: what they need for the note at `path`. False: that is no
    // note of the folder. `embeds`: the notes it showed last, whose text not
    // saved yet goes with it (null: every note's); `names`: it has links to
    // notes, whose names are read if they are not yet. showing_gen: another
    // number whenever it would show something else (0: no note).
    bool showing(const std::string& path, const std::vector<std::string>* embeds, bool names, NoteSources* of, std::string* in);
    u64 showing_gen(const std::string& path, const std::vector<std::string>& embeds) const;
    bool showing_busy() const;
    void with_names(std::function<void()> then);  // `then`, once every note there is has been read
    // A shown note's link followed: "note:math/Groups.md#Heading". False: it is no such link.
    bool follow_shown(const std::string& url, const std::string& path);

    // The side panel's Links tab, and its Tags tab.
    enum Tab : u8 { kLinks, kTags };
    u64 gen(Tab t);
    void panel_draw(Tab t, TextBox& box, bool focused);
    bool panel_key(Tab t, const SDL_KeyboardEvent& k);
    void panel_click(Tab t, int row, int col, const SDL_MouseButtonEvent& b);
    void panel_wheel(Tab t, float dy);

    bool busy() const { return under_way_ > 0; }  // (the tests)
    std::string dump(Tab t);                      // (the tests: the rows, as words)

private:
    void rename_to(const std::string& was, const std::string& path);
    struct View;
    std::string note_of(const std::string& path) const;  // a file's place in the notes folders ("": no note of them)
    void ask_names();
    void go(const NoteLink& link, const std::string& in, bool peek);
    void go_file(const std::string& path, const NoteLink& link, bool peek);
    void moved_apply(const std::shared_ptr<const NoteMoved>& how, std::vector<std::string> notes, std::pair<std::string, std::string> first);
    void refresh(Tab t);
    void rows_make(Tab t);
    void open_row(Tab t);
    void fold_row(Tab t, int open);  // (1 open, 0 shut, -1 the other way)
    void link_mention();
    void link_marked();
    void mark_row(u32 row);  // (a note's row, or the section's: all in it)
    void mark_all();
    bool complete_part(const NoteTyping& at, const std::string& line, u64 start, const std::string& in, std::vector<CompletionItem>* out);
    const std::vector<NotePart>& parts_of(const std::string& note);
    template <class T>
    void look_up(T work);  // (the index asked on a worker; what it gives back then run here)

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    LspAccess& code_;
    SessionAccess& session_;
    RefactorAccess& refactors_;
    InputAccess& input_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    FrameAccess& frame_;
    std::shared_ptr<const NoteNames> names_;  // (for completing: kept as the notes change, once asked for)
    u64 names_gen_ = 1;
    std::shared_ptr<NotesFiles> files_;  // (where the folder's other files are, by name)
    struct Parts;
    std::unique_ptr<Parts> parts_;  // (what a link can go to in the note last named with a #)
    bool names_asked_ = false, names_wanted_ = false;
    std::unique_ptr<View> views_[2];
    u32 under_way_ = 0;  // (questions not answered yet)
};

}  // namespace blit
