// Comments put into notes (appcodenotes.hpp). The note is written first and
// the code changed after it, so a comment is never in neither. What ties
// the two is the id in both (codenotes.hpp): from the code, the notes'
// index says which note has it now; from the note, the file is searched for
// it, then the files around it.
#include "appcodenotes.hpp"

#include <algorithm>

#include "appnotelinks.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notelinks.hpp"
#include "notesdb.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 4u << 20;  // (a larger file has no signs: it is read again at each edit)

std::string whole(const std::string& path) { return is_remote(path) ? path : full_path(path); }

bool code_text(const Doc& d) { return d.title.empty() && !d.ed.path.empty() && !d.loading && d.has_own_text() && !d.hex && !note_file(d.ed.path); }

}  // namespace

CodeNotesFeature::CodeNotesFeature(NotesFeature& notes, NoteLinksFeature& links, BufferAccess& docs, Status& status, TaskRunner& tasks, InputAccess& input, LspAccess& code)
    : notes_(notes), links_(links), docs_(docs), status_(status), tasks_(tasks), input_(input), code_(code) {
    links_.on_code = [this](const CodeNotePlace& to, bool peek, const std::string& from) { go_code(to, peek, from); };
}
CodeNotesFeature::~CodeNotesFeature() { links_.on_code = {}; }

// ---------------------------------------------------------------- put into a note

void CodeNotesFeature::put(bool move) {
    Doc* d = docs_.front_doc();
    if (!d || docs_.front_file().empty() || !code_text(*d)) return status_.notify("Open a saved file of code first: a comment in it goes to a note, with a link to that file", 1);
    if (d->read_only) return status_.notify("This file is read only: the link to the note could not be left in it", 1);
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    Going g;
    g.lang = docs_.doc_language(*d);
    const std::optional<CodeComment> c = code_comment_at(text, code_style(g.lang), d->ed.cursor());
    if (!c) return status_.notify("There is no comment on this line");
    if (c->text.empty()) return status_.notify(code_note_marks(std::string_view(text).substr(c->from, c->to - c->from)).empty() ? "This comment says nothing" : "This comment is in a note already: only its link is here");
    if (!code_note_edit(text, code_style(g.lang), *c, code_note_mark({}, "aaaa"), move)) return status_.notify("No link to a note can be left here: this language has no comment for it", 1);
    g.doc = d->id, g.path = whole(d->ed.path), g.comment = *c, g.move = move;
    g.was = text.substr(c->from, c->to - c->from);
    g.line = d->ed.buf.line_of(c->from);
    notes_.choose_note(move ? "Move the comment to which note?" : "Copy the comment to which note?", "A name none has: a new note", last_,
                       [this, g](const std::string& file, const std::string& link) { put_in(g, file, link); });
}

void CodeNotesFeature::put_in(const Going& g, const std::string& file, const std::string& link) {
    const std::string id = code_note_id();
    ++under_way_;
    notes_.add_entry(code_note_entry(g.path, g.line, id, g.comment.text), file, [this, g, file, mark = code_note_mark(link, id)](const std::string& wrong) {
        if (under_way_) --under_way_;
        if (!wrong.empty()) return status_.notify(wrong, 2);
        last_ = file;
        leave_link(g, file, mark);
    });
}

// The note has it: the link left in the code, if the comment is still there.
void CodeNotesFeature::leave_link(const Going& g, const std::string& file, const std::string& mark) {
    Doc* d = docs_.find_doc(g.doc);
    const std::string text = d && !d->loading ? d->ed.buf.text(0, d->ed.buf.size()) : std::string();
    const CodeStyle& style = code_style(g.lang);
    std::optional<CodeComment> c;
    if (d && text.compare(std::min<size_t>(g.comment.from, text.size()), g.was.size(), g.was) == 0) c = code_comment_at(text, style, g.comment.from);
    const std::optional<TextChange> e = c && c->from == g.comment.from && c->to == g.comment.to ? code_note_edit(text, style, *c, mark, g.move) : std::nullopt;
    bool left = false;
    if (e) {
        if (docs_.front_id() != g.doc) docs_.show_doc(g.doc);
        // (The cursor on the link, or where it was.)
        left = docs_.front_changes({*e}, {g.move ? e->at + e->with.find(mark) : d->ed.cursor()});
    }
    if (!left) return status_.notify("The comment is in the note " + notes_.folders().shown(file) + ", but the code has changed since: " + mark + " in a comment there links to it", 1);
    status_.notify((g.move ? "Moved to the note " : "Copied to the note ") + notes_.folders().shown(file));
}

// ---------------------------------------------------------------- followed

bool CodeNotesFeature::follow(u64 at, bool peek, bool line) {
    Doc* d = docs_.front_doc();
    if (!d || !code_text(*d)) return false;
    at = std::min(at, d->ed.buf.size());
    const u64 n = d->ed.buf.line_of(at), start = d->ed.buf.line_start(n);
    if (d->ed.line_end(n) - start > 100'000) return false;
    const std::vector<CodeNoteMark> marks = code_note_marks(d->ed.buf.text(start, d->ed.line_end(n) - start));
    for (const CodeNoteMark& m : marks)
        if (start + m.from <= at && at < start + m.to) return go_note(m, peek), true;
    if (!line || marks.empty()) return false;
    go_note(marks[0], peek);
    return true;
}

void CodeNotesFeature::show(const std::string& path, u64 line, bool peek) {
    if (peek) {
        LspLocation at;
        at.path = path;
        at.line = static_cast<u32>(line);
        return code_.peek_show(at);
    }
    input_.remember_place();
    docs_.open_at(path, line, 0);
}

void CodeNotesFeature::go_note(const CodeNoteMark& mark, bool peek) {
    NotesIndex* ix = notes_.index();
    if (!ix) return;
    ++under_way_;
    ix->read([this, mark, peek, main = tasks_.main_queue().handle()] {
        main.post([this, mark, peek, main] {
            NotesIndex* now = notes_.index();
            if (!now) return void(under_way_ -= under_way_ ? 1 : 0);
            now->look_up([this, mark, peek, main, folders = now->folders()](NotesAll* db) {
                At at;
                std::string named;  // (the note of the name in the link, where no note has the id)
                if (db) {
                    db->code_links([&](const std::string& note, u32 line, const CodeNotePlace& p) {
                        if (p.id == mark.id && at.note.empty()) at = {note, line};
                    });
                    NoteLink l;
                    l.target = mark.name, l.wiki = true;
                    const NoteNames names(db->notes(), folders.all_linked());  // (code is in none of them: it may name any)
                    if (const i32 i = mark.name.empty() ? -1 : names.find(l, {}); i >= 0) named = names.notes()[static_cast<u32>(i)].path;
                }
                main.post([this, mark, peek, folders, at, named] {
                    if (under_way_) --under_way_;
                    if (!at.note.empty()) return show(folders.whole(at.note), at.line, peek);
                    if (named.empty()) return status_.notify("No note has this comment" + (mark.name.empty() ? std::string() : ", and there is no note \"" + mark.name + "\""), 1);
                    show(folders.whole(named), 0, peek);
                    status_.notify("The note " + folders.shown(named) + " has no link to this comment now", 1);
                });
            });
        });
    });
}

// From a note: the line that has the id, wherever it is now.
// (`from`: that note's file. One of a folder that may not run anything has
// nothing looked for: that runs git there, on another machine it may be.)
void CodeNotesFeature::go_code(const CodeNotePlace& to, bool peek, const std::string& from) {
    const std::string path = whole(to.path);
    for (Doc* d : docs_.open_docs())  // (as it is here, saved or not)
        if (code_text(*d) && whole(d->ed.path) == path)
            for (const CodeNoteMark& m : code_note_marks(d->ed.buf.text(0, d->ed.buf.size())))
                if (m.id == to.id) return show(path, m.line, peek);
    if (std::string why; !notes_.may_run(from, &why)) {
        if (!is_remote(path) && fs_kind(path) != 1) return status_.notify("There is no file " + path + " now", 1);
        show(path, to.line, peek);
        return status_.notify("This is the line the comment was on: it was not looked for. " + why, 1);
    }
    std::string host, there = path;
    if (is_remote(path)) (void)split_remote(path, &host, &there);
    ++under_way_;
    tasks_.host_run(host, code_note_search(there, to.id), {}, [this, to, peek, path, host, there](int status, const std::string& out, const std::string& err) {
        if (under_way_) --under_way_;
        const CodeNoteFound f = code_note_found(out, there);
        const std::string name(path_base(path));
        if (!f.path.empty()) {
            show(host.empty() ? f.path : remote_path(host, f.path), f.line, peek);
            if (f.path != there) status_.notify("Moved: it is in " + std::string(path_base(f.path)) + " now, not in " + name);
            return;
        }
        if (!f.there) return status_.notify(!host.empty() && status != 0 ? name + " could not be looked for on " + host + ": " + std::string(str_trim(err)) : "There is no file " + path + " now, and no link to this note in the files around it", 1);
        show(path, to.line, peek);
        status_.notify("The link to this note is not in " + name + " now: this is the line it was on", 1);
    });
}

// ---------------------------------------------------------------- shown in the code

void CodeNotesFeature::ask_known() {
    // (Quietly: a file with such links may be another person's, whose notes are not here.)
    if (asked_ || known_at_ == notes_.changes() || fs_kind(notes_.folder()) != 2) return;
    NotesIndex* ix = notes_.index();
    if (!ix) return;
    asked_ = true;
    known_at_ = notes_.changes();
    ++under_way_;
    ix->look_up([this, main = tasks_.main_queue().handle()](NotesAll* db) {
        std::map<std::string, At> found;
        if (db) db->code_links([&](const std::string& note, u32 line, const CodeNotePlace& p) { found.try_emplace(p.id, At{note, line}); });
        main.post([this, found = std::move(found)]() mutable {
            if (under_way_) --under_way_;
            asked_ = false;
            known_ = std::move(found);
            ++gen_;
            status_.redraw();
        });
    });
}

void CodeNotesFeature::sync() {
    bool any = false;
    std::map<u64, Seen> now;
    for (Doc* d : docs_.open_docs()) {
        if (!code_text(*d) || d->ed.buf.size() > kTextMost) continue;
        const auto was = seen_.find(d->id);
        Seen s = was == seen_.end() ? Seen{} : std::move(was->second);
        if (s.revision != d->ed.revision() || s.openings != d->ed.openings()) {
            s.revision = d->ed.revision(), s.openings = d->ed.openings();
            const bool had = !s.marks.empty();
            s.marks = code_note_marks(d->ed.buf.text(0, d->ed.buf.size()));
            if (had || !s.marks.empty()) ++gen_;
        }
        any = any || !s.marks.empty();
        now.emplace(d->id, std::move(s));
    }
    seen_ = std::move(now);
    if (any) ask_known();
}

// A pilcrow beside a line whose comment is in a note that is there.
u32 CodeNotesFeature::gutter(const Doc& d, u64 line, Font& font) const {
    const auto it = seen_.find(d.id);
    if (it == seen_.end()) return 0;
    for (const CodeNoteMark& m : it->second.marks)
        if (m.line == line && known_.contains(m.id)) return (font.glyph(0xB6) & (Font::kWide - 1)) | (kInkAccent << kCellInkShift);
    return 0;
}

std::string CodeNotesFeature::dump() {
    sync();
    const Doc* d = docs_.front_doc();
    const auto it = d ? seen_.find(d->id) : seen_.end();
    std::string out;
    if (it != seen_.end())
        for (const CodeNoteMark& m : it->second.marks) {
            const auto k = known_.find(m.id);
            out += (out.empty() ? "" : " | ") + std::to_string(m.line + 1) + " " + m.name + " " + (k == known_.end() ? std::string("no note") : notes_.folders().shown(k->second.note) + ":" + std::to_string(k->second.line + 1));
        }
    return out.empty() ? "none" : out;
}

}  // namespace blit
