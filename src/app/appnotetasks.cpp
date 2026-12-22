// The Notes window's Tasks tab (NotesFeature, appnotes.hpp): the notes'
// tasks from their index, under when they are due (notetasks.hpp), those of
// a note with changes not saved as its tab has them; one ticked there is
// ticked in its note.
#include <SDL3/SDL.h>

#include <algorithm>
#include <map>

#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"

namespace blit {

namespace {

// A task by what it says, wherever its line has moved to.
std::string task_key(const NoteTaskIn& t) { return t.path + "\n" + t.task.due + "\n" + t.task.text; }

// (No year where it is this one: "Dec 1", "Jan 20 2027".)
std::string day_text(const std::string& day, const std::string& today) {
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!note_date(day)) return {};
    const std::string year = day.substr(0, 4);
    return std::string(kMonths[(day[5] - '0') * 10 + day[6] - '0' - 1]) + " " + day.substr(day[8] == '0' ? 9 : 8) + (today.starts_with(year) ? "" : " " + year);
}

}  // namespace

u64 NotesFeature::tasks_gen() const { return tab_.gen; }

void NotesFeature::tasks_shown() {
    tab_.on = true;
    tab_.ticked.clear();
    tasks_read();
}

void NotesFeature::tasks_frame() {
    u64 changes = 0;
    for (const Doc* d : docs_.open_docs())
        if (d->title.empty() && note_file(d->ed.path) && d->ed.modified()) changes = (changes ^ d->id) * 0x100000001B3ull + d->ed.buf.generation() + 1;
    if (tab_.on && changes == tab_.changes && tab_.day == note_today()) return;
    tab_.on = true;
    tab_.changes = changes;
    tasks_read();
}

// The tasks asked of the index again, on a worker.
void NotesFeature::tasks_read() {
    tab_.day = note_today();
    if (!index()) return void(tab_.told = tab_.asked);
    std::map<std::string, std::string> open;  // (the notes with changes not saved: their text)
    const std::string in = full_path(index_->folder()) + "/";
    for (Doc* d : docs_.open_docs())
        if (const std::string at = full_path(d->ed.path); d->title.empty() && d->ed.modified() && note_file(at) && at.starts_with(in)) open[at.substr(in.size())] = d->ed.buf.text(0, d->ed.buf.size());
    auto ask = [this, n = ++tab_.asked, all = tab_.all, ticked = tab_.ticked, open = std::move(open), main = tasks_.main_queue().handle()](NotesDb* db) {
        std::vector<NoteTaskIn> tasks = db ? db->tasks(!all && ticked.empty()) : std::vector<NoteTaskIn>();
        std::erase_if(tasks, [&](const NoteTaskIn& t) { return open.contains(t.path); });
        for (const auto& [path, text] : open)
            for (NoteTask& t : note_read(text).tasks) tasks.push_back({path, std::move(t)});
        std::erase_if(tasks, [&](const NoteTaskIn& t) { return t.task.text.empty() || note_is_template(t.path) || (t.task.done && !all && !ticked.contains(task_key(t))); });
        note_tasks_sort(&tasks);
        main.post([this, n, tasks = std::move(tasks)]() mutable {
            if (tab_.asked != n) return;  // (asked again since)
            tab_.told = n;
            tab_.tasks = std::move(tasks);
            tasks_lines();
        });
    };
    // (Once what is being read now has been: a note just ticked, all of them the first time.)
    index_->read([this, n = tab_.asked, ask = std::move(ask), main = tasks_.main_queue().handle()] {
        main.post([this, n, ask] {
            if (index_ && tab_.asked == n) index_->ask(ask, NotesIndex::kTasks);
        });
    });
}

// The rows made again, the same task chosen as before (else the one now in its place).
void NotesFeature::tasks_lines() {
    TaskTab& t = tab_;
    const std::string was = t.chosen;
    t.lines = note_task_lines(t.tasks, t.day);
    for (size_t i = 0; i < t.lines.size(); ++i)
        if (!t.lines[i].heading && task_key(t.tasks[t.lines[i].task]) == was) {
            // (Two may say the same: the row it was on, if that is one.)
            if (t.sel >= t.lines.size() || t.lines[t.sel].heading || task_key(t.tasks[t.lines[t.sel].task]) != was) t.sel = i;
            break;
        }
    tasks_choose(static_cast<i64>(t.sel), 1);
}

// The row chosen: `to`, or the nearest task to it, that way first.
void NotesFeature::tasks_choose(i64 to, int way) {
    TaskTab& t = tab_;
    const i64 n = static_cast<i64>(t.lines.size());
    to = std::clamp<i64>(to, 0, std::max<i64>(n - 1, 0));
    i64 at = to;
    while (at >= 0 && at < n && t.lines[static_cast<size_t>(at)].heading) at += way;
    if (at < 0 || at >= n)
        for (at = to; at >= 0 && at < n && t.lines[static_cast<size_t>(at)].heading;) at -= way;
    t.sel = at >= 0 && at < n ? static_cast<size_t>(at) : 0;
    t.chosen = n ? task_key(t.tasks[t.lines[t.sel].task]) : std::string();
    ++t.gen;
    status_.redraw();
}

void NotesFeature::tasks_open(size_t row) {
    if (row >= tab_.lines.size() || tab_.lines[row].heading || !index_) return;
    const NoteTaskIn& t = tab_.tasks[tab_.lines[row].task];
    const std::string path = index_->folder() + "/" + t.path;
    const u32 line = t.task.line;
    panels_.panel_focus(false);
    docs_.open_at(path, line, 0);
}

// A task ticked, or its tick taken away, in its note: in its tab, if it has
// changes there that are not saved (to be saved with them), else in the
// file, which is read again here as any other is.
void NotesFeature::tasks_tick(size_t row) {
    if (row >= tab_.lines.size() || tab_.lines[row].heading || !index_) return;
    NoteTaskIn& t = tab_.tasks[tab_.lines[row].task];
    const std::string path = index_->folder() + "/" + t.path;
    Doc* const d = open_changed(path);
    std::string text, why;
    if (d) text = d->ed.buf.text(0, d->ed.buf.size());
    else if (!fs_read_whole(path, &text, &why, 64u << 20, {})) return status_.notify(t.path + " could not be read: " + why, 2);
    const std::optional<NoteTick> tick = note_task_tick(text, t.task);
    if (!tick) {
        status_.notify("That task has changed in " + t.path + ": the tasks are read again", 1);
        index_->saved(path);
        return tasks_read();
    }
    if (d) {
        d->ed.apply_remote(tick->at, 1, std::string_view(&tick->to, 1));
    } else {
        text[tick->at] = tick->to;
        if (why = write(path, text); !why.empty()) return status_.notify(why, 2);
    }
    t.task.done = !t.task.done;
    tab_.ticked.insert(task_key(t));
    tasks_lines();
    tasks_read();  // (an answer still on its way is of before: dropped)
}

void NotesFeature::tasks_draw(TextBox& box, Font& font, bool focused, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at) {
    TaskTab& t = tab_;
    const u32 cols = box.cols, rows = box.rows;
    const size_t open = static_cast<size_t>(std::ranges::count_if(t.tasks, [](const NoteTaskIn& i) { return !i.task.done; }));
    if (!t.lines.empty()) put(box, font, 1, 0, fit_text(std::to_string(open) + " open" + (t.all ? ", with those done" : ""), cols), ink::kMuted);
    t.first = 3;
    t.body = rows > t.first + 2 ? rows - t.first - 2 : 0;
    if (t.lines.empty()) {
        u32 y = t.first;
        const bool reading = t.told != t.asked || (index_ && index_->busy());
        for (const std::string& line : wrap_words(reading ? std::string("Reading\xE2\x80\xA6") : "No open tasks. In any note, a line \"- [ ] what to do\" is one, and due:" + note_today() + " in it says when.", cols))
            if (y + 1 < rows) put(box, font, y++, 0, line, ink::kMuted);
        return;
    }
    if (t.sel < t.top) t.top = t.sel;
    if (t.top == 1 && t.sel == 1) t.top = 0;  // (the first task: its heading with it)
    if (t.body && t.sel >= t.top + t.body) t.top = t.sel - t.body + 1;
    if (t.top + t.body > t.lines.size()) t.top = t.lines.size() > t.body ? t.lines.size() - t.body : 0;
    for (u32 r = 0; r < t.body && t.top + r < t.lines.size(); ++r) {
        const NoteTaskLine& l = t.lines[t.top + r];
        const u32 y = t.first + r;
        const bool late = l.due == NoteDue::kOverdue;
        if (l.heading) {
            const u32 c = put(box, font, y, 0, note_due_name(l.due), late && l.open ? ink::kError : ink::kHeading);
            if (c + 5 < cols) put(box, font, y, c + 1, std::to_string(l.open), ink::kMuted);
            continue;
        }
        const NoteTaskIn& i = t.tasks[l.task];
        put(box, font, y, 1, i.task.done ? "\xE2\x9C\x93" : "\xE2\x97\x8B", i.task.done ? ink::kAdded : late ? ink::kError : ink::kMuted);
        // (On the right, as much as leaves the task 12 columns: its note, and
        // the day where the heading does not say it.)
        constexpr u32 x = 4;
        const std::string note(note_title(i.path)), day = l.due == NoteDue::kToday ? std::string() : day_text(i.task.due, t.day);
        std::string right = note + (day.empty() || note.empty() ? "" : " \xC2\xB7 ") + day;
        if (cols < x + 12 + width_of(right) + 2) right = day.empty() ? note : day;
        if (cols < x + 12 + width_of(right) + 2) right.clear();
        const u32 rw = width_of(right), taken = x + rw + (rw ? 2 : 0);
        name_at(y, x, i.task.text, cols > taken ? cols - taken : 1, i.task.done ? ink::kMuted : ink::kText);
        if (rw) put(box, font, y, cols - rw, right, late && !i.task.done ? ink::kError : ink::kMuted);
        if (t.top + r == t.sel) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    const Hint keys[] = {{"Space", "tick"}, {"Enter", "open"}, {"d", t.all ? "hide done" : "done too"}};
    if (rows > 3) put_hints(box, font, rows - 1, 0, fit_hints(keys, cols, font));
}

bool NotesFeature::tasks_key(const SDL_KeyboardEvent& k) {
    if (k.mod & (kPrimaryMod | SDL_KMOD_CTRL | SDL_KMOD_ALT)) return false;
    const i64 at = static_cast<i64>(tab_.sel), page = std::max<i64>(tab_.body, 2) - 1;
    switch (k.key) {
        case SDLK_UP: tasks_choose(at - 1, -1); break;
        case SDLK_DOWN: tasks_choose(at + 1, 1); break;
        case SDLK_PAGEUP: tasks_choose(at - page, -1); break;
        case SDLK_PAGEDOWN: tasks_choose(at + page, 1); break;
        case SDLK_HOME: tasks_choose(0, 1); break;
        case SDLK_END: tasks_choose(static_cast<i64>(tab_.lines.size()), -1); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: tasks_open(tab_.sel); break;
        case SDLK_SPACE:
        case SDLK_X: tasks_tick(tab_.sel); break;
        case SDLK_D:
            tab_.all = !tab_.all;
            tab_.ticked.clear();
            tasks_read();
            break;
        default: return false;
    }
    return true;
}

// A click on a task's box ticks it, on the rest chooses it, twice opens it.
void NotesFeature::tasks_click(int row, int col, const SDL_MouseButtonEvent& b) {
    const i64 r = static_cast<i64>(row) - tab_.first;
    if (b.button != SDL_BUTTON_LEFT || r < 0 || r >= static_cast<i64>(tab_.body)) return;
    const size_t i = tab_.top + static_cast<size_t>(r);
    if (i >= tab_.lines.size() || tab_.lines[i].heading) return;
    tasks_choose(static_cast<i64>(i), 1);
    if (col < 3) tasks_tick(i);
    else if (b.clicks >= 2) tasks_open(i);
}

std::string NotesFeature::tasks_dump() const {
    std::string out;
    for (size_t i = 0; i < tab_.lines.size(); ++i) {
        const NoteTaskLine& l = tab_.lines[i];
        out += out.empty() ? "" : " | ";
        if (l.heading) {
            out += std::string(note_due_name(l.due)) + " " + std::to_string(l.open);
            continue;
        }
        const NoteTaskIn& t = tab_.tasks[l.task];
        out += std::string(i == tab_.sel ? ">" : "") + (t.task.done ? "[x] " : "[ ] ") + t.task.text + " @" + t.path + ":" + std::to_string(t.task.line + 1);
    }
    return out.empty() ? "no tasks" : out;
}

}  // namespace blit
