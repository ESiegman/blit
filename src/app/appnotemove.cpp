// A task or a section moved to another note or to the archive
// (appnotemove.hpp): where it goes asked, the notes with a link to where it
// was looked up in the index, and all of them changed as one.
#include "appnotemove.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetasks.hpp"
#include "notetemplate.hpp"
#include "refactorplan.hpp"

namespace blit {

namespace {

constexpr u64 kLargest = 64u << 20;

// "the task “Read chapter 4”", a long one cut.
std::string called(const NotePiece& p) {
    std::string name = p.name;
    if (name.size() > 60) {
        size_t n = 57;
        while (n && (static_cast<u8>(name[n]) & 0xC0) == 0x80) --n;
        name = name.substr(0, n) + "\xE2\x80\xA6";
    }
    return std::string(p.section ? "the section" : "the task") + " \xE2\x80\x9C" + name + "\xE2\x80\x9D";
}

}  // namespace

// What is moved and where to, as it is asked.
struct NoteMoveFeature::Ask {
    std::string from, to;  // their places
    NoteFolders folders;   // (as they were when it was asked)
    NotePiece piece;
    std::string was;       // its text, by which it is found again
    std::optional<NoteUnder> under;
    bool archive = false;

    // The piece in the text as it is now (its `why`: it is not there).
    NotePiece again(std::string_view text) const {
        if (text.substr(std::min<size_t>(piece.from, text.size()), was.size()) == was) return note_piece(text, piece.line, piece.section);
        NotePiece out;
        size_t at = text.find(was);
        while (at != std::string_view::npos && at && text[at - 1] != '\n') at = text.find(was, at + 1);
        if (at == std::string_view::npos) return out.why = "It has changed in " + folders.shown(from) + " since: nothing was moved", out;
        return note_piece(text, static_cast<u32>(std::ranges::count(text.substr(0, at), '\n')), piece.section);
    }
};

NoteMoveFeature::NoteMoveFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, LspAccess& code, SessionAccess& session)
    : notes_(notes), docs_(docs), status_(status), tasks_(tasks), code_(code), session_(session) {
    notes_.on_refile = [this](const std::string& path, const NoteTask& t, bool archive) { task(path, t, archive); };
}
NoteMoveFeature::~NoteMoveFeature() { notes_.on_refile = {}; }

bool NoteMoveFeature::text(const std::string& path, std::string* out, std::string* why) {
    const std::string full = notes_.whole(path);
    const auto shown = [&](const std::string& place) { return notes_.folders().shown(place); };
    if (const Doc* const d = session_.edit_doc(full)) {
        if (d->loading) return *why = shown(path) + " is still being read", false;
        return *out = d->ed.buf.text(0, d->ed.buf.size()), true;
    }
    std::string err;
    if (fs_read_whole(full, out, &err, kLargest, {})) return true;
    return *why = shown(path) + " could not be read: " + err, false;
}

bool NoteMoveFeature::change(const std::vector<NoteTextEdits>& notes, const std::string& what, const std::string& made) {
    LspWorkspaceEdit e;
    e.utf16 = false;
    std::string why;
    for (const NoteTextEdits& n : notes) {
        LspFileEdit f;
        f.path = notes_.whole(n.path);
        if (n.path == made) {  // (its text as it starts, with the edits made: put in as one)
            LspFileOp op;
            op.path = f.path;
            op.at = e.files.size();
            e.ops.push_back(std::move(op));
            f.edits.push_back({0, 0, 0, 0, note_edited(note_new_text(notes_.folders().inner(n.path)), n.edits)});
        } else {
            std::string now;
            if (!text(n.path, &now, &why)) return status_.notify(why, 2), false;
            std::vector<PlanEdit> edits;
            for (const NoteLinkEdit& x : n.edits) edits.push_back({x.from, x.to, x.text, edits.size()});
            f.edits = plan_places(now, edits);
        }
        e.files.push_back(std::move(f));
    }
    EditHow how;
    how.what = what;
    how.save = how.keep = true;
    if (!code_.lsp_apply(e, &why, how)) return status_.notify("Not changed: " + why, 2), false;
    for (const LspFileEdit& f : e.files) notes_.saved(f.path);
    return true;
}

void NoteMoveFeature::here(bool archive) {
    const std::string path = docs_.front_path(), in = path.empty() || !note_file(path) ? std::string() : notes_.inside(path);
    if (in.empty()) return status_.notify("Open a note of the notes folder first: the task or section at its cursor is what is moved", 1);
    const auto ask = std::make_shared<Ask>();
    const std::string text = docs_.front_text();
    ask->from = in;
    ask->folders = notes_.folders();
    ask->archive = archive;
    ask->piece = note_piece(text, static_cast<u32>(docs_.front_cursor_line()));
    if (!ask->piece.why.empty()) return status_.notify(ask->piece.why, 1);
    ask->was = text.substr(ask->piece.from, ask->piece.to - ask->piece.from);
    choose(ask);
}

void NoteMoveFeature::task(const std::string& path, const NoteTask& task, bool archive) {
    const auto ask = std::make_shared<Ask>();
    std::string now, why;
    if (!text(path, &now, &why)) return status_.notify(why, 2);
    const std::optional<NoteTask> t = note_task_find(now, task);
    if (!t) return status_.notify("That task has changed in " + notes_.folders().shown(path) + " since", 1);
    ask->from = path;
    ask->folders = notes_.folders();
    ask->archive = archive;
    ask->piece = note_piece(now, t->line);
    if (!ask->piece.why.empty()) return status_.notify(ask->piece.why, 1);
    ask->was = now.substr(ask->piece.from, ask->piece.to - ask->piece.from);
    choose(ask);
}

// The notes to move it to, those changed last first; for the archive, none to choose.
void NoteMoveFeature::choose(const std::shared_ptr<Ask>& ask) {
    if (ask->archive) {
        if (note_is_archived(ask->from, ask->folders)) return status_.notify(ask->folders.shown(ask->from) + " is in the archive already", 1);
        ask->to = note_archive_file(ask->from, ask->folders);
        return go(ask);
    }
    NotesIndex* const index = notes_.index();
    if (!index) return;
    ++under_way_;
    index->look_up([this, ask, main = tasks_.main_queue().handle()](NotesAll* db) {
        std::vector<NoteInfo> notes = db ? db->notes() : std::vector<NoteInfo>();
        std::erase_if(notes, [&](const NoteInfo& n) { return note_is_template(ask->folders.inner(n.path)); });
        std::ranges::stable_sort(notes, std::ranges::greater{}, &NoteInfo::modified);
        main.post([this, ask, notes = std::move(notes)] {
            --under_way_;
            std::vector<std::string> rows, also;
            for (const NoteInfo& n : notes) {
                rows.push_back(ask->folders.shown(n.path));
                also.emplace_back(n.path == ask->from ? "this note" : "");
                for (const std::string& a : n.aliases) also.back() += (also.back().empty() ? "" : ", ") + a;
            }
            status_.choose("Move " + called(ask->piece) + " to", std::move(rows), [this, ask, notes](int i) {
                if (i < 0 || static_cast<size_t>(i) >= notes.size()) return;
                ask->to = notes[static_cast<size_t>(i)].path;
                // (Once this box has shut: the next opens in its place.)
                tasks_.main_queue().post([this, ask] { choose_under(ask); });
            });
            status_.choose_typed([this, ask](const std::string& typed) -> std::string {
                std::string why;
                ask->to = note_new_place(typed, ask->from, ask->folders, &why);
                if (!why.empty()) return why;
                if (!ask->to.empty()) go(ask);
                return {};
            });
            status_.find_notes(std::move(also));
            status_.find_ask_footer("A name none has: a new note");
        });
    });
}

// The heading it goes under, where the note has more than its title.
void NoteMoveFeature::choose_under(const std::shared_ptr<Ask>& ask) {
    std::string now, why;
    if (!text(ask->to, &now, &why)) return status_.notify(why, 2);
    std::vector<NoteUnder> under = note_unders(now, ask->to == ask->from ? &ask->piece : nullptr);
    if (!under.empty() && under[0].depth == 0 && std::ranges::count(under, 0u, &NoteUnder::depth) == 1) under.erase(under.begin());  // (its title)
    if (under.empty()) return go(ask);
    std::vector<std::string> rows{ask->piece.section ? "At its end" : "At its top, before the headings"};
    const u32 out = std::ranges::min(under, {}, &NoteUnder::depth).depth;
    for (const NoteUnder& u : under) rows.push_back(std::string(static_cast<size_t>(u.depth - out) * 2, ' ') + (u.name.empty() ? "(no name)" : u.name));
    status_.choose("Under which heading of " + ask->folders.shown(ask->to), std::move(rows), [this, ask, under](int i) {
        if (i < 0 || static_cast<size_t>(i) > under.size()) return;
        if (i > 0) ask->under = under[static_cast<size_t>(i) - 1];
        go(ask);
    });
}

// Every note with a link to the two, asked of the index as the files are now.
void NoteMoveFeature::go(const std::shared_ptr<Ask>& ask) {
    NotesIndex* const index = notes_.index();
    if (!index) return;
    ++under_way_;
    index->read([this, ask, main = tasks_.main_queue().handle()] {
        main.post([this, ask, main] {
            NotesIndex* const now = notes_.index();
            if (!now) return void(--under_way_);
            now->look_up([this, ask, main, folders = now->folders()](NotesAll* db) {
                std::vector<NoteInfo> notes = db ? db->notes() : std::vector<NoteInfo>();
                for (const std::string& path : {ask->from, ask->to})
                    if (!std::ranges::contains(notes, path, &NoteInfo::path)) notes.emplace_back().path = path;
                auto names = std::make_shared<const NoteNames>(notes, folders);
                std::set<std::string> with;
                if (db)
                    db->each_link([&](const std::string& path, const NoteLink& l) {
                        if (with.contains(path)) return;
                        const i32 i = names->find(l, path);
                        if (i >= 0 && (names->notes()[static_cast<u32>(i)].path == ask->from || names->notes()[static_cast<u32>(i)].path == ask->to)) with.insert(path);
                    });
                main.post([this, ask, ok = db != nullptr, names, with = std::vector<std::string>(with.begin(), with.end())] {
                    --under_way_;
                    if (!ok) return status_.notify("Nothing was moved: the notes' index cannot be read, so the links to it are not known", 2);
                    made(ask, *names, with);
                });
            });
        });
    });
}

void NoteMoveFeature::made(const std::shared_ptr<Ask>& ask, const NoteNames& names, std::vector<std::string> with) {
    const NoteFolders& folders = names.folders();
    const auto shown = [&](const std::string& place) { return folders.shown(place); };
    std::map<std::string, std::string> texts;
    std::string why;
    const bool fresh = !session_.edit_doc(folders.whole(ask->to)) && fs_kind(folders.whole(ask->to)) == 0;
    if (!text(ask->from, &texts[ask->from], &why)) return status_.notify("Nothing was moved: " + why, 2);
    if (fresh) texts[ask->to] = note_new_text(folders.inner(ask->to));
    else if (!text(ask->to, &texts[ask->to], &why)) return status_.notify("Nothing was moved: " + why, 2);
    // (Those with changes not saved may have links the index does not know of.)
    for (const Doc* d : docs_.open_docs())
        if (d->ed.modified() && d->title.empty() && note_file(d->ed.path))
            if (std::string n = notes_.inside(full_path(d->ed.path)); !n.empty()) with.push_back(std::move(n));
    size_t unread = 0;
    for (const std::string& n : with)
        if (std::string t; !texts.contains(n)) {
            if (text(n, &t, &why)) texts[n] = std::move(t);
            else ++unread;
        }
    const NotePiece piece = ask->again(texts[ask->from]);
    if (!piece.why.empty()) return status_.notify(piece.why, 1);
    i64 under = -1;
    if (ask->under) {
        for (const NoteUnder& u : note_unders(texts[ask->to]))  // (the nearest of its name to where it was)
            if (u.name == ask->under->name && (under < 0 || std::abs(i64{u.line} - i64{ask->under->line}) < std::abs(under - i64{ask->under->line}))) under = u.line;
        if (under < 0) return status_.notify("Nothing was moved: the heading " + ask->under->name + " is not in " + shown(ask->to) + " any more", 1);
    }
    const NoteRefiled done = note_refile(piece, ask->from, ask->to, under, texts, names, {[&](const std::string& p) { return fs_kind(p.starts_with('/') ? p : folders.whole(p)) != 0; }, [&](std::string_view name, size_t f) { return folders.place(notes_file_named(folders.all()[f].path, name)); }});
    if (!done.why.empty()) return status_.notify(done.why, 1);
    if (!change(done.notes, ask->archive ? "the archiving of " + called(piece) : "the move of " + called(piece), fresh ? ask->to : std::string())) return;
    std::string said = (ask->archive ? "Archived " : "Moved ") + called(piece) + (ask->archive ? " in " : " to ") + shown(ask->to) + (ask->under ? ", under " + ask->under->name : "");
    if (done.links) said += done.links == 1 ? ": 1 link follows" : ": " + std::to_string(done.links) + " links follow";
    status_.notify(said);
    if (done.shut) status_.notify(std::to_string(done.shut) + (done.shut == 1 ? " link goes" : " links go") + " nowhere until its folder may link to the others (Notes folders\xE2\x80\xA6)", 1);
    if (done.lost) status_.notify((done.lost == 1 ? "1 link goes" : std::to_string(done.lost) + " links go") + " to another heading of the same name in " + shown(ask->to) + " now", 1);
    if (unread) status_.notify(std::to_string(unread) + (unread == 1 ? " note" : " notes") + " could not be read: links in them may name what was moved", 1);
}

}  // namespace blit
