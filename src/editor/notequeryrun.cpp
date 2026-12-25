// A note's query asked of the index (notequeryrun.hpp).
#include "notequeryrun.hpp"

#include <algorithm>
#include <set>

#include "notefiles.hpp"
#include "notesall.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Whether a note not saved yet is one the first line finds, by its text.
bool finds(const NotesQuery& q, const std::string& place, std::string_view text, const NoteRecord& r, const NoteFolders& folders) {
    const std::string path = str_lower(folders.inner(place)), folder = folders.size() ? str_lower(folders.all()[folders.of(place)].name) : std::string();
    const auto in = [](const std::string& s) { return [&s](const std::string& w) { return s.contains(w); }; };
    if (!std::ranges::all_of(q.paths, in(path)) || !std::ranges::all_of(q.folders, in(folder))) return false;
    for (const std::string& t : q.tags)
        if (std::ranges::none_of(r.tags, [&](const NoteRecord::Tag& have) { return have.key == t || have.key.starts_with(t + "/"); })) return false;
    if (q.said.empty()) return true;
    const std::string all = str_lower(note_title(path)) + "\n" + str_lower(text);
    return std::ranges::all_of(q.said, in(all));
}

}  // namespace

std::vector<NotePropTypes> note_types_of(NotesAll* db, const NoteFolders& folders, const std::map<std::string, std::string>* unsaved) {
    std::vector<NotePropTypes> out;
    for (size_t f = 0; f < folders.size(); ++f) {
        const std::string place = folders.key(f) + kNotePropsFile;
        const auto it = unsaved ? unsaved->find(place) : std::map<std::string, std::string>::const_iterator();
        out.push_back(note_prop_types(unsaved && it != unsaved->end() ? it->second : db->text(place)));
    }
    return out;
}

NoteQueryAnswer note_query_ask(NotesAll* db, const NoteQueryAsk& ask) {
    NoteQueryAnswer none;
    NoteQuery q;
    if (!note_query_read(ask.block, &q, &none.wrong)) return none;
    none.tasks = q.tasks, none.title = q.title;
    if (!db) return none.remarks.emplace_back("The notes' index cannot be read"), none;
    const NoteFolders& folders = db->folders();
    const NoteQueryNeeds needs = note_query_needs(q);
    const NotesQuery find = notes_query(q.find + " ");  // (the space: its last word is whole)
    const size_t own = folders.of(ask.in);
    const bool archived = std::ranges::any_of(find.paths, [](const std::string& p) { return p.contains("archive"); });
    const auto passed = [&](const std::string& place) {
        const std::string_view inner = folders.inner(place);
        return note_is_template(inner) || inner == kNotePropsFile || (!archived && note_is_archived(place, folders));
    };

    NoteQueryData data;
    data.folders = folders, data.in = ask.in, data.today = ask.today;
    if (!db->records(find, needs.props, needs.tags || q.tasks, own, &data.notes)) return none.remarks.emplace_back("The notes' index cannot be read"), none;
    data.types = note_types_of(db, folders, ask.unsaved.get());
    std::vector<NoteTaskIn> tasks;
    if (q.tasks) tasks = db->tasks(!needs.done);
    std::erase_if(tasks, [&](const NoteTaskIn& t) { return t.task.text.empty() || !folders.sees(own, folders.of(t.path)) || note_is_template(folders.inner(t.path)); });
    std::erase_if(data.notes, [&](const NoteRecord& n) { return passed(n.path); });

    // Those with changes not saved: as they are now.
    if (ask.unsaved && !ask.unsaved->empty()) {
        std::map<std::string, i64> were;
        std::erase_if(data.notes, [&](const NoteRecord& n) { return ask.unsaved->contains(n.path) && (were[n.path] = n.modified, true); });
        std::erase_if(tasks, [&](const NoteTaskIn& t) { return ask.unsaved->contains(t.path); });
        for (const auto& [place, text] : *ask.unsaved) {
            if (passed(place) || !folders.sees(own, folders.of(place))) continue;
            const Note n = note_read(text);
            NoteRecord r = note_record(place, n);
            if (const auto it = were.find(place); it != were.end()) r.modified = it->second;
            if (!finds(find, place, text, r, folders)) continue;
            data.notes.push_back(std::move(r));
            if (q.tasks)
                for (const NoteTask& t : n.tasks)
                    if (!t.text.empty()) tasks.push_back({place, t});
        }
    }
    if (q.tasks) data.tasks = note_todos(std::move(tasks), ask.today, folders);

    // A name none of them has may be another note's, or mistyped.
    for (const std::string& p : needs.props)
        if (std::ranges::none_of(data.notes, [&](const NoteRecord& n) { return std::ranges::any_of(n.props, [&](const NoteRecord::Prop& x) { return x.key == p; }); })) {
            data.known = db->props(own);
            break;
        }
    NoteQueryAnswer a = note_query_run(q, data);
    if (a.wrong.said.empty() && a.total == 0 && !find.tags.empty()) {
        const std::vector<NoteTagUse> all = db->tags();
        for (const std::string& t : find.tags)
            if (std::ranges::none_of(all, [&](const NoteTagUse& u) { return str_lower(u.name) == t || str_lower(u.name).starts_with(t + "/"); })) a.remarks.push_back("No note has the tag #" + t);
    }
    return a;
}

std::string note_query_page(const NoteQueryAsk& ask, const NoteFolders& folders, const std::string& cache, bool links) {
    std::vector<std::unique_ptr<NotesDb>> open;
    std::vector<NotesDb*> dbs;
    const size_t own = folders.of(ask.in);
    for (size_t f = 0; f < folders.size(); ++f) {
        std::string why;
        const std::string& path = folders.all()[f].path;
        std::unique_ptr<NotesDb> db = folders.sees(own, f) ? NotesDb::open(path, notes_db_path(cache, path), &why) : nullptr;
        // (Kept current by the window, once it has read them at all.)
        if (NotesDb::Look look; db && db->count() == 0) (void)db->scan(&look);
        dbs.push_back(db.get());
        open.push_back(std::move(db));
    }
    NotesAll all(folders, dbs);
    return note_query_markdown(note_query_ask(&all, ask), ask.block, folders, ask.today, links);
}

bool note_mistakes_may(std::string_view text, std::string_view inner) { return !note_is_template(inner) && (text.starts_with("---") || text.starts_with("\xEF\xBB\xBF---") || text.contains("query") || inner == kNotePropsFile); }

std::vector<NoteMistake> note_mistakes(NotesAll* db, std::string_view text, const NoteQueryAsk& ask) {
    std::vector<NoteMistake> out;
    if (!db) return out;
    const NoteFolders& folders = db->folders();
    if (folders.inner(ask.in) == kNotePropsFile) {
        std::vector<NotePropMistake> types;
        (void)note_prop_types(text, &types);
        for (NotePropMistake& m : types) out.push_back({m.line, 0, std::move(m.why)});
    }
    const Note n = note_read(text);
    const auto start_of = [&](u32 at) {
        const size_t nl = at ? text.rfind('\n', at - 1) : std::string_view::npos;
        return nl == std::string_view::npos ? 0u : static_cast<u32>(nl + 1);
    };
    if (!n.front.props.empty()) {
        const std::vector<NotePropTypes> types = note_types_of(db, folders, ask.unsaved.get());
        const NotePropTypes& own = types[folders.of(ask.in)];
        for (const NoteProp& p : n.front.props)
            if (const auto t = own.find(str_lower(p.name)); t != own.end())
                if (std::string why = note_prop_wrong(p, t->second); !why.empty()) out.push_back({p.line, p.to > p.from ? p.from - start_of(p.from) : 0, p.name + ": " + why});
    }
    for (const NoteCell& c : n.cells) {
        if (c.lang != "query" || !c.closed) continue;
        NoteQueryAsk one = ask;
        one.block = note_cell_code(text, c);
        const NoteQueryWrong wrong = note_query_ask(db, one).wrong;
        if (wrong.said.empty()) continue;
        const std::vector<u32> cuts = note_cell_cuts(text, c);
        out.push_back({c.line + 1 + wrong.line, wrong.from + (wrong.line < cuts.size() ? cuts[wrong.line] : 0), wrong.said});
    }
    return out;
}

}  // namespace blit
