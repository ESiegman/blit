// The Notes window's Tasks tab (NotesFeature, appnotes.hpp): the notes'
// tasks from their index, under when they are due or by note (notetasks.hpp),
// those of a note with changes not saved as its tab has them; one ticked
// there is ticked in its note, or moved on to its next day.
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
#include "noteplan.hpp"
#include "noterepeat.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"

namespace blit {

namespace {

// A task by what it says, wherever its line has moved to.
std::string task_key(const std::string& path, const NoteTask& t) { return path + "\n" + t.due + "\n" + t.text; }
std::string task_key(const NoteTodo& t) { return task_key(t.path, t.task); }

// Every task the index has, those of the notes in `open` as their texts have them.
std::vector<NoteTaskIn> tasks_found(NotesDb* db, bool open_only, const std::map<std::string, std::string>& open) {
    std::vector<NoteTaskIn> found = db ? db->tasks(open_only) : std::vector<NoteTaskIn>();
    std::erase_if(found, [&](const NoteTaskIn& t) { return open.contains(t.path); });
    for (const auto& [path, text] : open)
        for (NoteTask& t : note_read(text).tasks) found.push_back({path, std::move(t)});
    std::erase_if(found, [&](const NoteTaskIn& t) { return t.task.text.empty() || note_is_template(t.path); });
    return found;
}

}  // namespace

u64 NotesFeature::tasks_gen() const { return tab_.gen; }

void NotesFeature::tasks_shown() {
    tab_.on = true;
    tab_.ticked.clear();
    tab_.moved.clear();
    tasks_read();
}

u64 NotesFeature::unsaved() const {
    u64 changes = 0;
    for (const Doc* d : docs_.open_docs())
        if (d->title.empty() && note_file(d->ed.path) && d->ed.modified()) changes = (changes ^ d->id) * 0x100000001B3ull + d->ed.buf.generation() + 1;
    return changes;
}

// The notes with changes not saved, by their paths from the notes folder: their text.
std::map<std::string, std::string> NotesFeature::texts_unsaved() const {
    std::map<std::string, std::string> open;
    const std::string in = full_path(index_->folder()) + "/";
    for (Doc* d : docs_.open_docs())
        if (const std::string at = full_path(d->ed.path); d->title.empty() && d->ed.modified() && note_file(at) && at.starts_with(in)) open[at.substr(in.size())] = d->ed.buf.text(0, d->ed.buf.size());
    return open;
}

bool NotesFeature::todos(std::function<void(std::vector<NoteTodo>)> then) {
    if (!index()) return false;
    index_->read([this, then = std::move(then), main = tasks_.main_queue().handle()] {
        main.post([this, then, main] {
            if (!index_) return then({});
            index_->look_up([then, main, open = texts_unsaved(), day = note_today()](NotesDb* db) {
                std::vector<NoteTodo> all = note_todos(tasks_found(db, false, open), day);
                std::erase_if(all, [](const NoteTodo& t) { return note_is_archived(t.path); });
                main.post([then, all = std::move(all)]() mutable { then(std::move(all)); });
            });
        });
    });
    return true;
}

void NotesFeature::tasks_frame() {
    const u64 changes = unsaved();
    if (tab_.on && changes == tab_.changes && tab_.day == note_today()) return;
    tab_.on = true;
    tab_.changes = changes;
    tasks_read();
}

// The tasks asked of the index again, on a worker.
void NotesFeature::tasks_read() {
    tab_.day = note_today();
    if (!index()) return void(tab_.told = tab_.asked);
    auto ask = [this, n = ++tab_.asked, all = tab_.all, by = tab_.by, day = tab_.day, ticked = tab_.ticked, moved = tab_.moved, open = texts_unsaved(), main = tasks_.main_queue().handle()](NotesDb* db) {
        std::vector<NoteTodo> tasks = note_todos(tasks_found(db, !all && ticked.empty(), open), day);
        // (One that was moved on by a tick here stays where it was, ticked.)
        for (const auto& [key, m] : moved)
            if (const auto it = std::ranges::find_if(tasks, [&](const NoteTodo& t) { return task_key(t) == m.now_key; }); it != tasks.end()) *it = moved_row(m, it->path, it->task.line);
        std::erase_if(tasks, [&](const NoteTodo& t) { return !all && ((t.task.done && !ticked.contains(task_key(t))) || note_is_archived(t.path)); });
        note_todos_sort(&tasks, by);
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
            if (index_ && tab_.asked == n) index_->look_up(ask);
        });
    });
}

// The rows made again, the same task chosen as before (else the one now in its place).
void NotesFeature::tasks_lines() {
    TaskTab& t = tab_;
    const std::string was = t.chosen;
    t.lines = note_task_lines(t.tasks, t.day, t.by, t.waiting);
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
    const NoteTodo& t = tab_.tasks[tab_.lines[row].task];
    const std::string path = index_->folder() + "/" + t.path;
    const u32 line = t.task.line;
    panels_.panel_focus(false);
    docs_.open_at(path, line, 0);
}

// A task ticked, or its tick taken away, in its note: in its tab, if it has
// changes there that are not saved (to be saved with them), else in the
// file, which is read again here as any other is. One that repeats is moved
// on to its next day, and stays here as it was, ticked, to be put back by
// the same key.
void NotesFeature::tasks_tick(size_t row) {
    if (row >= tab_.lines.size() || tab_.lines[row].heading || !index_) return;
    NoteTodo& t = tab_.tasks[tab_.lines[row].task];
    const std::string path = index_->folder() + "/" + t.path, key = task_key(t);
    Doc* const d = open_changed(path);
    std::string text, why;
    if (d) text = d->ed.buf.text(0, d->ed.buf.size());
    else if (!fs_read_whole(path, &text, &why, 64u << 20, {})) return status_.notify(t.path + " could not be read: " + why, 2);
    const std::string today = note_today();
    const auto moved = tab_.moved.find(key);
    const bool back = moved != tab_.moved.end();
    const std::optional<NoteTick> tick = back ? note_task_back(text, moved->second.now, moved->second.tick) : note_task_tick(text, t.task, today);
    if (!tick) {
        status_.notify("That task has changed in " + t.path + ": the tasks are read again", 1);
        tab_.moved.erase(key);
        index_->saved(path);
        return tasks_read();
    }
    if (d) d->ed.apply_remote(tick->from, tick->to - tick->from, tick->put);
    text.replace(tick->from, tick->to - tick->from, tick->put);
    if (!d)
        if (why = write(path, text); !why.empty()) return status_.notify(why, 2);
    if (back) {
        t = {t.path, moved->second.was, NoteTodo::kReady, {}, {}};
        tab_.moved.erase(moved);
    } else if (std::optional<NoteTask> now = tick->again.empty() ? std::nullopt : note_task_on(text, tick->line)) {
        TaskMoved m{std::move(*now), t.task, *tick, {}};
        m.now_key = task_key(t.path, m.now);
        t = moved_row(m, t.path, t.task.line);
        status_.notify(ticked_text(*tick, today));
        tab_.moved.insert_or_assign(key, std::move(m));
    } else {
        t.task.done = !t.task.done;
    }
    tab_.ticked.insert(key);
    tasks_lines();
    tasks_read();  // (an answer still on its way is of before: dropped)
}

// Its task moved to another note, or to the archive (as its note has it now,
// if it was moved on by a tick here).
void NotesFeature::refile(size_t row, bool archive) {
    if (row >= tab_.lines.size() || tab_.lines[row].heading || !on_refile) return;
    const NoteTodo& t = tab_.tasks[tab_.lines[row].task];
    const auto moved = tab_.moved.find(task_key(t));
    on_refile(t.path, moved == tab_.moved.end() ? t.task : moved->second.now, archive);
}

NoteTodo NotesFeature::moved_row(const TaskMoved& m, const std::string& path, u32 line) {
    NoteTodo t{path, m.was, NoteTodo::kReady, {}, m.tick.again};
    t.task.done = true;
    t.task.line = line;
    t.task.streak = m.tick.streak;
    return t;
}

// "Done: again on Jan 21, 12 in a row"
std::string NotesFeature::ticked_text(const NoteTick& tick, const std::string& today) {
    return "Done: again on " + note_day_text(tick.again, today) + (tick.streak > 0 ? ", " + std::to_string(tick.streak) + " in a row" : "");
}

void NotesFeature::tick_here() {
    const std::optional<NoteTask> t = note_task_on(docs_.front_text(), static_cast<u32>(docs_.front_cursor_line()));
    Doc* const d = docs_.front_doc();
    if (!t || !d || (!note_file(docs_.front_path()) && docs_.front_language() != "markdown")) return status_.notify("There is no task on this line: \"- [ ] what to do\" is one", 1);
    const std::string today = note_today();
    const std::optional<NoteTick> tick = note_task_tick(docs_.front_text(), *t, today);
    if (!tick) return;
    // (The cursor where it was, or at the end of a line now shorter.)
    const u64 at = d->ed.cursor(), end = tick->from + tick->put.size();
    const bool after = at >= tick->to;
    if (!docs_.front_changes({{tick->from, tick->to, tick->put}}, {after ? at - tick->to + end : std::min<u64>(at, end)})) return;
    if (!tick->again.empty()) status_.notify(ticked_text(*tick, today));
}

void NotesFeature::tasks_draw(TextBox& box, Font& font, bool focused, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at) {
    TaskTab& t = tab_;
    const u32 cols = box.cols, rows = box.rows;
    if (!t.lines.empty() || std::ranges::any_of(t.tasks, [](const NoteTodo& i) { return i.wait == NoteTodo::kWaits; })) put(box, font, 1, 0, fit_text(tasks_sum(), cols), ink::kMuted);
    t.first = 3;
    // (Above the keys: what the task chosen waits for and how it repeats, in up to three lines.)
    constexpr size_t kSaid = 3;
    const NoteTodo* const chosen = t.sel < t.lines.size() && !t.lines[t.sel].heading ? &t.tasks[t.lines[t.sel].task] : nullptr;
    const bool wrong_chosen = chosen && chosen->wait != NoteTodo::kWaits && !chosen->why.empty();
    std::vector<std::string> said;
    if (const std::string all = chosen ? task_said(*chosen) : std::string(); !all.empty() && rows >= t.first + 8) said = wrap_words(all, cols);
    if (said.size() > kSaid) {
        for (size_t k = kSaid; k < said.size(); ++k) said[kSaid - 1] += " " + said[k];
        said.resize(kSaid);
    }
    const u32 under = 1 + std::max(static_cast<u32>(said.size()), 1u);
    t.body = rows > t.first + under ? rows - t.first - under : 0;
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
        if (l.heading) {
            const std::string effort = l.effort ? note_effort_text(l.effort) : std::string(), open = std::to_string(l.open);
            // (How many stays, however long the note's name; then the effort, on the right.)
            const u32 c = put(box, font, y, 0, fit_text(l.name, cols > open.size() + 2 ? cols - static_cast<u32>(open.size()) - 1 : cols), l.wrong || (l.late && l.open) ? ink::kError : ink::kHeading);
            const u32 e = c + 1 + static_cast<u32>(open.size());
            if (e <= cols) put(box, font, y, c + 1, open, ink::kMuted);
            if (const u32 w = width_of(effort); w && e + 2 + w <= cols) put(box, font, y, cols - w, effort, ink::kMuted);
            continue;
        }
        const NoteTodo& i = t.tasks[l.task];
        const bool late = l.late, done = i.task.done, waits = i.wait == NoteTodo::kWaits, wrong = i.wait == NoteTodo::kLoop || (!waits && !i.why.empty());
        put(box, font, y, 1, done ? "\xE2\x9C\x93" : "\xE2\x97\x8B", done ? ink::kAdded : late || wrong ? ink::kError : ink::kMuted);
        // (On the right, as much as leaves the task 12 columns: its note, its
        // effort, and the day where the heading does not say it, or how often
        // in a row a habit was done; left out in that order, the note
        // already where the task would not be whole, or have 24.)
        constexpr u32 x = 4;
        // (The day one comes back: its year only if that is far off.)
        const bool headed = t.by == NoteGroup::kDay ? !late && !waits : i.task.due == t.day;
        const u32 streak = note_streak(i.task, done ? std::string_view() : t.day);
        std::string parts[] = {t.by == NoteGroup::kNote && i.wait != NoteTodo::kLoop ? std::string() : std::string(note_title(i.path)), i.task.effort ? note_effort_text(i.task.effort) : std::string(),
                               !i.again.empty() ? "again " + note_day_text(i.again, i.again < note_day_plus(t.day, 300) ? i.again : t.day) : headed ? std::string() : note_day_text(i.task.due, t.day), streak ? std::to_string(streak) + " in a row" : std::string()};
        std::string right;
        const u32 whole = std::clamp(width_of(i.task.text), 12u, 24u);
        for (std::string& drop : parts) {
            right.clear();
            for (const std::string& p : parts)
                if (!p.empty()) right += (right.empty() ? "" : " \xC2\xB7 ") + p;
            if (cols >= x + (&drop == parts ? whole : 12) + width_of(right) + 2) break;
            drop.clear();
            right.clear();
        }
        const u32 rw = width_of(right), taken = x + rw + (rw ? 2 : 0);
        name_at(y, x, i.task.text, cols > taken ? cols - taken : 1, done || waits ? ink::kMuted : ink::kText);
        if (rw) put(box, font, y, cols - rw, right, late && !done ? ink::kError : ink::kMuted);
        if (t.top + r == t.sel) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    for (size_t k = 0; k < said.size(); ++k) put(box, font, rows - 1 - static_cast<u32>(said.size() - k), 0, k + 1 == kSaid ? fit_text(said[k], cols) : said[k], wrong_chosen ? ink::kError : ink::kMuted);
    const Hint keys[] = {{"Space", "tick"}, {"Enter", "open"}, {"h", t.by == NoteGroup::kDue ? "by day" : t.by == NoteGroup::kDay ? "by note" : "by due date"}, {"w", t.waiting ? "hide waiting" : "waiting too"}, {"d", t.all ? "hide done" : "done too"}, {"m", "move"}, {"a", "archive"}};
    if (rows > 3) put_hints(box, font, rows - 1, 0, fit_hints(keys, cols, font));
}

// "5 open, 2 waiting, 3h 30m": the tasks listed, and those that are not yet.
std::string NotesFeature::tasks_sum() const {
    u32 open = 0, waiting = 0, effort = 0;
    for (const NoteTodo& i : tab_.tasks)
        if (i.task.done) continue;
        else if (i.wait == NoteTodo::kWaits) ++waiting;
        else ++open, effort += i.task.effort;
    return std::to_string(open) + " open" + (waiting ? ", " + std::to_string(waiting) + " waiting" : "") + (effort ? ", " + note_effort_text(effort) : "") + (tab_.all ? ", with those done" : "");
}

// What a task's row has no room for: what it waits for, how it repeats.
std::string NotesFeature::task_said(const NoteTodo& t) {
    const std::optional<NoteRepeat> rule = note_repeat(t.task.repeat);
    std::string out = t.why;
    if (rule) out += (out.empty() ? "Repeats " : ". Repeats ") + note_repeat_text(*rule);
    if (const std::string at = t.task.at.empty() ? std::string() : note_when_text(t.task, note_today()); !at.empty()) out += (out.empty() ? "Planned for " : ". Planned for ") + at;
    return out;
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
            tab_.moved.clear();
            tasks_read();
            break;
        case SDLK_H:
            tab_.by = tab_.by == NoteGroup::kDue ? NoteGroup::kDay : tab_.by == NoteGroup::kDay ? NoteGroup::kNote : NoteGroup::kDue;
            note_todos_sort(&tab_.tasks, tab_.by);
            tasks_lines();
            tasks_read();  // (one asked before is in the order of before)
            break;
        case SDLK_M: refile(tab_.sel, false); break;
        case SDLK_A: refile(tab_.sel, true); break;
        case SDLK_W:
            tab_.waiting = !tab_.waiting;
            tasks_lines();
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
            out += l.name + " " + std::to_string(l.open) + (l.effort ? " " + note_effort_text(l.effort) : "");
            continue;
        }
        const NoteTodo& t = tab_.tasks[l.task];
        out += std::string(i == tab_.sel ? ">" : "") + (t.task.done ? "[x] " : "[ ] ") + t.task.text + " @" + t.path + ":" + std::to_string(t.task.line + 1) + (t.again.empty() ? "" : " again " + t.again);
    }
    if (tab_.sel < tab_.lines.size() && !tab_.lines[tab_.sel].heading)
        if (const std::string said = task_said(tab_.tasks[tab_.lines[tab_.sel].task]); !said.empty()) out += " | (" + said + ")";
    return out.empty() ? "no tasks" : out;
}

}  // namespace blit
