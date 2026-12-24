// Every notes folder's index asked as one (notesall.hpp).
#include "notesall.hpp"

#include <algorithm>
#include <iterator>
#include <map>

#include "notelinks.hpp"
#include "noteshere.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

template <class T>
void add(std::vector<T>* out, std::vector<T> more) {
    if (out->empty()) *out = std::move(more);
    else out->insert(out->end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}

}  // namespace

NotesAll::NotesAll(const NoteFolders& folders, const std::vector<NotesDb*>& dbs) : folders_(folders) {
    for (size_t f = 0; f < dbs.size(); ++f)
        if (dbs[f]) {
            dbs[f]->known_as(folders_.key(f));
            of_.push_back({f, dbs[f]});
        }
}

bool NotesAll::find(const NotesQuery& q, size_t most_notes, std::vector<NoteHit>* hits) {
    hits->clear();
    size_t asked = 0;
    for (const One& o : of_) {
        const std::string name = str_lower(folders_.all()[o.folder].name);
        if (!std::ranges::all_of(q.folders, [&](const std::string& f) { return name.contains(f); })) continue;
        std::vector<NoteHit> found;
        if (!o.db->find(q, most_notes, &found)) return false;
        add(hits, std::move(found));
        ++asked;
    }
    if (asked < 2) return true;
    std::ranges::stable_sort(*hits, {}, &NoteHit::order);
    size_t notes = 0;
    for (size_t k = 0; k < hits->size(); ++k)
        if ((k == 0 || (*hits)[k].path != (*hits)[k - 1].path) && ++notes > most_notes) return hits->resize(k), true;
    return true;
}

std::vector<NoteInfo> NotesAll::notes() {
    std::vector<NoteInfo> out;
    for (const One& o : of_) add(&out, o.db->notes());
    return out;
}

std::vector<NoteTagUse> NotesAll::tags() {
    if (of_.size() == 1) return of_[0].db->tags();
    std::map<std::string, NoteTagUse> by;
    for (const One& o : of_)
        for (NoteTagUse& t : o.db->tags()) {
            NoteTagUse& u = by[str_lower(t.name)];
            if (u.name.empty()) u.name = std::move(t.name);
            u.notes += t.notes;
        }
    std::vector<NoteTagUse> out;
    for (auto& [key, t] : by) out.push_back(std::move(t));
    return out;
}

std::vector<NoteTaskIn> NotesAll::tasks(bool open_only) {
    std::vector<NoteTaskIn> out;
    for (const One& o : of_) add(&out, o.db->tasks(open_only));
    return out;
}

void NotesAll::each_link(const std::function<void(const std::string& path, const NoteLink& link)>& each) {
    for (const One& o : of_) o.db->each_link(each);
}

std::vector<NoteTagAt> NotesAll::tags_at() {
    std::vector<NoteTagAt> out;
    for (const One& o : of_) add(&out, o.db->tags_at());
    if (of_.size() > 1) std::ranges::stable_sort(out, {}, [](const NoteTagAt& t) { return str_lower(t.name); });
    return out;
}

std::vector<NoteCardIn> NotesAll::cards() {
    std::vector<NoteCardIn> out;
    for (const One& o : of_) add(&out, o.db->cards());
    return out;
}

std::vector<NoteCoded> NotesAll::coded() {
    std::vector<NoteCoded> out;
    for (const One& o : of_) add(&out, o.db->coded());
    return out;
}

void NotesAll::each_pdf_link(const std::function<void(const std::string& path, i64 modified, const NoteLink& link)>& each) {
    for (const One& o : of_) o.db->each_pdf_link(each);
}

void NotesAll::code_links(const std::function<void(const std::string& path, u32 line, const CodeNotePlace& to)>& each) {
    for (const One& o : of_) o.db->code_links(each);
}

void NotesAll::each_text(const std::function<bool(const std::string& path, std::string_view text, i64 size)>& each) {
    bool on = true;
    for (const One& o : of_)
        if (on) o.db->each_text([&](const std::string& path, std::string_view text, i64 size) { return on = each(path, text, size); });
}

std::string NotesAll::text(const std::string& path) {
    for (const One& o : of_)
        if (o.folder == folders_.of(path)) return o.db->text(path);
    return {};
}

bool NotesAll::both(const std::string& path, size_t folder) const { return folders_.sees(folders_.of(path), folder) && folders_.sees(folder, folders_.of(path)); }

std::vector<NoteHit> NotesAll::links_to(const std::string& path, const NoteNames& names) {
    std::vector<NoteHit> out;
    for (const One& o : of_)
        if (both(path, o.folder)) add(&out, o.db->links_to(path, names));
    return out;
}

std::vector<NoteHit> NotesAll::mentions(const std::string& path, const NoteNames& names, size_t most, bool* more) {
    std::vector<NoteHit> out;
    *more = false;
    for (const One& o : of_) {
        if (!both(path, o.folder)) continue;
        bool others = false;
        add(&out, o.db->mentions(path, names, most - std::min(most, out.size()), &others));
        *more = *more || others;
    }
    return out;
}

bool NotesAll::here(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out) {
    out->clear();
    if (place.path.empty()) return true;
    std::vector<NotesDb*> dbs;
    for (const One& o : of_)
        if (place.note.empty() || both(place.note, o.folder)) dbs.push_back(o.db);
    NotesDb::TagsFrom tags;
    std::vector<NoteHere> tagged;
    // (Every folder's links first: a tag one's note gives the place is looked for in all.)
    for (NotesDb* const db : dbs)
        if (!db->here_named(place, names, out, &tags)) return false;
    for (NotesDb* const db : dbs)
        if (!db->here_tagged(place, names, tags, out, &tagged)) return false;
    NotesDb::here_sorted(out, std::move(tagged));
    return true;
}

}  // namespace blit
