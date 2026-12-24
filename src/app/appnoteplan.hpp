#pragma once
// The notes' tasks on a grid of days and hours, in a tab of its own
// (appnoteplan.cpp, over noteplan.hpp): a day or a week, each task at its
// time and as long as its effort, those with no day beside it; moved,
// made longer and ticked there by keys or the mouse, each a change to its
// note that is undone as one. A feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "noteplan.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class Font;
class NoteMoveFeature;
class NotesFeature;
class UiPaint;
struct FrameDesc;
struct Theme;

class NotePlanFeature {
public:
    NotePlanFeature(NotesFeature& notes, NoteMoveFeature& moves, BufferAccess& docs, PanelHost& panels, Status& status, InputAccess& input, FrameAccess& frame);
    ~NotePlanFeature();
    NotePlanFeature(const NotePlanFeature&) = delete;
    NotePlanFeature& operator=(const NotePlanFeature&) = delete;

    void open();  // "Show the tasks on a time grid": its tab, this week

    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);  // (true: a task is being dragged)
    void mouse_up();
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the grid painted under the text's lines

    bool busy() const { return told_ != asked_; }  // (the tests)
    std::string dump(const std::string& arg);

private:
    // Something painted that the mouse can take hold of.
    struct Spot {
        size_t task = 0;
        int x = 0, y = 0, w = 0, h = 0;
        bool timed = false, tick = false, end = false;  // (on the grid at a time; only its circle; only its lower edge)
        bool in(float px, float py) const { return px >= static_cast<float>(x) && px < static_cast<float>(x + w) && py >= static_cast<float>(y) && py < static_cast<float>(y + h); }
    };
    struct Drag {
        size_t task = 0;
        bool longer = false, moved = false;  // (its end dragged; gone further than a click does)
        float x = 0, y = 0;                  // where it was taken hold of
        i32 hold = 0;                        // the minutes from its start to there
        std::optional<NoteAt> at;            // where it would go now
        u32 effort = 0;
    };

    bool front() const { return doc_ && panels_.tab_in_front(doc_); }
    void read();
    void planned();        // the plan made again from the tasks
    void fill();           // the lines of text at its top
    void turn(std::string first);
    void day_step(int by);
    void step(int by);     // to the next task of the day (or of the rest)
    void show(size_t task);  // it is chosen, and scrolled to
    std::vector<size_t> column() const;  // the tasks of the day chosen (of the rest), in order
    std::string day_at(u32 day) const;
    const NoteTodo* chosen() const { return sel_ < tasks_.size() ? &tasks_[sel_] : nullptr; }
    bool put(size_t task, const std::optional<NoteAt>& at, std::optional<u32> effort);
    void shift(int days, i32 minutes);
    void tick(size_t task);
    void open_task(size_t task);
    void undo();
    std::optional<NoteAt> at_point(float x, float y, i32 hold) const;

    NotesFeature& notes_;
    NoteMoveFeature& moves_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    InputAccess& input_;
    FrameAccess& frame_;

    u64 doc_ = 0;
    std::vector<NoteTodo> tasks_;
    NotePlan plan_;
    std::string first_, today_;     // the first day shown; today, when they were read
    u32 days_ = 7, day_ = 0;        // how many; the one chosen
    bool rest_ = false;             // (the list of those with no day has the keys)
    size_t sel_ = ~size_t{0};       // the task chosen
    bool done_ = true;              // (those done are shown)
    u32 undos_ = 0;                 // (changes made here, not undone)
    u64 asked_ = 0, told_ = 0, unsaved_ = 0;
    std::string text_;
    std::optional<Drag> drag_;
    // Where it was painted last (pixels), and what of the day is in view.
    std::vector<Spot> spots_;
    double top_ = -1;               // the first minute in view (-1: not yet known)
    double per_ = 0;                // pixels a minute
    bool to_sel_ = false;           // (the one chosen to be in view)
    size_t rest_top_ = 0;
    int x_ = 0, day_w_ = 0, all_y_ = 0, y_ = 0, h_ = 0;         // the days, those at no time, the hours
    int rest_x_ = 0, rest_y_ = 0, rest_w_ = 0, rest_h_ = 0;     // (rest_w_ 0: not on show)
};

}  // namespace blit
