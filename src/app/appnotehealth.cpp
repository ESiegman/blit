// "Check the notes for problems": the Notes check tab. Broken links, notes
// nothing links to, unused pictures, tags that are nearly the same and empty
// notes in one list (notehealth.hpp works it out, on the index's worker). x
// ticks one, a all of its kind, c chooses another way to put it right, and f
// shows what is ticked (or the one at the cursor) as the preview of a change
// to files (apprefactor.cpp), where it is made: nothing is changed or
// deleted before that, and one undo takes it all back.
#include "appnotehealth.hpp"

#include <algorithm>
#include <filesystem>
#include <set>
#include <utility>

#include "appnotes.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "refactorplan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kLargest = 64u << 20;
constexpr u64 kMostDeleted = 512u << 20;  // files deleted at once: undoing it has them in memory

std::string shown(const std::string& path) { return note_file(path) ? path.substr(0, path.size() - 3) : path; }

}  // namespace

NoteHealthFeature::NoteHealthFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, SessionAccess& session, RefactorAccess& refactors, PanelHost& panels, Workspace& workspace)
    : notes_(notes), docs_(docs), status_(status), tasks_(tasks), session_(session), refactors_(refactors), panels_(panels), workspace_(workspace) {
    notes_.on_changed[this] = [this] {
        if (here()) check();
        else stale_ = true;
    };
}
void NoteHealthFeature::follow() {
    if (!stale_ || checking_ || !here()) return;
    stale_ = false;  // (asked for once, though there be no notes any more)
    check();
}
NoteHealthFeature::~NoteHealthFeature() {
    *stop_ = true;
    notes_.on_changed.erase(this);
}

void NoteHealthFeature::show() {
    opening_ = true;
    if (tab_ && panels_.tab_open(tab_)) panels_.view_open(&tab_, "Notes check");
    check();
    if (!checking_) opening_ = false;  // (there are no notes, and that is said)
}

// The notes as they are now: once what is being read has been, on the
// worker, those open with changes not saved as their tabs have them.
void NoteHealthFeature::check() {
    if (checking_) return void(again_ = true);
    NotesIndex* const ix = notes_.index();
    if (!ix) return;
    checking_ = true, stale_ = false;
    std::map<std::string, std::string> open;
    for (Doc* d : docs_.open_docs())
        if (d->title.empty() && !d->loading && d->ed.modified() && note_file(d->ed.path))
            if (std::string at = notes_.inside(full_path(d->ed.path)); !at.empty()) open[std::move(at)] = d->ed.buf.text(0, d->ed.buf.size());
    const auto main = tasks_.main_queue().handle();
    ix->read([this, main, open = std::move(open), folders = ix->folders(), stop = stop_] {
        main.post([this, main, open, folders, stop] {
            NotesIndex* const now = notes_.index();
            if (!now) return void(checking_ = opening_ = fixing_ = false);
            now->look_up([this, main, open, folders, stop](NotesAll* db) {
                NoteDisk disk;
                disk.there = note_file_there;
                disk.picture = [](std::string_view p) { return ImageTabs::is_picture_path(p) || ImageTabs::is_svg_path(p); };
                disk.stop = [stop] { return stop->load(); };
                NoteHealth h;
                if (db) h = note_health(*db, open, note_other_files(folders), note_today(), disk);
                else h.wrong = "the notes' index cannot be read";
                main.post([this, h = std::move(h)]() mutable { took(std::move(h)); });
            });
        });
    });
}

void NoteHealthFeature::took(NoteHealth health) {
    checking_ = false;
    if (std::exchange(again_, false)) return check();
    const bool opening = std::exchange(opening_, false), fixing = std::exchange(fixing_, false);
    if (!health.wrong.empty()) return status_.notify("The notes were not checked: " + health.wrong, 2);
    // (What was ticked, and the fix chosen, stays so.)
    std::map<std::string, const NoteProblem*> was;
    for (const NoteProblem& p : health_.problems) was.emplace(p.key(), &p);
    for (NoteProblem& p : health.problems) {
        const auto it = was.find(p.key());
        if (it == was.end()) continue;
        p.on = it->second->on;
        if (const u32 fix = it->second->fix; fix < p.fixes.size() && fix < it->second->fixes.size() && p.fixes[fix].how == it->second->fixes[fix].how && p.fixes[fix].to == it->second->fixes[fix].to) p.fix = fix;
        else if (fix) p.on = false;  // (it would do something else now)
    }
    health_ = std::move(health);
    if (!opening && !(tab_ && panels_.tab_open(tab_))) return;
    const bool fresh = !tab_ || !panels_.tab_open(tab_);
    if (opening) {
        Doc* d = panels_.view_open(&tab_, "Notes check");
        if (!d) return;
        d->read_only = true;
        d->no_numbers = true;
        d->style_bits[1] = kInkAdded << kCellInkShift;
        d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    }
    fill(-1);
    if (fresh) {
        const auto first = std::ranges::find_if(page_.rows, [](const NoteHealthRow& r) { return r.problem >= 0; });
        if (first != page_.rows.end()) fill(first - page_.rows.begin());
    }
    if (opening && workspace_.config().modal) docs_.vim_attach();
    status_.redraw();
    if (fixing && here()) fix();
}

// The tab drawn again, the cursor on `line` (-1: where it is).
void NoteHealthFeature::fill(i64 line) {
    page_ = note_health_page(health_);
    panels_.view_fill(tab_, page_.text, page_.off, page_.style, line, line < 0 ? 0 : kNoteHealthBox);
}

NoteHealthRow NoteHealthFeature::row_here() const {
    const i64 line = panels_.tab_cursor_line(tab_);
    return line >= 0 && static_cast<size_t>(line) < page_.rows.size() ? page_.rows[static_cast<size_t>(line)] : NoteHealthRow{};
}

void NoteHealthFeature::tick(const NoteHealthRow& row) {
    if (row.problem < 0) return status_.notify("Put the cursor on a problem to tick it");
    NoteProblem& p = health_.problems[static_cast<size_t>(row.problem)];
    if (p.fixes.empty()) return status_.notify("Only by hand: Enter goes there");
    p.on = !p.on;
    fill(-1);
}

bool NoteHealthFeature::click(u64 off) {
    Doc* const d = docs_.front_doc();
    if (!here() || !d) return false;
    const u64 line = d->ed.buf.line_of(std::min(off, d->ed.buf.size())), col = off - d->ed.buf.line_start(line);
    if (line >= page_.rows.size() || page_.rows[line].problem < 0 || col < kNoteHealthBox || col > kNoteHealthBox + 3) return false;
    d->ed.move_to(off, false);
    tick(page_.rows[line]);
    return true;
}

bool NoteHealthFeature::key(const SDL_KeyboardEvent& k) {
    if (!here() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    const NoteHealthRow row = row_here();
    std::vector<NoteProblem>& all = health_.problems;
    switch (k.key) {
        case SDLK_X:
        case SDLK_SPACE: tick(row); break;
        case SDLK_A: {
            if (row.kind < 0) {
                status_.notify("Put the cursor on a problem, or on a heading, to tick all of that kind");
                break;
            }
            const auto its = [&](const NoteProblem& p) { return p.kind == row.kind && !p.fixes.empty(); };
            const bool on = std::ranges::any_of(all, [&](const NoteProblem& p) { return its(p) && !p.on; });
            for (NoteProblem& p : all)
                if (its(p)) p.on = on;
            fill(-1);
            break;
        }
        case SDLK_C: {
            NoteProblem* const p = row.problem < 0 ? nullptr : &all[static_cast<size_t>(row.problem)];
            if (!p || p->fixes.size() < 2) {
                status_.notify(p ? "There is no other way to put this one right here" : "Put the cursor on a problem to choose another fix");
                break;
            }
            p->fix = (p->fix + 1) % static_cast<u32>(p->fixes.size());
            fill(-1);
            break;
        }
        case SDLK_F: fix(); break;
        case SDLK_R: check(); break;
        case SDLK_RIGHTBRACKET:
        case SDLK_LEFTBRACKET: {
            const i64 at = panels_.tab_cursor_line(tab_), n = static_cast<i64>(page_.rows.size()), by = k.key == SDLK_RIGHTBRACKET ? 1 : -1;
            i64 to = at + by;
            while (to >= 0 && to < n && !(page_.rows[static_cast<size_t>(to)].kind >= 0 && page_.rows[static_cast<size_t>(to)].problem < 0)) to += by;
            if (to >= 0 && to < n) fill(to);
            else status_.notify(by > 0 ? "The last kind" : "The first kind");
            break;
        }
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open_here(); break;
        default: return false;
    }
    panels_.key_taken();
    status_.redraw();
    return true;
}

void NoteHealthFeature::open_here() {
    const NoteHealthRow row = row_here();
    if (row.problem < 0) return;
    const NoteProblem& p = health_.problems[static_cast<size_t>(row.problem)];
    docs_.open_place(health_.names.folders().whole(p.path), p.line + (p.kind == NoteProblem::kPicture ? 0 : 1), 0);
}

bool NoteHealthFeature::text_now(const std::string& path, std::string* text) const {
    const std::string whole = health_.names.folders().whole(path);
    if (const Doc* d = session_.edit_doc(whole)) return !d->loading && !d->read_only && (*text = d->ed.buf.text(0, d->ed.buf.size()), true);
    std::string why;
    return fs_read_whole(whole, text, &why, kLargest, {});
}

// Those ticked, or else the one at the cursor: put right in the preview,
// the note that links are to be put in asked for first.
void NoteHealthFeature::fix() {
    follow();
    if (checking_) return void(fixing_ = true);  // (the notes have changed: from what they are now)
    std::vector<std::string> keys;
    bool ask = false;
    std::set<size_t> linked;  // (the folders of the notes a link is to be put in to)
    const NoteHealthRow row = row_here();
    const bool ticked = std::ranges::any_of(health_.problems, &NoteProblem::on);
    for (size_t i = 0; i < health_.problems.size(); ++i) {
        const NoteProblem& p = health_.problems[i];
        if (p.fixes.empty() || (ticked ? !p.on : static_cast<i32>(i) != row.problem)) continue;
        keys.push_back(p.key());
        if (p.fixes[p.fix].how == NoteFix::kLinkIn) ask = true, linked.insert(health_.names.folders().of(p.path));
    }
    if (keys.empty()) return status_.notify("Nothing is ticked: x ticks what the cursor is on");
    if (!ask) return preview(keys, {});
    std::vector<std::string> notes, rows;
    const NoteFolders& folders = health_.names.folders();
    for (const NoteNames::One& n : health_.names.notes())
        if (std::ranges::all_of(linked, [&](size_t to) { return folders.sees(n.folder, to); })) notes.push_back(n.path), rows.push_back(folders.size() > 1 ? folders.shown(n.path) : shown(n.path));
    if (notes.empty()) return status_.notify("No note may link to all of those: tick those of one folder at a time", 1);
    status_.choose("Put the links at the end of which note?", std::move(rows), [this, keys, notes](int i) {
        if (i >= 0 && static_cast<size_t>(i) < notes.size()) preview(keys, notes[static_cast<size_t>(i)]);
    });
}

void NoteHealthFeature::preview(const std::vector<std::string>& keys, const std::string& link_in) {
    const std::set<std::string> want(keys.begin(), keys.end());
    std::vector<const NoteProblem*> of;
    for (const NoteProblem& p : health_.problems)
        if (want.contains(p.key())) of.push_back(&p);
    NoteFixes fixes = note_health_fixes(health_, of, link_in, [this](const std::string& path, std::string* text) { return text_now(path, text); });
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    const NoteFolders folders = health_.names.folders();
    for (const auto& [path, edits] : fixes.edits) {
        std::string text;
        if (!text_now(path, &text)) continue;
        std::vector<PlanEdit> as;
        for (const NoteLinkEdit& x : edits) as.push_back({x.from, x.to, x.text, as.size()});
        e->files.push_back({folders.whole(path), plan_places(text, as)});
    }
    for (const std::string& path : fixes.make) {
        std::string why;
        const NoteStart start = notes_.begun(path, {}, &why);
        if (!why.empty()) return status_.notify(why, 2);
        LspFileOp op;
        op.kind = LspFileOp::kCreate;
        op.path = folders.whole(path);
        op.at = e->files.size();
        e->ops.push_back(std::move(op));
        e->files.push_back({folders.whole(path), {{0, 0, 0, 0, start.text}}});
    }
    u64 bytes = 0;
    size_t left = 0;
    for (const std::string& path : fixes.remove) {
        std::error_code ec;
        const u64 size = std::filesystem::file_size(folders.whole(path), ec);
        if (ec || (bytes && bytes + size > kMostDeleted)) {
            left += !ec;
            continue;  // (gone already, or for the next time)
        }
        bytes += size;
        LspFileOp op;
        op.kind = LspFileOp::kDelete;
        op.path = folders.whole(path);
        op.at = e->files.size();
        e->ops.push_back(std::move(op));
    }
    if (!fixes.unread.empty()) status_.notify("Left as they are, as they could not be read: " + session_.files_said(fixes.unread), 1);
    if (left) status_.notify(std::to_string(left) + (left == 1 ? " file is" : " files are") + " left for the next time: undo keeps what is deleted, 512 MB of it at most", 1);
    if (e->empty()) {
        status_.notify("Nothing to change: the notes no longer say that");
        return check();
    }
    RefactorAsk ask;
    ask.title = "Fixes for the notes";
    ask.what = "the fixes for the notes";
    ask.done = "Fixed";
    ask.edit = std::move(e);
    ask.then = [this](bool made) {
        if (!made) return;
        for (NoteProblem& p : health_.problems) p.on = false;
        if (NotesIndex* ix = notes_.index()) ix->look();  // (as the files are now, not as the system gets to say so)
        check();
    };
    refactors_.refactor_show(std::move(ask));
}

}  // namespace blit
