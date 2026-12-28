// A query in a note, read, answered and shown (notequery.hpp).
#include "notequery.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <ctime>
#include <limits>
#include <map>
#include <numeric>
#include <set>

#include "fnv.hpp"
#include "markdown.hpp"
#include "noteembed.hpp"
#include "notefiles.hpp"
#include "notetemplate.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
using Kind = NotePropType::Kind;
using Field = NoteQuery::Field;
using Op = NoteQuery::Op;
using Name = NoteQuery::Name;
using Value = NoteQuery::Value;

std::string quoted(std::string_view s) { return "\xE2\x80\x9C" + std::string(s) + "\xE2\x80\x9D"; }

struct Builtin {
    const char* name;
    Field field;
    enum Of : u8 { kNote = 0, kTask = 1, kHeading = 2, kEither = 3 } of;  // whose, if not every note's
    Kind kind;   // (kEffort is a number of minutes)
};
constexpr Builtin kBuiltins[] = {
    {"name", NoteQuery::kName, Builtin::kNote, NotePropType::kText},       {"note", NoteQuery::kName, Builtin::kNote, NotePropType::kText},      {"path", NoteQuery::kPath, Builtin::kNote, NotePropType::kText},
    {"folder", NoteQuery::kFolder, Builtin::kNote, NotePropType::kText},   {"changed", NoteQuery::kChanged, Builtin::kNote, NotePropType::kDate}, {"tags", NoteQuery::kTags, Builtin::kNote, NotePropType::kText},
    {"tag", NoteQuery::kTags, Builtin::kNote, NotePropType::kText},        {"text", NoteQuery::kText, Builtin::kEither, NotePropType::kText},       {"due", NoteQuery::kDue, Builtin::kTask, NotePropType::kDate},
    {"at", NoteQuery::kAt, Builtin::kTask, NotePropType::kDate},            {"done", NoteQuery::kDone, Builtin::kTask, NotePropType::kYesNo},      {"last", NoteQuery::kLast, Builtin::kTask, NotePropType::kDate},
    {"repeat", NoteQuery::kRepeat, Builtin::kTask, NotePropType::kText},    {"effort", NoteQuery::kEffort, Builtin::kTask, NotePropType::kNumber}, {"id", NoteQuery::kId, Builtin::kTask, NotePropType::kText},
    {"streak", NoteQuery::kStreak, Builtin::kTask, NotePropType::kNumber},  {"waiting", NoteQuery::kWaiting, Builtin::kTask, NotePropType::kYesNo},
    {"level", NoteQuery::kLevel, Builtin::kHeading, NotePropType::kNumber},
};

// Whether a query's rows have it by itself.
bool has(const NoteQuery& q, const Builtin& b) { return b.of == Builtin::kNote || (q.tasks && b.of & Builtin::kTask) || (q.outline && b.of & Builtin::kHeading); }

Kind builtin_kind(Field f) {
    for (const Builtin& b : kBuiltins)
        if (b.field == f) return b.kind;
    return NotePropType::kAny;
}

const char* kind_said(Kind k) {
    switch (k) {
        case NotePropType::kNumber: return "a number";
        case NotePropType::kDate: return "a date";
        case NotePropType::kYesNo: return "yes or no";
        case NotePropType::kChoice: return "a choice";
        case NotePropType::kLink: return "a link";
        case NotePropType::kAny:
        case NotePropType::kText: break;
    }
    return "text";
}

// How many letters are to be changed to make one of the other.
size_t apart(std::string_view a, std::string_view b) {
    std::vector<size_t> row(b.size() + 1);
    std::iota(row.begin(), row.end(), size_t{0});
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t was = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, was + (a[i - 1] == b[j - 1] ? 0 : 1)});
            was = up;
        }
    }
    return row[b.size()];
}
// Of `all`, the one meant by `s` ("" none is near).
std::string nearest(std::string_view s, const std::vector<std::string>& all) {
    std::string best;
    size_t least = std::max<size_t>(1, s.size() / 3) + 1;
    const std::string low = str_lower(s);
    for (const std::string& a : all) {
        const std::string b = str_lower(a);
        size_t d = apart(low, b);
        if (low.size() >= 3 && b.starts_with(low)) d = std::min<size_t>(d, 1);
        if (d < least) least = d, best = a;
    }
    return best;
}
std::string meant(const std::string& near) { return near.empty() ? std::string() : ". Did you mean " + near + "?"; }

// ---------------------------------------------------------------- read

struct Token {
    enum Kind : u8 { kWord, kText, kLink, kOp, kOpen, kClose, kComma, kEnd } kind = kEnd;
    std::string text;
    u32 from = 0, to = 0;
};

class Reader {
public:
    Reader(NoteQuery* q, NoteQueryWrong* wrong) : q_(*q), wrong_(*wrong) {}

    bool read(std::string_view block) {
        q_ = {}, wrong_ = {};
        bool first = true;
        for (const std::string_view whole : str_split(block, '\n')) {
            const std::string_view l = str_trim_right(whole);
            line_ = no_++;
            if (str_trim(l).empty() || str_trim(l).starts_with('#')) continue;
            const u32 in = static_cast<u32>(l.find_first_not_of(" \t"));
            const size_t colon = l.find(':');
            const std::string_view word = str_trim(l.substr(in, colon == kNone ? kNone : colon - in));
            const std::string key = str_lower(word);
            const u32 end = in + static_cast<u32>(word.size());
            static const std::vector<std::string> kKeys{"notes", "tasks", "outline", "title", "where", "sort", "show", "group", "limit", "folded"};
            if (colon == kNone || std::ranges::find(kKeys, key) == kKeys.end()) {
                const std::string near = nearest(key.substr(0, key.find(' ')), kKeys);
                if (colon == kNone && !near.empty() && key.starts_with(near)) return no(in, end, "A : is missing after " + near);
                if (first) return no(in, end, "A query starts with what it lists: notes:, tasks: or outline:" + meant(near.empty() ? "" : near + ":"));
                return no(in, end, "A line starts with where:, sort:, show:, group:, folded:, limit: or title:" + meant(near.empty() ? "" : near + ":"));
            }
            size_t at = l.find_first_not_of(" \t", colon + 1);
            if (at == kNone) at = l.size();
            const u32 from = static_cast<u32>(at);
            const std::string_view says = l.substr(at);
            if (key == "title") {
                q_.title = says;
                continue;
            }
            if (key == "notes" || key == "tasks" || key == "outline") {
                if (!first) return no(in, end, "It lists " + std::string(q_.tasks ? "tasks" : q_.outline ? "headings" : "notes") + " already: a second query is a block of its own");
                first = false;
                q_.tasks = key == "tasks", q_.outline = key == "outline", q_.find = says;
                q_.find_line = line_, q_.find_from = from, q_.find_to = static_cast<u32>(l.size());
                if (q_.outline && !says.empty()) {
                    if (!says.starts_with("[[") || !says.ends_with("]]") || says.size() < 5) return no(from, q_.find_to, "An outline is of one note: outline: [[Its name]]");
                    q_.find = str_trim(says.substr(2, says.size() - 4));
                }
                continue;
            }
            if (first) return no(in, end, "A query starts with what it lists: notes:, tasks: or outline:");
            if (says.empty()) return no(in, static_cast<u32>(l.size()), key + ": says nothing" + (key == "where" ? ": rating >= 4, say" : key == "limit" ? ": 20, say" : key == "folded" ? ": done, say" : ": due, say"));
            if (!tokens(l, from)) return false;
            if (key == "where" ? !where() : key == "limit" ? !limit() : key == "folded" ? !folded() : !names(key)) return false;
        }
        if (first) return line_ = 0, no(0, 0, "A query starts with what it lists: notes:, tasks: or outline:");
        return true;
    }

private:
    bool no(u32 from, u32 to, std::string said) {
        wrong_ = {line_, from, std::max(from, to), std::move(said)};
        return false;
    }
    bool no(const Token& t, std::string said) { return no(t.from, t.to, std::move(said)); }

    bool tokens(std::string_view l, u32 from) {
        tokens_.clear(), t_ = 0;
        for (size_t i = from; i < l.size();) {
            const char c = l[i];
            if (c == ' ' || c == '\t') {
                ++i;
                continue;
            }
            Token t;
            t.from = static_cast<u32>(i);
            const auto take = [&](Token::Kind k, size_t n, std::string_view as) { t.kind = k, t.text = as, i += n; };
            const std::string_view rest = l.substr(i);
            if (c == '(') take(Token::kOpen, 1, "(");
            else if (c == ')') take(Token::kClose, 1, ")");
            else if (c == ',') take(Token::kComma, 1, ",");
            else if (rest.starts_with("[[")) {
                const size_t close = rest.find("]]");
                if (close == kNone) return no(t.from, static_cast<u32>(l.size()), "The link is not closed: ]] is missing");
                take(Token::kLink, close + 2, rest.substr(0, close + 2));
            } else if (c == '"' || rest.starts_with("\xE2\x80\x9C")) {
                // (A " is closed by the next one: a curly one before it is part of what they hold.)
                const size_t open = c == '"' ? 1 : 3, straight = rest.find('"', open), curly = rest.find("\xE2\x80\x9D", open);
                const size_t close = open == 1 && straight != kNone ? straight : std::min(straight, curly);
                if (close == kNone) return no(t.from, static_cast<u32>(l.size()), "The quotes are not closed: a \" is missing");
                take(Token::kText, close + (rest[close] == '"' ? 1 : 3), rest.substr(open, close - open));
            } else {
                static constexpr std::pair<const char*, const char*> kOps[] = {{"==", "="}, {"!=", "!="}, {"<>", "!="}, {"<=", "<="}, {">=", ">="}, {"=<", "<="}, {"=>", ">="},
                                                                               {"\xE2\x89\xA4", "<="}, {"\xE2\x89\xA5", ">="}, {"\xE2\x89\xA0", "!="}, {"=", "="}, {"<", "<"}, {">", ">"}};
                const auto op_at = [&](std::string_view s) { return std::ranges::find_if(kOps, [&](const auto& o) { return s.starts_with(o.first); }); };
                if (const auto op = op_at(rest); op != std::end(kOps)) {
                    take(Token::kOp, std::string_view(op->first).size(), op->second);
                } else {
                    size_t n = 0;
                    while (n < rest.size() && std::string_view(" \t(),\"").find(rest[n]) == kNone && op_at(rest.substr(n)) == std::end(kOps) && !(n && rest.substr(n).starts_with("[["))) ++n;
                    take(Token::kWord, n, rest.substr(0, n));
                }
            }
            t.to = static_cast<u32>(i);
            tokens_.push_back(std::move(t));
        }
        Token end;
        end.from = end.to = static_cast<u32>(l.size());
        tokens_.push_back(end);
        return true;
    }
    const Token& now() const { return tokens_[t_]; }
    const Token& next() const { return tokens_[std::min(t_ + 1, tokens_.size() - 1)]; }
    void step() { t_ = std::min(t_ + 1, tokens_.size() - 1); }
    bool word(const char* w) const { return now().kind == Token::kWord && str_lower(now().text) == w; }
    // Whether what a value or a name is made of ends here.
    bool over() const { return (now().kind != Token::kWord && now().kind != Token::kText && now().kind != Token::kLink) || word("and") || word("or"); }

    // A name: words up to what is none, "reading time" two of them.
    bool name(Name* out, bool in_where) {
        if (now().kind == Token::kText) {
            out->said = now().text, out->from = now().from, out->to = now().to;
            step();
        } else {
            out->from = now().from;
            while (!over() && now().kind == Token::kWord) {
                if (in_where && !out->said.empty() && (word("is") || word("in") || word("contains") || word("has"))) break;
                if (!in_where && !out->said.empty() && (word("down") || word("up"))) break;
                out->said += (out->said.empty() ? "" : " ") + now().text;
                out->to = now().to;
                step();
            }
        }
        if (out->said.empty()) return no(now(), now().kind == Token::kEnd ? "The name of a property is missing here" : "The name of a property is to be here, not " + quoted(now().text));
        std::string key = str_lower(out->said);
        out->line = line_;
        const bool note = key.starts_with("note.");  // (a note's own, where a task has one of the name)
        if (note) key = key.substr(5);
        for (const Builtin& b : kBuiltins)
            if (key == b.name && (b.of == Builtin::kNote || (has(q_, b) && !note))) out->field = b.field;
        out->note = note;
        out->key = std::move(key);
        return true;
    }

    // What a name is held against: words, up to what is none.
    bool value(Value* out) {
        out->from = now().from;
        std::string text;
        size_t n = 0;
        for (; !over(); step(), ++n) {
            if (now().kind == Token::kText) out->quoted = true;
            text += (n ? " " : "") + now().text;
            out->to = now().to;
        }
        out->text = std::move(text);
        if (!out->quoted) relative(out);
        return n > 0;
    }
    // today, today + 7d, tomorrow, today - 2 weeks
    static void relative(Value* v) {
        std::string s = str_lower(v->text);
        std::erase(s, ' ');
        i32 start = 0;
        if (s.starts_with("today")) s.erase(0, 5);
        else if (s.starts_with("tomorrow")) s.erase(0, 8), start = 1;
        else if (s.starts_with("yesterday")) s.erase(0, 9), start = -1;
        else return;
        i32 days = start, months = 0;
        if (!s.empty()) {
            if (s[0] != '+' && s[0] != '-') return;
            const size_t n = std::min(s.find_first_not_of("0123456789", 1), s.size());
            if (n == 1 || n > 6) return;
            i32 many = 0;
            std::from_chars(s.data() + 1, s.data() + n, many);
            if (s[0] == '-') many = -many;
            const std::string unit = s.substr(n);
            if (unit.empty() || unit == "d" || unit == "day" || unit == "days") days += many;
            else if (unit == "w" || unit == "week" || unit == "weeks") days += many * 7;
            else if (unit == "m" || unit == "month" || unit == "months") months = many;
            else if (unit == "y" || unit == "year" || unit == "years") months = many * 12;
            else return;
        }
        v->relative = true, v->days = days, v->months = months;
    }

    i32 add(NoteQuery::Node n) {
        q_.nodes.push_back(std::move(n));
        return static_cast<i32>(q_.nodes.size()) - 1;
    }
    // (deep: how many brackets it is in)
    bool either(i32* out, int deep) {
        if (!both(out, deep)) return false;
        while (word("or")) {
            step();
            NoteQuery::Node n;
            n.op = NoteQuery::kOr, n.a = *out;
            if (!both(&n.b, deep)) return false;
            *out = add(std::move(n));
        }
        return true;
    }
    bool both(i32* out, int deep) {
        if (!one(out, deep)) return false;
        while (word("and")) {
            step();
            NoteQuery::Node n;
            n.op = NoteQuery::kAnd, n.a = *out;
            if (!one(&n.b, deep)) return false;
            *out = add(std::move(n));
        }
        return true;
    }
    bool one(i32* out, int deep) {
        if (deep > 60) return no(now(), "That is too many brackets");
        if (word("not")) {
            step();
            NoteQuery::Node n;
            n.op = NoteQuery::kNot;
            if (!one(&n.a, deep + 1)) return false;
            *out = add(std::move(n));
            return true;
        }
        if (now().kind == Token::kOpen) {
            const Token open = now();
            step();
            if (!either(out, deep + 1)) return false;
            if (now().kind != Token::kClose) return now().kind == Token::kEnd ? no(open, "This bracket is not closed: a ) is missing") : no(now(), "A ) is to be here, or and, or or");
            step();
            return true;
        }
        if (word("and") || word("or")) return no(now(), quoted(now().text) + " has nothing before it");
        if (now().kind == Token::kEnd) return no(now(), t_ == 0 ? "It says nothing: rating >= 4, say" : "Something is missing after " + quoted(tokens_[t_ - 1].text));
        NoteQuery::Node n;
        if (!name(&n.name, true)) return false;
        const Token op = now();
        if (op.kind == Token::kOp) {
            n.op = op.text == "=" ? NoteQuery::kEq : op.text == "!=" ? NoteQuery::kNe : op.text == "<" ? NoteQuery::kLt : op.text == "<=" ? NoteQuery::kLe : op.text == ">" ? NoteQuery::kGt : NoteQuery::kGe;
        } else if (word("is")) {
            n.op = NoteQuery::kEq;
            if (next().kind == Token::kWord && str_lower(next().text) == "not") step(), n.op = NoteQuery::kNe;
        } else if (word("contains") || word("has")) {
            n.op = NoteQuery::kContains;
        } else if (word("in")) {
            n.op = NoteQuery::kIn;
        } else {
            if (op.kind == Token::kText || op.kind == Token::kLink) return no(op, "What is between " + n.name.said + " and this is missing: =, <, contains");
            if (op.kind == Token::kComma || op.kind == Token::kOpen) return no(op, "and, or or is to be here");
            *out = add(std::move(n));  // (its name alone: it has one, and not a no)
            return true;
        }
        step();
        const bool open = n.op == NoteQuery::kIn && now().kind == Token::kOpen;
        if (open) step();
        for (;;) {
            Value v;
            if (!value(&v)) return no(op.from, op.to, "What " + n.name.said + " is held against is missing after " + quoted(op.text));
            n.values.push_back(std::move(v));
            if (now().kind != Token::kComma) break;
            if (n.op != NoteQuery::kIn) return no(now(), "One of several is written with in: " + n.name.said + " in " + n.values[0].text + ", ...");
            step();
        }
        if (open) {
            if (now().kind != Token::kClose) return no(now(), "A ) is missing after the values");
            step();
        }
        if (now().kind == Token::kOp) return no(now(), "One comparison at a time: and is to be between two (" + n.name.said + " ... and " + n.name.said + " ...)");
        *out = add(std::move(n));
        return true;
    }
    bool where() {
        i32 all = -1;
        if (!either(&all, 0)) return false;
        if (now().kind == Token::kClose) return no(now(), "This bracket closes none");
        if (now().kind != Token::kEnd) return no(now(), "and, or or is to be here, not " + quoted(now().text));
        if (q_.where >= 0) {  // (a second line: that too)
            NoteQuery::Node n;
            n.op = NoteQuery::kAnd, n.a = q_.where, n.b = all;
            all = add(std::move(n));
        }
        q_.where = all;
        return true;
    }
    bool limit() {
        const Token t = now();
        u32 n = 0;
        const auto [end, err] = std::from_chars(t.text.data(), t.text.data() + t.text.size(), n);
        if (t.kind != Token::kWord || err != std::errc() || end != t.text.data() + t.text.size() || n == 0 || next().kind != Token::kEnd) return no(t.from, tokens_.back().to, "A limit is a number of rows: 20, say");
        q_.limit = std::min(n, 5000u);
        return true;
    }
    // The groups left folded: their names, with commas between.
    bool folded() {
        for (;; step()) {
            Value v;
            if (now().kind == Token::kText && now().text.empty()) step();
            else if (!value(&v)) return no(now(), "The name of a group is missing here");
            q_.folded.push_back(std::move(v.text));
            if (now().kind == Token::kEnd) return true;
            if (now().kind != Token::kComma) return no(now(), "A comma is to be between two groups");
        }
    }
    bool names(const std::string& key) {
        for (;;) {
            Name n;
            if (!name(&n, false)) return false;
            bool down = false;
            if (word("down") || word("up")) {
                if (key != "sort") return no(now(), "Only sort: goes up or down");
                down = word("down");
                step();
            }
            if (key == "sort") {
                q_.sort.push_back({std::move(n), down});
            } else if (key == "show") {
                q_.show.push_back(std::move(n));
            } else {
                if (!q_.group.empty()) return no(n.from, n.to, "It groups by one property, " + q_.group[0].said + " already");
                q_.group.push_back(std::move(n));
            }
            if (now().kind == Token::kEnd) return true;
            if (now().kind != Token::kComma) return no(now(), "A comma is to be between two names");
            step();
        }
    }

    NoteQuery& q_;
    NoteQueryWrong& wrong_;
    std::vector<Token> tokens_;
    size_t t_ = 0;
    u32 line_ = 0, no_ = 0;
};

// ---------------------------------------------------------------- answered

// What a note is called in small letters: of "math/Groups.md#Order", "groups".
std::string link_key(std::string_view s) {
    s = str_trim(s.substr(0, s.find('#')));
    if (const size_t colon = s.find(':'); colon != kNone) s = s.substr(colon + 1);
    s = path_base(s);
    if (s.ends_with(".md")) s.remove_suffix(3);
    return str_lower(s);
}

bool numeric(Kind k) { return k == NotePropType::kNumber || k == NotePropType::kDate || k == NotePropType::kYesNo; }

// When a file was written, here: "2026-12-24T14:05".
std::string time_said(i64 ns) {
    if (ns <= 0) return {};
    const std::time_t t = static_cast<std::time_t>(ns / 1'000'000'000);
    std::tm at{};
    if (!::localtime_r(&t, &at)) return {};
    char out[32] = "";
    return std::strftime(out, sizeof out, "%Y-%m-%dT%H:%M", &at) ? out : "";
}

// A note's name, for one of the note `in`.
std::string titled(const NoteFolders& folders, std::string_view place, std::string_view in) {
    if (!folders.size() || folders.of(place) == folders.of(in)) return std::string(note_title(folders.inner(place)));
    return folders.titled(place);
}

// The row a query is asked of.
struct Subject {
    const NoteRecord* note = nullptr;
    const NoteTodo* task = nullptr;
    const NoteOutlineRow* head = nullptr;
};

class Runner {
public:
    Runner(const NoteQuery& q, const NoteQueryData& d) : q_(q), d_(d) {}

    NoteQueryAnswer run() {
        a_.tasks = q_.tasks, a_.outline = q_.outline, a_.in = d_.in, a_.title = q_.title, a_.columns = q_.show;
        if (!q_.group.empty()) a_.grouped = q_.group[0].said;
        std::vector<Subject> all;
        if (q_.tasks) {
            std::map<std::string_view, const NoteRecord*> by;
            for (const NoteRecord& n : d_.notes) by.emplace(n.path, &n);
            const bool done = note_query_needs(q_).done;
            for (const NoteTodo& t : d_.tasks)
                if (const auto it = by.find(t.path); it != by.end() && (done || !t.task.done)) all.push_back({it->second, &t, nullptr});
        } else if (q_.outline) {
            for (const NoteOutlineRow& h : d_.outline)
                for (const NoteProp& p : h.props)
                    if (std::ranges::none_of(a_.props, [&](const std::string& has) { return str_lower(has) == str_lower(p.name); })) a_.props.push_back(p.name);
            if (!d_.notes.empty())
                for (const NoteOutlineRow& h : d_.outline) all.push_back({&d_.notes[0], nullptr, &h});
        } else {
            for (const NoteRecord& n : d_.notes) all.push_back({&n, nullptr, nullptr});
        }
        all_ = &all;
        for (const NoteQuery::Node& n : q_.nodes)
            if (n.op >= NoteQuery::kHas && !name_known(n.name)) return a_;
        for (const NoteQuery::Sort& s : q_.sort)
            if (!d_.any_column && !name_known(s.name)) return a_;
        for (const Name& n : q_.show)
            if (!d_.any_column && !name_known(n)) return a_;
        for (const Name& n : q_.group)
            if (!d_.any_column && !name_known(n)) return a_;
        tests_.resize(q_.nodes.size());
        for (size_t k = 0; k < q_.nodes.size(); ++k)
            if (q_.nodes[k].op > NoteQuery::kHas && !test(k)) return a_;

        std::vector<Subject> found;
        for (const Subject& s : all)
            if (q_.where < 0 || holds(q_.where, s)) found.push_back(s);
        a_.total = found.size();
        order(&found);
        if (found.empty()) nothing();
        passed_over();
        const size_t most = q_.limit ? q_.limit : d_.most;
        if (found.size() > most) found.resize(most);
        for (const Subject& s : found) a_.rows.push_back(row(s));
        if (!q_.group.empty()) groups(found);
        return a_;
    }

private:
    bool wrong(const Name& n, u32 from, u32 to, std::string said) {
        a_.wrong = {n.line, from, to, std::move(said)};
        return false;
    }
    const NotePropType* declared(const std::string& key, std::string_view place) const {
        const size_t f = d_.folders.size() ? d_.folders.of(place) : 0;
        if (f >= d_.types.size()) return nullptr;
        const auto it = d_.types[f].find(key);
        return it == d_.types[f].end() ? nullptr : &it->second;
    }
    // The type a property has in the first folder that says one.
    const NotePropType* declared(const std::string& key) const {
        for (const NotePropTypes& t : d_.types)
            if (const auto it = t.find(key); it != t.end()) return &it->second;
        return nullptr;
    }

    // Whether there is anything of that name: else it is mistyped.
    bool name_known(const Name& n) {
        if (n.field != NoteQuery::kProp || declared(n.key)) return true;
        for (const NotePropUse& u : d_.known)
            if (str_lower(u.name) == n.key) return true;
        if (std::ranges::any_of(d_.notes, [&](const NoteRecord& r) { return prop(r, n.key) != nullptr; })) return true;
        std::vector<std::string> all;
        for (const NoteOutlineRow& h : d_.outline)
            for (const NoteProp& p : h.props)
                if (str_lower(p.name) == n.key) return true;
                else all.push_back(p.name);
        bool task_word = false;
        for (const Builtin& b : kBuiltins)
            if (has(q_, b)) all.emplace_back(b.name);
            else task_word = task_word || (n.key == b.name && b.of & Builtin::kTask);
        for (const NotePropUse& u : d_.known) all.push_back(u.name);
        std::string said = (q_.outline && !n.note ? "No heading there has a property " : "No note has a property ") + quoted(n.said);
        if (task_word) said += ", and only a task has that by itself: start with tasks: to list tasks";
        else said += meant(nearest(n.key, all));
        return wrong(n, n.from, n.to, said);
    }

    static const std::vector<std::string>* prop(const NoteRecord& r, const std::string& key) {
        for (const NoteRecord::Prop& p : r.props)
            if (p.key == key) return &p.values;
        return nullptr;
    }

    static const std::vector<std::string>* own(const NoteOutlineRow& r, const std::string& key) {
        for (const NoteProp& p : r.props)
            if (str_lower(p.name) == key) return &p.values;
        return nullptr;
    }

    // What a row has under a name.
    void values(const Name& n, const Subject& s, std::vector<NoteValue>* out) const {
        out->clear();
        const auto text = [&](std::string t) {
            if (!t.empty()) out->push_back({NotePropType::kText, std::move(t), 0});
        };
        const auto as = [&](const std::string& t, Kind k) {
            if (!t.empty()) out->push_back(note_value(t, k));
        };
        const auto yes = [&](bool b) { out->push_back({NotePropType::kYesNo, b ? "yes" : "no", b ? 1.0 : 0.0}); };
        const std::string_view inner = d_.folders.size() ? d_.folders.inner(s.note->path) : std::string_view(s.note->path);
        switch (n.field) {
            case NoteQuery::kProp:
                if (const std::vector<std::string>* v = s.head && !n.note ? own(*s.head, n.key) : prop(*s.note, n.key)) {
                    const NotePropType* t = declared(n.key, s.note->path);
                    const Kind k = !t ? NotePropType::kAny : t->kind == NotePropType::kChoice ? NotePropType::kText : t->kind;
                    for (const std::string& one : *v) as(one, k);
                }
                break;
            case NoteQuery::kName: text(std::string(note_title(inner))); break;
            case NoteQuery::kPath: text(s.note->path); break;
            case NoteQuery::kFolder: text(std::string(path_dir(inner))); break;
            case NoteQuery::kChanged: as(time_said(s.note->modified), NotePropType::kDate); break;
            case NoteQuery::kTags:
                for (const NoteRecord::Tag& t : s.note->tags)
                    if ((!s.task || t.front || t.line == s.task->task.line) && std::ranges::none_of(*out, [&](const NoteValue& v) { return v.text == t.key; })) text(t.key);
                break;
            case NoteQuery::kText: text(s.head ? s.head->heading.text : s.task->task.text); break;
            case NoteQuery::kLevel: as(std::to_string(s.head->heading.level), NotePropType::kNumber); break;
            case NoteQuery::kDue: as(s.task->task.due, NotePropType::kDate); break;
            case NoteQuery::kAt:
                if (const auto at = note_at(s.task->task.at)) {
                    std::string t = at->day.empty() ? s.task->task.due : at->day;
                    if (at->minute >= 0 && !t.empty()) {
                        const auto two = [](i32 v) { return std::string(v < 10 ? "0" : "") + std::to_string(v); };
                        t += "T" + two(at->minute / 60) + ":" + two(at->minute % 60);
                    }
                    as(t, NotePropType::kDate);
                }
                break;
            case NoteQuery::kDone: yes(s.task->task.done); break;
            case NoteQuery::kLast: as(s.task->task.last, NotePropType::kDate); break;
            case NoteQuery::kRepeat: text(s.task->task.repeat); break;
            case NoteQuery::kEffort:
                if (s.task->task.effort) out->push_back({NotePropType::kNumber, note_effort_text(s.task->task.effort), static_cast<double>(s.task->task.effort)});
                break;
            case NoteQuery::kId: text(s.task->task.id); break;
            case NoteQuery::kStreak:
                if (s.task->task.streak >= 0) as(std::to_string(note_streak(s.task->task, d_.today)), NotePropType::kNumber);
                break;
            case NoteQuery::kWaiting: yes(s.task->wait != NoteTodo::kReady); break;
        }
    }

    // ---- a comparison, its values read once

    struct Test {
        std::vector<NoteValue> against;
        std::vector<std::string> low;
        std::vector<bool> timed;     // (a date with a time of day)
        mutable std::set<std::string_view> odd;  // the notes (the headings) whose value could not be compared
    };

    // What values of the property are, where nothing declares it: the first
    // note that has each kind.
    std::map<Kind, std::pair<size_t, const NoteRecord*>> present(const Name& n) const {
        std::map<Kind, std::pair<size_t, const NoteRecord*>> out;
        std::vector<NoteValue> v;
        const NoteRecord* last = nullptr;
        for (const Subject& s : *all_) {
            if (s.note == last && n.field == NoteQuery::kProp && !s.head) continue;
            last = s.note;
            values(n, s, &v);
            for (const NoteValue& x : v) {
                auto& [count, note] = out[x.kind];
                if (!count++) note = s.note;
            }
        }
        return out;
    }

    bool test(size_t k) {
        const NoteQuery::Node& n = q_.nodes[k];
        Test& t = tests_[k];
        const NotePropType* const type = n.name.field == NoteQuery::kProp ? declared(n.name.key) : nullptr;
        const Kind kind = n.name.field != NoteQuery::kProp ? builtin_kind(n.name.field) : type ? type->kind : NotePropType::kAny;
        const bool order = n.op >= NoteQuery::kLt && n.op <= NoteQuery::kGe;
        for (const Value& v : n.values) {
            NoteValue x;
            if (v.relative) {
                std::string day = note_day_plus(d_.today, v.days);
                if (v.months) day = note_months_after(day, v.months);
                x = note_value(day, NotePropType::kDate);
                if (day.empty()) return wrong(n.name, v.from, v.to, quoted(v.text) + " is no day there is");
            } else if (n.name.field == NoteQuery::kEffort) {
                const u32 minutes = note_effort(v.text);
                if (!minutes && v.text != "0") return wrong(n.name, v.from, v.to, quoted(v.text) + " is no length of time: 45m, 2h or 1h30m");
                x = {NotePropType::kNumber, v.text, static_cast<double>(minutes)};
            } else {
                x = v.quoted ? NoteValue{NotePropType::kText, v.text, 0} : note_value(v.text, kind == NotePropType::kChoice || kind == NotePropType::kText ? NotePropType::kText : kind);
            }
            if (numeric(kind) && x.kind != kind && n.op != NoteQuery::kContains) {
                if (kind == NotePropType::kDate)
                    if (const std::string day = note_day_said(v.text, d_.today); !day.empty()) return wrong(n.name, v.from, v.to, quoted(v.text) + " is no date as a query has it: " + day + ", or today + 7d");
                return wrong(n.name, v.from, v.to, n.name.said + " is " + kind_said(kind) + ", and " + quoted(v.text) + " is not" + (kind == NotePropType::kDate ? ": 2026-01-20, or today + 7d" : ""));
            }
            if (type && type->kind == NotePropType::kChoice && !order && n.op != NoteQuery::kContains) {
                if (std::ranges::none_of(type->choices, [&](const std::string& c) { return str_lower(c) == str_lower(v.text); })) {
                    std::string of;
                    for (size_t c = 0; c < type->choices.size(); ++c) of += (c == 0 ? "" : c + 1 == type->choices.size() ? " or " : ", ") + type->choices[c];
                    return wrong(n.name, v.from, v.to, n.name.said + " is never " + quoted(v.text) + ": it is " + of);
                }
            }
            // (Nothing says what it is: what the notes have there does.)
            if (order && kind == NotePropType::kAny) {
                const auto there = present(n.name);
                if (!there.empty() && !there.contains(x.kind)) {
                    const auto& [is, first] = *std::ranges::max_element(there, {}, [](const auto& e) { return e.second.first; });
                    return wrong(n.name, v.from, v.to, n.name.said + " is " + kind_said(is) + " in the notes (in " + titled(d_.folders, first.second->path, d_.in) + ", say), and " + quoted(v.text) + (is == NotePropType::kText ? " is not" : " is not one"));
                }
            }
            t.low.push_back(x.kind == NotePropType::kLink ? link_key(x.text) : str_lower(x.text));
            t.timed.push_back(x.kind == NotePropType::kDate && x.text.size() > 10);
            t.against.push_back(std::move(x));
        }
        // (A choice's order is the one it is given in.)
        return true;
    }

    static bool under(std::string_view s, std::string_view top) { return s == top || (s.size() > top.size() && s.starts_with(top) && s[top.size()] == '/'); }

    bool equal(const Name& n, const NoteValue& v, const Test& t, size_t k) const {
        const NoteValue& w = t.against[k];
        if (v.kind == w.kind && numeric(v.kind)) return v.kind == NotePropType::kDate && !t.timed[k] ? std::floor(v.num) == std::floor(w.num) : v.num == w.num;
        if (v.kind == NotePropType::kLink || w.kind == NotePropType::kLink) return link_key(v.text) == (w.kind == NotePropType::kLink ? t.low[k] : link_key(w.text));
        const std::string low = str_lower(v.text);
        if (n.field == NoteQuery::kTags) return under(low, std::string_view(t.low[k]).substr(t.low[k].starts_with('#') ? 1 : 0));
        if (n.field == NoteQuery::kFolder) return under(low, str_trim_right(t.low[k], "/"));
        return low == t.low[k];
    }
    // -1, 0, 1; 2: they cannot be compared.
    int against(const Name& n, const NoteValue& v, const Test& t, std::string_view place) const {
        const NoteValue& w = t.against[0];
        if (numeric(w.kind) || numeric(v.kind)) {
            if (v.kind != w.kind) return 2;
            const double a = v.kind == NotePropType::kDate && !t.timed[0] ? std::floor(v.num) : v.num;
            return a < w.num ? -1 : a > w.num ? 1 : 0;
        }
        if (n.field == NoteQuery::kProp)
            if (const NotePropType* type = declared(n.key, place); type && type->kind == NotePropType::kChoice) {
                const size_t a = choice(*type, v.text), b = choice(*type, w.text);
                return a == b ? 0 : a < b ? -1 : 1;
            }
        const int c = str_lower(v.text).compare(t.low[0]);
        return c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    static size_t choice(const NotePropType& t, std::string_view s) {
        const std::string low = str_lower(s);
        return static_cast<size_t>(std::ranges::find_if(t.choices, [&](const std::string& c) { return str_lower(c) == low; }) - t.choices.begin());
    }

    bool holds(i32 k, const Subject& s) const {
        const NoteQuery::Node& n = q_.nodes[static_cast<size_t>(k)];
        const Test& t = tests_[static_cast<size_t>(k)];
        switch (n.op) {
            case NoteQuery::kAnd: return holds(n.a, s) && holds(n.b, s);
            case NoteQuery::kOr: return holds(n.a, s) || holds(n.b, s);
            case NoteQuery::kNot: return !holds(n.a, s);
            default: break;
        }
        std::vector<NoteValue> v;
        values(n.name, s, &v);
        const auto any_equal = [&] {
            for (const NoteValue& x : v)
                for (size_t w = 0; w < t.against.size(); ++w)
                    if (equal(n.name, x, t, w)) return true;
            return false;
        };
        switch (n.op) {
            case NoteQuery::kHas: return std::ranges::any_of(v, [](const NoteValue& x) { return !x.text.empty() && (x.kind != NotePropType::kYesNo || x.num != 0); });
            case NoteQuery::kEq:
            case NoteQuery::kIn: return any_equal();
            case NoteQuery::kNe: return !any_equal();
            case NoteQuery::kContains: return any_equal() || std::ranges::any_of(v, [&](const NoteValue& x) { return str_lower(x.text).contains(t.low[0]); });
            default: break;
        }
        for (const NoteValue& x : v) {
            const int c = against(n.name, x, t, s.note->path);
            if (c == 2) {
                t.odd.insert(s.head ? std::string_view(s.head->heading.text) : s.note->path);
                continue;
            }
            if (n.op == NoteQuery::kLt ? c < 0 : n.op == NoteQuery::kLe ? c <= 0 : n.op == NoteQuery::kGt ? c > 0 : c >= 0) return true;
        }
        return false;
    }

    // ---- put in order

    struct Key {
        bool none = true;
        double num = 0;
        std::string text;
    };
    Key key(const Name& n, const Subject& s) const {
        std::vector<NoteValue> v;
        values(n, s, &v);
        Key out;
        if (v.empty()) return out;
        out.none = false;
        const NotePropType* const type = n.field == NoteQuery::kProp ? declared(n.key, s.note->path) : nullptr;
        if (type && type->kind == NotePropType::kChoice) out.num = static_cast<double>(choice(*type, v[0].text));
        else if (numeric(v[0].kind)) out.num = v[0].num;
        else out.num = std::numeric_limits<double>::infinity(), out.text = v[0].kind == NotePropType::kLink ? link_key(v[0].text) : str_lower(v[0].text);
        return out;
    }
    void order(std::vector<Subject>* rows) const {
        struct Keyed {
            Subject s;
            std::vector<Key> keys;
            std::string name;
        };
        std::vector<Keyed> all;
        all.reserve(rows->size());
        for (const Subject& s : *rows) {
            Keyed k;
            k.s = s;
            for (const NoteQuery::Sort& by : q_.sort) k.keys.push_back(key(by.name, s));
            k.name = str_lower(note_title(s.note->path));
            all.push_back(std::move(k));
        }
        std::ranges::stable_sort(all, [&](const Keyed& a, const Keyed& b) {
            for (size_t k = 0; k < q_.sort.size(); ++k) {
                const Key &x = a.keys[k], &y = b.keys[k];
                if (x.none != y.none) return y.none;  // (what has none last, whichever way)
                const int c = x.num < y.num ? -1 : x.num > y.num ? 1 : x.text.compare(y.text);
                if (c) return q_.sort[k].down ? c > 0 : c < 0;
            }
            if (a.s.task) {
                const NoteTask &x = a.s.task->task, &y = b.s.task->task;
                if (x.due != y.due) return x.due.empty() || y.due.empty() ? y.due.empty() : x.due < y.due;
            } else if (a.name != b.name) {
                return a.name < b.name;
            }
            if (a.s.note->path != b.s.note->path) return a.s.note->path < b.s.note->path;
            if (a.s.head) return a.s.head->heading.line < b.s.head->heading.line;
            return a.s.task && a.s.task->task.line < b.s.task->task.line;
        });
        for (size_t k = 0; k < all.size(); ++k) (*rows)[k] = all[k].s;
    }

    NoteQueryAnswer::Row row(const Subject& s) const {
        NoteQueryAnswer::Row r;
        r.place = s.note->path;
        if (s.task) {
            r.said = s.task->task.text, r.task = r.line = s.task->task.line, r.done = s.task->task.done, r.due = s.task->task.due;
            r.late = !r.done && !r.due.empty() && r.due < d_.today;
        } else if (s.head) {
            r.said = s.head->heading.text, r.line = s.head->heading.line, r.level = s.head->heading.level;
        } else {
            r.said = titled(d_.folders, s.note->path, d_.in);
        }
        for (const Name& n : q_.show) values(n, s, &r.cells.emplace_back());
        return r;
    }

    void groups(const std::vector<Subject>& found) {
        const Name& by = q_.group[0];
        struct Of {
            Key key;
            std::string said;
            std::vector<size_t> rows;
        };
        std::vector<Of> all;
        std::map<std::string, size_t> at;
        std::vector<NoteValue> v;
        for (size_t k = 0; k < found.size(); ++k) {
            values(by, found[k], &v);
            if (v.empty()) v.push_back({NotePropType::kText, {}, 0});
            for (const NoteValue& x : v) {
                // (A date with its time is under its day.)
                const std::string said = x.kind == NotePropType::kDate ? x.text.substr(0, 10) : x.text, low = x.kind == NotePropType::kLink ? link_key(said) : str_lower(said);
                const auto [it, fresh] = at.try_emplace(low, all.size());
                if (fresh) {
                    Of o;
                    o.said = said;
                    o.key.none = said.empty();
                    const NotePropType* const type = by.field == NoteQuery::kProp ? declared(by.key, found[k].note->path) : nullptr;
                    if (type && type->kind == NotePropType::kChoice) o.key.num = static_cast<double>(choice(*type, said));
                    else if (numeric(x.kind)) o.key.num = x.num;
                    else o.key.num = std::numeric_limits<double>::infinity();
                    o.key.text = low;
                    all.push_back(std::move(o));
                }
                if (std::vector<size_t>& rows = all[it->second].rows; rows.empty() || rows.back() != k) rows.push_back(k);
            }
        }
        std::ranges::stable_sort(all, [](const Of& a, const Of& b) {
            if (a.key.none != b.key.none) return b.key.none;
            return a.key.num != b.key.num ? a.key.num < b.key.num : a.key.text < b.key.text;
        });
        for (Of& o : all) a_.groups.push_back({std::move(o.said), std::move(o.rows)});
    }

    // ---- what is said beside the rows

    // Nothing matches: a value that no note has is likely mistyped.
    void nothing() {
        for (const NoteQuery::Node& n : q_.nodes) {
            if ((n.op != NoteQuery::kEq && n.op != NoteQuery::kIn) || n.name.field != NoteQuery::kProp || declared(n.name.key)) continue;
            const Test& t = tests_[static_cast<size_t>(&n - q_.nodes.data())];
            std::map<std::string, size_t> there;
            bool any = false;
            std::vector<NoteValue> v;
            for (const Subject& s : *all_) {
                values(n.name, s, &v);
                for (const NoteValue& x : v) {
                    ++there[x.kind == NotePropType::kLink ? "[[" + x.text + "]]" : x.text];
                    for (size_t w = 0; w < t.against.size(); ++w) any = any || equal(n.name, x, t, w);
                }
            }
            if (any || there.empty()) continue;
            std::vector<std::pair<size_t, std::string>> most;
            for (const auto& [text, count] : there) most.emplace_back(count, text);
            std::ranges::stable_sort(most, [](const auto& a, const auto& b) { return a.first > b.first; });
            std::string said = "No " + std::string(q_.outline ? "heading" : q_.tasks ? "note here" : "note") + " has " + n.name.said + " " + quoted(n.values[0].text) + ". There is: ";
            for (size_t k = 0; k < most.size() && k < 8; ++k) said += (k ? ", " : "") + most[k].second;
            a_.remarks.push_back(said + (most.size() > 8 ? ", and others" : ""));
        }
    }

    void passed_over() {
        for (size_t k = 0; k < q_.nodes.size(); ++k) {
            const Test& t = tests_[k];
            if (t.odd.empty()) continue;
            std::string said = std::to_string(t.odd.size()) + (q_.outline ? t.odd.size() == 1 ? " heading has a " : " headings have a " : t.odd.size() == 1 ? " note has a " : " notes have a ") + q_.nodes[k].name.said + " that is not " + kind_said(t.against[0].kind) + ", passed over: ";
            size_t n = 0;
            for (const std::string_view p : t.odd) {
                if (n == 3) break;
                said += (n++ ? ", " : "") + (q_.outline ? std::string(p) : titled(d_.folders, p, d_.in));
            }
            a_.remarks.push_back(said + (t.odd.size() > 3 ? ", and others" : ""));
        }
    }

    const NoteQuery& q_;
    const NoteQueryData& d_;
    NoteQueryAnswer a_;
    std::vector<Test> tests_;
    const std::vector<Subject>* all_ = nullptr;
};

// ---------------------------------------------------------------- shown

std::string link(const std::string& said, const std::string& to, bool links) { return links ? "[" + said + "](" + to + ")" : said; }

std::string value_said(const NoteValue& v, const Name& n, std::string_view today, bool links) {
    switch (v.kind) {
        case NotePropType::kDate: return md_escape(note_day_text(v.text.substr(0, 10), today) + (v.text.size() > 10 ? ", " + v.text.substr(11, 5) : ""));
        case NotePropType::kYesNo: return v.num != 0 ? "\xE2\x9C\x93" : "no";
        case NotePropType::kLink: return link(md_escape(v.text), "query:note:" + note_file_address(v.text), links);
        default: return md_escape(n.field == NoteQuery::kTags ? "#" + v.text : v.text);
    }
}

std::string cell_said(const std::vector<NoteValue>& all, const Name& n, std::string_view today, bool links) {
    std::string out;
    for (const NoteValue& v : all) out += (out.empty() ? "" : ", ") + value_said(v, n, today, links);
    return out;
}

std::string head_said(const Name& n) {
    std::string s = n.said;
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return md_escape(s);
}

}  // namespace

bool note_query_read(std::string_view block, NoteQuery* out, NoteQueryWrong* wrong) { return Reader(out, wrong).read(block); }

NoteQueryNeeds note_query_needs(const NoteQuery& q) {
    NoteQueryNeeds out;
    const auto name = [&](const Name& n) {
        if (n.field == NoteQuery::kProp && std::ranges::find(out.props, n.key) == out.props.end()) out.props.push_back(n.key);
        out.tags = out.tags || n.field == NoteQuery::kTags;
        out.waits = out.waits || n.field == NoteQuery::kWaiting;
        out.done = out.done || n.field == NoteQuery::kDone;
    };
    for (const NoteQuery::Node& n : q.nodes)
        if (n.op >= NoteQuery::kHas) name(n.name);
    for (const NoteQuery::Sort& s : q.sort) name(s.name);
    for (const Name& n : q.show) name(n);
    for (const Name& n : q.group) name(n);
    return out;
}

std::vector<NoteQueryBuiltin> note_query_builtins(const NoteQuery& q) {
    std::vector<NoteQueryBuiltin> out;
    for (const Builtin& b : kBuiltins)
        if (has(q, b) && std::ranges::none_of(out, [&](const NoteQueryBuiltin& o) { return o.field == b.field; })) out.push_back({b.name, b.field});
    const Field own = q.tasks || q.outline ? NoteQuery::kText : NoteQuery::kName;
    std::ranges::stable_partition(out, [&](const NoteQueryBuiltin& b) { return b.field == own; });
    return out;
}

NoteQueryAnswer note_query_run(const NoteQuery& q, const NoteQueryData& data) { return Runner(q, data).run(); }

u32 note_task_mark(std::string_view text) {
    return fnv1a32(text);
}

std::string note_query_markdown(const NoteQueryAnswer& a, std::string_view block, const NoteFolders& folders, std::string_view today, bool links) {
    std::string md;
    if (!a.wrong.said.empty()) {
        // The line with the mistake, and what is wrong marked under it.
        const std::vector<std::string_view> lines = str_split(block, '\n');
        const std::string_view l = a.wrong.line < lines.size() ? str_trim_right(lines[a.wrong.line]) : std::string_view();
        const auto wide = [&](size_t from, size_t to) {  // (characters, not bytes)
            size_t n = 0;
            for (size_t k = from; k < std::min(to, l.size()); ++k) n += (static_cast<u8>(l[k]) & 0xC0) != 0x80;
            return n;
        };
        std::string shown(l);
        std::ranges::replace(shown, '\t', ' ');
        md = "**This query has a mistake in line " + std::to_string(a.wrong.line + 1) + "**\n\n";
        md += "~~~~\n" + shown + "\n" + std::string(wide(0, a.wrong.from), ' ') + std::string(std::max<size_t>(1, wide(a.wrong.from, a.wrong.to)), '^') + "\n~~~~\n\n";
        return md + md_escape(a.wrong.said);
    }
    const std::string count = std::to_string(a.total) + (a.tasks ? a.total == 1 ? " task" : " tasks" : a.outline ? a.total == 1 ? " heading" : " headings" : a.total == 1 ? " note" : " notes");
    md = a.title.empty() ? "**" + count + "**\n" : "**" + md_escape(a.title) + "** \xC2\xB7 " + count + "\n";
    const auto note_link = [&](const NoteQueryAnswer::Row& r, const std::string& said) {
        return link(md_escape(said), "query:open:" + std::to_string(r.line) + ":" + note_file_address(r.place), links);
    };
    const auto box = [&](const NoteQueryAnswer::Row& r) {
        const char* const mark = r.done ? "\xE2\x8A\xA0" : "\xE2\x96\xA1";
        return link(mark, "query:tick:" + std::to_string(r.task) + ":" + std::to_string(note_task_mark(r.said)) + ":" + note_file_address(r.place), links);
    };
    const auto deep = [&](const NoteQueryAnswer::Row& r) {  // (a heading as far in as it is)
        std::string in;
        for (u32 k = 1; k < r.level && a.outline; ++k) in += "&nbsp;&nbsp;&nbsp;";
        return in;
    };
    const auto rows = [&](const std::vector<size_t>& of, std::string_view under) {  // (under: what they are grouped as, not said again of a task)
        if (!a.columns.empty()) {
            md += std::string("\n| ") + (a.tasks ? "Task" : a.outline ? "Heading" : "Note") + " |";
            for (const Name& n : a.columns) md += " " + head_said(n) + " |";
            md += "\n|---|";
            for (const Name& n : a.columns) {
                bool numbers = false, other = false;
                for (const size_t k : of)
                    for (const NoteValue& v : a.rows[k].cells[static_cast<size_t>(&n - a.columns.data())]) (v.kind == NotePropType::kNumber ? numbers : other) = true;
                md += numbers && !other ? "---:|" : "---|";
            }
            md += "\n";
            for (const size_t k : of) {
                const NoteQueryAnswer::Row& r = a.rows[k];
                md += "| " + (a.tasks ? box(r) + " " : deep(r)) + note_link(r, r.said) + " |";
                for (size_t c = 0; c < a.columns.size(); ++c) {
                    const std::string said = cell_said(r.cells[c], a.columns[c], today, links);
                    const bool strong = r.late && a.columns[c].field == NoteQuery::kDue && !said.empty();
                    md += " " + (strong ? "**" + said + "**" : a.columns[c].field == NoteQuery::kName && !said.empty() ? link(said, "query:open:0:" + note_file_address(r.place), links) : said) + " |";
                }
                md += "\n";
            }
            return;
        }
        md += "\n";
        for (const size_t k : of) {
            const NoteQueryAnswer::Row& r = a.rows[k];
            if (!a.tasks) {
                md += "- " + deep(r) + note_link(r, r.said) + "\n";
                continue;
            }
            const std::string day = r.due.empty() || r.due == under ? std::string() : md_escape(note_day_text(r.due, today)), of_note = titled(folders, r.place, a.in);
            std::string more = r.late && !day.empty() ? "**" + day + "**" : day;
            if (of_note != under) more += (more.empty() ? "*" : ", *") + md_escape(of_note) + "*";
            md += (k == of.front() ? "" : "\\\n") + box(r) + " " + note_link(r, r.said) + (more.empty() ? "" : " \xC2\xB7 " + more);
        }
        if (a.tasks) md += "\n";
    };
    if (!a.groups.empty()) {
        for (const NoteQueryAnswer::Group& g : a.groups) {
            std::string said = g.said;
            if (note_date(said)) said = note_day_text(said, today);
            md += "\n**" + (said.empty() ? "No " + md_escape(a.grouped) : md_escape(said)) + "** (" + std::to_string(g.rows.size()) + ")\n";
            rows(g.rows, g.said);
        }
    } else if (!a.rows.empty()) {
        std::vector<size_t> all(a.rows.size());
        std::iota(all.begin(), all.end(), size_t{0});
        rows(all, {});
    } else {
        md += "\n*Nothing matches*\n";
    }
    if (a.rows.size() < a.total) md += "\n*The first " + std::to_string(a.rows.size()) + " of " + std::to_string(a.total) + "*\n";
    for (const std::string& r : a.remarks) md += "\n*" + md_escape(r) + "*\n";
    return md;
}

bool note_query_link(std::string_view url, NoteQueryLink* out) {
    if (!url.starts_with("query:")) return false;
    url.remove_prefix(6);
    *out = {};
    const auto number = [&](u32* n) {
        const auto [end, err] = std::from_chars(url.data(), url.data() + url.size(), *n);
        if (err != std::errc() || end == url.data() + url.size() || *end != ':') return false;
        url.remove_prefix(static_cast<size_t>(end - url.data()) + 1);
        return true;
    };
    if (url.starts_with("note:")) {
        out->kind = NoteQueryLink::kNote;
        url.remove_prefix(5);
    } else if (url.starts_with("open:")) {
        url.remove_prefix(5);
        if (!number(&out->line)) return false;
    } else if (url.starts_with("tick:")) {
        out->kind = NoteQueryLink::kTick;
        url.remove_prefix(5);
        if (!number(&out->line) || !number(&out->task)) return false;
    } else {
        return false;
    }
    out->place = note_file_unaddress(url);
    return !out->place.empty();
}

const std::vector<NoteQueryStart>& note_query_starts() {
    static const std::vector<NoteQueryStart> all{
        {"Tasks due in the next week", "tasks:\nwhere: due <= today + 7d\n"},
        {"Tasks of this folder's notes, by note", "tasks: path:{{folder}}\ngroup: note\n"},
        {"Notes with a property, as a table", "notes:\nwhere: {{property}}\nshow: {{property}}, changed\n"},
        {"Notes with a tag", "notes: tag:{{tag}}\n"},
        {"Notes changed this week", "notes:\nwhere: changed > today - 7d\nsort: changed down\nshow: changed\n"},
    };
    return all;
}

}  // namespace blit
