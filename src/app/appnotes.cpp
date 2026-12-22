// Notes in the app (appnotes.hpp): the notes folder's index, started when
// it is first asked for, and "Find in notes…".
#include "appnotes.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "config.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "notesindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostFound = 200;  // notes, for one question
constexpr size_t kLongName = 40;    // a longer one does not move the others' lines over

// A note as a row has it: its path from the notes folder, without .md.
std::string shown(const std::string& path) { return note_file(path) ? path.substr(0, path.size() - 3) : path; }

size_t letters(const std::string& s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

}  // namespace

NotesFeature::NotesFeature(BufferAccess& docs, Status& status, Workspace& workspace, TaskRunner& tasks)
    : docs_(docs), status_(status), workspace_(workspace), tasks_(tasks) {}
NotesFeature::~NotesFeature() = default;

// notes.folder as a whole path, "~" the home folder.
std::string NotesFeature::folder() const {
    std::string f = workspace_.config().notes_folder;
    if (f == "~" || f.starts_with("~/"))
        if (const char* home = std::getenv("HOME")) f = home + f.substr(1);
    while (f.size() > 1 && f.ends_with('/')) f.pop_back();
    return f;
}

NotesIndex* NotesFeature::index() {
    const std::string at = folder(), named = workspace_.config().notes_folder;
    const char* wrong = is_remote(at) ? " is on another machine: notes are read from this one" : !at.starts_with('/') ? " should be a whole path (or start with ~/)" : nullptr;
    if (at.empty() || wrong) {
        index_.reset();
        status_.notify(at.empty() ? "No notes folder: notes.folder in Settings names it" : "notes.folder: " + named + wrong, 1);
        return nullptr;
    }
    if (fs_kind(at) != 2) {
        index_.reset();
        status_.notify("There is no notes folder " + named + " yet: make it, or name another with notes.folder in Settings", 1);
        return nullptr;
    }
    if (!index_ || index_->folder() != at) {
        index_.reset();
        // (What it says comes from its threads: to the main one, which
        // looks whether it is still the index asked.)
        index_ = std::make_unique<NotesIndex>(at, notes_db_path(cache_dir(), at), [this, main = tasks_.main_queue().handle()] { main.post([this] { changed(); }); });
    }
    return index_.get();
}

void NotesFeature::saved(const std::string& path) {
    if (index_ && note_file(path)) index_->saved(full_path(path));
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
            docs_.open_at(index_->folder() + "/" + h.path, h.line, h.col);
        });
    box_ = box;
    status_.find_ask_footer(index_->status());
}

void NotesFeature::ask(const std::shared_ptr<Box>& box) {
    if (!index_) return;
    box->asked = ++asked_;
    index_->ask([this, asked = asked_, typed = box->typed, weak = std::weak_ptr<Box>(box), main = tasks_.main_queue().handle()](NotesDb* db) {
        std::vector<NoteHit> hits;
        if (db) db->find(notes_query(typed), kMostFound, &hits);
        main.post([this, asked, weak, hits = std::move(hits)]() mutable {
            const std::shared_ptr<Box> b = weak.lock();  // (the box may be shut by now)
            if (!b || b->asked != asked) return;
            std::vector<std::string> rows;
            for (const NoteHit& h : hits) rows.push_back(shown(h.path) + (h.text.empty() ? "" : ":" + std::to_string(h.line + 1)));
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

// The index says something else now: asked again, if the box is open.
void NotesFeature::changed() {
    const std::shared_ptr<Box> box = box_.lock();
    if (!box || !index_) return;
    status_.find_ask_footer(index_->status());
    ask(box);
}

bool NotesFeature::busy() const {
    const std::shared_ptr<Box> box = box_.lock();
    return index_ && (index_->busy() || index_->asking() || (box && box->told != box->asked));
}

// (The tests.) "status": what the index holds or is doing; "start": it is
// started; "find:TYPED": what is found, each as NOTE:LINE.
std::string NotesFeature::dump(const std::string& what) {
    if (what == "start") return index() ? "started" : "none";
    if (!index_) return "no index";
    if (what.starts_with("find:")) {
        std::string err;
        const std::unique_ptr<NotesDb> db = NotesDb::open(index_->folder(), notes_db_path(cache_dir(), index_->folder()), &err);
        std::vector<NoteHit> hits;
        if (!db || !db->find(notes_query(what.substr(5)), kMostFound, &hits)) return "failed " + err;
        std::string out;
        for (const NoteHit& h : hits) out += (out.empty() ? "" : " | ") + shown(h.path) + ":" + std::to_string(h.line + 1);
        return out.empty() ? "none" : out;
    }
    return index_->status();
}

}  // namespace blit
