#include "trigseq.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <set>
#include <utility>

namespace blit {

namespace {

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// The first word of a line taken off it, if it is `word`.
bool take(std::string_view* s, std::string_view word) {
    if (!s->starts_with(word) || (s->size() > word.size() && !std::isspace(static_cast<unsigned char>((*s)[word.size()])))) return false;
    *s = trimmed(s->substr(word.size()));
    return true;
}

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Words of a condition: names (a hierarchy's dots, slashes and brackets in
// them), values, operators, brackets.
struct Reader {
    std::string_view s;
    size_t at = 0;
    std::string why;

    void space() {
        while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
    }
    bool is(std::string_view t) {
        space();
        if (!s.substr(at).starts_with(t)) return false;
        at += t.size();
        return true;
    }
    std::string word() {
        space();
        const size_t from = at;
        while (at < s.size() && (name_char(s[at]) || std::string_view("./[]:$'\\?").find(s[at]) != std::string_view::npos)) ++at;
        return std::string(s.substr(from, at - from));
    }
    bool wrong(std::string w) { return why = std::move(w), false; }

    bool term(TrigTerm* t) {
        std::string name = word();
        if (name.empty()) {
            space();
            return wrong(at < s.size() ? "a probe's name was expected at \"" + std::string(s.substr(at, 12)) + "\"" : "a comparison was expected at the end");
        }
        if (name[0] == '$') {
            t->counter = true;
            name.erase(0, 1);
            if (!trig_name_ok(name)) return wrong("$" + name + " is not a counter's name");
        }
        t->name = name;
        static constexpr std::pair<std::string_view, IlaOp> kOps[] = {
            {"==", IlaOp::kEq}, {"!=", IlaOp::kNeq}, {"<=", IlaOp::kLtEq}, {">=", IlaOp::kGtEq}, {"<", IlaOp::kLt}, {">", IlaOp::kGt}, {"=", IlaOp::kEq},
        };
        for (const auto& [text, op] : kOps) {
            if (!is(text)) continue;
            t->op = op;
            t->value = word();
            if (t->value.empty()) return wrong("no value after " + name + " " + std::string(text));
            if (t->counter) {
                char* end = nullptr;
                errno = 0;
                t->count = std::strtoull(t->value.c_str(), &end, 0);
                if (*end || errno || !std::isdigit(static_cast<unsigned char>(t->value[0]))) return wrong("a counter is compared with a number, not " + t->value);
                t->value.clear();
                return true;
            }
            // (What no width would take is wrong now.)
            IlaCompare c;
            c.width = 1u << 20;
            return ila_value_typed(t->value, &c, &why);
        }
        if (t->counter) return wrong("$" + name + " is compared with nothing: $" + name + " == 3");
        const size_t back = at;
        const std::string edge = word();
        if (edge == "rising") t->op = IlaOp::kRising;
        else if (edge == "falling") t->op = IlaOp::kFalling;
        else if (edge == "changes") t->op = IlaOp::kEither;
        else {
            at = back;
            return wrong(name + " is compared with nothing: " + name + " == 1, or " + name + " rising");
        }
        return true;
    }
    bool factor(TrigWhen* out) {
        if (is("(")) {
            if (!either(out)) return false;
            return is(")") || wrong("a ) is missing");
        }
        TrigTerm t;
        if (!term(&t)) return false;
        *out = {{std::move(t)}};
        return true;
    }
    bool both(TrigWhen* out) {
        if (!factor(out)) return false;
        while (is("&&")) {
            TrigWhen more, all;
            if (!factor(&more)) return false;
            for (const auto& a : *out)
                for (const auto& b : more) {
                    all.push_back(a);
                    for (const TrigTerm& t : b)
                        if (std::ranges::find(all.back(), t) == all.back().end()) all.back().push_back(t);
                }
            if (all.size() > 64) return wrong("too many ways for it to hold");
            *out = std::move(all);
        }
        return true;
    }
    bool either(TrigWhen* out) {
        if (!both(out)) return false;
        while (is("||")) {
            TrigWhen more;
            if (!both(&more)) return false;
            out->insert(out->end(), more.begin(), more.end());
        }
        return true;
    }
};

std::string dotted(std::string_view name) {
    std::string out(name);
    std::ranges::replace(out, '/', '.');
    return out;
}

bool ends_with_path(std::string_view path, std::string_view tail) {
    return path == tail || (path.size() > tail.size() && path.ends_with(tail) && path[path.size() - tail.size() - 1] == '.');
}

}  // namespace

bool trig_name_ok(std::string_view name) {
    static constexpr std::string_view kTaken[] = {"if", "then", "else", "elseif", "endif", "goto", "state", "trigger", "stay", "true", "false"};
    std::string low(name);
    std::ranges::transform(low, low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return !name.empty() && !std::isdigit(static_cast<unsigned char>(name[0])) && std::ranges::all_of(name, name_char) && std::ranges::find(kTaken, low) == std::end(kTaken);
}

int TrigSequence::state(std::string_view name) const {
    for (size_t i = 0; i < states.size(); ++i)
        if (states[i].name == name) return static_cast<int>(i);
    return -1;
}

std::vector<std::string> TrigSequence::probes() const {
    std::vector<std::string> out;
    for (const TrigState& s : states)
        for (const TrigRow& r : s.rows)
            for (const auto& all : r.any)
                for (const TrigTerm& t : all)
                    if (!t.counter && std::ranges::find(out, t.name) == out.end()) out.push_back(t.name);
    return out;
}

std::vector<std::string> TrigSequence::counters() const {
    std::vector<std::string> out;
    const auto add = [&](const std::string& n) {
        if (std::ranges::find(out, n) == out.end()) out.push_back(n);
    };
    for (const TrigState& s : states)
        for (const TrigRow& r : s.rows) {
            for (const auto& all : r.any)
                for (const TrigTerm& t : all)
                    if (t.counter) add(t.name);
            for (const std::string& n : r.reset) add(n);
            for (const std::string& n : r.count) add(n);
        }
    return out;
}

bool trig_when_read(std::string_view text, TrigWhen* out, std::string* why) {
    Reader r{.s = text, .at = 0, .why = {}};
    TrigWhen w;
    bool ok = r.either(&w);
    r.space();
    if (ok && r.at < text.size()) ok = r.wrong("&& or || was expected at \"" + std::string(text.substr(r.at, 12)) + "\"");
    if (!ok) return *why = r.why, false;
    *out = std::move(w);
    return true;
}

bool trig_row_read(std::string_view text, TrigRow* out, std::string* why) {
    TrigRow r;
    std::string_view s = trimmed(text), does;
    if (take(&s, "else")) {
        does = s;
    } else {
        if (!take(&s, "if")) return *why = "a row is \"if CONDITION then ...\" or \"else ...\"", false;
        size_t then = std::string_view::npos;
        for (size_t at = s.find("then"); at != std::string_view::npos; at = s.find("then", at + 1))
            if ((at == 0 || !name_char(s[at - 1])) && (at + 4 == s.size() || !name_char(s[at + 4]))) then = at;
        if (then == std::string_view::npos) return *why = "no \"then\" after the condition", false;
        r.when = std::string(trimmed(s.substr(0, then)));
        if (!trig_when_read(r.when, &r.any, why)) return false;
        does = trimmed(s.substr(then + 4));
    }
    bool ended = false;
    std::set<std::string> used;
    for (size_t at = 0; at < does.size();) {
        const size_t comma = std::min(does.find(',', at), does.size());
        std::string_view a = trimmed(does.substr(at, comma - at));
        at = comma + 1;
        if (a.empty()) continue;
        if (ended) return *why = "nothing comes after the jump, the trigger or the stay: " + std::string(a), false;
        const bool counts = take(&a, "count"), resets = !counts && take(&a, "reset");
        if (counts || resets) {
            if (!a.starts_with("$") || !trig_name_ok(a.substr(1))) return *why = "a counter is a name after a $: $n", false;
            std::string n(a.substr(1));
            if (!used.insert(n).second) return *why = "$" + n + " is counted or reset twice in a row", false;
            (counts ? r.count : r.reset).push_back(std::move(n));
        } else if (take(&a, "goto")) {
            if (!trig_name_ok(a)) return *why = "goto needs a state's name", false;
            r.then = TrigRow::kGoto, r.to = std::string(a), ended = true;
        } else if (a == "trigger") {
            r.then = TrigRow::kTrigger, ended = true;
        } else if (a == "stay") {
            ended = true;
        } else {
            return *why = "what to do is count $n, reset $n, goto STATE, stay or trigger, not " + std::string(a), false;
        }
    }
    *out = std::move(r);
    return true;
}

std::string trig_does_text(const TrigRow& r) {
    std::string out;
    const auto add = [&](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    for (const std::string& n : r.reset) add("reset $" + n);
    for (const std::string& n : r.count) add("count $" + n);
    return out;
}

std::string trig_row_text(const TrigRow& r) {
    std::string does = trig_does_text(r);
    if (r.then != TrigRow::kStay || does.empty()) {
        if (!does.empty()) does += ", ";
        does += r.then == TrigRow::kTrigger ? "trigger" : r.then == TrigRow::kGoto ? "goto " + r.to : "stay";
    }
    return (r.any.empty() ? "else " : "if " + r.when + " then ") + does;
}

bool trig_read(std::string_view text, TrigSequence* out, std::string* why) {
    TrigSequence s;
    std::string note;  // (comments not yet above anything)
    size_t n = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = trimmed(text.substr(at, nl - at));
        at = nl + 1;
        ++n;
        const auto wrong = [&](const std::string& w) { return *why = "line " + std::to_string(n) + ": " + w, false; };
        if (line.starts_with("#")) {
            note += std::string(trimmed(line.substr(1))) + "\n";
            continue;
        }
        if (line.empty()) {
            if (s.states.empty()) s.note += std::exchange(note, {});
            continue;
        }
        if (take(&line, "clock")) {
            s.note += std::exchange(note, {});
            s.clock = std::string(line);
        } else if (take(&line, "state")) {
            if (line.ends_with(":")) line = trimmed(line.substr(0, line.size() - 1));
            if (!trig_name_ok(line)) return wrong("a state needs a name of letters, digits and _");
            if (s.state(line) >= 0) return wrong("there is a state " + std::string(line) + " already");
            // (What starts the text says what it is for; further on, what the state is.)
            if (s.states.empty() && s.note.empty()) s.note = std::exchange(note, {});
            s.states.push_back({std::exchange(note, {}), std::string(line), {}});
        } else {
            TrigRow r;
            std::string w;
            if (!trig_row_read(line, &r, &w)) return wrong(w);
            if (s.states.empty()) return wrong("a row before the first state");
            r.note = std::exchange(note, {});
            s.states.back().rows.push_back(std::move(r));
        }
    }
    s.end = std::move(note);
    *out = std::move(s);
    return true;
}

std::string trig_text(const TrigSequence& s) {
    std::string out;
    const auto notes = [&](const std::string& note, std::string_view in) {
        for (size_t at = 0; at < note.size();) {
            const size_t nl = std::min(note.find('\n', at), note.size());
            out += std::string(in) + (nl > at ? "# " + note.substr(at, nl - at) : "#") + "\n";
            at = nl + 1;
        }
    };
    notes(s.note, "");
    if (!s.clock.empty()) out += "clock " + s.clock + "\n";
    for (const TrigState& st : s.states) {
        // (Apart from the text's own notes, which it would be read into.)
        if (!st.note.empty() && &st == &s.states[0]) out += "\n";
        notes(st.note, "");
        out += "state " + st.name + "\n";
        for (const TrigRow& r : st.rows) {
            notes(r.note, "  ");
            out += "  " + trig_row_text(r) + "\n";
        }
    }
    notes(s.end, "  ");
    return out;
}

std::vector<std::string> trig_faults(const TrigSequence& s) {
    std::vector<std::string> out;
    if (s.states.empty()) return {"It has no state"};
    bool fires = false;
    for (const TrigState& st : s.states)
        for (size_t i = 0; i < st.rows.size(); ++i) {
            const TrigRow& r = st.rows[i];
            if (r.then == TrigRow::kGoto && s.state(r.to) < 0) out.push_back("In " + st.name + ": there is no state " + r.to);
            if (r.any.empty() && i + 1 < st.rows.size()) out.push_back("In " + st.name + ": the rows after its else are never tried");
            fires |= r.then == TrigRow::kTrigger;
        }
    if (!fires) out.push_back("No row triggers");
    std::vector<u8> seen(s.states.size());
    std::vector<int> todo{0};
    seen[0] = 1;
    while (!todo.empty()) {
        const TrigState& st = s.states[static_cast<size_t>(todo.back())];
        todo.pop_back();
        for (const TrigRow& r : st.rows)
            if (const int to = r.then == TrigRow::kGoto ? s.state(r.to) : -1; to >= 0 && !seen[static_cast<size_t>(to)]) seen[static_cast<size_t>(to)] = 1, todo.push_back(to);
    }
    for (size_t i = 0; i < seen.size(); ++i)
        if (!seen[i]) out.push_back("Nothing goes to the state " + s.states[i].name);
    return out;
}

// ---------------------------------------------------------------- on signals

std::string_view trig_bare(std::string_view name) {
    if (!name.ends_with(']')) return name;
    const size_t open = name.rfind('[');
    if (open == std::string_view::npos || open == 0) return name;
    const std::string_view in = name.substr(open + 1, name.size() - open - 2);
    const size_t colon = in.find(':');
    const auto digits = [](std::string_view d) { return !d.empty() && std::ranges::all_of(d, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); };
    if (colon == std::string_view::npos || !digits(trimmed(in.substr(0, colon))) || !digits(trimmed(in.substr(colon + 1)))) return name;
    return trimmed(name.substr(0, open));
}

int trig_signal(const std::vector<TrigSignal>& signals, std::string_view name, std::string* why) {
    const std::string want = dotted(trig_bare(name));
    int found = -1, others = 0;
    for (const bool longer : {false, true}) {
        for (size_t i = 0; i < signals.size(); ++i) {
            const std::string is = dotted(trig_bare(signals[i].name));
            if (is == want) return static_cast<int>(i);
            if (longer ? !ends_with_path(want, is) : !ends_with_path(is, want)) continue;
            if (found < 0) found = static_cast<int>(i);
            else if (++others == 1 && why) *why = std::string(name) + " could be " + signals[static_cast<size_t>(found)].name + " or " + signals[i].name + ": write more of its path";
        }
        if (found >= 0) return others ? -1 : found;
    }
    if (why) *why = "there is no " + std::string(name);
    return -1;
}

bool trig_bind(const TrigTerm& t, u32 width, IlaCompare* out, std::string* why) {
    IlaCompare c;
    c.width = std::max(1u, width);
    const bool edge = t.op == IlaOp::kRising || t.op == IlaOp::kFalling || t.op == IlaOp::kEither;
    if (edge) {
        if (c.width != 1) return *why = t.name + " has " + std::to_string(width) + " bits: an edge is one bit's", false;
        c.op = t.op;
        *out = c;
        return true;
    }
    if (!ila_value_typed(t.value, &c, why)) return *why = t.name + ": " + *why, false;
    c.op = t.op;
    const bool order = t.op != IlaOp::kEq && t.op != IlaOp::kNeq;
    if (order && c.width == 1) return *why = t.name + " has one bit: it is compared with == or !=", false;
    if (order && c.value.find('X') != std::string::npos) return *why = t.name + ": an x in a value is for == and != only", false;
    *out = std::move(c);
    return true;
}

std::string trig_bits(const IlaCompare& c) {
    std::string b;
    if (c.radix == 'b') {
        for (const char ch : c.value) b += ch == 'X' ? 'x' : ch;
    } else if (c.radix == 'h') {
        for (const char ch : c.value) {
            if (ch == 'X') {
                b += "xxxx";
                continue;
            }
            const int v = std::isdigit(static_cast<unsigned char>(ch)) ? ch - '0' : std::toupper(static_cast<unsigned char>(ch)) - 'A' + 10;
            for (int k = 3; k >= 0; --k) b += v >> k & 1 ? '1' : '0';
        }
    } else {
        const u64 v = std::strtoull(c.value.c_str(), nullptr, 10);
        for (int k = 63; k >= 0; --k) b += v >> k & 1 ? '1' : '0';
    }
    if (b.size() > c.width) b.erase(0, b.size() - c.width);
    else b.insert(0, c.width - b.size(), '0');
    return b;
}

namespace {

// (With the value's bits worked out once.)
bool met(IlaOp op, std::string_view want, std::string_view bits, std::string_view before) {
    if (bits.empty()) return false;
    switch (op) {
        case IlaOp::kAny: return true;
        case IlaOp::kRising: return before == "0" && bits == "1";
        case IlaOp::kFalling: return before == "1" && bits == "0";
        case IlaOp::kEither: return (before == "0" && bits == "1") || (before == "1" && bits == "0");
        default: break;
    }
    if (bits.size() != want.size()) return false;
    const auto known = [](char c) { return c == '0' || c == '1'; };
    if (op == IlaOp::kEq || op == IlaOp::kNeq) {
        bool same = true;
        for (size_t i = 0; i < want.size(); ++i) {
            if (!known(want[i])) continue;
            if (!known(bits[i])) return false;
            same &= bits[i] == want[i];
        }
        return same == (op == IlaOp::kEq);
    }
    if (!std::ranges::all_of(bits, known)) return false;
    const int d = bits.compare(want);
    return op == IlaOp::kLt ? d < 0 : op == IlaOp::kLtEq ? d <= 0 : op == IlaOp::kGt ? d > 0 : d >= 0;
}

}  // namespace

bool trig_holds(const IlaCompare& c, std::string_view bits, std::string_view before) { return met(c.op, trig_bits(c), bits, before); }

// ---------------------------------------------------------------- run on samples

TrigWalk::TrigWalk(const TrigSamples& on, std::vector<std::pair<int, IlaCompare>> terms)
    : on_(on), terms_(std::move(terms)), next_(on.signals.size()), now_(on.signals.size()), before_(on.signals.size()), moved_(on.signals.size()), look_(on.signals.size()), holds_(terms_.size()) {
    // (Each value as its bits from here on.)
    for (auto& [signal, c] : terms_)
        if (c.op <= IlaOp::kGtEq) c.value = trig_bits(c), c.radix = 'b';
}

void TrigWalk::to(u64 sample, bool first) {
    for (size_t i = 0; i < next_.size(); ++i) {
        const auto& changes = on_.signals[i].changes;
        const size_t at = next_[i];
        before_[i] = first ? std::string_view() : now_[i];
        while (next_[i] < changes.size() && changes[next_[i]].first <= sample) now_[i] = changes[next_[i]++].second;
        // (Looked at again the sample after a change too: an edge is over then.)
        const bool moved = first || next_[i] != at;
        look_[i] = moved || moved_[i];
        moved_[i] = moved;
    }
    for (size_t k = 0; k < terms_.size(); ++k) {
        const auto& [signal, c] = terms_[k];
        const auto i = static_cast<size_t>(signal);
        if (look_[i]) holds_[k] = met(c.op, c.value, now_[i], before_[i]);
    }
}

bool trig_run(const TrigSequence& s, const TrigSamples& on, TrigRun* out, std::string* why) {
    if (const std::vector<std::string> faults = trig_faults(s); !faults.empty() && s.states.empty()) return *why = faults[0], false;
    std::vector<TrigSignal> signals;
    for (const TrigSamples::Signal& g : on.signals) signals.push_back(g.is);
    const std::vector<std::string> names = s.counters();
    // The rows with their terms as numbers: of the walk's, or of a counter.
    struct Term {
        bool counter;
        size_t i;
        IlaOp op;
        u64 count;
    };
    struct Row {
        std::vector<std::vector<Term>> any;
        std::vector<size_t> count, reset;
        TrigRow::Then then;
        u32 to;
    };
    std::vector<std::vector<Row>> states;
    std::vector<std::pair<int, IlaCompare>> terms;
    const auto counter = [&](const std::string& n) { return static_cast<size_t>(std::ranges::find(names, n) - names.begin()); };
    for (const TrigState& st : s.states) {
        std::vector<Row>& rows = states.emplace_back();
        for (const TrigRow& r : st.rows) {
            Row row{.any = {}, .count = {}, .reset = {}, .then = r.then, .to = 0};
            for (const auto& all : r.any) {
                std::vector<Term>& to = row.any.emplace_back();
                for (const TrigTerm& t : all) {
                    if (t.counter) {
                        to.push_back({true, counter(t.name), t.op, t.count});
                        continue;
                    }
                    IlaCompare c;
                    const int signal = trig_signal(signals, t.name, why);
                    if (signal < 0 || !trig_bind(t, signals[static_cast<size_t>(signal)].width, &c, why)) return *why = "In " + st.name + ": " + *why, false;
                    to.push_back({false, terms.size(), t.op, 0});
                    terms.emplace_back(signal, std::move(c));
                }
            }
            for (const std::string& n : r.count) row.count.push_back(counter(n));
            for (const std::string& n : r.reset) row.reset.push_back(counter(n));
            if (r.then == TrigRow::kGoto) {
                const int to = s.state(r.to);
                if (to < 0) return *why = "In " + st.name + ": there is no state " + r.to, false;
                row.to = static_cast<u32>(to);
            }
            rows.push_back(std::move(row));
        }
    }
    TrigRun run;
    TrigWalk walk(on, std::move(terms));
    std::vector<u64> counts(names.size());
    u32 state = 0;
    const auto kept = [&] {
        for (size_t i = 0; i < names.size(); ++i) run.counters[names[i]] = counts[i];
    };
    const auto came = [&](u64 sample) {
        if (run.fired) return;
        run.steps.push_back({sample, state});
        if (run.steps.size() > 2 * TrigRun::kMost) {
            const auto over = static_cast<i64>(run.steps.size() - TrigRun::kMost);
            run.dropped += static_cast<u64>(over);
            run.steps.erase(run.steps.begin(), run.steps.begin() + over);
        }
    };
    const auto arm = [&](u64 sample) {
        state = 0;
        std::ranges::fill(counts, 0);
        came(sample);
    };
    const auto meets = [&](const Term& t) {
        if (!t.counter) return walk.holds(t.i);
        const u64 v = counts[t.i];
        switch (t.op) {
            case IlaOp::kEq: return v == t.count;
            case IlaOp::kNeq: return v != t.count;
            case IlaOp::kLt: return v < t.count;
            case IlaOp::kLtEq: return v <= t.count;
            case IlaOp::kGt: return v > t.count;
            default: return v >= t.count;
        }
    };
    size_t window = 0;
    bool idle = false;  // (it has fired in this window: an analyser takes one trigger a window)
    if (on.count) arm(0);
    for (u64 i = 0; i < on.count; ++i) {
        const bool first = i == 0 || (window < on.windows.size() && on.windows[window] == i);
        if (first && i) ++window, idle = false, arm(i);
        walk.to(i, first);
        if (idle) continue;
        for (const Row& r : states[state]) {
            if (!r.any.empty() && !std::ranges::any_of(r.any, [&](const auto& all) { return std::ranges::all_of(all, meets); })) continue;
            for (const size_t c : r.reset) counts[c] = 0;
            for (const size_t c : r.count) ++counts[c];
            if (r.then == TrigRow::kTrigger) {
                if (run.fired) {
                    ++run.again;
                } else {
                    kept();
                    run.at = i, run.fired = true;
                }
                if (!on.windows.empty()) idle = true;
                state = 0;
                std::ranges::fill(counts, 0);
            } else if (r.then == TrigRow::kGoto && r.to != state) {
                state = r.to;
                came(i + 1);
            }
            break;
        }
    }
    if (!run.fired) kept();
    if (run.steps.size() > TrigRun::kMost) {
        const auto over = static_cast<i64>(run.steps.size() - TrigRun::kMost);
        run.dropped += static_cast<u64>(over);
        run.steps.erase(run.steps.begin(), run.steps.begin() + over);
    }
    *out = std::move(run);
    return true;
}

}  // namespace blit
