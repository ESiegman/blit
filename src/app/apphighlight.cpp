// Passages of PDFs in notes (apphighlight.hpp).
#include "apphighlight.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "applibrary.hpp"
#include "appnotes.hpp"
#include "apppdf.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesdb.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string shown(const std::string& note) { return note_file(note) ? note.substr(0, note.size() - 3) : note; }

// The notes' links into PDFs: which note, which file (its name alone: it
// may have moved since), and where in it.
struct Kept {
    std::string note, file;
    i64 modified = 0;
    PdfPassage passage;
};
std::vector<Kept> kept_in(NotesDb* db) {
    std::vector<Kept> out;
    if (db)
        db->each_pdf_link([&](const std::string& note, i64 modified, const NoteLink& l) {
            Kept k{note, {}, modified, {}};
            std::string path;
            if (!pdf_link_read(l.target + "#" + l.heading, &path, &k.passage)) return;
            k.file = leaf(path);
            out.push_back(std::move(k));
        });
    return out;
}

}  // namespace

HighlightFeature::HighlightFeature(NotesFeature& notes, LibraryFeature& library, PdfFeature& pdfs, BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks)
    : notes_(notes), library_(library), pdfs_(pdfs), docs_(docs), panels_(panels), status_(status), tasks_(tasks), before_(std::move(notes.on_changed)) {
    notes_.on_changed = [this] {
        if (before_) before_();
        refresh();
    };
    pdfs_.on_opened = [this] { refresh(); };
    pdfs_.on_save = [this](const std::string& path, const PdfPassage& passage, const std::string& text, bool ask) { save(path, passage, text, ask); };
}

HighlightFeature::~HighlightFeature() {
    notes_.on_changed = std::move(before_);
    pdfs_.on_opened = {};
    pdfs_.on_save = {};
}

// The notes' index asked on a worker, what it gives back run here; false
// (and nothing asked, nor said) where there is no notes folder.
bool HighlightFeature::ask_notes(std::function<std::function<void()>(NotesDb*)> ask) {
    const std::string at = notes_.folder();
    if (!at.starts_with('/') || fs_kind(at) != 2) return false;
    NotesIndex* const ix = notes_.index();
    if (!ix) return false;
    ix->look_up([ask = std::move(ask), main = tasks_.main_queue().handle()](NotesDb* db) { main.post(ask(db)); });
    return true;
}

void HighlightFeature::refresh() {
    const std::vector<Doc*> open = docs_.open_docs();
    if (std::ranges::none_of(open, [](const Doc* d) { return d->pdf != nullptr; })) return;
    if (asked_) {
        again_ = true;
        return;
    }
    asked_ = ask_notes([this](NotesDb* db) -> std::function<void()> {
        return [this, kept = kept_in(db)] {
            asked_ = false;
            for (Doc* d : docs_.open_docs()) {
                if (!d->pdf) continue;
                std::vector<PdfPassage> of;
                for (const Kept& k : kept)
                    if (!k.passage.start.empty() && k.file == leaf(d->ed.path)) of.push_back(k.passage);
                pdfs_.passages(*d, of);
            }
            if (std::exchange(again_, false)) refresh();
        };
    });
}

// ---------------------------------------------------------------- saved

// Which note: the one last chosen for this PDF, else the one changed last
// of those that have a link to it, else one with its name.
void HighlightFeature::save(const std::string& path, const PdfPassage& passage, const std::string& text, bool ask) {
    const std::string entry = pdf_passage_entry(text, is_remote(path) ? path : full_path(path), passage), file = leaf(path);
    if (entry.empty()) return;
    if (const auto it = note_.find(file); it != note_.end() && !ask) return put(path, entry, it->second);
    ++saving_;
    auto with = [this, path, entry, file, ask](const std::vector<Kept>& kept, const std::vector<NoteChoice>& notes, const std::vector<std::string>& files) {
        --saving_;
        std::string to = pdf_passage_note(path);
        i64 last = 0;
        for (const Kept& k : kept)
            if (k.file == file && !note_is_template(k.note) && k.modified > last) to = k.note, last = k.modified;
        if (const auto it = note_.find(file); it != note_.end()) to = it->second;
        if (!ask) return put(path, entry, to);
        // (The one it would go to first, there or not.)
        std::vector<std::string> rows{shown(to)}, at{to};
        for (size_t k = 0; k < files.size(); ++k)
            if (files[k] != to) rows.push_back(notes[k].row), at.push_back(files[k]);
        status_.choose("Save the passage to which note?", rows, [this, path, entry, at, file](int i) {
            if (i < 0 || static_cast<size_t>(i) >= at.size()) return;
            note_[file] = at[static_cast<size_t>(i)];
            put(path, entry, at[static_cast<size_t>(i)]);
        });
        status_.choose_typed([this, path, entry, file](const std::string& typed) {
            std::string why;
            const std::string name = note_new_file(typed, &why);
            if (!why.empty()) return status_.notify(why, 1);
            if (name.empty()) return;
            note_[file] = name;
            put(path, entry, name);
        });
        status_.find_ask_footer("A name none has: a new note");
    };
    const bool asked = ask_notes([with, ask](NotesDb* db) -> std::function<void()> {
        std::vector<NoteInfo> notes = db && ask ? db->notes() : std::vector<NoteInfo>();
        for (NoteInfo& n : notes) n.aliases.clear();  // (a row a note)
        std::erase_if(notes, [](const NoteInfo& n) { return note_is_template(n.path); });
        std::vector<std::string> files;
        for (const NoteInfo& n : notes) files.push_back(n.path);
        return [with, kept = kept_in(db), rows = note_choices(notes), files] { with(kept, rows, files); };
    });
    if (!asked) with({}, {}, {});  // (no folder yet: the note makes it)
}

void HighlightFeature::put(const std::string& path, const std::string& entry, const std::string& note) {
    ++saving_;
    notes_.add_entry(entry, note, [this, note, file = leaf(path)](const std::string& wrong) {
        --saving_;
        if (!wrong.empty()) return status_.notify(wrong, 2);
        status_.notify("Saved to the note " + shown(note));
        refresh();  // (the index started, if there was no folder before)
    });
}

// ---------------------------------------------------------------- followed

bool HighlightFeature::follow(const std::string& link) {
    std::string path;
    PdfPassage p;
    if (!pdf_link_read(link, &path, &p)) return false;
    if (path.starts_with("~/"))
        if (const char* home = std::getenv("HOME")) path = home + path.substr(1);
    wanted_ = false;
    if (is_remote(path) || fs_kind(path) == 1) {
        panels_.pdf_open_passage(path, p);
        return true;
    }
    // Not there: where the library has it now, or once it has been looked
    // through again.
    want_path_ = path, want_ = p, wanted_ = true;
    if (find_moved(false)) return true;
    library_.sync(true);
    if (!library_.busy()) find_moved(true);
    else status_.notify("Looking for " + leaf(path) + " in the document library\xE2\x80\xA6");
    return true;
}

void HighlightFeature::library_read() {
    if (wanted_) find_moved(!library_.busy());
}

// The file looked for in the library: by its name (of several, the one
// with the passage, on its page first), or, once all of the library has
// been read (`last`), renamed: by the passage.
bool HighlightFeature::find_moved(bool last) {
    const std::string name = leaf(want_path_), words = pdf_passage_words(want_);
    std::vector<std::string> named = library_.named(name);
    std::erase_if(named, [](const std::string& f) { return fs_kind(f) != 1; });  // (moved on since it was read)
    std::string found;
    if (!words.empty() && (last || !named.empty())) {
        int best = -1;
        for (const auto& [file, page] : library_.having(words)) {
            const bool same = std::ranges::find(named, file) != named.end();
            if ((!named.empty() && !same) || fs_kind(file) != 1) continue;
            if (const int off = std::abs(page - want_.page); best < 0 || off < best) best = off, found = file;
        }
    }
    // (One of its name without the passage may be another document, or a
    // revision: it will do once nothing better can come.)
    if (found.empty() && !named.empty() && (last || words.empty())) found = named[0];
    if (found.empty() && !last) return false;
    wanted_ = false;
    if (found.empty()) {
        status_.notify(library_.any() ? "No " + name + " where the link says, nor in the document library" : "No file " + want_path_ + ", and no document library to look for it in: docs.pdfs in Settings names its folders", 1);
        return true;
    }
    if (named.empty()) status_.notify(name + " is " + leaf(found) + " now: it has the passage");
    panels_.pdf_open_passage(found, want_);
    return true;
}

}  // namespace blit
