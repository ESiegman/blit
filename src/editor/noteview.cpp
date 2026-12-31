// A query as a table to work in (noteview.hpp).
#include "noteview.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>

#include "noteoutline.hpp"
#include "noteplan.hpp"
#include "notetasks.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
using Name = NoteQuery::Name;
using Type = NotePropType;

std::string quoted(std::string_view s) { return "\xE2\x80\x9C" + std::string(s) + "\xE2\x80\x9D"; }

// The lines a query may have, in the order they are put in.
constexpr std::array<std::string_view, 10> kKeys{"notes", "tasks", "outline", "title", "where", "sort", "show", "group", "folded", "limit"};
size_t rank(std::string_view key) {
    const size_t k = static_cast<size_t>(std::ranges::find(kKeys, key) - kKeys.begin());
    return k < 3 ? 0 : k;  // (the first three are its first line)
}
// The key a line starts with ("" none).
std::string key_of(std::string_view line) {
    const std::string_view s = str_trim(line);
    const size_t colon = s.find(':');
    if (s.starts_with('#') || colon == kNone) return {};
    const std::string key = str_lower(str_trim(s.substr(0, colon)));
    return std::ranges::find(kKeys, key) == kKeys.end() ? std::string() : key;
}
std::string_view says_of(std::string_view line) { return str_trim(line.substr(line.find(':') + 1)); }

std::vector<std::string> lines_of(std::string_view block) {
    std::vector<std::string> out;
    for (const std::string_view l : str_split(block, '\n')) out.emplace_back(str_trim_right(l, "\r"));
    if (!out.empty() && out.back().empty()) out.pop_back();
    return out;
}
std::string block_of(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    return out;
}
void put_in(std::vector<std::string>* lines, std::string_view key, std::string_view says) {
    size_t at = 0;
    for (size_t k = 0; k < lines->size(); ++k)
        if (const std::string has = key_of((*lines)[k]); !has.empty() && rank(has) <= rank(key)) at = k + 1;
    lines->insert(lines->begin() + static_cast<std::ptrdiff_t>(at), std::string(key) + ": " + std::string(says));
}

// Whether words of a query's line are to be in quotes, `words` being those that end them there.
bool odd(std::string_view s, std::initializer_list<std::string_view> words) {
    if (s.empty() || str_trim(s) != s || s.find("  ") != kNone || s.find_first_of(",()\"=<>!\t") != kNone || s.find("\xE2\x89") != kNone || s.find("\xE2\x80\x9C") != kNone || s.find("[[") != kNone) return true;
    return std::ranges::any_of(str_split(s, ' '), [&](std::string_view w) { return std::ranges::find(words, str_lower(w)) != words.end(); });
}
std::string in_quotes(std::string s) {
    std::ranges::replace(s, '"', '\'');
    return "\"" + s + "\"";
}

NoteQuery read(std::string_view block) {
    NoteQuery q;
    NoteQueryWrong wrong;
    (void)note_query_read(block, &q, &wrong);
    return q;
}

// Several values with commas between, but for those in links and in quotes.
std::vector<std::string> several(std::string_view typed) {
    const std::vector<NoteProp> all = note_read("---\nx: [" + std::string(typed) + "]\n---\n").front.props;
    if (all.size() == 1 && !all[0].nested) return all[0].values;
    std::vector<std::string> out;
    for (const std::string_view v : str_split(typed, ','))
        if (const std::string_view one = str_trim(v); !one.empty()) out.emplace_back(one);
    return out;
}

NoteTask task_of(const NoteQueryAnswer::Row& row) {
    NoteTask t;
    t.text = row.said, t.due = row.due, t.done = row.done, t.line = row.line;
    return t;
}
NoteHeading heading_of(const NoteQueryAnswer::Row& row) { return {row.said, row.line, row.level}; }

// A word of a task's line put another way, taken out (""), or added at its end.
NotePropEdit word_put(const NoteTask& t, std::string_view text, NoteTaskWord::Kind kind, const std::string& put) {
    const auto w = std::ranges::find(t.words, kind, &NoteTaskWord::kind);
    if (w == t.words.end()) return put.empty() ? NotePropEdit() : NotePropEdit{t.end, t.end, (t.end && text[t.end - 1] == ' ' ? "" : " ") + put};
    u32 from = w->from;
    if (put.empty())
        while (from > t.mark + 2 && (text[from - 1] == ' ' || text[from - 1] == '\t')) --from;
    return {from, w->to, put};
}
// Where what is to be done is written, if it is all in one piece in front of the words that say more of it.
std::optional<std::pair<u32, u32>> text_place(const NoteTask& t, std::string_view text) {
    u32 end = t.end;
    for (const NoteTaskWord& w : t.words) end = std::min(end, w.from);
    const size_t from = text.find_first_not_of(" \t", t.mark + 2);
    if (from == kNone || from >= end) return std::nullopt;
    const std::string_view s = str_trim_right(text.substr(from, end - from));
    if (s != t.text) return std::nullopt;
    return std::pair(static_cast<u32>(from), static_cast<u32>(from + s.size()));
}

bool many_by_name(const std::string& key) { return key == "tags" || key == "aliases" || key == "code"; }

}  // namespace

// ---------------------------------------------------------------- the views kept

std::vector<NoteView> note_views(std::string_view text) {
    std::vector<NoteView> out;
    for (const NoteCell& c : note_read(text).cells) {
        if (c.lang != "query" || !c.closed || c.quote || c.indent) continue;
        NoteView v;
        v.block = text.substr(c.from, c.to - c.from);
        v.title = note_view_line(v.block, "title");
        v.line = c.line + 1, v.from = c.from, v.to = c.to;
        if (!v.title.empty() && std::ranges::none_of(out, [&](const NoteView& o) { return str_lower(o.title) == str_lower(v.title); })) out.push_back(std::move(v));
    }
    return out;
}

NotePropEdit note_view_keep(std::string_view text, std::string_view title, std::string_view block) {
    const std::string put = note_view_put(block, "title", title);
    for (const NoteView& v : note_views(text))
        if (str_lower(v.title) == str_lower(title)) return v.block == put ? NotePropEdit() : NotePropEdit{v.from, v.to, put};
    std::string more = "```query\n" + put + "```\n";
    const u32 end = static_cast<u32>(text.size());
    if (str_trim(text).empty()) return {0, end, "# Views\n\nThe tables of the notes that were kept, each by its title.\n\n" + more};
    more.insert(0, text.ends_with("\n\n") ? "" : text.ends_with('\n') ? "\n" : "\n\n");
    return {end, end, more};
}

// ---------------------------------------------------------------- a query's lines

std::string note_view_line(std::string_view block, std::string_view key) {
    for (const std::string& l : lines_of(block))
        if (key_of(l) == key) return std::string(says_of(l));
    return {};
}

std::string note_view_put(std::string_view block, std::string_view key, std::string_view says) {
    std::vector<std::string> lines = lines_of(block), out;
    bool there = false;
    for (std::string& l : lines) {
        if (key_of(l) != key) {
            out.push_back(std::move(l));
        } else if (!std::exchange(there, true) && (!says.empty() || !rank(key))) {
            out.push_back(says_of(l) == says ? std::move(l) : std::string(key) + (says.empty() ? ":" : ": ") + std::string(says));
        }
    }
    if (!there && !says.empty()) put_in(&out, key, says);
    return block_of(out);
}

std::vector<std::string> note_view_wheres(std::string_view block) {
    std::vector<std::string> out;
    for (const std::string& l : lines_of(block))
        if (key_of(l) == "where") out.emplace_back(says_of(l));
    return out;
}

std::string note_view_where_add(std::string_view block, std::string_view test) {
    std::vector<std::string> lines = lines_of(block);
    put_in(&lines, "where", test);
    return block_of(lines);
}

std::string note_view_where_drop(std::string_view block, size_t which) {
    std::vector<std::string> out;
    size_t k = 0;
    for (std::string& l : lines_of(block))
        if (key_of(l) != "where" || k++ != which) out.push_back(std::move(l));
    return block_of(out);
}

std::string note_view_name(std::string_view name) { return odd(name, {"and", "or", "is", "in", "contains", "has", "down", "up", "not"}) ? in_quotes(std::string(name)) : std::string(name); }

std::string note_view_value(std::string_view value) {
    if (value.starts_with("[[") && value.find("]]") == value.size() - 2) return std::string(value);  // (one link, and nothing after it)
    return odd(value, {"and", "or"}) ? in_quotes(std::string(value)) : std::string(value);
}

bool note_view_same(const Name& a, const Name& b) { return a.field == b.field && (a.field != NoteQuery::kProp || (a.key == b.key && a.note == b.note)); }

std::string note_view_sorted(std::string_view block, const Name& by, bool more) {
    std::vector<NoteQuery::Sort> now = read(block).sort;
    const auto it = std::ranges::find_if(now, [&](const NoteQuery::Sort& s) { return note_view_same(s.name, by); });
    const bool there = it != now.end() && (more || now.size() == 1);
    if (!there) {
        if (!more) now.clear();
        now.push_back({by, false});
    } else if (!it->down) {
        it->down = true;
    } else {
        now.erase(it);
    }
    std::string says;
    for (const NoteQuery::Sort& s : now) says += (says.empty() ? "" : ", ") + note_view_name(s.name.said) + (s.down ? " down" : "");
    return note_view_put(block, "sort", says);
}

std::string note_view_columns(std::string_view block, const std::vector<Name>& show) {
    std::string says;
    for (const Name& n : show) says += (says.empty() ? "" : ", ") + note_view_name(n.said);
    return note_view_put(block, "show", says);
}

std::string note_view_fold(std::string_view block, std::string_view group, bool folded) {
    std::vector<std::string> now = read(block).folded;
    const std::string key = str_lower(group);
    std::erase_if(now, [&](const std::string& g) { return str_lower(g) == key; });
    if (folded) now.emplace_back(group);
    std::string says;
    for (const std::string& g : now) says += (says.empty() ? "" : ", ") + (g.empty() ? std::string("\"\"") : note_view_value(g));
    return note_view_put(block, "folded", says);
}

std::string note_view_test(const Name& column, std::string_view typed, std::string* why) {
    std::string_view s = str_trim(typed);
    const std::string name = note_view_name(column.said), low = str_lower(s);
    if (s.empty()) return *why = "Say what to keep: > 3, or a value", std::string();
    if (low == "none" || low == "null" || low == "empty") return "not " + name;
    if (low == "any" || low == "!null") return name;
    std::string op;
    for (const std::string_view o : {"==", "!=", "<=", ">=", "=", "<", ">", "~"})
        if (s.starts_with(o)) {
            op = o == "==" ? "=" : o == "~" ? "contains" : std::string(o);
            s = str_trim(s.substr(o.size()));
            break;
        }
    if (op.empty() && low.starts_with("contains ")) op = "contains", s = str_trim(s.substr(9));
    if (s.empty()) return *why = "What it is held against is missing", std::string();
    const std::vector<std::string> values = several(s);
    if ((op.empty() || op == "=") && values.size() > 1) {
        std::string of;
        for (const std::string& v : values) of += (of.empty() ? "" : ", ") + note_view_value(v);
        return name + " in " + of;
    }
    const std::string value = s.size() >= 2 && s.starts_with('"') && s.find('"', 1) == s.size() - 1 ? std::string(s) : note_view_value(s);
    return name + " " + (op.empty() ? "=" : op) + " " + value;
}

// ---------------------------------------------------------------- its rows

std::vector<NoteTableLine> note_table_lines(const NoteQueryAnswer& a, const std::vector<std::string>& folded) {
    std::vector<NoteTableLine> out;
    if (a.groups.empty()) {
        for (size_t k = 0; k < a.rows.size(); ++k) out.push_back({NoteTableLine::kNone, k, false});
        return out;
    }
    for (size_t g = 0; g < a.groups.size(); ++g) {
        const std::string key = str_lower(a.groups[g].said);
        const bool shut = std::ranges::any_of(folded, [&](const std::string& f) { return str_lower(f) == key; });
        out.push_back({g, NoteTableLine::kNone, shut});
        if (!shut)
            for (const size_t r : a.groups[g].rows) out.push_back({g, r, false});
    }
    return out;
}

std::string note_cell_text(const std::vector<NoteValue>& values, const Name& column, std::string_view today) {
    std::string out;
    for (const NoteValue& v : values) {
        std::string s = v.text;
        if (v.kind == Type::kDate) s = note_day_text(v.text.substr(0, 10), today) + (v.text.size() > 10 ? ", " + v.text.substr(11, 5) : "");
        else if (v.kind == Type::kYesNo) s = v.num != 0 ? "yes" : "no";
        else if (column.field == NoteQuery::kTags) s = "#" + s;
        out += (out.empty() ? "" : ", ") + s;
    }
    return out;
}

// ---------------------------------------------------------------- a cell

std::string NoteField::typed() const {
    std::string out;
    for (const std::string& v : values) {
        const bool comma = values.size() > 1 && v.find(',') != kNone && !v.starts_with("[[");
        out += (out.empty() ? "" : ", ") + (comma ? "\"" + v + "\"" : v);
    }
    return out;
}

NoteField note_field(std::string_view text, const NoteQueryAnswer::Row& row, const Name& column, const NotePropTypes& types, Type::Kind like) {
    NoteField f;
    const auto no = [&](std::string why) {
        f.where = NoteField::kNowhere, f.why = std::move(why);
        return f;
    };
    f.line = row.line;
    f.name = column.said;
    if (column.note && f.name.size() >= 5) f.name = f.name.substr(5);
    f.name = str_trim(std::string(f.name));
    const auto one = [&](NoteField::Where where, Type::Kind kind, const std::string& value) {
        f.where = where, f.type.kind = kind;
        if (!value.empty()) f.values.push_back(value);
        return f;
    };
    const bool task = row.task >= 0, heading = row.level > 0;
    std::optional<NoteTask> t;
    if (task && column.field != NoteQuery::kProp) {
        t = note_task_find(text, task_of(row));
        if (!t) return no("That task has changed in its note");
        f.line = t->line;
    }
    std::string key(str_trim(column.key));
    switch (column.field) {
        case NoteQuery::kProp: break;
        case NoteQuery::kTags:
            if (task || heading) return no("Tags are changed in the note's text");
            key = f.name = "tags";
            break;
        case NoteQuery::kName: return no(task || heading ? "That is the note it is in" : "A note is given another name by \"Rename or move this note\xE2\x80\xA6\", which changes the links to it too");
        case NoteQuery::kPath:
        case NoteQuery::kFolder: return no("A note is moved by \"Rename or move this note\xE2\x80\xA6\", which changes the links to it too");
        case NoteQuery::kChanged: return no("That is when the note was last written");
        case NoteQuery::kLevel: return no("A heading's level is changed in the note's text");
        case NoteQuery::kText:
            if (heading) return no("A heading is changed in the note's text");
            if (!text_place(*t, text)) return no("Its text has words like due: in the middle: change it in the note");
            return one(NoteField::kTask, Type::kText, t->text);
        case NoteQuery::kDue: return one(NoteField::kTask, Type::kDate, t->due);
        case NoteQuery::kAt: return one(NoteField::kTask, Type::kText, t->at);
        case NoteQuery::kEffort: return one(NoteField::kTask, Type::kText, t->effort ? note_effort_text(t->effort) : std::string());
        case NoteQuery::kRepeat: return one(NoteField::kTask, Type::kText, t->repeat);
        case NoteQuery::kId: return one(NoteField::kTask, Type::kText, t->id);
        case NoteQuery::kDone: return one(NoteField::kTask, Type::kYesNo, t->done ? "yes" : "no");
        case NoteQuery::kLast:
        case NoteQuery::kStreak: return no("That is counted as the task is ticked");
        case NoteQuery::kWaiting: return no("That follows from the tasks it needs (needs:)");
    }
    std::vector<NoteProp> props;
    f.where = heading && !column.note ? NoteField::kHeading : NoteField::kFront;
    if (f.where == NoteField::kHeading) {
        std::vector<NoteOutlineRow> all = note_outline(text);
        const i32 at = note_outline_find(all, heading_of(row));
        if (at < 0) return no("That heading has changed in its note");
        props = std::move(all[static_cast<size_t>(at)].props);
        f.line = all[static_cast<size_t>(at)].heading.line;
    } else {
        props = note_read(text).front.props;
    }
    const auto p = std::ranges::find_if(props, [&](const NoteProp& x) { return str_lower(x.name) == key; });
    if (p != props.end()) {
        f.name = p->name, f.line = p->line;
        if (p->nested) return no(quoted(p->name) + " has lines of its own that are no values: change it in the note");
        f.values = p->values;
    }
    if (const auto given = types.find(key); given != types.end()) {
        f.type = given->second, f.given = true;
        if (p != props.end()) f.wrong = note_prop_wrong(*p, f.type);
    } else {
        f.type.many = many_by_name(key) || (p != props.end() && p->list);
        f.type.kind = f.values.empty() ? like : note_value(f.values[0]).kind;
        // (Nothing says that it is always one: text is fine there too, but for the words of a date.)
        if (f.type.kind != Type::kDate && f.type.kind != Type::kYesNo && f.type.kind != Type::kLink) f.type.kind = Type::kAny;
    }
    return f;
}

bool note_field_put(std::string_view text, const NoteQueryAnswer::Row& row, const NoteField& field, const Name& column, std::string_view typed, std::string_view today, NotePropEdit* edit, std::string* why) {
    *edit = {};
    const std::string_view s = str_trim(typed);
    const auto no = [&](std::string said) { return *why = std::move(said), false; };
    if (field.where == NoteField::kNowhere) return no(field.why);
    if (s.find_first_of("\r\n") != kNone) return no("A value is one line");
    if (field.where == NoteField::kTask) {
        const std::optional<NoteTask> t = note_task_find(text, task_of(row));
        if (!t) return no("That task has changed in its note");
        std::string day;
        const auto put = [&](const std::optional<NotePut>& p) {
            if (p) *edit = {p->from, p->to, p->put};
            return true;
        };
        switch (column.field) {
            case NoteQuery::kText: {
                const auto at = text_place(*t, text);
                if (!at) return no(field.why);
                if (s.empty()) return no("A task says what is to be done");
                *edit = {at->first, at->second, std::string(s)};
                break;
            }
            case NoteQuery::kDue:
                if (!note_prop_typed(s, {Type::kDate, false, {}}, today, &day, why)) return false;
                if (day.size() > 10) return no("A due day has no time: at: says when it is to be worked on");
                *edit = word_put(*t, text, NoteTaskWord::kDue, day.empty() ? day : "due:" + day);
                break;
            case NoteQuery::kAt: {
                NoteAt at;
                if (!s.empty()) {
                    // (A day, a time, or both: "fri 14:00".)
                    std::string_view day_said = s, time;
                    if (const size_t space = s.rfind(' '); space != kNone && s.substr(space).find(':') != kNone) day_said = str_trim(s.substr(0, space)), time = s.substr(space + 1);
                    else if (note_at(s)) day_said = {}, time = s;
                    if (!time.empty()) {
                        const auto read = note_at(time);
                        if (!read) return no(quoted(time) + " is no time: 14:00");
                        at = *read;
                    }
                    if (!day_said.empty() && (at.day = note_day_said(day_said, today)).empty()) return no(quoted(day_said) + " is no day: 2026-01-20, today, fri or +3d");
                    if (at.day.empty()) at.day = t->due;
                    if (at.day.empty()) return no("Say the day too: fri 14:00");
                }
                return put(note_plan_put(text, *t, at, std::nullopt));
            }
            case NoteQuery::kEffort: {
                std::string said(s);
                std::erase(said, ' ');
                const u32 minutes = note_effort(said);
                if (!s.empty() && !minutes) return no(quoted(s) + " is no effort: 45m, 2h or 1h30m");
                return put(note_plan_put(text, *t, std::nullopt, minutes));
            }
            case NoteQuery::kRepeat: {
                std::string said;
                if (!s.empty()) {
                    said = str_lower(s);
                    for (const char* w : {"every ", "after "})
                        if (said.starts_with(w)) said[std::string_view(w).size() - 1] = ':';
                    std::erase(said, ' ');
                    if (!said.starts_with("every:") && !said.starts_with("after:")) said.insert(0, "every:");
                    if (!note_repeat(said)) return no(quoted(s) + " is no way to repeat: every:week, every:mon,thu or after:2weeks");
                }
                *edit = word_put(*t, text, NoteTaskWord::kRepeat, said);
                break;
            }
            case NoteQuery::kId: {
                const std::string word = s.empty() ? std::string() : "id:" + std::string(s);
                if (!word.empty()) {
                    const std::vector<NoteTask> as = note_read("- [ ] a " + word).tasks;
                    if (as.empty() || as[0].id != s) return no("An id is one word, of letters, digits and - _ . /");
                }
                *edit = word_put(*t, text, NoteTaskWord::kId, word);
                break;
            }
            case NoteQuery::kDone: {
                std::string yes;
                if (!note_prop_typed(s, {Type::kYesNo, false, {}}, today, &yes, why)) return false;
                if ((yes == "yes") == t->done) return true;
                if (const std::optional<NoteTick> k = note_task_tick(text, *t, today)) *edit = {k->from, k->to, k->put};
                break;
            }
            default: return no("That is not changed here");
        }
        if (edit->put == text.substr(edit->from, edit->to - edit->from)) *edit = {};
        return true;
    }

    std::vector<NoteOutlineRow> heads;
    const NoteOutlineRow* head = nullptr;
    if (field.where == NoteField::kHeading) {
        heads = note_outline(text);
        const i32 at = note_outline_find(heads, heading_of(row));
        if (at < 0) return no("That heading has changed in its note");
        head = &heads[static_cast<size_t>(at)];
    }
    if (s.empty()) {
        if (field.values.empty()) return true;
        *edit = head ? note_outline_drop(text, *head, field.name) : note_prop_drop(text, field.name);
        return true;
    }
    if (const std::string wrong = head ? note_outline_name_wrong(field.name) : note_prop_name_wrong(field.name); !wrong.empty()) return no(wrong);
    std::vector<std::string> values;
    for (const std::string& v : field.type.many ? several(s) : std::vector<std::string>{std::string(s)}) {
        std::string as;
        // (Where nothing says what it must be, another text is taken as it is.)
        if (!note_prop_typed(v, field.type, today, &as, why)) {
            if (field.given) return false;
            as = v;
        }
        if (field.name == "tags") as = str_trim_left(as, "#");
        if (std::ranges::find(values, as) == values.end()) values.push_back(std::move(as));
    }
    if (values == field.values) return true;
    *edit = head ? note_outline_put(text, *head, field.name, values, field.type.many) : note_prop_put(text, field.name, values, field.type.many);
    return true;
}

}  // namespace blit
