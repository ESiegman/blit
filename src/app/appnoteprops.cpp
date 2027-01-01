// A note's properties as fields (appnoteprops.hpp).
#include "appnoteprops.hpp"

#include <algorithm>

#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "notefiles.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "textchange.hpp"

namespace blit {

namespace {

constexpr size_t kMostUsed = 50;  // values of other notes offered
constexpr const char* kHas = "\xE2\x9C\x93 ";  // (in front of a value it has)

std::string quoted(std::string_view s) { return "\xE2\x80\x9C" + std::string(s) + "\xE2\x80\x9D"; }

std::string values_said(const NoteProp& p) {
    if (p.nested) return "(lines of its own)";
    std::string out;
    for (const std::string& v : p.values) out += (out.empty() ? "" : ", ") + v;
    return out.empty() ? "(nothing)" : out;
}

// At most so many bytes, and not a part of a character.
std::string cut(std::string s, size_t most) {
    if (s.size() <= most) return s;
    while (most > 0 && (static_cast<u8>(s[most]) & 0xC0) == 0x80) --most;
    return s.substr(0, most) + "\xE2\x80\xA6";
}

std::string wide(std::string s, size_t cols) {
    const size_t w = width_of(s);
    return w < cols ? s + std::string(cols - w, ' ') : s;
}

bool date_like(const std::string& name) { return name == "date" || name.ends_with(" date") || name == "due" || name == "deadline"; }

}  // namespace

NotePropsFeature::NotePropsFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks) : notes_(notes), docs_(docs), status_(status), tasks_(tasks) {}

const NoteProp* NotePropsFeature::Front::prop(const std::string& name) const {
    const std::string key = str_lower(name);
    const auto it = std::ranges::find_if(props, [&](const NoteProp& p) { return str_lower(p.name) == key; });
    return it == props.end() ? nullptr : &*it;
}

// What it is: by Properties.md, else (its kind kAny) whether it has several.
NotePropType NotePropsFeature::Front::type(const std::string& name) const {
    const std::string key = str_lower(name);
    if (const auto it = types.find(key); it != types.end()) return it->second;
    const NoteProp* const p = prop(name);
    return {NotePropType::kAny, key == "tags" || key == "aliases" || key == "code" || (p && p->list), {}};
}

bool NotePropsFeature::front(Front* out, bool say) {
    const Doc* const d = docs_.front_doc();
    const std::string in = d && d->has_own_text() && note_file(d->ed.path) ? notes_.inside(full_path(d->ed.path)) : std::string();
    if (in.empty()) {
        if (say) status_.notify("Open a note of the notes folder first: the properties are of the one in front", 1);
        return false;
    }
    if (d->read_only) {
        if (say) status_.notify("The note is read-only", 1);
        return false;
    }
    out->doc = d->id, out->in = in, out->text = docs_.front_text();
    out->props = note_read(out->text).front.props;
    const NoteFolders& folders = notes_.folders();
    std::string types;
    if (const std::string file = folders.key(folders.of(in)) + kNotePropsFile; fs_kind(notes_.whole(file)) == 1) (void)notes_.text_now(file, &types);
    out->types = note_prop_types(types);
    return true;
}

bool NotePropsFeature::same(u64 doc) { return docs_.front_id() == doc; }

void NotePropsFeature::ask(u64 doc, std::function<std::vector<NotePropUse>(NotesAll*, size_t)> what, std::function<void(std::vector<NotePropUse>)> then) {
    NotesIndex* const index = notes_.index_there();
    if (!index) return then({});
    asking_ = true;
    index->look_up([this, doc, what = std::move(what), then = std::move(then), own = notes_.folders().of(notes_.inside(docs_.front_path())), main = tasks_.main_queue().handle()](NotesAll* db) {
        main.post([this, doc, then, got = db ? what(db, own) : std::vector<NotePropUse>()] {
            asking_ = false;
            if (same(doc)) then(got);
        });
    });
}

// ---------------------------------------------------------------- all of them

void NotePropsFeature::edit() {
    Front f;
    if (!front(&f, true)) return;
    if (f.props.empty()) return add(f.doc);
    size_t names = 0, values = 0;
    std::vector<std::string> said;
    for (const NoteProp& p : f.props) {
        said.push_back(values_said(p));
        if (said.back().size() > 60) said.back() = cut(said.back(), 60);
        names = std::max<size_t>(names, width_of(p.name)), values = std::max<size_t>(values, width_of(said.back()));
    }
    std::vector<std::string> rows;
    for (size_t k = 0; k < f.props.size(); ++k) {
        const NoteProp& p = f.props[k];
        const auto t = f.types.find(str_lower(p.name));
        const std::string wrong = t == f.types.end() ? std::string() : note_prop_wrong(p, t->second);
        rows.push_back(wide(p.name, names) + "  " + wide(said[k], values) + (t == f.types.end() ? "" : "  " + (wrong.empty() ? note_prop_type_text(t->second) : "\xE2\x9A\xA0 " + wrong)));
    }
    rows.emplace_back("Add a property\xE2\x80\xA6");
    status_.choose("This note's properties", rows, [this, doc = f.doc, props = f.props](int i) {
        if (i < 0 || !same(doc)) return;
        if (static_cast<size_t>(i) >= props.size()) return add(doc);
        open(doc, props[static_cast<size_t>(i)].name);
    });
}

void NotePropsFeature::add(u64 doc) {
    ask(doc, [](NotesAll* db, size_t own) { return db->props(own); }, [this, doc](std::vector<NotePropUse> used) {
        Front f;
        if (!front(&f, true)) return;
        std::ranges::stable_sort(used, std::ranges::greater{}, &NotePropUse::notes);
        std::vector<std::string> names;
        const auto offer = [&](const std::string& name) {
            if (!f.prop(name) && std::ranges::none_of(names, [&](const std::string& n) { return str_lower(n) == str_lower(name); })) names.push_back(name);
        };
        for (const NotePropUse& u : used) offer(u.name);
        for (const auto& [name, t] : f.types) offer(name);
        for (const char* n : {"tags", "aliases", "date"}) offer(n);
        status_.choose("Add which property", names, [this, doc, names](int i) {
            if (i >= 0 && same(doc) && static_cast<size_t>(i) < names.size()) open(doc, names[static_cast<size_t>(i)]);
        });
        status_.choose_typed([this, doc](const std::string& text) -> std::string {
            const std::string name(str_trim(text));
            if (name.empty() || !same(doc)) return {};
            if (const std::string why = note_prop_name_wrong(name); !why.empty()) return why;
            open(doc, name);
            return {};
        });
        status_.find_ask_footer("Those of the other notes; a new one by typing its name");
    });
}

// ---------------------------------------------------------------- one

void NotePropsFeature::field(u32 line) {
    Front f;
    if (!front(&f, true)) return;
    for (const NoteProp& p : f.props)
        if (line >= p.line && line < p.end) return open(f.doc, p.name);
}

void NotePropsFeature::turn(u32 line) {
    Front f;
    if (!front(&f, true)) return;
    for (const NoteProp& p : f.props)
        if (line == p.line && p.values.size() == 1)
            if (const NoteValue v = note_value(p.values[0], NotePropType::kYesNo); v.kind == NotePropType::kYesNo) {
                const std::string low = str_lower(p.values[0]);  // (in the words it has)
                return change(note_prop_put(f.text, p.name, {low == "true" ? "false" : low == "false" ? "true" : v.num != 0 ? "no" : "yes"}));
            }
}

void NotePropsFeature::open(u64 doc, const std::string& name) {
    ask(doc, [key = str_lower(name)](NotesAll* db, size_t own) { return db->prop_values(key, own, kMostUsed); }, [this, name](const std::vector<NotePropUse>& used) {
        Front f;
        if (front(&f, true)) field_shown(f, name, used);
    });
}

void NotePropsFeature::field_shown(const Front& f, const std::string& name, const std::vector<NotePropUse>& used) {
    const NoteProp* const p = f.prop(name);
    if (p && p->nested) {
        docs_.open_at(docs_.front_path(), p->line, 0);
        return status_.notify(quoted(p->name) + " has lines of its own that are no values: change it in the text", 1);
    }
    const NotePropType t = f.type(name);
    const std::vector<std::string> has = p ? p->values : std::vector<std::string>();
    const u64 doc = f.doc;
    const std::string today = note_today();
    struct Row {
        std::string said;
        std::function<void()> then;
    };
    std::vector<Row> rows;
    const auto is_there = [&](const std::string& v) { return std::ranges::find_if(has, [&](const std::string& h) { return str_lower(h) == str_lower(v); }) != has.end(); };
    // One that it may have: chosen, it is all it has, or one more (or one less) of several.
    const auto offer = [&](const std::string& value, const std::string& said) {
        const bool there = is_there(value);
        std::vector<std::string> now{value};
        if (t.many) {
            now = has;
            if (there) std::erase_if(now, [&](const std::string& h) { return str_lower(h) == str_lower(value); });
            else now.push_back(value);
        }
        rows.push_back({(there ? kHas : "  ") + said, [this, doc, name, now] { put(doc, name, now); }});
    };
    std::string footer;
    const NotePropType::Kind kind = t.kind != NotePropType::kAny ? t.kind : has.empty() ? date_like(str_lower(name)) ? NotePropType::kDate : NotePropType::kAny : note_value(has[0]).kind;
    switch (kind) {
        case NotePropType::kChoice:
            for (const std::string& c : t.choices) offer(c, c);
            for (const std::string& h : has)
                if (std::ranges::none_of(t.choices, [&](const std::string& c) { return str_lower(c) == str_lower(h); })) offer(h, h);
            break;
        case NotePropType::kYesNo:
            for (const char* v : {"yes", "no"}) offer(v, v);
            break;
        case NotePropType::kDate:
            for (const std::string& h : has) offer(h, h);
            for (const auto& [word, days] : {std::pair("Today", 0), std::pair("Tomorrow", 1), std::pair("In a week", 7)})
                if (const std::string day = note_day_plus(today, days); !is_there(day)) offer(day, std::string(word) + ", " + day);
            footer = "A day as a word too: 2026-01-20, fri, +3d, +2w, jan 20";
            break;
        case NotePropType::kLink:
            for (const std::string& h : has) offer(h, h);
            rows.push_back({"  A note\xE2\x80\xA6", [this, doc, name, has, many = t.many, in = f.in] {
                                notes_.choose_note(name + ": which note?", "A name none has: a note to come", {}, [this, doc, name, has, many](const std::string&, const std::string& link) {
                                    std::vector<std::string> now = many ? has : std::vector<std::string>();
                                    now.push_back("[[" + link + "]]");
                                    put(doc, name, now);
                                }, in);
                            }});
            for (const NotePropUse& u : used)
                if (!is_there(u.name)) offer(u.name, u.name);
            break;
        case NotePropType::kAny:
        case NotePropType::kText:
        case NotePropType::kNumber:
            for (const std::string& h : has) offer(h, h);
            if (!t.many && has.size() == 1)
                rows.push_back({"  Change " + quoted(cut(has[0], 40)) + "\xE2\x80\xA6", [this, doc, name, was = has[0]] {
                                    status_.ask(name, was, [this, doc, name](const std::string& now) { typed(doc, name, now); });
                                }});
            for (const NotePropUse& u : used)
                if (!is_there(u.name)) offer(u.name, u.name);
            footer = kind == NotePropType::kNumber ? "A number: type it" : t.many ? "One more: type it" : "What it is to be: type it";
            break;
    }
    std::vector<std::string> others;
    for (const NotePropUse& u : used) others.push_back(u.name);
    rows.push_back({"  Its type: " + (t.kind == NotePropType::kAny ? "none given" : note_prop_type_text(t)) + "\xE2\x80\xA6", [this, doc, name, others] { type(doc, name, others); }});
    if (p) rows.push_back({"  Take " + quoted(p->name) + " out of this note", [this, doc, name] { drop(doc, name); }});
    std::vector<std::string> said;
    for (const Row& r : rows) said.push_back(r.said);
    status_.choose(name, said, [this, doc, rows](int i) {
        if (!same(doc)) return;
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        rows[static_cast<size_t>(i)].then();
    });
    status_.choose_typed([this, doc, name](const std::string& text) { typed(doc, name, text); });
    if (!footer.empty()) status_.find_ask_footer(footer);
}

void NotePropsFeature::typed(u64 doc, const std::string& name, const std::string& text) {
    Front f;
    if (!same(doc) || !front(&f, true)) return;
    NotePropType t = f.type(name);
    const NoteProp* const p = f.prop(name);
    // (A date's word is one where nothing says that it is a date, if what is there is.)
    if (t.kind == NotePropType::kAny && (p && p->values.size() == 1 ? note_value(p->values[0]).kind == NotePropType::kDate : !p && date_like(str_lower(name))) && !note_day_said(text, note_today()).empty()) t.kind = NotePropType::kDate;
    std::string value, why;
    if (!note_prop_typed(text, t, note_today(), &value, &why)) return status_.refuse(why);
    std::vector<std::string> now = t.many && p ? p->values : std::vector<std::string>();
    if (!value.empty() && std::ranges::find(now, value) == now.end()) now.push_back(value);
    put(doc, name, now);
}

void NotePropsFeature::change(const NotePropEdit& e) {
    const Doc* const d = docs_.front_doc();
    if (!d || (e.from == e.to && e.put.empty())) return;
    const u64 c = d->ed.cursor();  // (it stays where it was in the text)
    (void)docs_.front_changes({{e.from, e.to, e.put}}, {c < e.to || c < e.from ? std::min<u64>(c, e.from) : c - (e.to - e.from) + e.put.size()});
    status_.redraw();
}

void NotePropsFeature::put(u64 doc, const std::string& name, const std::vector<std::string>& values) {
    Front f;
    if (!same(doc) || !front(&f, true)) return;
    const NoteProp* const p = f.prop(name);
    const bool many = f.type(name).many;
    if (!p || p->values != values) change(note_prop_put(f.text, name, values, many));
    if (many) open(doc, name);  // (more of them, until it is left)
    else edit();
}

void NotePropsFeature::drop(u64 doc, const std::string& name) {
    Front f;
    if (!same(doc) || !front(&f, true)) return;
    change(note_prop_drop(f.text, name));
    if (front(&f, false) && !f.props.empty()) edit();
}

// ---------------------------------------------------------------- what it is

void NotePropsFeature::type(u64 doc, const std::string& name, const std::vector<std::string>& used) {
    static const std::vector<std::pair<const char*, NotePropType>> kTypes{
        {"text", {NotePropType::kText, false, {}}},   {"list", {NotePropType::kText, true, {}}},      {"number", {NotePropType::kNumber, false, {}}}, {"date", {NotePropType::kDate, false, {}}},
        {"yes/no", {NotePropType::kYesNo, false, {}}}, {"choice", {NotePropType::kChoice, false, {}}}, {"choices", {NotePropType::kChoice, true, {}}},  {"link", {NotePropType::kLink, false, {}}},
        {"links", {NotePropType::kLink, true, {}}}};
    static constexpr const char* kSaid[] = {"Text", "A list of texts", "A number", "A date", "Yes or no", "One of a few\xE2\x80\xA6", "Some of a few\xE2\x80\xA6", "A link to a note", "Links to notes"};
    status_.choose(quoted(name) + " is, in every note", {std::begin(kSaid), std::end(kSaid)}, [this, doc, name, used](int i) {
        if (i < 0 || static_cast<size_t>(i) >= kTypes.size() || !same(doc)) return;
        NotePropType t = kTypes[static_cast<size_t>(i)].second;
        if (t.kind != NotePropType::kChoice) return type_put(doc, name, t);
        Front f;
        if (!front(&f, true)) return;
        std::vector<std::string> of = f.type(name).choices;
        if (of.empty())
            for (const std::string& u : used)
                if (of.size() < 12 && u.find_first_of(",()") == std::string::npos) of.push_back(u);
        std::string all;
        for (const std::string& c : of) all += (all.empty() ? "" : ", ") + c;
        status_.ask("What " + quoted(name) + " may be, in order", all, [this, doc, name, t](const std::string& text) mutable -> std::string {
            for (const std::string_view c : str_split(text, ','))
                if (const std::string one(str_trim(c)); !one.empty() && std::ranges::find(t.choices, one) == t.choices.end()) t.choices.push_back(one);
            if (t.choices.empty()) return {};
            if (text.find_first_of("()") != std::string::npos) return "A choice has no ( or ) in it";
            type_put(doc, name, t);
            return {};
        });
        status_.find_ask_footer("With commas between: to read, reading, done");
    });
    status_.find_ask_footer(std::string("Kept in ") + kNotePropsFile + ", at the top of the notes folder");
}

void NotePropsFeature::type_put(u64 doc, const std::string& name, const NotePropType& t) {
    const NoteFolders& folders = notes_.folders();
    const std::string place = folders.key(folders.of(notes_.inside(docs_.front_path()))) + kNotePropsFile;
    std::string text, why;
    const bool there = fs_kind(notes_.whole(place)) == 1;
    if (!there && notes_.made_note(place, &why).empty()) return status_.notify(why, 2);
    if (why = notes_.text_now(place, &text); !why.empty()) return status_.notify(why, 2);
    if (why = notes_.change(place, 0, text.size(), note_prop_types_put(there ? text : std::string(), name, t)); !why.empty()) return status_.notify(why, 2);
    open(doc, name);
}

}  // namespace blit
