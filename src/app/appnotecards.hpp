#pragma once
// "Review the cards in notes" (appnotecards.cpp, over notecards.hpp): the
// day's cards, the notes' own "Q:" and "A:" lines, asked one by one in a tab
// drawn as a preview is, and graded by key; each grade a line in cards.log
// in the notes folder. A feature of its own, through the parts of AppCore it takes.
#include <optional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "notecards.hpp"
#include "notesdb.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;

namespace blit {

class MarkdownFeature;
class NotesFeature;

class NoteCardsFeature {
public:
    NoteCardsFeature(NotesFeature& notes, MarkdownFeature& pages, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace)
        : notes_(notes), pages_(pages), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace) {}
    void review();
    bool busy() const { return asked_ != told_; }  // (the tests)

private:
    void read();
    void loaded(std::vector<NoteCardIn> cards, std::string log, const std::string& wrong);
    void frame();
    bool key(const SDL_KeyboardEvent& k);
    void choose(const std::string& id = {});  // the next card, or the one with this id
    void show();
    void grade(CardGrade g);
    void back();
    std::string log_path() const;

    NotesFeature& notes_;
    MarkdownFeature& pages_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;

    u64 tab_ = 0;
    std::vector<NoteCardIn> cards_;
    CardHistory history_;
    std::optional<NoteCardIn> card_;  // the one asked now
    bool shown_ = false;              // and its answer is shown
    bool ready_ = false;              // (the cards have been read once)
    std::vector<CardReview> done_;    // this sitting's reviews, to take back
    u32 more_ = 0;                    // new cards asked for beyond the day's
    std::string wrong_;               // why cards.log could not be read
    u64 asked_ = 0, told_ = 0, stamp_ = 0;
    i64 day_ = 0;
};

}  // namespace blit
