#include "kanban.hpp"

#include <algorithm>
#include <cctype>
#include <tuple>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kAlways[] = {"todo", "doing", "review", "done"};

std::string_view line_of(std::string_view text, u32 line) {
    size_t at = 0;
    for (; line && at < text.size(); --line) at = std::min(text.find('\n', at), text.size() - 1) + 1;
    return line ? std::string_view() : text.substr(at, std::min(text.find('\n', at), text.size()) - at);
}

void about(std::vector<int>* named, const std::vector<int>& more) {
    for (const int n : more)
        if (std::ranges::find(*named, n) == named->end()) named->push_back(n);
}

// The record a link names by its file: [[0007-use-dma]], docs/adr/0007-use-dma.md.
std::vector<int> record_linked(std::string_view target) {
    const std::string_view name = target.substr(target.find_last_of('/') + 1);
    const size_t digits = std::min(name.find_first_not_of("0123456789"), name.size());
    if (digits < 3 || digits > 5 || digits == name.size() || name[digits] != '-') return {};
    return {decision_number(name.ends_with(".md") ? std::string(name) : std::string(name) + ".md")};
}

// What a task's box and its state: say, as a column's word.
std::string task_state(const NoteTask& t) { return t.done ? kKanbanDone : t.state.empty() ? kKanbanTodo : str_lower(t.state); }

const NoteTask* same_task(const Note& note, const KanbanCard& card) {
    const NoteTask& was = card.todo.task;
    const NoteTask* best = nullptr;
    const auto away = [&](const NoteTask& t) { return t.line > card.line ? t.line - card.line : card.line - t.line; };
    for (const NoteTask& t : note.tasks)
        if (t.done == was.done && t.text == was.text && t.due == was.due && t.state == was.state && (!best || away(t) < away(*best))) best = &t;
    return best;
}

std::optional<TodoItem> same_comment(std::string_view text, const KanbanCard& card) {
    std::optional<TodoItem> best;
    const auto away = [&](const TodoItem& t) { return t.line > card.line + 1 ? t.line - card.line - 1 : card.line + 1 - t.line; };
    for (TodoItem& t : todo_in({}, text))
        if (t.kind == card.comment.kind && t.who == card.comment.who && t.text == card.comment.text && t.state == card.comment.state && (!best || away(t) < away(*best))) best = std::move(t);
    return best;
}

// Where a word goes at the end of a task's line: before the name of the
// block it is ("^a1b2"), which has to stay last.
size_t words_end(std::string_view line) {
    const std::string_view all = str_trim_right(line);
    const size_t last = all.find_last_of(" \t");
    return last != std::string_view::npos && all.size() > last + 2 && all[last + 1] == '^' ? str_trim_right(all.substr(0, last)).size() : all.size();
}

// What of a line is another now, as few bytes of it as say so (whole characters).
KanbanMove changed(u32 line, std::string_view was, std::string_view now) {
    size_t a = 0, b = 0;
    while (a < was.size() && a < now.size() && was[a] == now[a]) ++a;
    while (b < was.size() - a && b < now.size() - a && was[was.size() - 1 - b] == now[now.size() - 1 - b]) ++b;
    const auto inside = [](std::string_view s, size_t at) { return at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80; };
    while (a && (inside(was, a) || inside(now, a))) --a;
    while (b && (inside(was, was.size() - b) || inside(now, now.size() - b))) --b;
    KanbanMove m;
    m.line = line, m.from = static_cast<u32>(a), m.to = static_cast<u32>(was.size() - b), m.put = now.substr(a, now.size() - b - a);
    return m;
}

}  // namespace

std::string kanban_name(std::string_view state) {
    if (state == kKanbanTodo) return "To do";
    std::string out(state);
    std::ranges::replace(out, '-', ' ');
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

std::string kanban_state(std::string_view typed) {
    std::string out;
    for (const char c : str_lower(str_trim(typed)))
        if (std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    while (out.ends_with('-')) out.pop_back();
    return out == "to-do" ? kKanbanTodo : out;
}

const KanbanDecision* Kanban::decision(int number) const {
    const auto it = std::ranges::find_if(decisions, [&](const KanbanDecision& d) { return d.is.number == number; });
    return it == decisions.end() ? nullptr : &*it;
}

KanbanCard kanban_comment(const std::string& root, TodoItem item) {
    KanbanCard c;
    c.path = root + "/" + item.path;
    c.shown = item.path;
    c.text = item.text;
    c.state = item.state.empty() ? kKanbanTodo : str_lower(item.state);
    c.line = item.line - 1;
    c.named = decisions_named(item.text);
    about(&c.named, decisions_named(item.who));
    c.comment = std::move(item);
    return c;
}

std::string kanban_files_command(bool git) {
    const std::string task = "'^[[:space:]>]*([-*+]|[0-9]+[.)])[[:space:]]+\\[[^]]\\][[:space:]]'";
    if (git) return "git -c core.quotepath=off grep --untracked -l -I -E " + task + " -- '*.md' ':!.github' 2>/dev/null";
    return "grep -rlIE " + task + " --include='*.md' --exclude-dir=.git --exclude-dir=.github --exclude-dir=node_modules --exclude-dir=build --exclude-dir='build-*' --exclude-dir=.venv --exclude-dir=venv . 2>/dev/null | sed 's|^\\./||'";
}

bool kanban_about(std::string_view note_path, const Note& note, std::string_view project) {
    const auto part = [&](std::string_view path) {
        for (const std::string_view p : str_split(path, '/'))
            for (const std::string_view q : str_split(p, ':'))  // (Papers:blit/ideas.md, of several folders of notes)
                if (q == project) return true;
        return false;
    };
    std::string path = str_lower(note_path);
    if (path.ends_with(".md")) path.resize(path.size() - 3);
    const auto in_task = [&](const NoteTag& t) { return !t.front && std::ranges::find(note.tasks, t.line, &NoteTask::line) != note.tasks.end(); };
    return !project.empty() && (part(path) || std::ranges::any_of(note.tags, [&](const NoteTag& t) { return !in_task(t) && part(str_lower(t.name)); }));
}

std::vector<KanbanCard> kanban_tasks(const std::vector<KanbanText>& texts, std::string_view today, u32* others) {
    std::vector<NoteTaskIn> tasks;
    std::vector<KanbanCard> cards;
    for (const KanbanText& t : texts) {
        const Note note = note_read(t.text);
        const std::string project = str_lower(t.about);
        const bool all = project.empty() || kanban_about(t.shown, note, project);
        const int record = decision_number(t.path);
        size_t next = 0;
        std::vector<std::pair<u32, std::string>> over;  // (the headings a task is under: how deep, what each says)
        for (const NoteTask& task : note.tasks) {
            for (; next < note.headings.size() && note.headings[next].line < task.line; ++next) {
                const NoteHeading& h = note.headings[next];
                while (!over.empty() && over.back().first >= h.level) over.pop_back();
                over.emplace_back(h.level, h.text);
            }
            KanbanCard c;
            const std::string_view line = line_of(t.text, task.line);
            // (Another note's task that has a link into the project, or its tag, is about it too.)
            const bool here = all || (!t.root.empty() && line.find(t.root + "/") != std::string_view::npos) || std::ranges::any_of(note.tags, [&](const NoteTag& g) {
                                  const std::string name = str_lower(g.name);
                                  return !g.front && g.line == task.line && (name == project || name.starts_with(project + "/"));
                              });
            if (!here && others && !task.done && !task.text.empty()) ++*others;
            c.task = true;
            c.path = t.path, c.shown = t.shown, c.text = task.text, c.line = task.line;
            c.state = here && !task.text.empty() ? task_state(task) : std::string();  // ("": not to be shown, but another may need it)
            c.named = decisions_named(line);
            for (const auto& [_, says] : over) about(&c.named, decisions_named(says));
            for (const NoteLink& l : note.links) {
                if (l.line != task.line) continue;
                if (!l.outside()) about(&c.named, record_linked(l.target));
                const std::string_view whole = std::string_view(t.text).substr(l.from, l.to - l.from);
                if (const size_t at = c.text.find(whole); at != std::string::npos && !whole.empty()) c.text.replace(at, whole.size(), l.text.empty() ? l.target : l.text);
            }
            if (record >= 0) about(&c.named, {record});
            cards.push_back(std::move(c));
            tasks.push_back({t.path, task});
        }
    }
    std::vector<NoteTodo> todos = note_todos(std::move(tasks), today);
    for (size_t i = 0; i < cards.size() && i < todos.size(); ++i) cards[i].todo = std::move(todos[i]);
    std::erase_if(cards, [](const KanbanCard& c) { return c.state.empty(); });
    return cards;
}

void kanban_lay(Kanban* board, std::string_view filter) {
    const std::string small = str_lower(filter);
    std::vector<std::string_view> words = str_split(small, ' ');
    std::erase(words, std::string_view());
    board->columns.clear();
    std::vector<std::string> own;
    for (const KanbanCard& c : board->cards)
        if (std::ranges::find(kAlways, c.state) == std::end(kAlways) && std::ranges::find(own, c.state) == own.end()) own.push_back(c.state);
    std::ranges::sort(own);
    for (const std::string_view s : kAlways) {
        if (s == kKanbanDone)  // (those of its own before what is done)
            for (const std::string& o : own) board->columns.push_back({o, {}});
        board->columns.push_back({std::string(s), {}});
    }
    for (KanbanDecision& d : board->decisions) d.open = 0;
    std::ranges::sort(board->decisions, {}, [](const KanbanDecision& d) { return d.is.number; });
    for (size_t i = 0; i < board->cards.size(); ++i) {
        const KanbanCard& c = board->cards[i];
        for (KanbanDecision& d : board->decisions) d.open += c.state != kKanbanDone && std::ranges::find(c.named, d.is.number) != c.named.end();
        std::string all = str_lower(c.text + "\n" + c.shown + "\n" + c.comment.kind + "\n" + c.comment.who + "\n" + c.todo.task.due);
        for (const int n : c.named) all += "\nadr-" + std::to_string(n) + "\n";
        if (!std::ranges::all_of(words, [&](std::string_view w) {
                // (A decision whole: adr-1 is not adr-12.)
                if (decision_named(w, 0) >= 0) return std::ranges::find(c.named, decision_named(w, 0)) != c.named.end();
                return all.find(w) != std::string::npos;
            }))
            continue;
        std::ranges::find(board->columns, c.state, &KanbanColumn::state)->cards.push_back(i);
    }
    for (KanbanColumn& col : board->columns)
        std::ranges::stable_sort(col.cards, [&](size_t x, size_t y) {
            const auto key = [&](const KanbanCard& c) {
                const bool broken = c.comment.kind == "FIXME" || c.comment.kind == "BUG";
                return std::tuple(c.todo.task.due.empty(), std::string_view(c.todo.task.due), !broken, std::string_view(c.path), c.line);
            };
            return key(board->cards[x]) < key(board->cards[y]);
        });
}

i64 kanban_find(std::string_view text, const KanbanCard& card) {
    if (card.task) {
        const Note note = note_read(text);
        const NoteTask* const t = same_task(note, card);
        return t ? i64{t->line} : -1;
    }
    const std::optional<TodoItem> t = same_comment(text, card);
    return t ? i64{t->line} - 1 : -1;
}

std::optional<KanbanMove> kanban_move(std::string_view text, const KanbanCard& card, std::string_view state, std::string_view today) {
    const std::string word = state == kKanbanTodo ? std::string() : " state:" + std::string(state);
    if (!card.task) {
        const std::optional<TodoItem> t = same_comment(text, card);
        if (!t) return std::nullopt;
        const std::string_view line = line_of(text, t->line - 1);
        std::string now(line);
        // (A comment that ends on its line keeps a space before its end: "/* TODO state:doing */".)
        const std::string_view after = line.substr(t->state_to);
        now.replace(t->state_from, t->state_to - t->state_from, word + (!word.empty() && !after.empty() && after[0] != ' ' && after[0] != '\t' && after[0] != '\r' ? " " : ""));
        return changed(t->line - 1, line, now);
    }
    const Note note = note_read(text);
    const NoteTask* const t = same_task(note, card);
    if (!t) return std::nullopt;
    const std::string_view was = line_of(text, t->line);
    const size_t start = static_cast<size_t>(was.data() - text.data());
    std::string now(was);
    // Its own state: first, from the end of the line's words back, as the box is before them.
    const auto own = std::ranges::find(t->words, NoteTaskWord::kState, &NoteTaskWord::kind);
    const bool done = state == kKanbanDone;
    const std::string put = done ? std::string() : word;
    if (own != t->words.end()) {
        size_t from = own->from - start;
        while (from && (now[from - 1] == ' ' || now[from - 1] == '\t')) --from;
        now.replace(from, own->to - start - from, put);
    } else {
        now.insert(words_end(now), put);
    }
    std::optional<NoteTick> tick;
    if (done != t->done) {
        // (Ticked on its line alone, which says all of it once its state is out.)
        const std::string whole = std::string(text.substr(0, start)) + now + std::string(text.substr(start + was.size()));
        const std::optional<NoteTask> here = note_task_on(whole, t->line);
        if (here) tick = note_task_tick(whole, *here, today);
        if (!tick || tick->line != t->line) return std::nullopt;
        now.replace(tick->from - start, tick->to - tick->from, tick->put);
    }
    KanbanMove m = changed(t->line, was, now);
    if (tick) m.again = tick->again, m.streak = tick->streak;
    return m;
}

}  // namespace blit
