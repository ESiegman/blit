// The notes as a table (appnotetable.hpp): what is on it, the query it is
// changed line by line, the tables kept in Views.md, and a cell changed in
// its note (noteview.hpp says how). appnotetableview.cpp paints it.
#include "appnotetable.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "appnotemove.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notemd.hpp"
#include "noteoutline.hpp"
#include "notequeryrun.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr u8 kAccentStyle = 3, kMutedStyle = 4;
constexpr const char* kDot = " \xC2\xB7 ";
constexpr size_t kNone = ~size_t{0};
constexpr size_t kMostRows = 100'000;    // (a query in a note shows kNoteQueryMost)
constexpr size_t kMostOffered = 300;     // values of a column to filter by
using Row = NoteQueryAnswer::Row;
using Type = NotePropType;

std::string quoted(std::string_view s) { return "\xE2\x80\x9C" + std::string(s) + "\xE2\x80\x9D"; }

NoteQuery query_of(const std::string& block) {
    NoteQuery q;
    NoteQueryWrong wrong;
    (void)note_query_read(block, &q, &wrong);
    return q;
}
// A name as a query like this one means it.
NoteQuery::Name named(const std::string& block, const std::string& said) {
    const NoteQuery q = query_of(block);
    NoteQuery one = query_of(std::string(q.tasks ? "tasks:" : q.outline ? "outline:" : "notes:") + "\nshow: " + note_view_name(said) + "\n");
    return one.show.empty() ? NoteQuery::Name() : std::move(one.show[0]);
}

// The row `was` among others, the nearest of those alike.
size_t again(const std::vector<Row>& rows, const Row& was) {
    size_t at = kNone;
    const auto away = [&](const Row& r) { return r.line > was.line ? r.line - was.line : was.line - r.line; };
    for (size_t k = 0; k < rows.size(); ++k) {
        const Row& r = rows[k];
        if (r.place != was.place || (r.task >= 0) != (was.task >= 0) || (r.level > 0) != (was.level > 0) || ((was.task >= 0 || was.level) && r.said != was.said)) continue;
        if (at == kNone || away(r) < away(rows[at])) at = k;
    }
    return at;
}

// The character before a byte of a text, and the one after it.
size_t before(const std::string& s, size_t at) {
    while (at) {
        do --at;
        while (at && is_cont(static_cast<u8>(s[at])));
        if (!at || !cp_extends(decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at).cp)) break;
    }
    return at;
}
size_t after(const std::string& s, size_t at) {
    const auto here = [&] { return decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at); };
    if (at < s.size()) at += here().len;
    while (at < s.size() && cp_extends(here().cp)) at += here().len;
    return at;
}

}  // namespace

NoteTableFeature::NoteTableFeature(NotesFeature& notes, NoteMoveFeature& moves, BufferAccess& docs, PanelHost& panels, Status& status, InputAccess& input, FrameAccess& frame, TaskRunner& tasks)
    : notes_(notes), moves_(moves), docs_(docs), panels_(panels), status_(status), input_(input), frame_(frame), tasks_(tasks) {}
NoteTableFeature::~NoteTableFeature() = default;

NoteTableFeature::Table* NoteTableFeature::of(u64 doc) {
    const auto it = std::ranges::find(tables_, doc, [](const auto& t) { return t->doc; });
    return it == tables_.end() ? nullptr : it->get();
}
NoteTableFeature::Table* NoteTableFeature::front() {
    for (const auto& t : tables_)
        if (panels_.tab_in_front(t->doc)) return t.get();
    return nullptr;
}

// ---------------------------------------------------------------- opened

void NoteTableFeature::choose() {
    if (!notes_.index()) return;
    struct Start {
        std::string said, kind, block, in, kept;
        enum { kOpen, kTag } then = kOpen;
    };
    const auto all = std::make_shared<std::vector<Start>>();
    const NoteFolders& folders = notes_.folders();
    for (size_t f = 0; f < folders.size(); ++f) {
        const std::string place = folders.key(f) + kNoteViewsFile;
        for (NoteView& v : note_views(views_text(place))) all->push_back({v.title, "kept" + (f ? " in " + folders.all()[f].name : std::string()), std::move(v.block), place, v.title});
    }
    const Doc* const d = docs_.front_doc();
    const std::string in = d && d->has_own_text() && note_file(d->ed.path) ? notes_.inside(full_path(d->ed.path)) : std::string();
    const std::string own = in.empty() ? std::string(kNoteViewsFile) : in;
    if (!in.empty()) {
        const std::string text = docs_.front_text();
        const u64 line = docs_.front_cursor_line();
        for (const NoteCell& c : note_read(text).cells)
            if (c.lang == "query" && line >= c.line && line < c.end) all->push_back({"The query at the cursor", {}, note_cell_code(text, c), in, {}});
        if (folders.inner(in) != kNoteViewsFile) all->push_back({"This note's outline", std::string(note_title(in)), "outline:\n", in, {}});
        if (const std::string folder(path_dir(folders.inner(in))); !folder.empty() && folder != ".") all->push_back({"The notes of this folder", folder, "notes: path:" + (folder.contains(' ') ? "\"" + folder + "\"" : folder) + "\n", in, {}});
    }
    all->push_back({"All notes", {}, "notes:\n", own, {}});
    all->push_back({"Notes with a tag\xE2\x80\xA6", {}, {}, own, {}, Start::kTag});
    all->push_back({"Open tasks", {}, "tasks:\nsort: due\n", own, {}});
    std::vector<std::string> said, kinds;
    for (const Start& s : *all) said.push_back(s.said), kinds.push_back(s.kind);
    status_.choose("Notes as a table", said, [this, all](int i) {
        if (i < 0 || static_cast<size_t>(i) >= all->size()) return;
        const Start& s = (*all)[static_cast<size_t>(i)];
        if (s.then == Start::kOpen) return (void)open(s.block, s.in, s.kept);
        NotesIndex* const index = notes_.index();
        if (!index) return;
        asking_ = true;
        index->look_up([this, in = s.in, main = tasks_.main_queue().handle()](NotesAll* db) {
            main.post([this, in, tags = db ? db->tags() : std::vector<NoteTagUse>()] {
                asking_ = false;
                if (tags.empty()) return status_.notify("No note has a tag yet", 1);
                std::vector<std::string> names;
                for (const NoteTagUse& t : tags) names.push_back(t.name);
                status_.choose("Notes with which tag", names, [this, in, names](int k) {
                    if (k >= 0 && static_cast<size_t>(k) < names.size()) open("notes: tag:" + names[static_cast<size_t>(k)] + "\n", in, {});
                });
            });
        });
    });
    status_.find_notes(kinds);
}

void NoteTableFeature::outline() {
    const Doc* const d = docs_.front_doc();
    const std::string in = d && d->has_own_text() && note_file(d->ed.path) ? notes_.inside(full_path(d->ed.path)) : std::string();
    if (in.empty()) return status_.notify("Open a note of the notes folder first: the outline is of the one in front", 1);
    if (notes_.index()) open("outline:\n", in, {});
}

NoteTableFeature::Table* NoteTableFeature::open(const std::string& asked, const std::string& in, const std::string& kept) {
    // (An outline says whose it is: the query may be kept elsewhere.)
    std::string block = asked;
    if (const NoteQuery q = query_of(block); q.outline && q.find.empty()) {
        std::string inner(notes_.folders().inner(in));
        if (inner.ends_with(".md")) inner.resize(inner.size() - 3);
        block = note_view_put(block, "outline", "[[" + inner + "]]");
    }
    for (const auto& t : tables_)
        if (panels_.tab_open(t->doc) && t->kept == kept && t->in == in && (!kept.empty() || t->from == block)) return docs_.show_doc(t->doc), t.get();
    auto made = std::make_unique<Table>();
    Table& t = *made;
    t.block = t.from = block, t.in = in, t.kept = kept;
    Doc* const d = docs_.new_doc();
    d->title = title_of(t);
    d->read_only = d->no_numbers = d->no_minimap = true;
    d->ed.path.clear();
    t.doc = d->id;
    tables_.push_back(std::move(made));
    lined(t);
    docs_.show_doc(t.doc);
    tick();
    return &t;
}

std::string NoteTableFeature::title_of(const Table& t) const {
    if (!t.kept.empty()) return t.kept;
    const NoteQuery q = query_of(t.block);
    if (!q.title.empty()) return q.title;
    if (q.outline) return "Outline of " + std::string(note_title(q.find));
    return std::string(q.tasks ? "Tasks" : "Notes") + (q.find.empty() ? "" : " " + q.find);
}

// ---------------------------------------------------------------- asked

void NoteTableFeature::tick() {
    if (tables_.empty()) return;
    std::erase_if(tables_, [&](const auto& t) { return !panels_.tab_open(t->doc); });
    NotesIndex* const index = notes_.index_there();
    const u64 stamp = notes_.stamp();
    const std::string day = note_today();
    if (std::exchange(today_, day) != day)
        for (const auto& t : tables_) t->stale = true;
    for (const auto& one : tables_) {
        Table& t = *one;
        if (t.reading && t.reading == index) continue;  // (asked again once it has been answered)
        t.reading = nullptr;
        if (!index || !panels_.on_show(t.doc) || (!t.stale && t.once && t.stamp == stamp)) continue;
        // (A note just written is not in the index yet: what it said before is not shown for that moment.)
        if (index->busy()) continue;
        if (!t.kept.empty() && t.once && t.stamp != stamp) {  // (the query may have been changed in Views.md)
            const std::vector<NoteView> all = note_views(views_text(views_place(t)));
            const auto v = std::ranges::find(all, t.kept, &NoteView::title);
            if (v == all.end()) t.kept.clear(), t.text.clear();
            else if (v->block != t.block && v->block != note_view_put(t.block, "show", "")) t.block = v->block, t.once = !note_view_line(v->block, "show").empty();
        }
        read(t);
    }
}

bool NoteTableFeature::busy() const {
    if (asking_) return true;
    const u64 stamp = notes_.stamp();
    return std::ranges::any_of(tables_, [&](const auto& t) { return panels_.on_show(t->doc) && (t->reading || t->stale || !t->once || t->stamp != stamp); });
}

void NoteTableFeature::read(Table& t) {
    NotesIndex* const index = notes_.index_there();
    if (!index) return;
    t.reading = index, t.stamp = notes_.stamp(), t.stale = false, t.asked = ++asks_;
    NoteQueryAsk ask{t.block, t.in, std::make_shared<const std::map<std::string, std::string>>(notes_.unsaved()), note_today(), kMostRows, true};
    index->query([this, doc = t.doc, n = t.asked, ask = std::move(ask), first = !t.once, main = tasks_.main_queue().handle()](NotesAll* db) {
        NoteQueryAsk now = ask;
        if (first) now.block = note_query_shows(db, ask);
        std::vector<NotePropTypes> types;
        NoteQueryAnswer a = note_query_ask(db, now, &types);
        main.post([this, doc, n, block = std::move(now.block), a = std::move(a), types = std::move(types)]() mutable {
            Table* const got = of(doc);
            if (!got || got->asked != n) return;
            got->reading = nullptr;
            if (got->stale) return tick();  // (the query is another by now)
            got->block = std::move(block), got->types = std::move(types), got->once = true;
            answered(*got, std::move(a));
        });
    });
}

void NoteTableFeature::answered(Table& t, NoteQueryAnswer a) {
    const Row* const at = row(t);
    const std::optional<Row> was = at ? std::optional(*at) : std::nullopt;
    const size_t group = t.line < t.lines.size() && t.lines[t.line].heading() ? t.lines[t.line].group : kNone;
    const std::string said = group < t.answer.groups.size() ? t.answer.groups[group].said : std::string();
    t.answer = std::move(a);
    ++t.gen;
    lined(t);
    // The same row, wherever it is by now; the same group.
    const size_t r = was ? again(t.answer.rows, *was) : kNone;
    for (size_t k = 0; k < t.lines.size(); ++k)
        if (was ? r != kNone && t.lines[k].row == r : group != kNone && t.lines[k].heading() && t.answer.groups[t.lines[k].group].said == said) {
            t.follow = t.follow || t.line != k;
            t.line = k;
            break;
        }
    fill(t);
}

void NoteTableFeature::lined(Table& t) {
    NoteQuery q = query_of(t.block);
    t.folded = std::move(q.folded), t.sort = std::move(q.sort), t.group = std::move(q.group);
    t.lines = note_table_lines(t.answer, t.folded);
    t.line = std::min(t.line, t.lines.empty() ? 0 : t.lines.size() - 1);
    t.col = std::min(t.col, columns(t) - 1);
    fill(t);
}

// ---------------------------------------------------------------- what its cells are

const Row* NoteTableFeature::row(const Table& t) const { return t.line < t.lines.size() && !t.lines[t.line].heading() ? &t.answer.rows[t.lines[t.line].row] : nullptr; }

NoteQuery::Name NoteTableFeature::name_of(const Table& t, size_t col) const {
    if (col && col <= t.answer.columns.size()) return t.answer.columns[col - 1];
    Name n;
    const bool note = !t.answer.tasks && !t.answer.outline;
    n.field = note ? NoteQuery::kName : NoteQuery::kText;
    n.key = n.said = note ? "name" : "text";
    return n;
}

std::string NoteTableFeature::head_of(const Table& t, size_t col) const {
    if (!col) return t.answer.tasks ? "Task" : t.answer.outline ? "Heading" : "Note";
    std::string s = name_of(t, col).said;
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string NoteTableFeature::cell_text(const Table& t, const Row& r, size_t col, const std::string& today) const {
    if (!col) return r.said;
    return col <= r.cells.size() ? note_cell_text(r.cells[col - 1], t.answer.columns[col - 1], today) : std::string();
}

// What is wrong with a cell, by the type its folder gives it.
std::string NoteTableFeature::wrong_of(const Table& t, const Row& r, size_t col) const {
    if (!col || col > r.cells.size() || r.cells[col - 1].empty() || t.answer.columns[col - 1].field != NoteQuery::kProp) return {};
    const size_t f = notes_.folders().of(r.place);
    if (f >= t.types.size()) return {};
    const auto it = t.types[f].find(t.answer.columns[col - 1].key);
    if (it == t.types[f].end()) return {};
    NoteProp p;
    for (const NoteValue& v : r.cells[col - 1]) p.values.push_back(v.kind == Type::kLink ? "[[" + v.text + "]]" : v.text);
    return note_prop_wrong(p, it->second);
}

// What the column's values are, if they are all of a kind.
Type::Kind NoteTableFeature::like(const Table& t, size_t col) const {
    Type::Kind kind = Type::kAny;
    for (const Row& r : t.answer.rows) {
        if (!col || col > r.cells.size()) break;
        for (const NoteValue& v : r.cells[col - 1])
            if (kind == Type::kAny) kind = v.kind;
            else if (kind != v.kind) return Type::kText;
    }
    return kind;
}

// The lines of text at its top: what it is of, the cell chosen in full, the keys.
void NoteTableFeature::fill(Table& t) {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto say = [&](const std::string& s, u8 as) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(as);
        text += s;
    };
    const NoteQuery q = query_of(t.block);
    say(title_of(t), kAccentStyle);
    const char* const of_what = t.answer.tasks ? "task" : t.answer.outline ? "heading" : "note";
    std::string about;
    if (!t.once) about = std::string(kDot) + "Reading the notes\xE2\x80\xA6";
    else if (t.answer.wrong.said.empty()) {
        about = kDot + std::to_string(t.answer.total) + " " + of_what + (t.answer.total == 1 ? "" : "s");
        if (t.answer.rows.size() < t.answer.total) about += ", the first " + std::to_string(t.answer.rows.size());
    }
    say(about, 0);
    say(kDot + (t.kept.empty() ? std::string("not kept: w keeps it") : "kept in " + notes_.folders().shown(views_place(t))), kMutedStyle);
    text += '\n';
    std::string from = q.outline ? "Headings of " + std::string(note_title(q.find)) : q.find.empty() ? std::string(q.tasks ? "Tasks of every note" : "Every note") : (q.tasks ? "Tasks of " : "Notes with ") + q.find;
    for (const std::string& w : note_view_wheres(t.block)) from += kDot + w;
    if (!t.group.empty()) from += std::string(kDot) + "by " + t.group[0].said;
    if (t.sort.size() > 1) {
        from += std::string(kDot) + "sorted by ";
        for (const NoteQuery::Sort& s : t.sort) from += (&s == t.sort.data() ? "" : ", then ") + s.name.said + (s.down ? " down" : "");
    }
    say(from, 0);
    text += '\n';
    const Row* const r = row(t);
    if (t.once && !t.answer.wrong.said.empty()) {
        say("\xE2\x9A\xA0 " + t.answer.wrong.said, 0);
    } else if (t.typing) {
        const NoteField& f = t.typing->field;
        std::string takes = f.type.many ? "several, with commas between" : "";
        const auto also = [&](const std::string& s) { takes += (takes.empty() ? "" : kDot) + s; };
        if (f.type.kind == Type::kDate) also("a day: 2026-01-20, fri, +3d, jan 20");
        else if (f.type.kind == Type::kNumber) also("a number");
        else if (f.type.kind == Type::kChoice) {
            std::string of;
            for (const std::string& c : f.type.choices) of += (of.empty() ? "" : ", ") + c;
            also(of);
        } else if (t.typing->name.field == NoteQuery::kAt) also("a day and a time: fri 14:00");
        else if (t.typing->name.field == NoteQuery::kEffort) also("45m, 2h, 1h30m");
        else if (t.typing->name.field == NoteQuery::kRepeat) also("every:week, every:mon,thu, after:2weeks");
        say(head_of(t, t.typing->col), kAccentStyle);
        say((takes.empty() ? std::string() : kDot + takes) + kDot + "Enter writes it" + kDot + "Tab, and on" + kDot + "Esc leaves it", kMutedStyle);
    } else if (r) {
        if (!t.col) {
            say(r->said, 0);
        } else {
            const std::string cell = cell_text(t, *r, t.col, today_), wrong = wrong_of(t, *r, t.col);
            say(head_of(t, t.col) + ": ", kMutedStyle);
            say(cell.empty() ? "nothing" : cell, cell.empty() ? kMutedStyle : 0);
            if (!wrong.empty()) say(std::string(kDot) + "\xE2\x9A\xA0 " + wrong, 0);
            say(kDot + r->said, kMutedStyle);
        }
        if (r->task >= 0 || (!t.answer.outline && notes_.folders().shown(r->place) != r->said)) say(kDot + notes_.folders().shown(r->place), kMutedStyle);
    } else if (t.once && t.lines.empty()) {
        std::string why = "Nothing to show";
        for (const std::string& m : t.answer.remarks) why += kDot + m;
        if (!note_view_wheres(t.block).empty()) why += std::string(kDot) + "F takes a filter away";
        say(why, kMutedStyle);
    }
    text += '\n';
    const std::string dot = kDot;
    say("Enter change" + dot + "i type" + dot + "x empty" + dot + "s sort" + dot + "f filter" + dot + "F unfilter" + dot + "gb group" + dot + "Space fold, tick" + dot + "o open" + dot + "u undo", kMutedStyle);
    text += '\n';
    say("a add a column" + dot + "- hide it" + dot + "H L move it" + dot + "/ find" + dot + "y copy" + dot + "e which " + (q.outline ? "note" : "notes") + dot + "E its query" + dot + "w keep as\xE2\x80\xA6", kMutedStyle);
    text += '\n';
    status_.redraw();
    if (text == t.text || !t.doc) return;
    t.text = text;
    panels_.view_fill(t.doc, std::move(text), std::move(off), std::move(style), 0, 0);
}

// ---------------------------------------------------------------- the query changed

std::string NoteTableFeature::views_place(const Table& t) const {
    const NoteFolders& f = notes_.folders();
    return f.key(f.of(t.in)) + kNoteViewsFile;
}

std::string NoteTableFeature::views_text(const std::string& place) const {
    std::string text;
    if (fs_kind(notes_.whole(place)) == 1) (void)notes_.text_now(place, &text);
    return text;
}

bool NoteTableFeature::keep(Table& t, const std::string& title) {
    const std::string place = views_place(t);
    const bool there = fs_kind(notes_.whole(place)) == 1;
    std::string text, why;
    if (!there && notes_.made_note(place, &why).empty()) return status_.notify(why, 2), false;
    if (why = notes_.text_now(place, &text); !why.empty()) return status_.notify(why, 2), false;
    const NotePropEdit e = note_view_keep(there ? std::string_view(text) : std::string_view(), title, t.block);
    // (A ``` left open further up would take it in.)
    std::string now = there ? text : std::string();
    now.replace(e.from, std::min<size_t>(e.to - e.from, now.size()), e.put);
    if (std::ranges::none_of(note_views(now), [&](const NoteView& v) { return v.title == title; })) return status_.notify("Not kept: a ``` in " + notes_.folders().shown(place) + " is not closed", 2), false;
    if (!there) why = notes_.change(place, 0, text.size(), e.put);
    else if (e != NotePropEdit()) why = notes_.change(place, e.from, e.to, e.put);
    if (!why.empty()) return status_.notify("Not kept: " + why, 2), false;
    t.block = note_view_put(t.block, "title", title);
    t.kept = title;
    t.in = place;
    if (Doc* const d = docs_.find_doc(t.doc)) d->title = title;
    return true;
}

void NoteTableFeature::put(Table& t, std::string block) {
    if (block == t.block) return;
    // (What is folded is of the groups there were.)
    if (note_view_line(block, "group") != note_view_line(t.block, "group")) block = note_view_put(block, "folded", "");
    const bool same = note_view_put(block, "folded", "") == note_view_put(t.block, "folded", "");
    t.block = std::move(block);
    if (!t.kept.empty()) (void)keep(t, std::string(t.kept));
    t.follow = true;
    lined(t);
    if (same) return;  // (no other rows)
    t.stale = true;
    tick();
}

void NoteTableFeature::save(Table& t) {
    status_.ask("Keep this table as", title_of(t), [this, doc = t.doc](const std::string& typed) {
        Table* const now = of(doc);
        const std::string title(str_trim(typed));
        if (!now || title.empty()) return;
        const std::vector<NoteView> all = note_views(views_text(views_place(*now)));
        const auto has = std::ranges::find_if(all, [&](const NoteView& v) { return str_lower(v.title) == str_lower(title); });
        if (has != all.end() && str_lower(now->kept) != str_lower(title) && !status_.confirm("There is a table called " + quoted(has->title) + " already. Put this one in its place?", "Replace it", "Cancel", false)) return;
        if (!keep(*now, title)) return;
        status_.notify("Kept as " + quoted(title) + " in " + notes_.folders().shown(views_place(*now)) + ": it is written there as it changes");
        fill(*now);
    });
    status_.find_ask_footer(std::string("In ") + kNoteViewsFile + ", at the top of the notes folder");
}

void NoteTableFeature::sort(Table& t, size_t col, bool more) { put(t, note_view_sorted(t.block, name_of(t, col), more)); }

void NoteTableFeature::filter(Table& t) {
    const Name name = name_of(t, t.col);
    const auto test = [this, doc = t.doc, name](const std::string& typed) {
        Table* const now = of(doc);
        std::string why;
        const std::string says = note_view_test(name, typed, &why);
        if (!now) return;
        if (says.empty()) return status_.notify(why, 1);
        put(*now, note_view_where_add(now->block, says));
    };
    const char* const how = "Or type it: > 3, not equal: != 3, ~ a part of it, two with a comma, any, none";
    if (!t.col) {  // (each has its own: by a part of it)
        status_.ask("Keep those with, in their " + str_lower(head_of(t, 0)), {}, [test](const std::string& typed) {
            const std::string_view s = str_trim(typed);
            if (!s.empty()) test(std::string("=!<>~").contains(s[0]) ? std::string(s) : "~ " + std::string(s));
        });
        return;
    }
    // What the column has, the most used first.
    std::map<std::string, std::pair<std::string, size_t>> has;
    for (const Row& r : t.answer.rows)
        for (const NoteValue& v : r.cells[t.col - 1]) {
            auto& [said, n] = has[v.text];
            if (!n++) said = note_cell_text({v}, name, today_);
        }
    std::vector<std::pair<std::string, std::pair<std::string, size_t>>> by(has.begin(), has.end());
    std::ranges::stable_sort(by, [](const auto& x, const auto& y) { return x.second.second > y.second.second; });
    if (by.size() > kMostOffered) by.resize(kMostOffered);
    std::vector<std::string> said, count, values;
    for (const auto& [value, one] : by) said.push_back(one.first), count.push_back(std::to_string(one.second)), values.push_back(note_view_value(value));
    for (const char* w : {"any", "none"}) said.emplace_back(w), count.emplace_back(*w == 'a' ? "whatever it is" : "nothing there"), values.emplace_back(w);
    status_.choose("Keep those whose " + name.said + " is", said, [test, values](int i) {
        if (i >= 0 && static_cast<size_t>(i) < values.size()) test(values[static_cast<size_t>(i)]);
    });
    status_.choose_typed(test);
    status_.find_notes(count);
    status_.find_ask_footer(how);
}

void NoteTableFeature::unfilter(Table& t) {
    const std::vector<std::string> all = note_view_wheres(t.block);
    if (all.empty()) return status_.notify("Nothing is filtered out: f does that, by the column the cursor is in");
    if (all.size() == 1) return put(t, note_view_where_drop(t.block, 0));
    std::vector<std::string> said = all;
    said.emplace_back("All of them");
    status_.choose("Take which filter away", said, [this, doc = t.doc, n = all.size()](int i) {
        Table* const now = of(doc);
        if (!now || i < 0) return;
        if (static_cast<size_t>(i) < n) return put(*now, note_view_where_drop(now->block, static_cast<size_t>(i)));
        std::string block = now->block;
        while (!note_view_wheres(block).empty()) block = note_view_where_drop(block, 0);
        put(*now, block);
    });
}

// By the column the cursor is in: a note's own is its folder, a task's its note.
void NoteTableFeature::group(Table& t) {
    std::string by = t.col ? name_of(t, t.col).said : t.answer.tasks ? "note" : t.answer.outline ? "" : "folder";
    if (!t.group.empty() && (by.empty() || t.group[0].said == by)) return put(t, note_view_put(t.block, "group", ""));
    if (by.empty()) return status_.notify("Go to the column to group them by first");
    put(t, note_view_put(t.block, "group", note_view_name(by)));
}

void NoteTableFeature::fold(Table& t) {
    if (t.line >= t.lines.size() || t.lines[t.line].group == NoteTableLine::kNone) return;
    const size_t g = t.lines[t.line].group;
    const std::string said = t.answer.groups[g].said;
    for (size_t k = 0; k < t.lines.size(); ++k)
        if (t.lines[k].heading() && t.lines[k].group == g) t.line = k;  // (its heading is what is left)
    put(t, note_view_fold(t.block, said, !t.lines[t.line].folded));
}

void NoteTableFeature::add_column(Table& t) {
    NotesIndex* const index = notes_.index();
    if (!index) return;
    asking_ = true;
    index->query([this, doc = t.doc, own = notes_.folders().of(t.in), main = tasks_.main_queue().handle()](NotesAll* db) {
        main.post([this, doc, own, used = db ? db->props(own) : std::vector<NotePropUse>()]() mutable {
            asking_ = false;
            Table* const now = of(doc);
            if (!now) return;
            std::vector<std::string> names, notes;
            const auto offer = [&](const std::string& said, const std::string& note) {
                const Name n = named(now->block, said);
                bool there = said.empty() || note_view_same(n, name_of(*now, 0));
                for (const Name& c : now->answer.columns) there = there || note_view_same(n, c);
                for (const std::string& o : names) there = there || str_lower(o) == str_lower(said);
                if (!there) names.push_back(said), notes.push_back(note);
            };
            std::ranges::stable_sort(used, std::ranges::greater{}, &NotePropUse::notes);
            for (const std::string& p : now->answer.props) offer(p, "of its headings");
            for (const NotePropUse& u : used) offer((now->answer.outline ? "note." : "") + u.name, std::to_string(u.notes) + (u.notes == 1 ? " note" : " notes"));
            if (own < now->types.size())
                for (const auto& [name, type] : now->types[own]) offer(name, note_prop_type_text(type));
            for (const NoteQueryBuiltin& b : note_query_builtins(query_of(now->block))) offer(b.name, now->answer.tasks ? "of every task" : now->answer.outline ? "of every heading" : "of every note");
            const auto add = [this, doc](const std::string& said) {
                Table* const to = of(doc);
                const std::string name(str_trim(said));
                if (!to || name.empty()) return;
                const Name n = named(to->block, name);
                if (const std::string why = n.field == NoteQuery::kProp ? note_prop_name_wrong(n.note ? name.substr(std::min<size_t>(name.size(), 5)) : name) : std::string(); !why.empty()) return status_.notify(why, 1);
                std::vector<Name> show = to->answer.columns;
                if (const auto at = std::ranges::find_if(show, [&](const Name& c) { return note_view_same(c, n); }); at != show.end()) return go(*to, static_cast<i64>(to->line), at - show.begin() + 1);
                show.insert(show.begin() + static_cast<std::ptrdiff_t>(std::min(to->col, show.size())), n);
                ++to->col;
                put(*to, note_view_columns(to->block, show));
            };
            status_.choose("Add which column", names, [names, add](int i) {
                if (i >= 0 && static_cast<size_t>(i) < names.size()) add(names[static_cast<size_t>(i)]);
            });
            status_.choose_typed(add);
            status_.find_notes(notes);
            status_.find_ask_footer("A name none has is a new property: type it");
        });
    });
}

void NoteTableFeature::hide_column(Table& t) {
    if (!t.col) return status_.notify("The first column says which each row is: it stays");
    if (t.answer.columns.size() < 2) return status_.notify("One column stays: a adds another first");
    std::vector<Name> show = t.answer.columns;
    show.erase(show.begin() + static_cast<std::ptrdiff_t>(t.col - 1));
    put(t, note_view_columns(t.block, show));
}

void NoteTableFeature::move_column(Table& t, int by) {
    const i64 to = static_cast<i64>(t.col) + by;
    if (!t.col || to < 1 || to > static_cast<i64>(t.answer.columns.size())) return;
    std::vector<Name> show = t.answer.columns;
    std::swap(show[t.col - 1], show[static_cast<size_t>(to - 1)]);
    t.col = static_cast<size_t>(to);
    put(t, note_view_columns(t.block, show));
}

// Which notes: what its first line says.
void NoteTableFeature::find_part(Table& t) {
    const NoteQuery q = query_of(t.block);
    const char* const key = q.tasks ? "tasks" : q.outline ? "outline" : "notes";
    status_.ask(q.outline ? "The outline of which note" : q.tasks ? "The tasks of which notes" : "Which notes", q.outline ? "[[" + q.find + "]]" : q.find, [this, doc = t.doc, key, outline = q.outline](const std::string& typed) {
        Table* const now = of(doc);
        std::string says(str_trim(typed));
        if (!now || (outline && says.empty())) return;
        if (outline && !says.starts_with("[[")) says = "[[" + says + "]]";
        put(*now, note_view_put(now->block, key, says));
        if (Doc* const d = docs_.find_doc(doc)) d->title = title_of(*now);
    });
    if (!q.outline) status_.find_ask_footer("As in Find in notes: tag:paper, path:cs, folder:Papers, words; nothing: all of them");
}

void NoteTableFeature::edit_query(Table& t) {
    if (t.kept.empty()) return status_.notify("Keep it under a name first (w): its query is then a block in " + std::string(kNoteViewsFile));
    const std::string place = views_place(t);
    for (const NoteView& v : note_views(views_text(place)))
        if (v.title == t.kept) return docs_.open_at(notes_.whole(place), v.line, 0);
}

// ---------------------------------------------------------------- a cell changed

std::optional<NoteField> NoteTableFeature::field(Table& t, std::string* text) {
    const Row* const r = row(t);
    std::string why;
    if (!r) return std::nullopt;
    if (!moves_.text(r->place, text, &why)) return status_.notify(why, 2), std::nullopt;
    const size_t f = notes_.folders().of(r->place);
    return note_field(*text, *r, name_of(t, t.col), f < t.types.size() ? t.types[f] : NotePropTypes(), like(t, t.col));
}

void NoteTableFeature::edit(Table& t, bool choose, bool empty) {
    const Row* const r = row(t);
    if (!r) return fold(t);
    if (!t.col && choose && r->task < 0) return open_row(t);  // (its name is no property)
    std::string text;
    const std::optional<NoteField> f = field(t, &text);
    if (!f) return;
    if (f->where == NoteField::kNowhere) return status_.notify(f->why);
    if (choose && f->type.kind == Type::kYesNo) return turn(t);
    if (choose && f->type.kind == Type::kChoice) return edit_choice(t, *f);
    if (choose && f->type.kind == Type::kLink) return edit_link(t, *f);
    Typing now;
    now.row = *r, now.col = t.col, now.name = name_of(t, t.col), now.field = *f;
    if (!empty) now.text = f->typed();
    now.caret = now.text.size();
    t.typing = std::move(now);
    t.follow = true;
    fill(t);
}

void NoteTableFeature::edit_choice(Table& t, const NoteField& f) {
    std::vector<std::string> of = f.type.choices;
    const auto same = [](const std::string& a) { return [low = str_lower(a)](const std::string& b) { return str_lower(b) == low; }; };
    for (const std::string& v : f.values)
        if (std::ranges::none_of(of, same(v))) of.push_back(v);
    std::vector<std::string> rows;
    for (const std::string& c : of) rows.push_back((std::ranges::any_of(f.values, same(c)) ? "\xE2\x9C\x93 " : "  ") + c);
    const size_t choices = of.size();
    if (!f.values.empty()) rows.emplace_back("  Nothing");
    const Row r = *row(t);
    status_.choose(f.name + " of " + quoted(r.said), rows, [this, doc = t.doc, r, col = t.col, name = name_of(t, t.col), f, of, choices, same](int i) {
        Table* const now = this->of(doc);
        if (!now || i < 0) return;
        const size_t at = static_cast<size_t>(i);
        if (at >= choices) return (void)cell_put(*now, r, col, name, {});
        if (!f.type.many) return (void)cell_put(*now, r, col, name, of[at]);
        NoteField next = f;
        if (!std::erase_if(next.values, same(of[at]))) next.values.push_back(of[at]);
        if (cell_put(*now, r, col, name, next.typed()) && row(*now) && now->col == col) edit(*now, true, false);  // (more of them, until it is left)
    });
}

void NoteTableFeature::edit_link(Table& t, const NoteField& f) {
    const Row r = *row(t);
    const auto one_more = [this, doc = t.doc, r, col = t.col, name = name_of(t, t.col), f] {
        notes_.choose_note(f.name + " of " + quoted(r.said) + ": which note?", "A name none has: a note to come", {}, [this, doc, r, col, name, f](const std::string&, const std::string& link) {
            Table* const now = of(doc);
            if (!now) return;
            NoteField next = f;
            if (!f.type.many) next.values.clear();
            next.values.push_back("[[" + link + "]]");
            (void)cell_put(*now, r, col, name, next.typed());
        }, r.place);
    };
    if (f.values.empty()) return one_more();
    std::vector<std::string> rows{f.type.many ? "One more note\xE2\x80\xA6" : "Another note\xE2\x80\xA6"};
    for (const std::string& v : f.values) rows.push_back("Take " + v + " out");
    status_.choose(f.name + " of " + quoted(r.said), rows, [this, doc = t.doc, r, col = t.col, name = name_of(t, t.col), f, one_more](int i) {
        Table* const now = of(doc);
        if (!now || i < 0) return;
        if (!i) return one_more();
        NoteField next = f;
        next.values.erase(next.values.begin() + (i - 1));
        (void)cell_put(*now, r, col, name, next.typed());
    });
}

// A yes made a no; in a table of tasks, the task ticked, whatever the column.
void NoteTableFeature::turn(Table& t) {
    const Row* const r = row(t);
    if (!r) return fold(t);
    std::string text;
    const std::optional<NoteField> f = field(t, &text);
    if (!f) return;
    if (f->where != NoteField::kNowhere && f->type.kind == Type::kYesNo) {
        const bool yes = !f->values.empty() && note_value(f->values[0], Type::kYesNo).num != 0;
        const std::string low = f->values.empty() ? std::string() : str_lower(f->values[0]);  // (in the words it has)
        return (void)cell_put(t, Row(*r), t.col, name_of(t, t.col), low == "true" ? "false" : low == "false" ? "true" : yes ? "no" : "yes");
    }
    if (r->task < 0) return status_.notify("Space is for a yes or a no: Enter changes this one");
    Name done;
    done.field = NoteQuery::kDone, done.key = done.said = "done";
    (void)cell_put(t, Row(*r), kNone, done, r->done ? "no" : "yes");
}

// What was typed written in its note, and shown so before the notes are read again.
bool NoteTableFeature::cell_put(Table& t, const Row& r, size_t col, const Name& name, const std::string& typed) {
    std::string text, why;
    if (!moves_.text(r.place, &text, &why)) return status_.notify(why, 2), false;
    const size_t folder = notes_.folders().of(r.place);
    const NotePropTypes& types = folder < t.types.size() ? t.types[folder] : NotePropTypes();
    const Type::Kind kind = col == kNone ? Type::kAny : like(t, col);
    NotePropEdit e;
    if (!note_field_put(text, r, note_field(text, r, name, types, kind), name, typed, note_today(), &e, &why)) return status_.notify(why, 1), false;
    if (e == NotePropEdit() || text.substr(e.from, e.to - e.from) == e.put) return true;
    const std::vector<NoteLinkEdit> edits{{e.from, e.to, e.put}};
    if (!moves_.change({{r.place, edits}}, "a cell of a table")) return false;
    ++undos_;
    t.stale = true;  // (sorted, filtered and counted again once the note has been read)
    const std::string now = note_edited(text, edits);
    const size_t at = again(t.answer.rows, r);
    if (at == kNone) return true;
    Row& shown = t.answer.rows[at];
    if (name.field == NoteQuery::kText) shown.said = str_trim(typed);
    const NoteField f = note_field(now, shown, name, types, kind);
    if (name.field == NoteQuery::kDone) {
        shown.done = !f.values.empty() && note_value(f.values[0], Type::kYesNo).num != 0;
        const NoteField due = note_field(now, shown, named(t.block, "due"), types, Type::kDate);
        if (!shown.done && !r.done && !due.values.empty() && due.values[0] != r.due) status_.notify("Done for now: it is due again " + note_day_text(due.values[0], note_today()));
    }
    for (size_t c = 0; c < t.answer.columns.size(); ++c) {
        if (!note_view_same(t.answer.columns[c], name)) continue;
        shown.cells[c].clear();
        for (const std::string& v : f.values) shown.cells[c].push_back(note_value(v, f.type.kind == Type::kChoice || f.type.kind == Type::kAny ? Type::kAny : f.type.kind));
    }
    ++t.gen;
    fill(t);
    return true;
}

bool NoteTableFeature::commit(Table& t) {
    if (!t.typing) return true;
    const Typing& w = *t.typing;
    if (w.text != w.field.typed() && !cell_put(t, Row(w.row), w.col, Name(w.name), std::string(w.text))) return false;  // (it stays open, what is wrong said)
    t.typing.reset();
    fill(t);
    return true;
}

void NoteTableFeature::undo(Table& t) {
    if (!undos_) return status_.notify("No cell changed here is left to undo");
    --undos_;
    (void)input_.command_by_title("Undo the last change to files");
    notes_.look();
    t.stale = true;
}

// ---------------------------------------------------------------- moving about

void NoteTableFeature::go(Table& t, i64 line, i64 col) {
    t.line = static_cast<size_t>(std::clamp<i64>(line, 0, std::max<i64>(static_cast<i64>(t.lines.size()) - 1, 0)));
    t.col = static_cast<size_t>(std::clamp<i64>(col, 0, static_cast<i64>(columns(t)) - 1));
    t.follow = true;
    fill(t);
}

void NoteTableFeature::open_row(Table& t) {
    if (const Row* const r = row(t)) docs_.open_at(notes_.whole(r->place), r->line, 0);
    else fold(t);
}

void NoteTableFeature::copy(Table& t, bool whole_row) {
    const Row* const r = row(t);
    if (!r) return;
    std::string s;
    for (size_t c = whole_row ? 0 : t.col; c < (whole_row ? columns(t) : t.col + 1); ++c) s += (whole_row && c ? "\t" : "") + cell_text(t, *r, c, today_);
    input_.clip_set(s);
    status_.notify(whole_row ? "Copied the row" : s.empty() ? "Nothing to copy: the cell is empty" : "Copied " + quoted(s));
}

void NoteTableFeature::find_next(Table& t, int by) {
    if (t.find.empty() || t.lines.empty()) return;
    const std::string low = str_lower(t.find);
    const i64 n = static_cast<i64>(t.lines.size());
    for (i64 k = 1; k <= n; ++k) {
        const i64 at = ((static_cast<i64>(t.line) + by * k) % n + n) % n;
        const NoteTableLine& l = t.lines[static_cast<size_t>(at)];
        if (l.heading()) continue;
        for (size_t c = 0; c < columns(t); ++c)
            if (str_lower(cell_text(t, t.answer.rows[l.row], c, today_)).contains(low)) return go(t, at, static_cast<i64>(c));
    }
    status_.notify("Nothing here has " + quoted(t.find) + " in it (in groups that are folded: not looked at)");
}

// ---------------------------------------------------------------- keys

bool NoteTableFeature::text(const char* typed) {
    Table* const t = front();
    if (!t || !t->typing || panels_.panel_has_keyboard()) return false;
    std::string s(typed);
    std::erase_if(s, [](char c) { return static_cast<u8>(c) < 0x20; });
    t->typing->text.insert(t->typing->caret, s);
    t->typing->caret += s.size();
    status_.redraw();
    return true;
}

bool NoteTableFeature::typing_key(const SDL_KeyboardEvent& k) {
    Table* const t = front();
    if (!t || !t->typing || panels_.panel_has_keyboard()) return false;
    Typing& w = *t->typing;
    std::string& s = w.text;
    const bool word = k.mod & kWordMod, line = k.mod & SDL_KMOD_GUI, held = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI);
    const auto left = [&] {
        size_t at = before(s, w.caret);
        if (line) return size_t{0};
        while (word && at && s[at] == ' ') at = before(s, at);
        while (word && at && s[before(s, at)] != ' ') at = before(s, at);
        return at;
    };
    const auto right = [&] {
        size_t at = after(s, w.caret);
        if (line) return s.size();
        while (word && at < s.size() && s[at] != ' ') at = after(s, at);
        return at;
    };
    const auto drop = [&](size_t from, size_t to) { s.erase(from, to - from), w.caret = from; };
    switch (k.key) {
        case SDLK_ESCAPE: t->typing.reset(), fill(*t); return true;
        case SDLK_RETURN: case SDLK_KP_ENTER: (void)commit(*t); return true;
        case SDLK_TAB:
            if (held) return false;
            if (commit(*t)) go(*t, static_cast<i64>(t->line), static_cast<i64>(t->col) + (k.mod & SDL_KMOD_SHIFT ? -1 : 1));
            return true;
        case SDLK_UP: case SDLK_DOWN:
            if (held) return false;
            if (commit(*t)) go(*t, static_cast<i64>(t->line) + (k.key == SDLK_UP ? -1 : 1), static_cast<i64>(t->col));
            return true;
        case SDLK_LEFT: w.caret = left(); break;
        case SDLK_RIGHT: w.caret = right(); break;
        case SDLK_HOME: w.caret = 0; break;
        case SDLK_END: w.caret = s.size(); break;
        case SDLK_BACKSPACE: drop(left(), w.caret); break;
        case SDLK_DELETE: drop(w.caret, right()); break;
        case SDLK_V:
            if (!(k.mod & kPrimaryMod)) return !held;
            if (std::string clip = input_.clip_get(); !clip.empty()) {
                clip = str_trim(clip);
                std::ranges::replace(clip, '\n', ' ');
                (void)text(clip.c_str());
            }
            return true;
        case SDLK_U:
            if (!(k.mod & SDL_KMOD_CTRL)) return !held;
            drop(0, w.caret);
            break;
        default: return !held && (k.key < SDLK_F1 || k.key > SDLK_F12);  // (what it types comes as text)
    }
    status_.redraw();
    return true;
}

bool NoteTableFeature::key(const SDL_KeyboardEvent& k) {
    Table* const at = front();
    if (!at || !panels_.view_keys()) return begun_ = 0, false;
    Table& t = *at;
    const bool up = k.mod & SDL_KMOD_SHIFT;
    const i64 line = static_cast<i64>(t.line), col = static_cast<i64>(t.col), page = std::max<i64>(t.row ? (t.end - t.y) / t.row - 1 : 10, 1);
    const auto taken = [&] { return panels_.key_taken(), true; };
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) {
        begun_ = 0;
        if (k.key == SDLK_C && k.mod & kPrimaryMod) return copy(t, false), taken();
        if (!(k.mod & SDL_KMOD_CTRL) || (k.key != SDLK_D && k.key != SDLK_U)) return false;
        return go(t, line + (k.key == SDLK_D ? page / 2 : -page / 2), col), taken();
    }
    if (const char was = std::exchange(begun_, 0); was == 'g') {
        if (k.key == SDLK_G) return go(t, 0, col), taken();
        if (k.key == SDLK_B) return group(t), taken();
        return taken();
    }
    switch (k.key) {
        case SDLK_LEFT: go(t, line, col - 1); break;
        case SDLK_RIGHT: go(t, line, col + 1); break;
        case SDLK_H: up ? move_column(t, -1) : go(t, line, col - 1); break;
        case SDLK_L: up ? move_column(t, 1) : go(t, line, col + 1); break;
        case SDLK_TAB: go(t, line, col + (up ? -1 : 1)); break;
        case SDLK_UP: case SDLK_K: go(t, line - 1, col); break;
        case SDLK_DOWN: case SDLK_J: go(t, line + 1, col); break;
        case SDLK_PAGEUP: go(t, line - page, col); break;
        case SDLK_PAGEDOWN: go(t, line + page, col); break;
        case SDLK_HOME: case SDLK_0: go(t, line, 0); break;
        case SDLK_END: case SDLK_DOLLAR: go(t, line, static_cast<i64>(columns(t))); break;
        case SDLK_4:
            if (!up) return false;
            go(t, line, static_cast<i64>(columns(t)));
            break;
        case SDLK_G:
            if (up) go(t, static_cast<i64>(t.lines.size()), col);
            else begun_ = 'g';
            break;
        case SDLK_S: sort(t, t.col, up); break;
        case SDLK_F: up ? unfilter(t) : filter(t); break;
        case SDLK_A: add_column(t); break;
        case SDLK_MINUS: case SDLK_KP_MINUS: hide_column(t); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: edit(t, true, false); break;
        case SDLK_I: edit(t, false, false); break;
        case SDLK_C: edit(t, false, true); break;
        case SDLK_X: case SDLK_DELETE: case SDLK_BACKSPACE:
            if (const Row* const r = row(t)) (void)cell_put(t, Row(*r), t.col, name_of(t, t.col), {});
            break;
        case SDLK_SPACE: turn(t); break;
        case SDLK_O: open_row(t); break;
        case SDLK_Y: copy(t, up); break;
        case SDLK_U: undo(t); break;
        case SDLK_W: save(t); break;
        case SDLK_E: up ? edit_query(t) : find_part(t); break;
        case SDLK_N: find_next(t, up ? -1 : 1); break;
        case SDLK_SLASH:
            if (up) return false;
            status_.ask("Find in the table", t.find, [this, doc = t.doc](const std::string& typed) {
                if (Table* const now = of(doc)) now->find = str_trim(typed), find_next(*now, 1);
            });
            break;
        default: return false;
    }
    return taken();
}

}  // namespace blit
