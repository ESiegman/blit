// Notes in the app (appnotes.hpp): the notes folder's index, started when
// it is first asked for, "Find in notes…", and what makes and writes notes
// (what they say: notefiles.hpp), in the Notes window or handed to it.
#include "appnotes.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "codenotes.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "instance.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notelinks.hpp"
#include "notemd.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kMostFound = 200;  // notes, for one question
constexpr size_t kLongName = 40;    // a longer one does not move the others' lines over

size_t letters(const std::string& s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

}  // namespace

NotesFeature::NotesFeature(BufferAccess& docs, Status& status, Workspace& workspace, TaskRunner& tasks, PanelHost& panels)
    : docs_(docs), status_(status), workspace_(workspace), tasks_(tasks), panels_(panels) {}
NotesFeature::~NotesFeature() = default;

std::string NotesFeature::folder() const {
    if (const std::string& own = workspace_.notes_window(); !own.empty()) return own;
    std::string f = from_tilde(workspace_.config().notes_folder);
    while (f.size() > 1 && f.ends_with('/')) f.pop_back();
    return f;
}

const char* NotesFeature::wrong_folder(const std::string& at) const {
    return is_remote(at) ? " is on another machine: notes are read from this one" : !at.starts_with('/') ? " should be a whole path (or start with ~/)" : nullptr;
}

std::string NotesFeature::made_folder(std::string* why) const {
    const std::string at = folder(), named = workspace_.config().notes_folder;
    const char* wrong = wrong_folder(at);
    if (at.empty() || wrong) return *why = at.empty() ? "No notes folder: notes.folder in Settings names it" : "notes.folder: " + named + wrong, std::string();
    const int kind = fs_kind(at);
    if (kind == 2) return at;
    if (kind != 0) return *why = "notes.folder: " + named + " is not a folder", std::string();
    // (Its last part made, not a whole path of folders: a drive that is not
    // mounted, or a name mistyped, is said instead.)
    if (fs_kind(at.substr(0, std::max<size_t>(at.find_last_of('/'), 1))) != 2) return *why = "There is no notes folder " + named + ", nor the folder it would be in: notes.folder in Settings names it", std::string();
    if (std::string err; !fs_mkdirs(at, &err)) return *why = "The notes folder " + named + " could not be made: " + err, std::string();
    return at;
}

std::string NotesFeature::pictures_folder(const std::string& path, bool* wiki) const {
    const std::string place = inside(path);
    *wiki = !place.empty();
    return *wiki ? folders().all()[folders().of(place)].path + "/" + kNoteAttachments : parent_of(path);
}

NotesIndex* NotesFeature::index() {
    const std::string at = folder(), named = workspace_.config().notes_folder;
    const char* wrong = wrong_folder(at);
    if (at.empty() || wrong) {
        index_.reset();
        status_.notify(at.empty() ? "No notes folder: notes.folder in Settings names it" : "notes.folder: " + named + wrong, 1);
        return nullptr;
    }
    if (fs_kind(at) != 2) {
        index_.reset();
        status_.notify("There is no notes folder " + named + " yet: a first note makes it (New note\xE2\x80\xA6), or name another with notes.folder in Settings", 1);
        return nullptr;
    }
    return index_there();
}

NotesIndex* NotesFeature::index_there() {
    const std::string at = folder();
    if (at.empty() || wrong_folder(at) || fs_kind(at) != 2) {
        index_.reset();
        return nullptr;
    }
    if (!index_ || index_->folders().path() != at) {
        index_.reset();
        waiting_ = 0;
        // (What it says comes from its threads: to the main one, which
        // looks whether it is still the index asked.)
        index_ = std::make_unique<NotesIndex>(folders(), cache_dir(), [this, main = tasks_.main_queue().handle()] {
            ++news_;
            main.post([this] {
                --news_;
                changed();
            });
        });
    }
    return index_.get();
}

void NotesFeature::saved(const std::string& path) {
    if (index_ && note_file(path)) index_->saved(full_path(path));
}

void NotesFeature::look() {
    if (index_) index_->look();
}

void NotesFeature::find() {
    if (!index()) return;
    const auto box = std::make_shared<Box>();
    status_.find_live_rows(
        "Find in notes",
        [this, box](const std::string& typed) {
            box->typed = typed;
            ask(box);
        },
        [this, box](int i) {
            if (i < 0 || static_cast<size_t>(i) >= box->hits.size() || !index_) return;
            const NoteHit& h = box->hits[static_cast<size_t>(i)];
            docs_.open_at(index_->folders().whole(h.path), h.line, h.col);
        });
    box_ = box;
    status_.find_ask_footer(index_->status());
}

void NotesFeature::ask(const std::shared_ptr<Box>& box) {
    if (!index_) return;
    box->asked = ++asked_;
    waiting_ = 0;  // (a newer question takes its place)
    index_->ask([this, asked = asked_, typed = box->typed, folders = index_->folders(), weak = std::weak_ptr<Box>(box), main = tasks_.main_queue().handle()](NotesAll* db) {
        std::vector<NoteHit> hits;
        if (db) db->find(notes_query(typed), kMostFound, &hits);
        main.post([this, asked, weak, folders, hits = std::move(hits)]() mutable {
            const std::shared_ptr<Box> b = weak.lock();  // (the box may be shut by now)
            if (!b || b->asked != asked) return;
            std::vector<std::string> rows;
            for (const NoteHit& h : hits) rows.push_back(folders.shown(h.path) + (h.text.empty() ? "" : ":" + std::to_string(h.line + 1)));
            size_t wide = 0;  // (the lines under each other, past all the names but very long ones)
            for (const std::string& r : rows)
                if (const size_t n = letters(r); n <= kLongName) wide = std::max(wide, n);
            for (size_t k = 0; k < rows.size(); ++k)
                if (const size_t n = letters(rows[k]); !hits[k].text.empty()) rows[k] += std::string((n < wide ? wide - n : 0) + 3, ' ') + hits[k].text;
            b->hits = std::move(hits);
            // (The same as they were, a note having changed elsewhere: the row chosen stays so.)
            const bool first = b->told == 0;
            b->told = asked;
            if (!first && rows == b->rows) return;
            b->rows = rows;
            status_.find_set_items(std::move(rows));
        });
    });
}

// ---------------------------------------------------------------- the Notes window

bool NotesFeature::other_windows() const { return workspace_.windowed() || std::getenv("BLIT_INSTANCE_SOCKET"); }

void NotesFeature::open(const std::string& path, u64 line, u64 col) {
    if (!workspace_.notes_window().empty()) {
        if (!path.empty()) docs_.open_place(path, line, col);
        return;
    }
    std::string why;
    const std::string at = made_folder(&why);
    if (at.empty()) return status_.notify(why, 1);
    InstanceAsk ask;
    if (!path.empty()) ask.files.push_back({path, line, col});
    // (Off the main thread: a Mac may take a moment to bring it forward.)
    tasks_.job([this, ask, at, asks = other_windows(), starts = workspace_.windowed()](std::stop_token) -> std::function<void()> {
        if (asks && instance_hand_over(ask, instance_front, instance_socket(at)) >= 0) return [] {};
        const std::string file = ask.files.empty() ? std::string() : ask.files[0].path + (ask.files[0].line ? ":" + std::to_string(ask.files[0].line) + (ask.files[0].col ? ":" + std::to_string(ask.files[0].col) : "") : "");
        if (!starts) return [at, file] { std::fprintf(stderr, "blit: opens the Notes window: %s%s\n", at.c_str(), file.empty() ? "" : (" " + file).c_str()); };  // (a test run's: said, not started)
        std::vector<std::string> argv{program_path(), "--notes", at};
        if (!file.empty()) argv.push_back(file);
        if (!argv[0].empty() && process_start_apart(argv)) return [] {};
        return [this] { status_.notify("The Notes window could not be started", 2); };
    });
}

std::string NotesFeature::write(const std::string& path, const std::string& text) {
    std::string err;
    const size_t slash = path.find_last_of('/');
    if (!fs_mkdirs(path.substr(0, slash), &err) || !fs_write(path, text, &err)) return std::string(note_title(path)) + " could not be written: " + err;
    saved(path);
    return {};
}

std::string NotesFeature::made_note(const std::string& place, std::string* why, NoteStart* start, const std::string& from) {
    const std::string home = made_folder(why);
    if (home.empty()) return {};
    const NoteFolders& all = folders();
    std::string path = all.whole(place);
    if (fs_kind(path) != 0) return path;
    NoteStart start_with = begun(place, from, why);
    if (!why->empty()) return {};
    if (*why = write(path, start_with.text); !why->empty()) return {};
    if (start) *start = std::move(start_with);
    return path;
}

NoteStart NotesFeature::begun(const std::string& place, const std::string& from, std::string* why) const {
    why->clear();
    const NoteFolders& all = folders();
    const std::string file(all.inner(place)), at = from.empty() && all.size() ? all.all()[all.of(place)].path : folder();
    const std::string day = note_day_of(file), model = note_template_file(!from.empty() ? from : day.empty() ? "note" : "daily"), in = at + "/" + model;
    std::string text = note_new_text("{{title}}");
    if (fs_kind(in) == 1)
        if (std::string err; !fs_read_whole(in, &text, &err, 8u << 20, {})) return *why = model + " could not be read: " + err, NoteStart();
    return note_from_template(text, note_title(file), day.empty() ? note_today() : day, note_time());
}

void NotesFeature::open_new(const std::string& place, const std::string& from) {
    std::string why;
    NoteStart start;
    const std::string path = made_note(place, &why, &start, from);
    if (path.empty()) return status_.notify(why, 1);
    if (start.text.empty()) open(path);  // (there already)
    else open(path, start.line + 1, start.col + 1);
}

void NotesFeature::make(const std::string& from) {
    status_.ask(from.empty() ? "New note" : "New note from " + from, {}, [this, from](const std::string& typed) -> std::string {
        std::string why;
        const std::string place = note_new_place(typed, {}, folders(), &why);
        if (!why.empty()) return why;
        if (!place.empty()) open_new(place, from);
        return {};
    });
    status_.find_ask_footer(folders().size() > 1 ? "Its name, folder/name, or " + folders().all()[1].name + ":name" : "Its name, or folder/name");
}

void NotesFeature::make_from() {
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(folder() + "/" + parent_of(note_template_file("note"))))
        if (!e.dir && !e.name.starts_with('.') && note_file(e.name)) names.emplace_back(note_title(e.name));
    if (names.empty()) return status_.notify("There are no templates yet: a note in the notes' folder templates is one");
    status_.choose("New note from which template?", names, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) make(names[static_cast<size_t>(i)]);
    });
}

void NotesFeature::today() { open_new(note_day_file(note_today())); }

void NotesFeature::day_step(bool after) {
    const std::string today = note_today(), front = note_day_of(docs_.front_file()), from = front.empty() ? today : front;
    std::vector<std::string> have;
    for (const FsEntry& e : fs_list(folder() + "/" + parent_of(note_day_file(today))))
        if (std::string day = note_day_of("daily/" + e.name); !e.dir && !day.empty()) have.push_back(std::move(day));
    const std::string day = note_day_step(have, from, today, after);
    if (day.empty()) return status_.notify("There is no daily note before " + from);
    open_new(note_day_file(day));
}

void NotesFeature::ask_read(std::function<std::function<void()>(NotesAll*)> ask) {
    waiting_ = ++waits_;
    index_->read([this, n = waits_, ask = std::move(ask), main = tasks_.main_queue().handle()] {
        main.post([this, n, ask, main] {
            if (!index_ || waiting_ != n) return;  // (another asked for since)
            index_->ask([this, n, ask, main](NotesAll* db) {
                main.post([this, n, then = ask(db)] {
                    if (std::exchange(waiting_, 0) == n) then();
                });
            });
        });
    });
}

void NotesFeature::unnamed(std::vector<std::string> words, std::function<void(const std::vector<std::string>&)> then) {
    if (!index()) return;
    index_->read([this, words = std::move(words), then = std::move(then), main = tasks_.main_queue().handle()] {
        main.post([this, words, then, main] {
            if (!index_) return;
            index_->ask([words, then, main](NotesAll* db) {
                std::vector<std::string> left = words;
                db->each_text([&](const std::string&, std::string_view text, i64) {
                    std::erase_if(left, [&](const std::string& w) { return text.find(w) != std::string_view::npos; });
                    return !left.empty();
                });
                main.post([left, then] { then(left); });
            });
        });
    });
}

void NotesFeature::link() {
    if (!note_file(docs_.front_path()) && docs_.front_language() != "markdown") return status_.notify("A link to a note goes in a note: open one first", 1);
    if (!index()) return;
    choose_note("Link to which note?", "A name none has: a note to come", {}, [this, id = docs_.front_id()](const std::string& place, const std::string& link) { link_part(id, place, link); }, inside(docs_.front_path()));
}

// The note chosen: what of it the link goes to, where that is a question
// (it has a heading that is not its name, or a block), then the link put in.
void NotesFeature::link_part(u64 id, const std::string& place, const std::string& link) {
    const auto put_in = [this, id](const std::string& to) {
        Doc* d = docs_.front_doc();
        if (!d || d->id != id) return;
        const std::vector<std::pair<u64, u64>> chosen = docs_.front_chosen();
        if (chosen.empty() || chosen[0].first == chosen[0].second) return docs_.paste(note_link(to, {}));
        const auto [from, end] = chosen[0];
        const std::string text = note_link(to, end - from > 1000 ? std::string() : d->ed.buf.text(from, end - from));
        (void)docs_.front_changes({{from, end, text}}, {from + text.size()});
    };
    std::string text;
    std::vector<NotePart> parts;
    if (note_sayable(link.substr(0, link.find('|'))) && text_now(place, &text).empty()) parts = note_parts(note_read(text));
    const std::string title = str_lower(note_title(folders().inner(place)));
    if (!parts.empty() && !parts[0].block() && str_lower(parts[0].text) == title) parts.erase(parts.begin());
    if (parts.empty()) return put_in(link);
    // (Once the notes' list has shut: this one opens in its place.)
    tasks_.main_queue().post([this, id, link, put_in, name = folders().shown(place), parts = std::move(parts)] {
        if (docs_.front_id() != id) return;
        std::vector<std::string> rows{"The whole note"}, notes{{}};
        size_t wide = 0;  // (the blocks' names', what they say in a column after them)
        for (const NotePart& p : parts)
            if (p.block()) wide = std::max(wide, std::min<size_t>(utf8_count(p.said), 24));
        for (const NotePart& p : parts) {
            const size_t own = p.block() ? utf8_count(p.said) : 0;
            rows.push_back(p.block() ? p.said + std::string(wide > own ? wide - own : 0, ' ') + "   " + p.text : p.text), notes.emplace_back(p.level, '#');
        }
        status_.choose("Link to what in " + name + "?", std::move(rows), [link, put_in, parts](int i) {
            if (i == 0) put_in(link);
            else if (i > 0 && static_cast<size_t>(i) <= parts.size()) put_in(note_link_part(link, parts[static_cast<size_t>(i) - 1].said));
        });
        status_.find_notes(std::move(notes));
    });
}

void NotesFeature::choose_note(const std::string& prompt, const std::string& footer, const std::string& first, std::function<void(const std::string& place, const std::string& link)> then, const std::string& in) {
    const auto typed = [this, then, in](const std::string& name) -> std::string {
        std::string why;
        const NoteFolders& all = folders();
        const std::string place = note_new_place(name, in, all, &why);
        if (!why.empty()) return why;
        if (place.empty()) return {};
        if (const size_t own = all.of(in), to = all.of(place); !in.empty() && !all.sees(own, to)) return all.all()[own].name + " may not link to " + all.all()[to].name + " (Notes folders\xE2\x80\xA6 lets it)";
        const std::string link = all.from(place, in);
        then(place, link.substr(0, link.size() - 3));
        return {};
    };
    if (fs_kind(folder()) != 2) {  // (no notes yet: the first one's name)
        std::string why;
        if (folder().empty() || wrong_folder(folder())) return (void)made_folder(&why), status_.notify(why, 1);
        status_.ask(prompt, {}, typed);
        return status_.find_ask_footer("There are no notes yet: a name makes the first");
    }
    if (!index()) return;
    ask_read([this, id = docs_.front_id(), prompt, footer, first, in, then, typed](NotesAll* db) -> std::function<void()> {
        std::vector<NoteChoice> notes = db ? note_choices(NoteNames(db->notes(), in.empty() ? db->folders().all_linked() : db->folders()), in) : std::vector<NoteChoice>();
        std::ranges::stable_partition(notes, [&](const NoteChoice& n) { return n.path == first; });
        return [this, id, prompt, footer, then, typed, notes = std::move(notes)] {
            if (docs_.front_id() != id) return;  // (another tab by now)
            std::vector<std::string> rows;
            for (const NoteChoice& n : notes) rows.push_back(n.row);
            status_.choose(prompt, rows, [then, notes](int i) {
                if (i >= 0 && static_cast<size_t>(i) < notes.size()) then(notes[static_cast<size_t>(i)].path, notes[static_cast<size_t>(i)].link);
            });
            status_.choose_typed(typed);
            status_.find_ask_footer(footer);
        };
    });
}

void NotesFeature::tasks() {
    if (!index()) return;
    ask_read([this](NotesAll* db) -> std::function<void()> {
        std::vector<NoteTaskIn> found = db ? db->tasks(true) : std::vector<NoteTaskIn>();
        const NoteFolders all = db ? db->folders() : NoteFolders();
        std::erase_if(found, [&](const NoteTaskIn& t) { return t.task.text.empty() || note_is_template(all.inner(t.path)); });
        std::vector<NoteTodo> open = note_todos(std::move(found), note_today(), all);
        std::erase_if(open, [&](const NoteTodo& t) { return t.task.done || note_is_archived(t.path, all) || t.wait == NoteTodo::kWaits; });
        return [this, all, open = std::move(open)] {
            if (open.empty()) return status_.notify("There are no open tasks in the notes: a line \"- [ ] what to do\" is one");
            std::vector<std::string> rows, in;
            for (NoteTaskRow& r : note_task_rows(open, note_today(), all)) rows.push_back(std::move(r.row)), in.push_back(std::move(r.note));
            status_.choose("Open tasks in the notes", std::move(rows), [this, all, open](int i) {
                if (i >= 0 && static_cast<size_t>(i) < open.size()) docs_.open_at(all.whole(open[static_cast<size_t>(i)].path), open[static_cast<size_t>(i)].task.line, 0);
            });
            status_.find_notes(std::move(in));
        };
    });
}

void NotesFeature::capture() {
    const std::string file = docs_.front_file();
    // (What is selected, else the line the cursor is on: there to be typed over, or added to.)
    constexpr u64 kMost = 500;
    u64 line = docs_.front_cursor_line(), first = 0;
    bool selected = false;
    std::string text = file.empty() ? std::string() : docs_.front_chosen(kMost, &first, &selected);
    if (selected && text.size() < kMost) line = first;
    else text = file.empty() ? std::string() : docs_.front_line();
    if (text.size() > kMost) text.clear();
    for (char& c : text)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    while (text.starts_with(' ')) text.erase(0, 1);
    while (text.ends_with(' ')) text.pop_back();
    status_.ask(std::string("Capture a note in ") + kNotesInbox, text, [this, file, line](const std::string& typed) {
        const std::string entry = note_captured(typed, file.empty() || is_remote(file) ? file : full_path(file), line);
        if (entry.empty()) return;
        add_entry(entry, {}, [this](const std::string& wrong) { status_.notify(wrong.empty() ? std::string("Captured in ") + kNotesInbox : wrong, wrong.empty() ? 0 : 2); });
    });
}

void NotesFeature::add_entry(const std::string& entry, const std::string& file, std::function<void(const std::string& wrong)> done) {
    std::string why;
    const std::string at = made_folder(&why);
    if (at.empty()) return done(why);
    if (own_window() || !other_windows()) return done(captured(entry, file));
    // The Notes window's to write, if it is open: the note may have
    // changes there that are not saved.
    tasks_.job([this, entry, file, at, done = std::move(done)](std::stop_token) -> std::function<void()> {
        InstanceAsk ask;
        ask.capture = entry;
        ask.capture_in = file;
        std::string reply;
        if (!instance_remote(ask, &reply, instance_socket(at), 5000)) return [this, entry, file, done] { done(captured(entry, file)); };
        while (reply.ends_with('\n')) reply.pop_back();
        return [done, wrong = reply.starts_with("failed ") ? reply.substr(7) : std::string()] { done(wrong); };
    });
}

Doc* NotesFeature::open_changed(const std::string& path) const {
    for (Doc* d : docs_.open_docs())
        if (d->ed.modified() && d->title.empty() && full_path(d->ed.path) == full_path(path)) return d;
    return nullptr;
}

u64 NotesFeature::unsaved_gen() const {
    u64 out = 0;
    for (const Doc* d : docs_.open_docs())
        if (d->title.empty() && note_file(d->ed.path) && d->ed.modified()) out = fnv1a_step(out, d->id) + d->ed.buf.generation() + 1;
    return out;
}

std::map<std::string, std::string> NotesFeature::unsaved() const {
    std::map<std::string, std::string> out;
    for (Doc* d : docs_.open_docs())
        if (d->title.empty() && d->ed.modified() && note_file(d->ed.path))
            if (const std::string at = inside(full_path(d->ed.path)); !at.empty()) out[at] = d->ed.buf.text(0, d->ed.buf.size());
    return out;
}

std::string NotesFeature::text_now(const std::string& note, std::string* text) const {
    const std::string path = whole(note);
    std::string why;
    if (Doc* const d = open_changed(path)) *text = d->ed.buf.text(0, d->ed.buf.size());
    else if (!fs_read_whole(path, text, &why, 64u << 20, {})) return note + " could not be read: " + why;
    return {};
}

std::string NotesFeature::change(const std::string& note, u64 from, u64 to, const std::string& put) {
    const std::string path = whole(note);
    if (Doc* const d = open_changed(path)) return d->ed.apply_remote(from, to - from, put), std::string();
    std::string text;
    if (std::string why = text_now(note, &text); !why.empty()) return why;
    text.replace(from, to - from, put);
    return write(path, text);
}

std::string NotesFeature::captured(const std::string& line, const std::string& file) {
    std::string why;
    const std::string at = made_folder(&why);
    if (at.empty()) return why;
    const std::string name = file.empty() ? std::string(kNotesInbox) : file, path = whole(name);
    if (!file.empty()) {  // (maybe another blit's word for it: inside the folders, and a note)
        const std::string in(folders().inner(file));
        if (!note_file(in) || in.starts_with('/') || ("/" + in).find("/../") != std::string::npos) return file + " is no note's name";
        if (made_note(file, &why).empty()) return why;
    }
    auto after = [&](const std::string& have) { return file.empty() ? note_line_after(have, line) : note_part_after(have, line); };
    // (Open here with changes: put after them, to be saved with them. As it
    // is on disk, the file is written, and read again here as any other is.)
    if (Doc* d = open_changed(path)) {
        const u64 size = d->ed.buf.size();
        const u64 end = std::min<u64>(size, 3);
        d->ed.apply_remote(size, 0, after(d->ed.buf.text(size - end, end)));
        status_.redraw();
        return {};
    }
    std::string text = note_new_text(kNotesInbox), err;
    if (fs_kind(path) != 0 && !fs_read_whole(path, &text, &err, 64u << 20, {})) return name + " could not be read: " + err;
    return write(path, text + after(text));
}

// The index says something else now: asked again, if the box is open.
void NotesFeature::changed() {
    ++changes_;
    status_.redraw();  // (what is drawn of it asks again: a note in the preview, the signs beside code, a card)
    if (tab_.on) tasks_read();
    for (const auto& [_, tell] : on_changed)
        if (index_) tell();
    const std::shared_ptr<Box> box = box_.lock();
    if (!box || !index_) return;
    status_.find_ask_footer(index_->status());
    ask(box);
}

bool NotesFeature::busy() const {
    const std::shared_ptr<Box> box = box_.lock();
    // (news_ after index_->busy(): a thread of the index says its news before it is done.)
    return index_ && (waiting_ || tab_.told != tab_.asked || index_->busy() || news_ > 0 || index_->asking() || (box && box->told != box->asked));
}

// (The tests.) "status": what the index holds or is doing; "start": it is
// started; "find:TYPED": what is found, each as NOTE:LINE; "tasks": the
// Tasks tab's rows; "folders": those open, and what each is allowed.
std::string NotesFeature::dump(const std::string& what) {
    if (what == "start") return index() ? "started" : "none";
    if (what == "folders") return folders_dump();
    if (!index_) return "no index";
    if (what == "tasks") return tasks_dump();
    if (what.starts_with("find:")) {
        std::string err;
        const NoteFolders& all = index_->folders();
        std::vector<std::unique_ptr<NotesDb>> dbs;
        std::vector<NotesDb*> of;
        for (const NoteFolder& f : all.all()) of.push_back(dbs.emplace_back(NotesDb::open(f.path, notes_db_path(cache_dir(), f.path), &err)).get());
        std::vector<NoteHit> hits;
        if (std::ranges::find(of, nullptr) != of.end() || !NotesAll(all, of).find(notes_query(what.substr(5)), kMostFound, &hits)) return "failed " + err;
        std::string out;
        for (const NoteHit& h : hits) out += (out.empty() ? "" : " | ") + all.shown(h.path) + ":" + std::to_string(h.line + 1);
        return out.empty() ? "none" : out;
    }
    return index_->status();
}

}  // namespace blit
