// The queries in notes, in the app (appnotequeries.hpp).
#include "appnotequeries.hpp"

#include <algorithm>
#include <utility>

#include "appnotelinks.hpp"
#include "appnoteresults.hpp"
#include "appnotes.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "noteembed.hpp"
#include "notefiles.hpp"
#include "notequery.hpp"
#include "notequeryrun.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textchange.hpp"

namespace blit {

namespace {
constexpr u64 kPauseNs = 400'000'000;  // typing stopped this long before a mistake is pointed at
constexpr size_t kFenceBytes = std::string_view(kNoteQueryFence).size();
}  // namespace

NoteQueriesFeature::NoteQueriesFeature(NotesFeature& notes, NoteLinksFeature& links, BufferAccess& docs, BuildAccess& build, Status& status, TaskRunner& tasks)
    : notes_(notes), links_(links), docs_(docs), build_(build), status_(status), tasks_(tasks), known_(std::make_shared<const Known>()) {}
NoteQueriesFeature::~NoteQueriesFeature() = default;

bool NoteQueriesFeature::is(const std::string& block) { return block.starts_with(kNoteQueryFence); }

// ---------------------------------------------------------------- shown

// (The same block in two notes of a folder is one query.)
std::string NoteQueriesFeature::key_of(const std::string& note, const std::string& block) const {
    const NoteFolders& f = notes_.folders();
    return f.key(f.of(notes_.inside(note))) + "\n" + block;
}

std::function<std::string(const std::string&)> NoteQueriesFeature::shown(const std::string& note) const {
    return [known = known_, top = key_of(note, {})](const std::string& block) -> std::string {
        if (const auto it = known->find(top + block); it != known->end()) return *it->second;
        return "*Reading the notes\xE2\x80\xA6*";
    };
}

u64 NoteQueriesFeature::gen(const std::string& block, const std::string& note) const {
    const auto it = entries_.find(key_of(note, block));
    return it == entries_.end() ? 0 : it->second.gen;
}

void NoteQueriesFeature::want(u64 view, const std::vector<std::string>& blocks, const std::string& note) {
    std::set<std::string> keys;
    for (const std::string& b : blocks) keys.insert(key_of(note, b));
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!keys.contains(it->first)) it->second.views.erase(view);
        it = it->second.views.empty() ? entries_.erase(it) : std::next(it);
    }
    for (const std::string& b : blocks) {
        const std::string key = key_of(note, b);
        const auto [it, fresh] = entries_.try_emplace(key);
        it->second.views.insert(view);
        if (!fresh) continue;
        it->second.block = b.substr(kFenceBytes), it->second.in = notes_.inside(note);
        read(key);
    }
}

NoteQueryAsk NoteQueriesFeature::ask_of(const std::string& block, const std::string& in) {
    if (const u64 now = notes_.stamp(); !unsaved_ || unsaved_at_ != now) unsaved_ = std::make_shared<const std::map<std::string, std::string>>(notes_.unsaved()), unsaved_at_ = now;
    return {block, in, unsaved_, note_today()};
}

bool NoteQueriesFeature::busy() const {
    return behind_ || asking_ || due_ns_ || std::ranges::any_of(entries_, [](const auto& e) { return e.second.reading != nullptr; }) ||
           std::ranges::any_of(open_, [](const auto& o) { return o.second.reading != nullptr; });
}

void NoteQueriesFeature::read(const std::string& key) {
    Entry& e = entries_[key];
    NotesIndex* const index = notes_.index_there();
    if (!index) return;
    e.reading = index, e.stamp = notes_.stamp();
    index->query([this, key, ask = ask_of(e.block, e.in), more = index->busy(), main = tasks_.main_queue().handle()](NotesAll* db) {
        const NoteFolders folders = db ? db->folders() : NoteFolders();
        std::string md = note_query_markdown(note_query_ask(db, ask), ask.block, folders, ask.today, true);
        if (more) md += "\n*The notes are still being read*\n";
        main.post([this, key, md = std::move(md)]() mutable {
            const auto it = entries_.find(key);
            if (it == entries_.end()) return;
            Entry& got = it->second;
            got.reading = nullptr;
            if (got.said && *got.said == md) return;
            got.said = std::make_shared<const std::string>(std::move(md)), got.gen = ++gens_;
            Known all;
            for (const auto& [k, x] : entries_)
                if (x.said) all.emplace(k, x.said);
            known_ = std::make_shared<const Known>(std::move(all));
            status_.redraw();
        });
    });
}

// ---------------------------------------------------------------- as notes change

void NoteQueriesFeature::tick() {
    const u64 stamp = notes_.stamp();
    behind_ = false;
    if (!entries_.empty()) {
        const NotesIndex* const index = notes_.index_there();
        const std::string day = note_today();
        const bool other = std::exchange(day_, day) != day;
        std::erase_if(entries_, [&](auto& kept) {  // (those of previews closed since)
            std::erase_if(kept.second.views, [&](u64 v) { return !(v & NoteResultsFeature::kSplit) && !docs_.find_doc(v); });
            return kept.second.views.empty();
        });
        for (auto& [key, e] : entries_) {
            if (other) e.stamp = ~stamp;
            if (e.reading == index && e.reading) continue;  // (asked again once it has been answered)
            e.reading = nullptr;
            if (!index || e.stamp == stamp) continue;
            // (A note just saved is not in the index yet: what it said before is not shown for that moment.)
            if (e.said && index->busy()) behind_ = true;
            else read(key);
        }
    }
    std::set<u64> there;
    due_ns_ = 0;
    const u64 now = now_ns();
    for (Doc* const d : docs_.open_docs()) {
        if (!d->title.empty() || d->loading || !note_file(d->ed.path) || is_remote(d->ed.path) || d->drawn_over()) continue;
        Open& o = open_[d->id];
        if (o.path != d->ed.path) o = {}, o.path = d->ed.path, o.in = notes_.inside(full_path(o.path));
        if (o.in.empty()) continue;
        there.insert(d->id);
        if (o.revision != d->ed.revision()) {
            const bool first = o.revision == ~0ull;
            o.revision = d->ed.revision(), o.due_ns = first ? now : now + kPauseNs;
        } else if (o.may && o.stamp != stamp && !o.due_ns) {  // (another note may have what a query of this one names)
            o.due_ns = now + kPauseNs;
        }
        if (o.reading && o.reading != notes_.index_there()) o.reading = nullptr;
        if (!o.due_ns || o.reading) continue;
        if (now >= o.due_ns) check(d->id, o);
        else due_ns_ = due_ns_ ? std::min(due_ns_, o.due_ns) : o.due_ns;
    }
    for (auto it = open_.begin(); it != open_.end();) {
        if (there.contains(it->first)) {
            ++it;
            continue;
        }
        if (!it->second.found.empty()) build_.forget_problems(it->first);
        it = open_.erase(it);
    }
}

int NoteQueriesFeature::wait_ms() {
    if (!due_ns_) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

// What is wrong in an open note, found by a worker.
void NoteQueriesFeature::check(u64 doc, Open& o) {
    Doc* const d = docs_.find_doc(doc);
    std::string text = d->ed.buf.size() > 1u << 20 ? std::string() : d->ed.buf.text(0, d->ed.buf.size());
    o.may = note_mistakes_may(text, notes_.folders().inner(o.in));
    if (NotesIndex* const now = o.may ? notes_.index_there() : nullptr; now && now->busy()) {  // (what no note has is known once all are read)
        o.due_ns = due_ns_ = now_ns() + kPauseNs;
        return;
    }
    o.due_ns = 0, o.stamp = notes_.stamp();
    const auto found = [this, doc](std::vector<NoteMistake> all) {
        const auto it = open_.find(doc);
        if (it == open_.end() || it->second.found == all) return;
        std::vector<BuildProblem> rows;
        for (const NoteMistake& m : all) {
            BuildProblem p;
            p.path = full_path(it->second.path), p.line = m.line + 1, p.col = m.col + 1, p.severity = 2, p.message = m.said;
            rows.push_back(std::move(p));
        }
        it->second.found = std::move(all);
        build_.forget_problems(doc);
        if (!rows.empty()) build_.build_crashes(doc, "Notes", std::move(rows));
    };
    NotesIndex* const index = o.may ? notes_.index_there() : nullptr;
    if (!index) return found({});
    o.reading = index;
    index->look_up([this, doc, found, text = std::move(text), ask = ask_of({}, o.in), main = tasks_.main_queue().handle()](NotesAll* db) {
        main.post([this, doc, found, all = note_mistakes(db, text, ask)] {
            if (const auto it = open_.find(doc); it != open_.end()) it->second.reading = nullptr;
            found(all);
        });
    });
}

// ---------------------------------------------------------------- followed

bool NoteQueriesFeature::follow(const std::string& url, u64 doc) {
    NoteQueryLink to;
    if (!note_query_link(url, &to)) return false;
    const Doc* const from = docs_.find_doc(doc);
    const std::string path = from ? full_path(from->ed.path) : std::string();
    if (to.kind == NoteQueryLink::kNote) {
        const size_t hash = to.place.find('#');
        return links_.follow_shown("note:?" + note_file_address(to.place.substr(0, hash)) + (hash == std::string::npos ? "" : "#" + note_file_address(to.place.substr(hash + 1))), path);
    }
    const NoteFolders& folders = notes_.folders();
    if (!folders.sees(folders.of(notes_.inside(path)), folders.of(to.place))) return status_.notify(folders.titled(to.place) + " is in a folder this note may not link to", 1), true;
    if (to.kind == NoteQueryLink::kOpen) return docs_.open_at(notes_.whole(to.place), to.line, 0), true;
    std::string text;
    if (const std::string why = notes_.text_now(to.place, &text); !why.empty()) return status_.notify(why, 2), true;
    const auto off = [&](const NoteTask& t) { return t.line > to.line ? t.line - to.line : to.line - t.line; };
    const std::vector<NoteTask> all = note_read(text).tasks;
    const NoteTask* was = nullptr;
    for (const NoteTask& t : all)
        if (note_task_mark(t.text) == to.task && (!was || off(t) < off(*was))) was = &t;
    const std::optional<NoteTick> tick = was ? note_task_tick(text, *was, note_today()) : std::nullopt;
    if (!tick) return status_.notify("That task has changed in " + folders.shown(to.place), 1), true;
    if (const std::string why = notes_.change(to.place, tick->from, tick->to, tick->put); !why.empty()) return status_.notify(why, 2), true;
    if (!tick->again.empty()) status_.notify("Done for now: it is due again " + note_day_text(tick->again, note_today()));
    return true;
}

// ---------------------------------------------------------------- a new one

void NoteQueriesFeature::put(u64 doc, std::string block) {
    Doc* const d = docs_.front_doc();
    if (!d || d->id != doc) return;  // (another tab by now)
    // (On a line of its own: the cursor's, if nothing is on it, else after it.)
    const Buffer& buf = d->ed.buf;
    const u64 line = docs_.front_cursor_line(), from = buf.line_start(line), end = line + 1 < buf.line_count() ? buf.line_start(line + 1) - 1 : buf.size();
    const bool bare = str_trim(buf.text(from, end - from)).empty();
    const std::string text = (bare ? "" : "\n\n") + ("```query\n" + block) + "```\n";
    if (!docs_.front_changes({{bare ? from : end, end, text}}, {(bare ? from : end) + text.size()})) return;
    docs_.cursor_shown();
    status_.redraw();
}

void NoteQueriesFeature::insert() {
    const Doc* const d = docs_.front_doc();
    const std::string in = d && d->has_own_text() && !d->read_only && note_file(d->ed.path) ? notes_.inside(full_path(d->ed.path)) : std::string();
    if (in.empty()) return status_.notify("Open a note of the notes folder first: a query goes in a note", 1);
    std::vector<std::string> rows;
    for (const NoteQueryStart& s : note_query_starts()) rows.emplace_back(s.said);
    status_.choose("Insert a query", std::move(rows), [this, doc = d->id, in](int i) {
        const std::vector<NoteQueryStart>& all = note_query_starts();
        if (i < 0 || static_cast<size_t>(i) >= all.size()) return;
        std::string block = all[static_cast<size_t>(i)].block;
        const auto fill = [](std::string s, const std::string& what, const std::string& with) {
            for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
            return s;
        };
        const std::string folder(path_dir(notes_.folders().inner(in)));
        block = folder.empty() ? fill(block, " path:{{folder}}", "") : fill(block, "{{folder}}", folder.contains(' ') ? "\"" + folder + "\"" : folder);
        const bool tag = block.contains("{{tag}}");
        if (!tag && !block.contains("{{property}}")) return put(doc, block);
        NotesIndex* const index = notes_.index();
        if (!index) return;
        asking_ = true;
        index->look_up([this, doc, block, tag, fill, own = notes_.folders().of(in), main = tasks_.main_queue().handle()](NotesAll* db) {
            std::vector<std::string> names;
            if (db && tag)
                for (NoteTagUse& t : db->tags()) names.push_back(std::move(t.name));
            else if (db)
                for (NotePropUse& p : db->props(own))
                    if (str_lower(p.name) != "tags") names.push_back(std::move(p.name));
            main.post([this, doc, block, tag, fill, names] {
                asking_ = false;
                if (names.empty()) return status_.notify(tag ? "No note has a tag yet" : "No note has a property yet: \"Edit this note's properties\xE2\x80\xA6\" gives it one", 1);
                status_.choose(tag ? "Notes with which tag" : "Notes with which property", names, [this, doc, block, tag, fill, names](int k) {
                    if (k >= 0 && static_cast<size_t>(k) < names.size()) put(doc, fill(block, tag ? "{{tag}}" : "{{property}}", names[static_cast<size_t>(k)]));
                });
            });
        });
    });
}

}  // namespace blit
