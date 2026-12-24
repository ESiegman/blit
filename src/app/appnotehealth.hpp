#pragma once
// "Check the notes for problems" (appnotehealth.cpp, over notehealth.hpp):
// what is wrong in the notes folder as one list in a tab, and the fixes of
// those chosen as a preview, made there as one change: a feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "notehealth.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class NotesFeature;

class NoteHealthFeature {
public:
    NoteHealthFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, SessionAccess& session, RefactorAccess& refactors, PanelHost& panels, Workspace& workspace);
    ~NoteHealthFeature();
    NoteHealthFeature(const NoteHealthFeature&) = delete;
    NoteHealthFeature& operator=(const NoteHealthFeature&) = delete;

    void show();                           // the notes checked, and the tab opened with what was found
    bool key(const SDL_KeyboardEvent& k);  // the tab's keys: x, a, c, f, r, ] and [, Enter
    bool click(u64 off);                   // a click at a byte of its text: on a checkbox, ticked or not
    void follow();                         // its tab in front again: checked again, if the notes have changed since
    bool busy() const { return checking_; }  // (the tests)

private:
    void check();
    void took(NoteHealth health);
    void fill(i64 line);
    bool here() const { return tab_ && panels_.tab_in_front(tab_); }
    NoteHealthRow row_here() const;
    void tick(const NoteHealthRow& row);
    void open_here();
    void fix();
    void preview(const std::vector<std::string>& keys, const std::string& link_in);
    bool text_now(const std::string& path, std::string* text) const;

    NotesFeature& notes_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    SessionAccess& session_;
    RefactorAccess& refactors_;
    PanelHost& panels_;
    Workspace& workspace_;
    std::shared_ptr<std::atomic<bool>> stop_ = std::make_shared<std::atomic<bool>>(false);
    u64 tab_ = 0;
    NoteHealth health_;
    NoteHealthPage page_;
    bool opening_ = false;                   // the tab is to be opened with the answer
    bool checking_ = false, again_ = false;  // (a check under way; one more after it)
    bool fixing_ = false;                    // the fixes are to be shown with the answer
    bool stale_ = false;                     // the notes have changed since, while another tab was in front
};

}  // namespace blit
