// The time grid (appnoteplan.hpp): a document with a few lines of text (the
// days shown, the keys, the task chosen) and under them the days, painted.
// What is moved is written in its note at once (noteplan.hpp says what), and
// shown where it is before the notes are read again.
#include "appnoteplan.hpp"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "appnotemove.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "notefiles.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u32 kPainted = 5;  // the line the grid starts at
constexpr u8 kAccentStyle = 3, kMutedStyle = 4;
constexpr const char* kDot = " \xC2\xB7 ";
constexpr size_t kNone = ~size_t{0};
constexpr size_t kMostAllDay = 4;  // rows of tasks at no time, over the hours

bool same(const NoteTodo& a, const NoteTodo& b) { return a.path == b.path && a.task.text == b.task.text && a.task.due == b.task.due && a.task.done == b.task.done; }
u32 away(const NoteTodo& a, const NoteTodo& b) { return a.task.line > b.task.line ? a.task.line - b.task.line : b.task.line - a.task.line; }

i32 minute_now() {
    const std::string now = note_time();
    return note_at(now).value_or(NoteAt{{}, 0}).minute;
}

}  // namespace

NotePlanFeature::NotePlanFeature(NotesFeature& notes, NoteMoveFeature& moves, BufferAccess& docs, PanelHost& panels, Status& status, InputAccess& input, FrameAccess& frame)
    : notes_(notes), moves_(moves), docs_(docs), panels_(panels), status_(status), input_(input), frame_(frame) {
    notes_.on_changed[this] = [this] {
        if (doc_ && panels_.tab_open(doc_)) read();
    };
}
NotePlanFeature::~NotePlanFeature() { notes_.on_changed.erase(this); }

// ---------------------------------------------------------------- what is on it

void NotePlanFeature::open() {
    if (doc_ && panels_.tab_open(doc_)) {
        docs_.show_doc(doc_);
        return read();
    }
    if (!notes_.index()) return;
    Doc* const d = docs_.new_doc();
    d->title = "Time grid";
    d->read_only = d->no_numbers = d->no_minimap = true;
    d->ed.path.clear();
    doc_ = d->id;
    today_ = note_today();
    first_ = note_week_start(today_);
    days_ = 7, day_ = static_cast<u32>(std::max(note_days_between(first_, today_), 0));
    sel_ = kNone, rest_ = false, top_ = -1, undos_ = 0;
    tasks_.clear();
    text_.clear();
    drag_.reset();
    planned();
    docs_.show_doc(doc_);
    read();
}

void NotePlanFeature::read() {
    unsaved_ = notes_.unsaved_gen();
    const u64 n = ++asked_;
    if (!notes_.todos([this, n](std::vector<NoteTodo> all) {
            if (n != asked_) return;  // (asked again since)
            told_ = n;
            if (!doc_ || !panels_.tab_open(doc_)) return;
            const auto copy = [&](size_t i) { return i < tasks_.size() ? std::optional(tasks_[i]) : std::nullopt; };
            const std::optional<NoteTodo> was = copy(sel_), held = copy(drag_ ? drag_->task : kNone);
            tasks_ = std::move(all);
            spots_.clear();  // (of the tasks before)
            today_ = note_today();
            // The same task among those read now: the nearest of those alike.
            const auto again = [&](const std::optional<NoteTodo>& t) {
                size_t at = kNone;
                for (size_t i = 0; t && i < tasks_.size(); ++i)
                    if (same(tasks_[i], *t) && (at == kNone || away(tasks_[i], *t) < away(tasks_[at], *t))) at = i;
                return at;
            };
            sel_ = again(was);
            if (drag_) drag_->task = again(held);
            if (drag_ && drag_->task == kNone) drag_.reset();
            planned();
        }))
        told_ = n;
}

std::string NotePlanFeature::day_at(u32 day) const { return note_day_plus(first_, static_cast<int>(day)); }

void NotePlanFeature::planned() {
    plan_ = note_plan(tasks_, first_, days_, today_, done_);
    const auto shown = [&](size_t i) { return std::ranges::contains(plan_.blocks, i, &NotePlanBlock::task) || std::ranges::contains(plan_.rest, i); };
    if (sel_ != kNone && !shown(sel_)) sel_ = kNone;
    if (sel_ != kNone) {  // (the day it is in now, or the list)
        const auto b = std::ranges::find(plan_.blocks, sel_, &NotePlanBlock::task);
        rest_ = b == plan_.blocks.end();
        if (!rest_) day_ = b->day;
    }
    if (rest_ && plan_.rest.empty()) rest_ = false;
    if (sel_ == kNone)
        if (const std::vector<size_t> c = column(); !c.empty()) sel_ = c.front();
    fill();
}

std::vector<size_t> NotePlanFeature::column() const {
    if (rest_) return plan_.rest;
    std::vector<size_t> out;
    for (const NotePlanBlock& b : plan_.blocks)
        if (b.day == day_) out.push_back(b.task);
    return out;
}

void NotePlanFeature::fill() {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto say = [&](const std::string& s, u8 as) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
    };
    const std::string last = day_at(days_ - 1);
    say(days_ == 1 ? note_weekday(first_) + ", " + note_day_text(first_, today_) : note_day_text(first_, today_) + " to " + note_day_text(last, today_), kAccentStyle);
    u32 effort = 0, open = 0;
    for (const NotePlanBlock& b : plan_.blocks)
        if (!tasks_[b.task].task.done) ++open, effort += tasks_[b.task].task.effort;
    say(kDot + std::to_string(open) + " open" + (effort ? ", " + note_effort_text(effort) : "") + (plan_.rest.empty() ? "" : kDot + std::to_string(plan_.rest.size()) + " to plan") + (told_ != asked_ && tasks_.empty() ? std::string(kDot) + "Reading\xE2\x80\xA6" : ""), 0);
    text += '\n';
    say("arrows choose" + std::string(kDot) + "Shift+arrows move" + kDot + "+ - length" + kDot + "Space tick" + kDot + "Enter open" + kDot + "Backspace no time", kMutedStyle);
    text += '\n';
    say("Tab to plan" + std::string(kDot) + "[ ] turn" + kDot + "t today" + kDot + (days_ == 1 ? "v week" : "v day") + kDot + (done_ ? "d hide done" : "d show done") + kDot + "m move" + kDot + "a archive" + kDot + "u undo", kMutedStyle);
    text += '\n';
    if (const NoteTodo* const t = chosen()) {
        say(t->task.text, 0);
        std::string more = kDot + notes_.folders().titled(t->path);
        if (const std::string when = note_when_text(t->task, today_); !when.empty()) more += kDot + when;
        if (t->task.effort) more += kDot + note_effort_text(t->task.effort);
        if (!t->task.due.empty()) more += std::string(kDot) + "due " + note_day_text(t->task.due, today_);
        if (!t->why.empty()) more += kDot + t->why;
        say(more, kMutedStyle);
    } else {
        say(tasks_.empty() ? "No tasks yet: in any note, a line \"- [ ] what to do\" is one" : "Nothing this day", kMutedStyle);
    }
    while (std::ranges::count(text, '\n') < kPainted) text += '\n';
    status_.redraw();
    if (text == text_ || !doc_) return;
    text_ = text;
    panels_.view_fill(doc_, std::move(text), std::move(off), std::move(style), 0, 0);
}

// ---------------------------------------------------------------- moving about

void NotePlanFeature::turn(std::string first) {
    if (first.empty()) return;  // (past the last year there is)
    first_ = std::move(first);
    drag_.reset();
    sel_ = kNone;
    planned();
    to_sel_ = sel_ != kNone;
}

// The day beside the one chosen, the days shown turned past their ends; the
// task there nearest in time to the one chosen.
void NotePlanFeature::day_step(int by) {
    const i32 at = chosen() ? note_when(chosen()->task).minute : -1;
    const int to = static_cast<int>(day_) + by;
    rest_ = false;
    if (to < 0 || to >= static_cast<int>(days_)) {
        const std::string next = note_day_plus(first_, by < 0 ? -static_cast<int>(days_) : static_cast<int>(days_));
        if (next.empty()) return;
        day_ = by < 0 ? days_ - 1 : 0;
        first_ = next;
    } else {
        day_ = static_cast<u32>(to);
    }
    sel_ = kNone;
    planned();
    for (const NotePlanBlock& b : plan_.blocks)
        if (b.day == day_ && sel_ != kNone && std::abs(b.from - at) < std::abs(note_when(tasks_[sel_].task).minute - at)) sel_ = b.task;
    to_sel_ = true;
    fill();
}

void NotePlanFeature::step(int by) {
    const std::vector<size_t> c = column();
    if (c.empty()) return;
    const auto at = std::ranges::find(c, sel_);
    const i64 to = at == c.end() ? 0 : std::clamp<i64>(at - c.begin() + by, 0, static_cast<i64>(c.size()) - 1);
    show(c[static_cast<size_t>(to)]);
}

void NotePlanFeature::show(size_t task) {
    sel_ = task;
    to_sel_ = true;
    const auto b = std::ranges::find(plan_.blocks, task, &NotePlanBlock::task);
    rest_ = b == plan_.blocks.end();
    if (!rest_) day_ = b->day;
    fill();
}

// ---------------------------------------------------------------- changing them

// A task put at another time or made longer, in its note; shown so at once.
bool NotePlanFeature::put(size_t task, const std::optional<NoteAt>& at, std::optional<u32> effort) {
    if (task >= tasks_.size()) return false;
    NoteTodo& t = tasks_[task];
    std::string text, why;
    if (!moves_.text(t.path, &text, &why)) return status_.notify(why, 2), false;
    if (!note_task_find(text, t.task)) {
        status_.notify("That task has changed in " + notes_.folders().shown(t.path) + ": the tasks are read again", 1);
        return read(), false;
    }
    const std::optional<NotePut> p = note_plan_put(text, t.task, at, effort);
    if (!p) return false;  // (it says so already)
    const std::vector<NoteLinkEdit> edits{{p->from, p->to, p->put}};
    if (!moves_.change({{t.path, edits}}, "the time of a task")) return false;
    ++undos_;
    if (std::optional<NoteTask> now = note_task_on(note_edited(text, edits), p->line)) t.task = std::move(*now);
    sel_ = task;
    // (Gone to a day not shown: that is turned to.)
    if (const NoteAt when = note_when(t.task); !when.day.empty())
        if (const int day = note_days_between(first_, when.day); day < 0 || day >= static_cast<int>(days_)) first_ = days_ == 1 ? when.day : note_week_start(when.day);
    planned();
    to_sel_ = true;
    read();  // (an answer still on its way is of before: dropped)
    return true;
}

// The one chosen moved by days, or by minutes. One of the list goes to the
// day chosen, at its next free time; one at no time of its day, to that.
void NotePlanFeature::shift(int days, i32 minutes) {
    const NoteTodo* const t = chosen();
    if (!t) return;
    NoteAt at = note_when(t->task);
    const i32 length = note_plan_length(t->task);
    const auto free = [&](u32 day) {
        const std::string date = day_at(day);
        const i32 from = date == today_ ? std::max(minute_now(), 9 * 60) : 9 * 60;
        const i32 found = note_plan_free(plan_, day, from, length, sel_);
        return NoteAt{date, found < 0 ? std::min(from / kPlanStep * kPlanStep, kPlanDay - kPlanStep) : found};
    };
    if (rest_) {
        at = free(day_);
    } else if (minutes) {
        if (at.minute < 0) {
            if (minutes < 0) return;
            at = free(day_);
        } else {
            // (To the next quarter of an hour, where it is between two.)
            const i32 to = minutes > 0 ? (at.minute / kPlanStep + 1) * kPlanStep : (at.minute - 1) / kPlanStep * kPlanStep;
            if (to >= kPlanDay || at.minute == 0) at.minute = minutes > 0 ? at.minute : 0;
            else at.minute = to;
        }
    } else {
        at.day = note_day_plus(at.day, days);
        if (at.day.empty()) return;
    }
    (void)put(sel_, at, {});
}

void NotePlanFeature::tick(size_t task) {
    if (task >= tasks_.size()) return;
    NoteTodo& t = tasks_[task];
    std::string text, why;
    if (!moves_.text(t.path, &text, &why)) return status_.notify(why, 2);
    const std::string today = note_today();
    const std::optional<NoteTick> k = note_task_tick(text, t.task, today);
    if (!k) {
        status_.notify("That task has changed in " + notes_.folders().shown(t.path) + ": the tasks are read again", 1);
        return read();
    }
    const std::vector<NoteLinkEdit> edits{{k->from, k->to, k->put}};
    if (!moves_.change({{t.path, edits}}, "the tick of a task")) return;
    ++undos_;
    if (!k->again.empty()) status_.notify("Done: again on " + note_day_text(k->again, today) + (k->streak > 0 ? ", " + std::to_string(k->streak) + " in a row" : ""));
    if (std::optional<NoteTask> now = note_task_on(note_edited(text, edits), k->line)) t.task = std::move(*now);
    planned();
    read();
}

void NotePlanFeature::open_task(size_t task) {
    if (task >= tasks_.size()) return;
    docs_.open_at(notes_.whole(tasks_[task].path), tasks_[task].task.line, 0);
}

void NotePlanFeature::undo() {
    if (!undos_) return status_.notify("Nothing done here is left to undo");
    --undos_;
    (void)input_.command_by_title("Undo the last change to files");
    notes_.look();
    read();
}

// ---------------------------------------------------------------- keys and the mouse

bool NotePlanFeature::key(const SDL_KeyboardEvent& k) {
    if (!front() || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    const bool shift_held = k.mod & SDL_KMOD_SHIFT;
    if (drag_ && k.key == SDLK_ESCAPE) return drag_.reset(), panels_.key_taken(), status_.redraw(), true;
    const auto longer = [&](i32 by) {
        if (const NoteTodo* const t = chosen(); t && !t->task.done) {
            const i32 now = t->task.effort ? static_cast<i32>(t->task.effort) : kPlanLength;
            const i32 to = by > 0 ? (now / kPlanStep + 1) * kPlanStep : (now - 1) / kPlanStep * kPlanStep;
            if (to >= kPlanStep && to <= kPlanDay) (void)put(sel_, {}, static_cast<u32>(to));
        }
    };
    const std::string page = note_day_plus(first_, -static_cast<int>(days_));
    switch (k.key) {
        case SDLK_LEFT: case SDLK_H: shift_held ? shift(-1, 0) : day_step(-1); break;
        case SDLK_RIGHT: case SDLK_L: shift_held ? shift(1, 0) : day_step(1); break;
        case SDLK_UP: case SDLK_K: shift_held ? shift(0, -kPlanStep) : step(-1); break;
        case SDLK_DOWN: case SDLK_J: shift_held ? shift(0, kPlanStep) : step(1); break;
        case SDLK_PLUS: case SDLK_EQUALS: case SDLK_KP_PLUS: longer(1); break;
        case SDLK_MINUS: case SDLK_UNDERSCORE: case SDLK_KP_MINUS: longer(-1); break;
        case SDLK_HOME: case SDLK_END: rest_ = false, day_ = k.key == SDLK_HOME ? 0 : days_ - 1, sel_ = kNone, planned(), to_sel_ = true; break;
        case SDLK_LEFTBRACKET: case SDLK_PAGEUP: turn(page); break;
        case SDLK_RIGHTBRACKET: case SDLK_PAGEDOWN: turn(day_at(days_)); break;
        case SDLK_TAB:
            if (rest_ || !plan_.rest.empty()) rest_ = !rest_, sel_ = kNone, planned(), to_sel_ = true;
            else status_.notify("Every open task has a day");
            break;
        case SDLK_BACKSPACE: case SDLK_DELETE:
            // (First its time, then its day.)
            if (const NoteTodo* const t = chosen(); t && !rest_) {
                const NoteAt at = note_when(t->task);
                (void)put(sel_, at.minute >= 0 ? NoteAt{at.day, -1} : NoteAt{}, {});
            }
            break;
        case SDLK_SPACE: case SDLK_X: tick(sel_); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: open_task(sel_); break;
        case SDLK_T:
            today_ = note_today();
            rest_ = false;
            day_ = days_ == 1 ? 0 : static_cast<u32>(std::max(note_days_between(note_week_start(today_), today_), 0));
            turn(days_ == 1 ? today_ : note_week_start(today_));
            top_ = -1;
            break;
        case SDLK_V: {
            const std::string day = day_at(day_);
            days_ = days_ == 1 ? 7 : 1;
            first_ = days_ == 1 ? day : note_week_start(day);
            day_ = static_cast<u32>(std::max(note_days_between(first_, day), 0));
            planned();
            to_sel_ = true;
            break;
        }
        case SDLK_D: done_ = !done_, planned(); break;
        case SDLK_U: undo(); break;
        case SDLK_M: case SDLK_A:
            if (const NoteTodo* const t = chosen()) moves_.task(t->path, t->task, k.key == SDLK_A);
            break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

// The day and minute under a point (`hold`: how far into the task it is
// held); over the row of those at no time, no time; over the list, no day.
std::optional<NoteAt> NotePlanFeature::at_point(float px, float py, i32 hold) const {
    const int x = static_cast<int>(px), y = static_cast<int>(py);
    if (rest_w_ && x >= rest_x_) return NoteAt{};
    if (x < x_ || !day_w_ || x >= x_ + day_w_ * static_cast<int>(days_)) return std::nullopt;
    NoteAt at{day_at(static_cast<u32>((x - x_) / day_w_)), -1};
    if (y < y_) return at;
    const double minute = top_ + (y - y_) / per_ - hold;
    at.minute = std::clamp(static_cast<i32>(std::lround(minute / kPlanStep)) * kPlanStep, 0, kPlanDay - kPlanStep);
    return at;
}

bool NotePlanFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (!doc_ || !day_w_ || !panels_.on_show(doc_)) return false;
    const float x = b.x * frame_.density(), y = b.y * frame_.density();
    const int right = rest_w_ ? rest_x_ + rest_w_ : x_ + day_w_ * static_cast<int>(days_);
    if (b.button != SDL_BUTTON_LEFT || x < static_cast<float>(x_) || x >= static_cast<float>(right) || y < static_cast<float>(all_y_) || y >= static_cast<float>(y_ + h_)) return false;
    docs_.show_doc(doc_);
    drag_.reset();
    const auto s = std::ranges::find_if(spots_.rbegin(), spots_.rend(), [&](const Spot& at) { return at.in(x, y); });  // (the last painted is on top)
    if (s == spots_.rend()) {  // (an empty place: its day)
        if (rest_w_ && x >= static_cast<float>(rest_x_)) return true;
        day_ = static_cast<u32>((static_cast<int>(x) - x_) / day_w_), rest_ = false, sel_ = kNone;
        planned();
        return true;
    }
    const Spot at = *s;
    show(at.task);
    to_sel_ = false;
    if (at.tick) return tick(at.task), true;
    if (b.clicks >= 2) return open_task(at.task), true;
    const NoteTask& t = tasks_[at.task].task;
    Drag d;
    d.task = at.task, d.longer = at.end, d.x = x, d.y = y;
    d.hold = at.timed ? static_cast<i32>(top_ + (static_cast<int>(y) - y_) / per_) - note_when(t).minute : 0;
    d.effort = static_cast<u32>(note_plan_length(t));
    drag_ = d;
    return true;
}

bool NotePlanFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!drag_) return false;
    Drag& d = *drag_;
    const float x = m.x * frame_.density(), y = m.y * frame_.density();
    if (!d.moved && std::abs(x - d.x) + std::abs(y - d.y) < 4 * frame_.density()) return true;
    d.moved = true;
    if (d.longer) {
        const i32 from = note_when(tasks_[d.task].task).minute;
        const i32 end = static_cast<i32>(std::lround((top_ + (static_cast<int>(y) - y_) / per_) / kPlanStep)) * kPlanStep;
        d.effort = static_cast<u32>(std::clamp(end - from, kPlanStep, std::max(kPlanDay - from, kPlanStep)));
    } else {
        d.at = at_point(x, y, d.hold);
    }
    status_.redraw();
    return true;
}

void NotePlanFeature::mouse_up() {
    if (!drag_) return;
    const Drag d = *drag_;
    drag_.reset();
    status_.redraw();
    if (!d.moved) return;
    if (d.longer) (void)put(d.task, {}, d.effort);
    else if (d.at) (void)put(d.task, d.at, {});
}

bool NotePlanFeature::wheel(const SDL_MouseWheelEvent& w) {
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    if (!doc_ || !day_w_ || !panels_.on_show(doc_) || mx < static_cast<float>(x_ - day_w_) || my < static_cast<float>(all_y_) || my >= static_cast<float>(y_ + h_)) return false;
    if (rest_w_ && mx >= static_cast<float>(rest_x_)) {
        if (mx >= static_cast<float>(rest_x_ + rest_w_)) return false;
        const i64 by = w.y > 0 ? -1 : w.y < 0 ? 1 : 0;
        rest_top_ = static_cast<size_t>(std::clamp<i64>(static_cast<i64>(rest_top_) + by, 0, std::max<i64>(static_cast<i64>(plan_.rest.size()) - 1, 0)));
    } else {
        if (mx >= static_cast<float>(x_ + day_w_ * static_cast<int>(days_))) return false;
        top_ = std::clamp(top_ - static_cast<double>(w.y) * 30, 0.0, std::max(0.0, kPlanDay - h_ / per_));
    }
    status_.redraw();
    return true;
}

// ---------------------------------------------------------------- painting

void NotePlanFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    if (!doc_) return;
    if (!panels_.tab_open(doc_)) {
        doc_ = 0, day_w_ = 0;
        drag_.reset();
        return;
    }
    day_w_ = 0;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        if (v.grid.doc != doc_) continue;
        if (notes_.unsaved_gen() != unsaved_ || note_today() != today_) read(), today_ = note_today();
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
        const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.85f, 9.0f, 15.0f);
        const int row = static_cast<int>(std::lround(pt * scale * 1.5f)), pad = 4 * px;
        const i64 r = v.grid.row_of(kPainted);
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw;
        const int top = r >= 0 ? v.y - static_cast<int>(v.origin[1]) + static_cast<int>(r) * ch : v.y;
        const int left = ui.text_w("00:00", pt) + 2 * pad, wide = v.x + v.w - cw - x0, bottom = v.y + v.h - 2 * px;
        const float *const fg = theme.fg, *const muted = theme.palette[kInkMuted], *const accent = theme.palette[kInkAccent], *const error = theme.palette[kInkDiagnostic], *const added = theme.palette[kInkAdded];
        // The list of those with no day, where there is room for it beside the days, or it has the keys.
        const int least = ui.text_w("Wed 30 0", pt, true);
        rest_w_ = std::clamp(wide / 4, 10 * row, 17 * row);
        if (plan_.rest.empty() && !drag_) rest_w_ = 0;
        else if (wide - left - rest_w_ < least * static_cast<int>(days_) + 2 * row && !rest_) rest_w_ = 0;
        const int days_px = std::max(wide - left - (rest_w_ ? rest_w_ + 3 * pad : 0), 0);
        size_t most = 0;  // (of those at no time in one day)
        for (u32 d = 0; d < days_; ++d) most = std::max(most, static_cast<size_t>(std::ranges::count_if(plan_.blocks, [&](const NotePlanBlock& b) { return b.day == d && b.from < 0; })));
        const int line = row + 2 * px, all_rows = static_cast<int>(std::clamp<size_t>(most, 1, kMostAllDay));
        x_ = x0 + left, all_y_ = top + row + 2 * pad, y_ = all_y_ + all_rows * line + pad, h_ = bottom - y_;
        spots_.clear();
        if (days_px < static_cast<int>(days_) * 2 * row || h_ < 4 * row) continue;
        day_w_ = days_px / static_cast<int>(days_);
        per_ = std::max(2.2 * row, h_ / 13.0) / 60;
        const double seen = h_ / per_, last_top = std::max(0.0, kPlanDay - seen);
        if (top_ < 0) {  // (first shown: from the morning, or a while before now)
            const i32 now = minute_now();
            const bool here = note_days_between(first_, today_) >= 0 && note_days_between(first_, today_) < static_cast<int>(days_);
            top_ = here && (now - 60 < 8 * 60 || now + 60 > 8 * 60 + seen) ? std::max(now - 120, 0) : 8 * 60;
            to_sel_ = false;
        }
        const auto sel = std::ranges::find(plan_.blocks, sel_, &NotePlanBlock::task);
        if (to_sel_ && sel != plan_.blocks.end() && sel->from >= 0) {
            if (sel->to > top_ + seen) top_ = sel->to - seen + 15;
            if (sel->from < top_) top_ = sel->from - 15;
        }
        top_ = std::clamp(top_, 0.0, last_top);
        const size_t rest_rows = static_cast<size_t>(std::max((bottom - top - row - 2 * pad) / (2 * row), 1));
        if (to_sel_ && rest_)
            if (const auto at = std::ranges::find(plan_.rest, sel_); at != plan_.rest.end()) {
                const size_t i = static_cast<size_t>(at - plan_.rest.begin());
                rest_top_ = std::clamp(rest_top_, i + 1 > rest_rows ? i + 1 - rest_rows : 0, i);
            }
        to_sel_ = false;
        const auto y_of = [&](double minute) { return y_ + static_cast<int>(std::lround((minute - top_) * per_)); };
        const int right = x_ + day_w_ * static_cast<int>(days_);
        const bool front_here = front();
        ui.after(fd.popup_count);
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);

        // The days' names, the one chosen and today lit.
        for (u32 d = 0; d < days_; ++d) {
            const std::string day = day_at(d);
            if (day.empty()) continue;
            const int x = x_ + static_cast<int>(d) * day_w_;
            const bool now = day == today_;
            if (d == day_ && !rest_) ui.rect(x + px, top, day_w_ - 2 * px, row + pad, accent, static_cast<float>(3 * px), 0.16f);
            const std::string full = days_ == 1 ? note_weekday(day) + ", " + note_day_text(day, today_) : note_weekday(day).substr(0, 3) + " " + std::to_string(std::atoi(day.c_str() + 8));
            ui.text_mid(x + day_w_ / 2, top + pad / 2, row, full, pt, now ? accent : d == day_ && !rest_ ? fg : muted, now);
            if (now) ui.rect(x + px, y_, day_w_ - px, h_, accent, 0, 0.05f);
        }
        // The hours, and a fainter line at each half.
        ui.clip(v.x, y_, v.x + v.w, bottom);
        for (int h = 0; h <= 24; ++h) {
            const int y = y_of(h * 60);
            ui.rect(x_, y, right - x_, px, muted, 0, 0.35f);
            if (h < 24) ui.rect(x_, y_of(h * 60 + 30), right - x_, px, muted, 0, 0.13f);
            if (h < 24 && y >= y_) ui.text_end(x_ - pad, std::max(y - row / 2, y_), row, note_time_text(h * 60), pt, muted);
        }
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        ui.rect(x_, y_ - px, right - x_, px, muted, 0, 0.6f);
        for (u32 d = 0; d <= days_; ++d) ui.rect(x_ + static_cast<int>(d) * day_w_, top + row + pad, px, bottom - top - row - pad, muted, 0, 0.3f);

        // A task as a box: a bar in its colour, its circle, what is to be done.
        const auto box = [&](size_t task, int x, int y, int w, int h, bool timed, i32 from, i32 to, float faint) {
            const NoteTodo& t = tasks_[task];
            const NoteAt when = note_when(t.task);
            const bool done = t.task.done, late = !done && !when.day.empty() && when.day < today_;
            const float* const ink = done ? added : late || t.wait == NoteTodo::kLoop ? error : t.wait == NoteTodo::kWaits ? muted : accent;
            const bool here = task == sel_ && faint >= 1;
            const float round = static_cast<float>(3 * px);
            ui.rect(x, y, w, h, theme.bg, round, faint);  // (over the lines behind it)
            ui.rect(x, y, w, h, ink, round, (here ? (front_here ? 0.42f : 0.32f) : done ? 0.10f : 0.20f) * faint);
            ui.rect(x, y, 3 * px, h, ink, 0, faint);
            const int dot = std::min(row * 6 / 10, h - 2 * px), tx = x + 3 * px + pad + dot + pad, first = std::min(row, h);
            const int cy = y + (first - dot) / 2;
            const bool room = w > 5 * row;  // (else its name alone)
            if (room) {
                if (done) ui.icon(UiIcon::kCheck, x + 3 * px + pad, cy, dot, ink);
                else ui.frame(x + 3 * px + pad, cy, dot, dot, ink, theme.bg, static_cast<float>(dot) / 2, px);
            }
            const int at = room ? tx : x + 3 * px + pad, most_w = x + w - at - pad;
            if (most_w > row / 2) {
                ui.text(at, y + (h < row ? (h - row) / 2 : 0), row, t.task.text, pt, done || t.wait == NoteTodo::kWaits ? muted : fg, here, most_w);
                std::string hours = note_time_text(from, to);
                if (static_cast<int>(ui.text_w(hours, pt * 0.9f)) > most_w) hours = note_time_text(from);  // (no room for both: when it starts)
                const bool more = timed && most_w > 2 * row;
                if (more && h >= 2 * row - pad) ui.text(at, y + row, row, hours, pt * 0.9f, muted, false, most_w);
                if (more && h >= 3 * row - pad) ui.text(at, y + 2 * row, row, notes_.folders().titled(t.path), pt * 0.9f, muted, false, most_w);
            }
            if (faint < 1) return;
            spots_.push_back({task, x, y, w, h, timed, false, false});
            if (timed && !done) spots_.push_back({task, x, y + h - std::max(h / 5, 3 * px), w, std::max(h / 5, 3 * px), true, false, true});
            if (room) spots_.push_back({task, x, y, tx - x, first, timed, true, false});
        };
        const auto place = [&](const NotePlanBlock& b, float faint) {
            const int x = x_ + static_cast<int>(b.day) * day_w_ + 2 * px, w = day_w_ - 4 * px;
            const int lane = w / static_cast<int>(b.lanes), y = y_of(b.from) + px;
            box(b.task, x + lane * static_cast<int>(b.lane), y, lane - (b.lanes > 1 ? px : 0), std::max(y_of(b.to) - y, row * 7 / 10), true, b.from, b.to, faint);
        };
        const auto hidden = [&](size_t task) { return drag_ && drag_->moved && drag_->task == task; };
        // Those at no time: as many as there is room for, how many more said.
        for (u32 d = 0; d < days_; ++d) {
            std::vector<size_t> none;
            for (const NotePlanBlock& b : plan_.blocks)
                if (b.day == d && b.from < 0) none.push_back(b.task);
            size_t from = 0, fit = none.size();
            if (none.size() > static_cast<size_t>(all_rows)) {
                fit = static_cast<size_t>(all_rows) - 1;
                if (const auto at = std::ranges::find(none, sel_); at != none.end()) from = std::min(static_cast<size_t>(std::max<i64>(at - none.begin() - static_cast<i64>(fit) + 1, 0)), none.size() - fit);
            }
            const int x = x_ + static_cast<int>(d) * day_w_ + 2 * px;
            for (size_t i = 0; i < fit; ++i)
                if (!hidden(none[from + i])) box(none[from + i], x, all_y_ + static_cast<int>(i) * line, day_w_ - 4 * px, row, false, -1, -1, 1);
            if (fit < none.size()) ui.text(x + pad, all_y_ + static_cast<int>(fit) * line, row, "and " + std::to_string(none.size() - fit) + " more", pt * 0.9f, muted, false, day_w_ - 2 * pad);
        }
        // Those at a time, inside the hours.
        ui.clip(x_, y_, right, bottom);
        const size_t before = spots_.size();
        for (const NotePlanBlock& b : plan_.blocks)
            if (b.from >= 0 && b.to > top_ && b.from < top_ + seen && !hidden(b.task)) place(b, 1);
        for (size_t i = before; i < spots_.size(); ++i) {  // (what is under the rows above the hours is not there to be clicked)
            Spot& s = spots_[i];
            const int end = std::min(s.y + s.h, bottom);
            s.y = std::max(s.y, y_), s.h = std::max(end - s.y, 0);
        }
        if (const int d = note_days_between(first_, today_); d >= 0 && d < static_cast<int>(days_)) {
            const int y = y_of(minute_now());
            ui.rect(x_ + d * day_w_, y, day_w_, 2 * px, error);
        }
        // The one being dragged, where it would go.
        if (drag_ && drag_->moved) {
            const Drag& g = *drag_;
            const NoteAt was = note_when(tasks_[g.task].task), at = g.longer ? was : g.at.value_or(was);
            const int d = note_days_between(first_, at.day);
            if (!at.day.empty() && d >= 0 && d < static_cast<int>(days_)) {
                if (at.minute >= 0) place({g.task, static_cast<u32>(d), at.minute, std::min(at.minute + static_cast<i32>(g.effort), kPlanDay), 0, 1}, 0.8f);
                else ui.clip(v.x, v.y, v.x + v.w, v.y + v.h), box(g.task, x_ + d * day_w_ + 2 * px, all_y_, day_w_ - 4 * px, row, false, -1, -1, 0.8f);
            }
        }
        // Those still to be given a day.
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
        rest_x_ = right + 3 * pad, rest_y_ = top + row + 2 * pad, rest_h_ = bottom - rest_y_;
        if (rest_w_) {
            if (rest_ || (drag_ && drag_->moved && drag_->at && drag_->at->day.empty())) ui.rect(rest_x_, top, rest_w_, row + pad, accent, static_cast<float>(3 * px), 0.16f);
            ui.text(rest_x_ + pad, top + pad / 2, row, "To plan", pt, rest_ ? fg : muted, true, rest_w_ - 2 * pad);
            ui.text_end(rest_x_ + rest_w_ - pad, top + pad / 2, row, std::to_string(plan_.rest.size()), pt, muted);
            rest_top_ = std::min(rest_top_, plan_.rest.size() > rest_rows ? plan_.rest.size() - rest_rows : 0);
            for (size_t i = rest_top_; i < plan_.rest.size() && i < rest_top_ + rest_rows; ++i) {
                const size_t task = plan_.rest[i];
                if (hidden(task)) continue;
                const int y = rest_y_ + static_cast<int>(i - rest_top_) * 2 * row;
                box(task, rest_x_, y, rest_w_, 2 * row - 3 * px, false, -1, -1, 1);
                const NoteTodo& t = tasks_[task];
                const NoteAt when = note_when(t.task);
                std::string under = notes_.folders().titled(t.path);
                if (t.task.effort) under += kDot + note_effort_text(t.task.effort);
                if (!when.day.empty()) under = (when.day == t.task.due ? "was due " : "was planned ") + note_day_text(when.day, today_) + kDot + under;
                const int dot = row * 6 / 10, tx = rest_x_ + 3 * px + 2 * pad + dot;
                ui.text(tx, y + row - 2 * px, row, under, pt * 0.9f, muted, false, rest_x_ + rest_w_ - tx - pad);
            }
        }
        ui.unclip();
    }
}

// (The tests: the grid as words, "2027-01-18 7 | Mon 14:00 to 15:30 >Read
// @Compilers | to plan: Write"; "at:DAY,HH:MM", "task:TEXT", "end:TEXT",
// "tick:TEXT" and "list": where that is painted, as a click has it.)
std::string NotePlanFeature::dump(const std::string& arg) {
    if (!doc_) return "no grid";
    const auto point = [&](double x, double y) { return std::to_string(static_cast<int>(x / static_cast<double>(frame_.density()))) + "," + std::to_string(static_cast<int>(y / static_cast<double>(frame_.density()))); };
    if (arg == "list") return rest_w_ ? point(rest_x_ + rest_w_ / 2, rest_y_ + rest_h_ * 0.9) : "not on show";
    if (arg.starts_with("at:")) {
        const int day = std::atoi(arg.c_str() + 3);
        const size_t comma = arg.find(',');
        const i32 minute = comma == std::string::npos ? -1 : note_at(std::string_view(arg).substr(comma + 1)).value_or(NoteAt{}).minute;
        if (!day_w_) return "not painted";
        return point(x_ + day_w_ * (day + 0.5), minute < 0 ? all_y_ + 3 : y_ + (minute - top_) * per_ + 1);
    }
    if (const size_t colon = arg.find(':'); colon != std::string::npos) {
        const std::string what = arg.substr(0, colon), name = arg.substr(colon + 1);
        for (const Spot& s : spots_)
            if (tasks_[s.task].task.text == name && s.tick == (what == "tick") && s.end == (what == "end")) return point(s.x + s.w * 0.7, s.y + (s.end ? s.h - 1 : std::min(s.h / 2, 6)));
        return "not on show";
    }
    std::string out = first_ + " " + std::to_string(days_) + " |";
    const auto name = [&](size_t i) { return std::string(i == sel_ ? ">" : "") + (tasks_[i].task.done ? "[x] " : "") + tasks_[i].task.text + " @" + notes_.folders().titled(tasks_[i].path); };
    for (const NotePlanBlock& b : plan_.blocks) out += " " + note_weekday(day_at(b.day)).substr(0, 3) + (b.from < 0 ? "" : " " + note_time_text(b.from, b.to)) + (b.lanes > 1 ? " " + std::to_string(b.lane + 1) + "/" + std::to_string(b.lanes) : "") + " " + name(b.task) + " |";
    out += " to plan:";
    for (const size_t i : plan_.rest) out += " " + name(i) + ";";
    return out;
}

}  // namespace blit
