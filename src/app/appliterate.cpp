// Literate code in notes (appliterate.hpp).
#include "appliterate.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>

#include "blitstate.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "literate.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 16u << 20;     // a note, or a file of one
constexpr u64 kMostShown = 2u << 20;     // (a larger note has no marks, which are worked out after each edit)
constexpr u32 kQuietMs = 100;
constexpr const char* kHow = "No block of the note names a file. One that does says so after its language: ```cpp file=src/lexer.cpp";

std::string whole(const std::string& path) { return path.empty() || is_remote(path) ? path : full_path(path); }

// A file by one name, whichever links lead to it: what blit's state has it by.
std::string key_of(const std::string& path) {
    if (is_remote(path)) return path;
    std::error_code ec;
    const std::filesystem::path real = std::filesystem::weakly_canonical(path, ec);
    return ec ? path : real.string();
}

std::string home_folder() {
    const char* const home = std::getenv("HOME");
    return home ? home : "";
}

std::string name_of(const std::string& path) { return std::string(path_base(path)); }

// Changes to a text's lines, as an edit to its file.
std::vector<LspTextEdit> as_edits(const std::string& text, const std::vector<std::string>& now) {
    const std::vector<std::string> was = lit_lines(text);
    const std::string end = text.find("\r\n") == std::string::npos ? "\n" : "\r\n";
    std::vector<LspTextEdit> out;
    for (const LitEdit& e : lit_edits(was, now)) {
        LspTextEdit t;
        t.l0 = e.from, t.l1 = e.to;
        for (const std::string& l : e.lines) t.text += l + end;
        if (e.to >= was.size() && !was.empty() && !text.ends_with('\n')) {  // (its last line has no end: what goes after it starts with one)
            const u32 last = static_cast<u32>(was.size()) - 1;
            t.l1 = last, t.c1 = static_cast<u32>(was.back().size());
            if (e.from > last) t.l0 = last, t.c0 = t.c1, t.text.insert(0, end);
        }
        out.push_back(std::move(t));
    }
    return out;
}

}  // namespace

// A file of a note, as both are now.
struct LiterateFeature::File {
    LitFile of;
    std::string path, key;
    std::string text;
    bool there = false;
    std::optional<LitKept> kept;
    LitState state = LitState::kSame;
    std::string wrong;  // it cannot be written, nor read back: why
    const std::string* agreed() const { return kept ? &kept->agreed(of.code.lines) : nullptr; }
};
struct LiterateFeature::Read {
    std::string note, text;  // its path, as its tab has it now (else its file)
    std::vector<File> files;
    const File* file(const std::string& name) const {
        const auto it = std::ranges::find_if(files, [&](const File& f) { return f.of.name == name; });
        return it == files.end() ? nullptr : &*it;
    }
};

// Edits brought back: the note's text with them, the files' where they are
// then another, and what is to be kept of each.
struct LiterateFeature::Edits {
    std::string note;
    struct One {
        const File* file = nullptr;
        std::string text, before;
    };
    std::vector<One> files;
    std::vector<std::string> ask;  // those to be asked about first
    std::string wrong;
    bool again = false;  // a block that is in a file more than once was changed everywhere
};

// What is on show beside a note's blocks.
struct LiterateFeature::Shown {
    u64 revision = ~0ull;
    bool reading = false, again = false;
    std::vector<std::pair<std::string, u32>> said;  // each file's, at the line of its first block
    std::map<std::string, std::unique_ptr<PathWatch>> watches;
    u32 font = ~0u;
    std::vector<GridNote> marks;
    std::vector<std::vector<u32>> cells;
};

LiterateFeature::LiterateFeature(BufferAccess& docs, Status& status, TaskRunner& tasks, InputAccess& input, LspAccess& code, SessionAccess& session, RefactorAccess& refactors, Workspace& workspace)
    : docs_(docs), status_(status), tasks_(tasks), input_(input), code_(code), session_(session), refactors_(refactors), workspace_(workspace) {}
LiterateFeature::~LiterateFeature() = default;

Doc* LiterateFeature::front() const {
    Doc* const d = docs_.front_doc();
    if (!d || d->nb || !d->has_own_text() || d->loading) return nullptr;
    return note_file(d->ed.path) || docs_.doc_language(*d) == "markdown" ? d : nullptr;
}

// A file's text as its tab has it, else as it is on disk.
std::string LiterateFeature::text_of(const std::string& path, bool* open) const {
    if (open) *open = false;
    if (Doc* const d = session_.edit_doc(path); d && !d->loading) {
        if (open) *open = true;
        return d->ed.buf.text(0, d->ed.buf.size());
    }
    std::string text;
    fs_read(path, &text, kMostText);
    return text;
}

bool LiterateFeature::may(const std::string& path) {
    std::string why;
    if (workspace_.may_run(path, &why)) return true;
    status_.notify(why, 1);
    return false;
}

// A note and its files, read by a worker (another machine's by the one that
// reaches it), and what has changed since they last agreed.
void LiterateFeature::read(const std::string& note, std::function<void(const Read&)> then) {
    bool open = false;
    std::string text;
    if (const Doc* const d = session_.edit_doc(note); d && !d->loading) open = true, text = d->ed.buf.text(0, d->ed.buf.size());
    ++under_way_;
    auto work = [this, note, open, text = std::move(text), then = std::move(then)](std::stop_token) mutable -> std::function<void()> {
        auto r = std::make_shared<Read>();
        r->note = note;
        if (!open) fs_read(note, &text, kMostText);
        r->text = std::move(text);
        Literate lit = literate_read(r->text);
        const std::string folder = parent_of(note), home = home_folder(), note_key = key_of(note);
        StateDb* const db = blit_state();
        std::map<std::string, std::string> names;  // (by the file)
        for (LitFile& of : lit.files) {
            File f;
            f.of = std::move(of);
            f.path = literate_path(f.of.name, folder, lit.base, home);
            f.key = f.path.empty() ? std::string() : key_of(f.path);
            const std::string at = "Line " + std::to_string(f.of.line + 1) + ": " + f.of.name;
            const int kind = f.path.empty() ? 0 : fs_kind(f.path);
            f.there = kind == 1;
            if (db && !f.key.empty()) f.kept = literate_kept(*db, f.key);
            if (!f.of.code.wrong.empty()) f.wrong = "Line " + std::to_string(f.of.code.wrong[0].line + 1) + ": " + f.of.code.wrong[0].what;
            else if (f.path.empty()) f.wrong = at + " is not known here: which home folder ~ is";
            else if (f.key == note_key) f.wrong = at + " is the note itself";
            else if (kind == 2) f.wrong = at + " is a folder";
            else if (f.there && !fs_read(f.path, &f.text, kMostText)) f.wrong = at + " cannot be read";
            else if (const auto [other, fresh] = names.try_emplace(f.key, f.of.name); !fresh) f.wrong = at + " and " + other->second + " are one file: name it in one way";
            else if (f.kept && f.kept->note != note) {
                // (Another note's, if there is one that still writes it.)
                std::string theirs;
                if (fs_read(f.kept->note, &theirs, kMostText)) {
                    const Literate o = literate_read(theirs);
                    for (const LitFile& of_o : o.files)
                        if (const std::string p = literate_path(of_o.name, parent_of(f.kept->note), o.base, home); !p.empty() && key_of(p) == f.key) f.wrong = at + " is written by the note " + name_of(f.kept->note) + " too";
                }
            }
            if (f.wrong.empty()) f.state = literate_state(f.of.code.lines, f.there ? &f.text : nullptr, f.agreed());
            r->files.push_back(std::move(f));
        }
        return [this, r, then] {
            if (under_way_) --under_way_;
            then(*r);
        };
    };
    if (!is_remote(note)) tasks_.job(std::move(work));
    else if (!tasks_.remote_errand(std::move(work))) --under_way_;
}

void LiterateFeature::keep(const std::string& file, const std::string& note, const std::string& text, const std::string& before) {
    if (StateDb* const db = blit_state()) literate_keep(*db, file, {note, text, before});
    notes_.clear();
    for (const auto& [id, s] : shown_) s->revision = ~0ull, s->again = s->reading;  // (looked at again)
    status_.redraw();
}

// Why a file cannot be written or read back now ("" it can).
std::string LiterateFeature::in_the_way(const File& f) const {
    if (!f.wrong.empty()) return f.wrong;
    if (const Doc* const d = session_.edit_doc(f.path); d && d->ed.modified()) return f.of.name + " has changes that are not saved: save them first";
    return {};
}

// ---------------------------------------------------------------- written out

void LiterateFeature::write() {
    const Doc* const d = front();
    if (!d) return status_.notify("Open a note first: a Markdown file whose code blocks name files (```cpp file=src/lexer.cpp)", 1);
    if (d->ed.path.empty()) return status_.notify("Save the note first: its files are in folders beside it", 1);
    const std::string path = whole(d->ed.path);
    if (!may(path) || !docs_.front_save()) return;
    read(path, [this](const Read& r) { write_out(r); });
}

void LiterateFeature::write_out(const Read& r) {
    if (r.files.empty()) return status_.notify(kHow, 1);
    std::vector<const File*> out;
    std::string outside;
    asked_note_ = r.note, asked_.clear();
    const std::string folder = parent_of(r.note);
    for (const File& f : r.files) {
        if (const std::string why = in_the_way(f); !why.empty()) return status_.notify("Nothing written. " + why, 1);
        if (f.state == LitState::kSame && (!f.kept || !f.kept->before.empty() || f.kept->text != f.text)) keep(f.key, r.note, f.text);
        if (f.state == LitState::kMissing || f.state == LitState::kNote) out.push_back(&f);
        if (f.state == LitState::kFile || f.state == LitState::kBoth) asked_.push_back(f.of.name);
        if (f.state == LitState::kMissing && !f.kept && !literate_inside(f.path, folder)) outside += "\n" + f.path;
    }
    if (!outside.empty() && !status_.confirm("Make files that are not in the note's folder?\n" + outside, "Write them", "Cancel", true)) return asked_.clear();
    if (out.empty() && asked_.empty()) return status_.notify(r.files.size() == 1 ? r.files[0].of.name + " is as the note has it" : "The note's " + std::to_string(r.files.size()) + " files are as it has them");
    if (!out.empty()) {
        std::string said = put(r, out);
        if (said.empty()) return asked_.clear();
        const size_t rest = r.files.size() - out.size() - asked_.size();
        status_.notify(said + (rest ? "; " + std::to_string(rest) + (rest == 1 ? " was" : " were") + " as the note has " + (rest == 1 ? "it" : "them") : ""));
    }
    ask_next();
}

// The note's code in these files, as one change that can be undone. What was
// done, in words ("": nothing, and it has been said why).
std::string LiterateFeature::put(const Read& r, const std::vector<const File*>& files) {
    FileTx tx{"writing the note's code", 0, {}};
    std::vector<std::string> names, failed;
    for (const File* const f : files) {
        const std::string now = f->there ? lit_edited(f->text, lit_edits(lit_lines(f->text), f->of.code.lines)) : f->of.code.text();
        tx.steps.push_back({f->there ? FileStep::kText : FileStep::kMake, f->path, {}, f->text, now});
        names.push_back(f->of.name);
    }
    if (!session_.files_do(tx, &failed)) return status_.notify("Nothing written: " + session_.files_said(failed), 2), std::string();
    for (size_t k = 0; k < files.size(); ++k) keep(files[k]->key, r.note, tx.steps[k].after);
    session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
    return "Wrote " + session_.files_said(names);
}

// The next of those someone has edited: what is to become of it.
void LiterateFeature::ask_next() {
    if (asked_.empty()) return;
    const std::string name = asked_.front();
    asked_.erase(asked_.begin());
    read(asked_note_, [this, name](const Read& r) {
        const File* const f = r.file(name);
        if (!f || !in_the_way(*f).empty() || (f->state != LitState::kFile && f->state != LitState::kBoth)) return ask_next();
        ask(r, *f);
    });
}

void LiterateFeature::ask(const Read& r, const File& f) {
    u32 conflicts = 0;
    const bool both = f.state == LitState::kBoth && f.kept;
    if (both) (void)literate_merge(f.agreed(), f.of.code.lines, lit_lines(f.text), true, &conflicts);
    enum Do : u8 { kBring, kBringNotes, kLook, kOver, kLookOver, kLeave };
    std::vector<std::string> items;
    std::vector<Do> of;
    const auto add = [&](Do what, std::string said) { of.push_back(what), items.push_back(std::move(said)); };
    const std::string places = std::to_string(conflicts) + (conflicts == 1 ? " place" : " places");
    if (!f.kept) {
        add(kBring, "Take the file's text into the note's blocks");
    } else if (!conflicts) {
        add(kBring, both ? "Keep the changes of both, in the note and in the file" : "Bring the file's edits back to the note");
    } else {
        add(kBring, "Keep the changes of both, the file's in " + places + " where they are not the same");
        add(kBringNotes, "Keep the changes of both, the note's in " + places + " where they are not the same");
    }
    add(kLook, "Look at what that would change in the note");
    add(kOver, "Write over the file with the note's code");
    add(kLookOver, "Look at what that would change in the file");
    add(kLeave, "Leave both as they are");
    // (Said first, for the box cuts a long name off.)
    const std::string prompt = (!f.kept ? "Was there before: " : both ? "Edited here and there: " : "Edited by hand: ") + (f.of.name.size() > 20 ? name_of(f.of.name) : f.of.name);
    status_.choose(prompt, std::move(items), [this, of, note = r.note, name = f.of.name](int i) {
        if (i < 0 || static_cast<size_t>(i) >= of.size()) {
            asked_.insert(asked_.begin(), name);
            status_.notify("Left as " + std::string(asked_.size() == 1 ? "it is: " : "they are: ") + session_.files_said(asked_));
            return asked_.clear();
        }
        const Do what = of[static_cast<size_t>(i)];
        if (what == kLeave) return ask_next();
        read(note, [this, what, name](const Read& now) {
            const File* const g = now.file(name);
            if (!g) return;
            if (const std::string why = in_the_way(*g); !why.empty()) return status_.notify(why, 1);
            if (what == kLookOver) return look_over(now, *g);
            if (what == kOver) {
                if (const std::string said = put(now, {g}); !said.empty()) status_.notify(said + ". \"Undo the last change to files\" brings back what it had");
                return ask_next();
            }
            bring(now, {name}, what == kBringNotes ? kNotes : kFiles, what == kLook);
            if (what != kLook) ask_next();
        });
    });
}

// What writing over the file would change in it, before that is done.
void LiterateFeature::look_over(const Read& r, const File& f) {
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    e->files.push_back({f.path, as_edits(f.text, f.of.code.lines)});
    RefactorAsk a;
    a.title = "Write over " + f.of.name, a.what = "writing the note's code", a.done = "Wrote the note's code", a.edit = e;
    a.then = [this, note = r.note, name = f.of.name](bool made) {
        if (!made) return;
        read(note, [this, name](const Read& now) {  // (all of it, or some of the edits left)
            if (const File* const g = now.file(name); g && g->state == LitState::kSame) keep(g->key, now.note, g->text);
        });
    };
    refactors_.refactor_show(std::move(a));
}

// ---------------------------------------------------------------- brought back

void LiterateFeature::bring_back() {
    if (const Doc* const d = front()) {
        if (d->ed.path.empty()) return status_.notify("Save the note first: its files are in folders beside it", 1);
        return read(whole(d->ed.path), [this](const Read& r) {
            if (r.files.empty()) return status_.notify(kHow, 1);
            std::vector<std::string> names;
            for (const File& f : r.files) names.push_back(f.of.name);
            bring(r, names, kAsk, false);
        });
    }
    const Doc* const d = docs_.front_doc();
    const std::string path = whole(docs_.front_file()), note = d ? note_of(*d) : std::string();
    if (note.empty()) return status_.notify("No note writes this file: a block of one that does names it (```cpp file=" + (path.empty() ? std::string("src/lexer.cpp") : name_of(path)) + ")", 1);
    if (!docs_.front_save()) return;
    read(note, [this, key = key_of(path), note](const Read& r) {
        for (const File& f : r.files)
            if (f.key == key) return bring(r, {f.of.name}, kAsk, false);
        status_.notify("The note " + name_of(note) + " does not name this file any more", 1);
    });
}

LiterateFeature::Edits LiterateFeature::edits_back(const Read& r, const std::vector<std::string>& names, Take take) const {
    Edits out;
    out.note = r.text;
    Literate now = literate_read(r.text);
    for (const std::string& name : names) {
        const File* const f = r.file(name);
        const LitFile* const of = now.file(name);
        if (!f || !of) continue;
        if (out.wrong = in_the_way(*f); !out.wrong.empty()) return out;
        if (!f->there) continue;
        // (Its blocks as the files before it left them.)
        const std::string* const kept = f->kept ? &f->kept->agreed(of->code.lines) : nullptr;
        const LitState state = literate_state(of->code.lines, &f->text, kept);
        if (state != LitState::kFile && state != LitState::kBoth) continue;
        const std::vector<std::string> lines = lit_lines(f->text);
        std::vector<std::string> want = lines;
        if (state == LitState::kBoth) {
            u32 conflicts = 0;
            if (kept) want = literate_merge(kept, of->code.lines, lines, take != kNotes, &conflicts);
            if (take == kAsk && (!kept || conflicts)) {
                out.ask.push_back(name);
                continue;
            }
        }
        const LitBack back = literate_back(out.note, name, want);
        if (!back.why.empty()) {
            out.wrong = name + ", line " + std::to_string(back.line + 1) + " cannot be brought back: " + back.why;
            return out;
        }
        Edits::One one;
        one.file = f;
        one.before = of->code.text();
        one.text = lit_same(back.file, lines) ? f->text : lit_edited(f->text, lit_edits(lines, back.file));
        out.again |= !lit_same(back.file, want);
        out.files.push_back(std::move(one));
        out.note = lit_edited(out.note, back.note);
        now = literate_read(out.note);
    }
    return out;
}

void LiterateFeature::bring(const Read& r, const std::vector<std::string>& names, Take take, bool look) {
    Edits all = edits_back(r, names, take);
    if (!all.wrong.empty()) return status_.notify(all.wrong, 1);
    if (!all.ask.empty()) asked_note_ = r.note, asked_ = all.ask;
    if (all.files.empty()) {
        if (all.ask.empty()) return status_.notify(names.size() == 1 ? "Nothing to bring back: " + names[0] + " is as the note wrote it" : "Nothing to bring back: the files are as the note wrote them");
        return ask_next();
    }
    // (As they were read a moment ago, by a worker.)
    if (text_of(r.note) != r.text) return status_.notify("Nothing changed: the note changed meanwhile", 1);
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    if (all.note != r.text) e->files.push_back({r.note, as_edits(r.text, lit_lines(all.note))});
    std::vector<std::string> said;
    std::vector<std::pair<std::string, LitKept>> kept;
    for (const Edits::One& f : all.files) {
        if (text_of(f.file->path) != f.file->text) return status_.notify("Nothing changed: " + f.file->of.name + " changed meanwhile", 1);
        if (f.text != f.file->text) e->files.push_back({f.file->path, as_edits(f.file->text, lit_lines(f.text))});
        said.push_back(f.file->of.name);
        kept.push_back({f.file->key, {r.note, f.text, f.before}});
    }
    const std::string note = name_of(r.note), again = all.again ? ", in each place that block is in" : "";
    if (look) {
        RefactorAsk a;
        a.title = "Bring " + said[0] + " back to " + note, a.what = "bringing edits back to the note", a.done = "Brought back to " + note, a.note = again, a.edit = e;
        a.then = [this, path = r.note, name = said[0], before = all.files[0].before](bool made) {
            if (!made) return;
            read(path, [this, name, before](const Read& now) {
                if (const File* const g = now.file(name); g && g->state == LitState::kSame) keep(g->key, now.note, g->text, before);
            });
        };
        return refactors_.refactor_show(std::move(a));
    }
    std::string how_much;
    EditHow how;
    how.what = "bringing edits back to the note", how.save = how.keep = true;
    if (!code_.lsp_apply(*e, &how_much, how)) return status_.notify("Not brought back: " + how_much, 2);
    for (auto& [file, k] : kept) keep(file, k.note, k.text, k.before);
    status_.notify("Brought " + session_.files_said(said) + " back to " + note + again);
    if (!all.ask.empty()) ask_next();
}

// ---------------------------------------------------------------- from one to the other

void LiterateFeature::go() {
    Doc* const d = docs_.front_doc();
    if (!d) return;
    const u64 line = docs_.front_cursor_line();
    const u64 col = d->ed.cursor() - d->ed.buf.line_start(line);
    const auto show = [this](const std::string& path, u64 to, i64 at) {
        input_.remember_place();
        docs_.open_at(path, to, static_cast<u64>(std::max<i64>(at, 0)));
    };
    if (front()) {
        if (d->ed.path.empty()) return status_.notify("Save the note first: its files are in folders beside it", 1);
        return read(whole(d->ed.path), [this, line, col, show](const Read& r) {
            if (r.files.empty()) return status_.notify(kHow, 1);
            const NoteCode code(r.text, note_read(r.text));
            const std::optional<u32> block = code.at_line(static_cast<u32>(line));
            if (!block) return status_.notify("Put the cursor in a block of the note's code", 1);
            for (const File& f : r.files) {
                if (std::ranges::none_of(f.of.code.parts, [&](const NoteCodeOut::Part& p) { return p.block == *block; })) continue;
                if (!f.wrong.empty()) return status_.notify(f.wrong, 1);
                if (!f.there) return status_.notify(f.of.name + " is not written yet: \"Write the note's code to its files\" does", 1);
                const std::vector<std::string> now = lit_lines(text_of(f.path));
                const u32 to = literate_line(f.of, now, static_cast<u32>(line)).value_or(0);
                const std::optional<LitPlace> back = literate_place(r.text, f.of, now, to);
                return show(f.path, to, static_cast<i64>(col) - (back ? back->shift : 0));
            }
            status_.notify("This block is in no file: neither it, nor one that includes it, names one", 1);
        });
    }
    const std::string path = whole(docs_.front_file()), note = note_of(*d);
    if (note.empty()) return status_.notify("No note writes this file", 1);
    read(note, [this, key = key_of(path), path, note, line, col, show](const Read& r) {
        for (const File& f : r.files) {
            if (f.key != key) continue;
            if (const std::optional<LitPlace> to = literate_place(r.text, f.of, lit_lines(text_of(path)), static_cast<u32>(line))) return show(note, to->line, static_cast<i64>(col) + to->shift);
        }
        status_.notify("The note " + name_of(note) + " does not name this file any more", 1);
    });
}

bool LiterateFeature::follow(u64 at, bool peek) {
    const Doc* const d = front();
    if (!d) return false;
    const Buffer& buf = d->ed.buf;
    const u64 line = buf.line_of(std::min(at, buf.size()));
    const std::string name(note_code_reference(buf.text(buf.line_start(line), std::min<u64>(d->ed.line_end(line) - buf.line_start(line), 1000))));
    if (name.empty()) return false;
    const std::string text = buf.text(0, buf.size());
    const NoteCode code(text, note_read(text));
    if (!code.at_line(static_cast<u32>(line))) return false;
    const std::vector<u32> to = code.named(name);
    if (to.empty()) return status_.notify("The note has no block named " + name + " (```cpp name=" + name + ")", 1), true;
    const u32 there = code.blocks()[to[0]].cell.line + 1;
    if (peek) {
        LspLocation l;
        l.path = whole(d->ed.path), l.line = there;
        code_.peek_show(l);
        return true;
    }
    input_.remember_place();
    docs_.open_at(d->ed.path, there, 0);
    if (to.size() > 1) status_.notify(name + " is " + std::to_string(to.size()) + " blocks, one after another: this is the first");
    return true;
}

// Worked out here and now, for a build's end counts them. A note, or a file,
// on another machine is not waited for: the note as its tab has it, the file
// as it was written.
void LiterateFeature::problems(std::vector<BuildProblem>* found) {
    StateDb* const db = blit_state();
    if (!db || found->empty()) return;
    struct Known {
        std::string note, text, name;
        LitFile file;
        std::vector<std::string> now;
        std::map<u32, std::optional<LitPlace>> lines;
    };
    std::map<std::string, std::optional<Known>> files;
    const auto known = [&](const std::string& path) -> Known* {
        const auto [it, fresh] = files.try_emplace(path);
        if (!fresh || path.empty()) return it->second ? &*it->second : nullptr;
        const std::string key = key_of(path);
        const std::string note = literate_note(*db, key);
        if (note.empty()) return nullptr;
        bool open = false;
        Known k;
        k.note = note;
        if (!is_remote(note)) k.text = text_of(note);
        else if (const Doc* const d = session_.edit_doc(note); d && !d->loading) k.text = d->ed.buf.text(0, d->ed.buf.size());
        const Literate lit = literate_read(k.text);
        for (const LitFile& f : lit.files)
            if (const std::string p = literate_path(f.name, parent_of(note), lit.base, home_folder()); !p.empty() && key_of(p) == key) k.file = f;
        if (k.file.code.lines.empty()) return nullptr;
        const std::optional<LitKept> kept = is_remote(path) ? literate_kept(*db, key) : std::nullopt;
        k.now = lit_lines(kept ? kept->text : text_of(path, &open));
        it->second = std::move(k);
        return &*it->second;
    };
    const auto lead = [&](std::string* path, u32* line, u32* col) {
        Known* const k = *line ? known(*path) : nullptr;
        if (!k) return false;
        const auto [it, fresh] = k->lines.try_emplace(*line);
        if (fresh) it->second = literate_place(k->text, k->file, k->now, *line - 1);
        if (!it->second) return false;
        *path = k->note, *line = it->second->line + 1;
        if (*col) *col = static_cast<u32>(std::max<i64>(static_cast<i64>(*col) + it->second->shift, 1));
        return true;
    };
    for (BuildProblem& p : *found) {
        BuildNote was{p.path, p.line, p.col, "in the file the note writes"};
        for (BuildNote& n : p.notes) (void)lead(&n.path, &n.line, &n.col);
        if (lead(&p.path, &p.line, &p.col)) p.notes.push_back(std::move(was));
    }
}

void LiterateFeature::moved(const std::vector<std::pair<std::string, std::string>>& moves) {
    StateDb* const db = blit_state();
    if (!db) return;
    for (const auto& [from, to] : moves) {
        literate_moved(*db, from, to);
        if (const std::string a = key_of(from), b = key_of(to); a != from || b != to) literate_moved(*db, a, b);
    }
    notes_.clear();
    for (const auto& [id, s] : shown_) s->revision = ~0ull, s->again = s->reading;
}

// ---------------------------------------------------------------- what is on show

std::string LiterateFeature::note_of(const Doc& d) {
    if (d.ed.path.empty() || !d.title.empty() || d.nb || note_file(d.ed.path)) return {};
    const auto [it, fresh] = notes_.try_emplace(d.ed.path);
    if (fresh)
        if (StateDb* const db = blit_state()) it->second = literate_note(*db, key_of(whole(d.ed.path)));
    return it->second;
}

// How each file and its blocks differ, worked out again after an edit to
// either (each file is watched).
void LiterateFeature::look(const Doc& d, Shown& s) {
    if (s.reading) return void(s.again = true);
    s.reading = true, s.again = false;
    read(whole(d.ed.path), [this, id = d.id, revision = d.ed.revision()](const Read& r) {
        const auto it = shown_.find(id);
        if (it == shown_.end()) return;
        Shown& now = *it->second;
        now.reading = false;
        now.said.clear(), now.marks.clear(), now.cells.clear();
        now.revision = now.again ? ~0ull : revision;
        for (const File& f : r.files) {
            const char* const said = !f.wrong.empty()                 ? ""
                                     : f.state == LitState::kMissing ? "\xE2\x97\x8B not written yet"
                                     : f.state == LitState::kNote    ? "\xE2\x9F\xB3 changed since it was written"
                                     : f.state == LitState::kFile    ? "\xE2\x9F\xB3 edited in the file"
                                     : f.state == LitState::kBoth    ? f.kept ? "\xE2\x9F\xB3 changed here and in the file" : "\xE2\x9F\xB3 another file is there"
                                                                     : "";
            const std::string wrong = f.wrong.empty() ? std::string() : "\xE2\x9C\x97 " + f.wrong;
            if (*said || !wrong.empty()) now.said.emplace_back(*said ? said : wrong, f.of.line);
        }
        now.font = ~0u;
        watch(id, now, r);
        status_.redraw();
    });
}

void LiterateFeature::watch(u64 doc, Shown& s, const Read& r) {
    std::map<std::string, std::unique_ptr<PathWatch>> now;
    for (const File& f : r.files) {
        if (f.path.empty() || is_remote(f.path)) continue;
        if (const auto was = s.watches.find(f.path); was != s.watches.end()) {
            now[f.path] = std::move(was->second);
            continue;
        }
        PathWatchSpec spec;
        spec.path = f.path, spec.quiet_ms = kQuietMs;
        spec.notify = [this, doc, path = f.path, main = tasks_.main_queue().handle()] {
            main.post([this, doc, path] {
                const auto it = shown_.find(doc);
                if (it == shown_.end()) return;
                if (const auto w = it->second->watches.find(path); w != it->second->watches.end() && w->second) (void)w->second->take();
                if (const Doc* const d = docs_.find_doc(doc)) look(*d, *it->second);
            });
        };
        now[f.path] = std::make_unique<PathWatch>(std::move(spec));
        s.revision = ~0ull;  // (looked at once more: it may have changed before it was watched)
    }
    s.watches = std::move(now);
}

void LiterateFeature::marks(FrameDesc& fd, Font& font) {
    std::set<u64> open;
    if (!shown_.empty())
        for (const Doc* const d : docs_.open_docs()) open.insert(d->id);
    std::erase_if(shown_, [&](const auto& s) { return !open.contains(s.first); });
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* const d = docs_.find_doc(g.doc);
        if (!d || d->nb || !d->has_own_text() || d->loading || d->ed.path.empty() || d->ed.buf.size() > kMostShown || !note_file(d->ed.path)) continue;
        std::unique_ptr<Shown>& of = shown_[d->id];
        if (!of) of = std::make_unique<Shown>();
        Shown& s = *of;
        if (s.revision != d->ed.revision() && !s.reading) {
            if (s.said.empty() && d->ed.buf.text(0, d->ed.buf.size()).find("file=") == std::string::npos) s.revision = d->ed.revision();
            else look(*d, s);
        }
        if (s.font != font.generation()) {
            s.font = font.generation();
            s.marks.clear(), s.cells.clear();
            for (const auto& [said, line] : s.said) {
                const Ink ink = said.starts_with("\xE2\x97\x8B") ? ink::kMuted : ink::kWarning;
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 160), 1);
                box.put(font, 0, 0, said, ink.ink, ink.style);
                s.cells.push_back(std::move(box.cells));
                s.marks.push_back({line, 0, nullptr, static_cast<u32>(s.cells.back().size())});
            }
            for (size_t k = 0; k < s.marks.size(); ++k) s.marks[k].cells = s.cells[k].data();
        }
        if (s.marks.empty()) continue;
        std::vector<GridNote>& all = marks_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        for (GridNote m : s.marks) {
            // (While an edit is still being looked at: on the lines that are such a block's.)
            if (m.line >= d->ed.buf.line_count() || d->ed.buf.text(d->ed.buf.line_start(m.line), std::min<u64>(d->ed.line_end(m.line) - d->ed.buf.line_start(m.line), 1000)).find("file=") == std::string::npos) continue;
            m.col = d->ed.col_between(d->ed.buf.line_start(m.line), d->ed.line_end(m.line)) + 3;
            if (g.wrap_cols) m.count = std::min(m.count, g.wrap_cols - std::min(g.wrap_cols, m.col));  // (not over the scroll bar)
            if (m.count && std::ranges::none_of(all, [&](const GridNote& o) { return o.line == m.line; })) all.push_back(m);
        }
        g.notes = all;
    }
}

// For the tests: what is said beside the front note's blocks; else the note
// the file in front is from.
std::string LiterateFeature::dump() {
    const Doc* const d = docs_.front_doc();
    if (!d) return "none";
    if (const std::string note = note_of(*d); !note.empty()) return "from " + name_of(note);
    const auto it = shown_.find(d->id);
    std::string out;
    if (it != shown_.end())
        for (const auto& [said, line] : it->second->said) out += (out.empty() ? "" : " | ") + std::to_string(line + 1) + ": " + said.substr(4);
    return out.empty() ? "none" : out;
}

}  // namespace blit
