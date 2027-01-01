// A recorded run read as a specification's steps (specrun.hpp): the steps
// file, the texts it looks for, and a log's lines, a trace's spans or a
// dump's signals taken as the events it says they are.
#include "specrun.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "amount.hpp"
#include "json.hpp"
#include "strutil.hpp"
#include "timebus.hpp"
#include "tomllines.hpp"
#include "traceindex.hpp"
#include "wave.hpp"

namespace blit {

namespace {

constexpr size_t kMostEvents = 200'000;  // kept of one recording (a checker is given far fewer)

bool blank(char c) { return c == ' ' || c == '\t'; }
bool name_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The name after a '$' at s[*i], "$who" or "${res.status}", *i past it ("":
// none is there).
std::string_view hole_name(std::string_view s, size_t* i) {
    size_t k = *i + 1;
    if (k < s.size() && s[k] == '{') {
        const size_t e = s.find('}', k);
        if (e == std::string_view::npos || e == k + 1) return {};
        *i = e + 1;
        return s.substr(k + 1, e - k - 1);
    }
    const size_t from = k;
    if (k >= s.size() || !name_start(s[k])) return {};
    while (k < s.size() && name_char(s[k])) ++k;
    *i = k;
    return s.substr(from, k - from);
}

// Of a dump's signal, "before x" and "after x": which side of the clock's
// edge is meant (-1, 1; 0: not said), and the signal.
std::pair<int, std::string_view> side_of(std::string_view name) {
    if (name.starts_with("before ")) return {-1, str_trim(name.substr(7))};
    if (name.starts_with("after ")) return {1, str_trim(name.substr(6))};
    return {0, name};
}

}  // namespace

// ---- texts with holes

bool spec_shape_read(std::string_view text, SpecShape* out, std::string* why) {
    *out = {};
    std::string plain;
    const auto flush = [&] {
        if (!plain.empty()) out->parts.push_back({std::exchange(plain, {}), false});
    };
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '$') {
            plain += '$', i += 2;
            continue;
        }
        if (text[i] != '$') {
            plain += text[i++];
            continue;
        }
        const std::string_view name = hole_name(text, &i);
        if (name.empty()) return *why = "a $ that no name follows (write $$ for the sign itself)", false;
        flush();
        if (!out->parts.empty() && out->parts.back().hole) return *why = "$" + out->parts.back().text + " and $" + std::string(name) + " with nothing between them: where one ends cannot be told", false;
        out->parts.push_back({std::string(name), true});
    }
    flush();
    if (out->parts.empty()) return *why = "it is empty", false;
    return true;
}

namespace {

// A plain part at `at` of a text, any blanks for any others: where it ends (npos: it is not there).
size_t plain_at(std::string_view part, std::string_view text, size_t at) {
    for (size_t i = 0; i < part.size();) {
        if (blank(part[i])) {
            const size_t from = at;
            while (i < part.size() && blank(part[i])) ++i;
            while (at < text.size() && blank(text[at])) ++at;
            if (at == from && at < text.size()) return std::string_view::npos;
            continue;
        }
        if (at >= text.size() || text[at] != part[i]) return std::string_view::npos;
        ++at, ++i;
    }
    return at;
}

bool shape_from(const SpecShape& s, size_t part, std::string_view text, size_t at, std::vector<std::string_view>* holes) {
    if (part == s.parts.size()) return true;
    const SpecShape::Part& p = s.parts[part];
    if (!p.hole) {
        const size_t e = plain_at(p.text, text, at);
        return e != std::string_view::npos && shape_from(s, part + 1, text, e, holes);
    }
    if (part + 1 == s.parts.size()) {  // (the last: one word, without the mark that ends its sentence)
        size_t e = at;
        if (e < text.size() && text[e] == '"') {
            const size_t q = text.find('"', e + 1);
            if (q == std::string_view::npos) return false;
            holes->push_back(text.substr(e + 1, q - e - 1));
            return true;
        }
        while (e < text.size() && !blank(text[e]) && !std::string_view(",;)]}\"'").contains(text[e])) ++e;
        while (e > at && (text[e - 1] == '.' || text[e - 1] == ':')) --e;
        if (e == at) return false;
        holes->push_back(text.substr(at, e - at));
        return true;
    }
    for (size_t e = at + 1; e <= text.size(); ++e) {
        holes->push_back(text.substr(at, e - at));
        // (What comes next is a plain part, so only where that is the rest is looked at.)
        if (plain_at(s.parts[part + 1].text, text, e) != std::string_view::npos && shape_from(s, part + 1, text, e, holes)) return true;
        holes->pop_back();
    }
    return false;
}

// As a number is written in every specification language: whole, in decimal
// ("": it is none). "0x1f" is one too.
std::string whole_number(std::string_view s) {
    const bool minus = s.starts_with('-');
    std::string_view d = minus || s.starts_with('+') ? s.substr(1) : s;
    if (d.size() > 2 && d.size() <= 18 && d[0] == '0' && (d[1] == 'x' || d[1] == 'X')) {
        const std::string t(d.substr(2));
        if (!std::ranges::all_of(t, [](unsigned char c) { return std::isxdigit(c); })) return {};
        return (minus ? "-" : "") + std::to_string(std::strtoull(t.c_str(), nullptr, 16));
    }
    if (d.empty() || d.size() > 60 || !std::ranges::all_of(d, [](unsigned char c) { return std::isdigit(c); })) return {};
    while (d.size() > 1 && d[0] == '0') d.remove_prefix(1);
    return (minus && d != "0" ? "-" : "") + std::string(d);
}

}  // namespace

bool spec_shape_find(const SpecShape& s, std::string_view text, std::vector<LogField>* out) {
    if (s.parts.empty()) return true;
    std::vector<std::string_view> holes;
    // (One that begins with a hole takes it from the start of a word.)
    for (size_t at = 0; at < text.size(); ++at) {
        if (s.parts[0].hole && (blank(text[at]) || (at && !blank(text[at - 1])))) continue;
        holes.clear();
        if (!shape_from(s, 0, text, at, &holes)) continue;
        // (One hole at two places is one thing.)
        std::map<std::string_view, std::string_view> had;
        size_t k = 0;
        if (std::ranges::any_of(s.parts, [&](const SpecShape::Part& p) {
                if (!p.hole) return false;
                const std::string_view v = str_trim(holes[k++]);
                return had.try_emplace(p.text, v).first->second != v;
            }))
            continue;
        k = 0;
        for (const SpecShape::Part& p : s.parts)
            if (p.hole) {
                const std::string_view v = str_trim(holes[k++]);
                LogField f;
                f.key = p.text, f.value = v, f.number = !whole_number(v).empty();
                out->push_back(std::move(f));
            }
        return true;
    }
    return false;
}

// ---- the steps file

bool spec_steps_read(std::string_view toml, SpecSteps* out, std::vector<BuildProblem>* wrong) {
    *out = {};
    bool good = true;
    const auto bad = [&](u32 line, std::string message, u8 severity = 1) {
        BuildProblem p;
        p.line = std::max(1u, line), p.severity = severity, p.message = std::move(message);
        wrong->push_back(std::move(p));
        good = good && severity != 1;
    };
    TomlValue root;
    std::string why;
    u32 line = 0;
    if (!toml_read(toml, &root, &why, &line)) return bad(line, why), false;
    // A text of the file's: false (said) where it is something else.
    const auto text = [&](const TomlValue& v, const std::string& key, SpecSaid* to) {
        if (v.kind != TomlValue::kString) return bad(v.line, key + " is a text: " + key + " = \"...\"");
        *to = {v.text, v.line};
    };
    const auto texts = [&](const TomlValue& v, const std::string& key, std::vector<SpecSaid>* to) {
        if (v.kind == TomlValue::kString) return to->push_back({v.text, v.line});
        if (v.kind != TomlValue::kArray || std::ranges::any_of(v.items, [](const TomlValue& x) { return x.kind != TomlValue::kString; })) return bad(v.line, key + " is a text, or a list of them");
        for (const TomlValue& x : v.items) to->push_back({x.text, x.line});
    };
    const auto rule = [&](const TomlValue& t, bool start) {
        SpecRule r;
        r.start = start, r.line = t.line;
        const std::string head = start ? "[[start]]" : "[[step]]";
        for (size_t i = 0; i < t.keys.size(); ++i) {
            const std::string& k = t.keys[i];
            const TomlValue& v = t.items[i];
            SpecSaid s;
            if (k == "text") {
                text(v, k, &s);
                if (s.line && !spec_shape_read(s.text, &r.text, &why)) bad(v.line, "text: " + why);
            } else if (k == "when") {
                text(v, k, &s);
                if (s.line && !log_filter_read(s.text, &r.when, &why)) bad(v.line, "when: " + why);
            } else if (k == "does" && !start) {
                text(v, k, &r.does);
            } else if (k == "then") {
                texts(v, k, &r.then);
            } else if (k == "at" && v.kind == TomlValue::kString && (v.text == "start" || v.text == "end")) {
                r.end = v.text == "end";
            } else {
                bad(v.line, k == "at" ? "at is \"start\" or \"end\", of a trace's span" : k == "does" ? "a [[start]] is where the first state is: `then` says what holds in it" : head + " has no `" + k + "`: it has text, when, " + (start ? "" : "does, ") + "then and at");
            }
        }
        if (r.text.parts.empty() && r.when.empty()) bad(t.line, head + " does not say what it is recorded as: `text`, `when`, or both");
        else if (!start && r.does.text.empty() && r.then.empty()) bad(t.line, "this [[step]] says neither what is done (`does`) nor what holds (`then`)");
        if (r.does.line) r.line = r.does.line;
        out->rules.push_back(std::move(r));
    };
    std::vector<std::pair<const TomlValue*, bool>> rules;
    for (size_t i = 0; i < root.keys.size(); ++i) {
        const std::string& k = root.keys[i];
        const TomlValue& v = root.items[i];
        if (k == "spec") text(v, k, &out->spec);
        else if (k == "run") text(v, k, &out->run);
        else if (k == "clock") text(v, k, &out->clock);
        else if (k == "init") text(v, k, &out->init);
        else if (k == "hidden") texts(v, k, &out->hidden);
        else if (k == "scope") {
            SpecSaid s;
            text(v, k, &s);
            out->scope = s.text;
        } else if (k == "edge") {
            if (v.kind != TomlValue::kString || (v.text != "rising" && v.text != "falling")) bad(v.line, "edge is \"rising\" or \"falling\"");
            out->falling = v.text == "falling";
        } else if (k == "signed") {
            std::vector<SpecSaid> s;
            texts(v, k, &s);
            for (SpecSaid& x : s) out->is_signed.push_back(std::move(x.text));
        } else if (k == "values" || k == "atoms") {
            if (v.kind != TomlValue::kTable) {
                bad(v.line, "[" + k + "] is a table");
                continue;
            }
            for (size_t j = 0; j < v.keys.size(); ++j) {
                const TomlValue& x = v.items[j];
                if (k == "atoms") {
                    SpecSaid s;
                    text(x, v.keys[j], &s);
                    if (s.line) out->atoms[v.keys[j]] = s.text;
                } else if (x.kind != TomlValue::kTable) {
                    bad(x.line, "[values." + v.keys[j] + "] is a table: what was recorded = \"what the specification calls it\"");
                } else {
                    for (size_t n = 0; n < x.keys.size(); ++n) {
                        const TomlValue& to = x.items[n];
                        if (to.kind != TomlValue::kString && to.kind != TomlValue::kNumber) bad(to.line, "a value is a text or a number");
                        else out->values[v.keys[j]][x.keys[n]] = to.text;
                    }
                }
            }
        } else if (k == "start" || k == "step") {
            if (v.kind != TomlValue::kArray || std::ranges::any_of(v.items, [](const TomlValue& x) { return x.kind != TomlValue::kTable; })) bad(v.line, "write [[" + k + "]], in two pairs of brackets: there may be several");
            else
                for (const TomlValue& t : v.items) rules.emplace_back(&t, k == "start");
        } else {
            bad(v.line, "`" + k + "` is not known here: spec, run, clock, edge, signed, init, hidden, scope, [values.NAME], [atoms], [[start]] and [[step]] are");
        }
    }
    for (const auto& [t, start] : rules) rule(*t, start);
    // (As the file has them: a [[start]] after a [[step]] is looked at after it.)
    std::ranges::stable_sort(out->rules, {}, &SpecRule::line);
    if (std::ranges::none_of(out->rules, [](const SpecRule& r) { return !r.start; }) && good) bad(1, "it has no [[step]]: what in the recorded run is a step of the specification");
    return good;
}

// ---- the first one

std::string spec_steps_first(std::string_view language, std::string_view text, std::string_view file, std::string_view run) {
    // Its actions: Quint's by their word; TLA+'s and Alloy's by the primes in them.
    struct Action {
        std::string name;
        std::vector<std::string> with;
    };
    std::vector<Action> found;
    const bool quint = language == kSpecQuint.language, alloy = language == kSpecAlloy.language;
    const auto words_in = [](std::string_view s) {  // (a list of parameters: the names, not their types)
        std::vector<std::string> out;
        for (std::string_view p : str_split(s, ',')) {
            p = str_trim(p.substr(0, p.find(':')));
            size_t e = 0;
            while (e < p.size() && name_char(p[e])) ++e;
            if (e) out.emplace_back(p.substr(0, e));
        }
        return out;
    };
    Action now;
    bool in = false, primed = false;
    const auto done = [&] {
        static const std::set<std::string_view> kWhole = {"init", "step", "Init", "Next", "Spec"};
        if (in && (primed || quint) && !kWhole.contains(now.name)) found.push_back(now);
        in = primed = false;
    };
    std::string code(text);
    // (Comments: blanked, so that a prime in one is none.)
    for (const std::string_view mark : {std::string_view(quint || alloy ? "//" : "\\*"), std::string_view(alloy ? "--" : "\\*")})
        for (size_t at = code.find(mark); at != std::string::npos; at = code.find(mark, at))
            while (at < code.size() && code[at] != '\n') code[at++] = ' ';
    for (const std::string_view line : str_split(code, '\n')) {
        std::string_view l = str_trim(line), rest;
        if (quint || alloy) {
            const std::string_view word = quint ? "action " : "pred ";
            if (l.starts_with(word)) rest = str_trim_left(l.substr(word.size()));
            else if (alloy && !line.empty() && !blank(line[0]) && line[0] != '}') done();
        } else if (!line.empty() && name_start(line[0]) && line.contains("==")) {
            rest = l;
        }
        if (!rest.empty()) {
            done();
            size_t e = 0;
            while (e < rest.size() && name_char(rest[e])) ++e;
            now = {std::string(rest.substr(0, e)), {}};
            in = e > 0;
            const char open = alloy ? '[' : '(', close = alloy ? ']' : ')';
            if (e < rest.size() && rest[e] == open) now.with = words_in(rest.substr(e + 1, rest.find(close, e) - e - 1));
        }
        for (size_t i = 1; i < line.size() && !primed; ++i) primed = line[i] == '\'' && name_char(line[i - 1]);
        primed = primed || line.contains("UNCHANGED");
    }
    done();
    if (found.empty()) return {};
    std::string out = "# What in a recorded run is a step of " + std::string(file) +
                      ".\n# A run is a log, a trace or a waveform dump. $names are what was recorded there.\n"
                      "spec = " + json::quoted(file) + "\nrun = " + json::quoted(run) + "\n";
    if (alloy) {
        out += "\n# The signature the things named in the run are of.\n[atoms]\n";
        std::set<std::string> had;
        for (const std::string_view line : str_split(code, '\n'))
            if (const std::string_view l = str_trim(line); l.starts_with("pred "))
                if (const size_t a = l.find('['), b = l.find(']'); a != std::string_view::npos && b != std::string_view::npos && b > a)
                    for (const std::string_view p : str_split(l.substr(a + 1, b - a - 1), ','))
                        if (const size_t c = p.find(':'); c != std::string_view::npos && had.insert(std::string(str_trim(p.substr(0, c)))).second)
                            if (std::ranges::any_of(found, [&](const Action& x) { return std::ranges::find(x.with, str_trim(p.substr(0, c))) != x.with.end(); }))
                                out += std::string(str_trim(p.substr(0, c))) + " = " + json::quoted(str_trim(p.substr(c + 1))) + "\n";
    }
    for (const Action& a : found) {
        std::string shape = a.name, does;
        for (const std::string& w : a.with) shape += " $" + w, does += (does.empty() ? "" : ", ") + ("$" + w);
        if (!does.empty()) does = alloy ? "[" + does + "]" : "(" + does + ")";
        out += "\n[[step]]\ntext = " + json::quoted(shape) + "\ndoes = " + json::quoted(a.name + does) + "\n";
    }
    return out;
}

// ---- events

namespace {

struct Writer {
    const SpecSteps& s;
    std::string_view language;
    std::map<std::string, std::pair<std::string, std::string>>* atoms;
    std::map<std::pair<std::string, std::string>, std::string> atom_of;  // (signature, recorded): its variable

    // What a field's value is in the specification: `quoted`, inside a
    // text of it. False: it cannot be said.
    bool value(std::string_view name, const LogEntry& e, bool quoted, std::string* shown, std::string* code, std::string* why) {
        const LogField* f = log_field(e, name);
        std::string v, own;
        bool number = false;
        if (f) v = f->value, number = f->number, own = f->key;
        else if (name == "message" && !e.message.empty()) v = e.message, own = name;
        else return *why = "it has no `" + std::string(name) + "`", false;
        name = side_of(name).second;
        const auto table = [&]() -> const std::map<std::string, std::string>* {
            for (const std::string_view n : {name, std::string_view(own)})
                if (const auto t = s.values.find(std::string(n)); t != s.values.end()) return &t->second;
            return nullptr;
        }();
        if (table) {
            const auto to = table->find(v);
            if (to == table->end()) return *why = "[values." + std::string(name) + "] does not say what " + (v.empty() ? "an empty text" : v) + " is", false;
            shown->append(to->second), code->append(to->second);
            return true;
        }
        if (quoted) {
            const std::string q = json::quoted(v);
            shown->append(q, 1, q.size() - 2), code->append(q, 1, q.size() - 2);
            return true;
        }
        if (const auto sig = s.atoms.find(std::string(name)); sig != s.atoms.end()) {
            std::string& var = atom_of[{sig->second, v}];
            if (var.empty()) {
                for (const char c : v) var += name_char(c) ? c : '_';
                if (var.empty() || !name_start(var[0])) var = std::string(name) + "_" + var;
                while (atoms->contains(var)) var += '_';
                (*atoms)[var] = {sig->second, v};
            }
            shown->append(v), code->append(var);
            return true;
        }
        std::string t;
        if (v == "x" || v == "z") return *why = "`" + std::string(name) + "` is not known there (" + v + ")", false;
        if (number || f == nullptr || !f->number) {
            if (const std::string n = number ? whole_number(v) : std::string(); !n.empty()) t = n.starts_with('-') ? "(" + n + ")" : n;
            else if (number) return *why = "`" + std::string(name) + "` is " + v + ", which is not a whole number", false;
        }
        if (t.empty() && (v == "true" || v == "false")) t = language == kSpecTlc.language ? (v == "true" ? "TRUE" : "FALSE") : v;
        if (t.empty()) t = json::quoted(v);
        shown->append(t), code->append(t);
        return true;
    }

    bool write(std::string_view in, const LogEntry& e, std::string* shown, std::string* code, std::string* why) {
        bool quoted = false;
        for (size_t i = 0; i < in.size();) {
            if (in[i] == '$' && i + 1 < in.size() && in[i + 1] == '$') {
                shown->push_back('$'), code->push_back('$'), i += 2;
                continue;
            }
            if (in[i] == '$')
                if (const std::string_view name = hole_name(in, &i); !name.empty()) {
                    if (!value(name, e, quoted, shown, code, why)) return false;
                    continue;
                }
            if (in[i] == '\\' && quoted && i + 1 < in.size()) shown->push_back(in[i]), code->push_back(in[i++]);
            else if (in[i] == '"') quoted = !quoted;
            shown->push_back(in[i]), code->push_back(in[i++]);
        }
        return true;
    }

    // The entry as the event a rule makes of it; `after`: what there is once
    // it has happened, where that is known.
    SpecEvent event(const SpecRule& r, const LogEntry& e, const LogEntry* after = nullptr) {
        SpecEvent v;
        v.ns = e.at, v.clock = e.clock, v.rule = r.line, v.start = r.start;
        v.is.at = e.line, v.is.when = e.time, v.is.said = e.message;
        if (e.clock == kLogEpoch) v.is.unix_ns = e.at;
        if (!r.does.text.empty() && !write(r.does.text, e, &v.is.does, &v.does_code, &v.fault)) v.is.does = r.does.text;
        for (const SpecSaid& t : r.then) {
            std::string shown, code;
            if (!v.fault.empty() || !write(t.text, after ? *after : e, &shown, &code, &v.fault)) break;
            v.then.push_back(std::move(shown)), v.then_code.push_back(std::move(code));
        }
        return v;
    }
};

// Whether a rule is of this entry; its texts' holes put with its fields.
bool takes(const SpecRule& r, LogEntry* e) {
    std::vector<LogField> holes;
    if (!r.text.parts.empty() && !spec_shape_find(r.text, e->message, &holes)) return false;
    if (holes.empty()) return log_filter_takes(r.when, *e);
    LogEntry with = *e;
    with.fields.insert(with.fields.begin(), std::make_move_iterator(holes.begin()), std::make_move_iterator(holes.end()));
    if (!log_filter_takes(r.when, with)) return false;
    *e = std::move(with);
    return true;
}

}  // namespace

bool spec_run_log(const SpecSteps& s, std::string_view language, std::string_view log, SpecRecorded* out) {
    Writer w{s, language, &out->atoms, {}};
    out->what = "lines";
    u64 no = 0;
    while (!log.empty()) {
        const size_t e = log.find('\n');
        std::string_view line = log.substr(0, e);
        log = e == std::string_view::npos ? std::string_view() : log.substr(e + 1);
        ++no;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty()) continue;
        ++out->looked;
        LogEntry entry;
        entry.line = no;
        std::string_view rest = line;
        entry.time = log_line_time(&rest);
        if (!log_json_line(line, &entry)) {
            entry.clock = log_time_read(entry.time, &entry.at);
            entry.message = std::string(rest);
            const int level = log_line_level(line);
            entry.level = static_cast<u8>(level < 0 ? static_cast<int>(kLogInfo) : level);
        }
        for (const SpecRule& r : s.rules)
            if (takes(r, &entry)) {
                if (out->events.size() >= kMostEvents) return out->more = true;
                out->events.push_back(w.event(r, entry));
                if (entry.json) out->events.back().is.said = line.substr(0, 400);
                break;
            }
    }
    return true;
}

namespace {

// A span's details as fields: one JSON object or more, or "key=value" and
// "key: value" with commas between.
void detail_fields(const std::string& detail, std::vector<LogField>* out) {
    if (detail.starts_with('{')) {
        std::string d = detail;
        // (Cut short as it was kept: up to its last whole field.)
        if (d.ends_with("\xE2\x80\xA6")) {
            const size_t at = d.rfind(",\"");
            d = at == std::string::npos ? "{}" : d.substr(0, at) + "}";
        }
        for (std::string_view rest = d; !rest.empty();) {
            const size_t cut = rest.find("} {");
            LogEntry e;
            if (log_json_line(rest.substr(0, cut == std::string_view::npos ? cut : cut + 1), &e))
                for (LogField& f : e.fields) out->push_back(std::move(f));
            if (cut == std::string_view::npos) break;
            rest = rest.substr(cut + 2);
        }
        return;
    }
    for (std::string_view p : str_split(detail, ',')) {
        p = str_trim(p);
        const size_t at = p.find_first_of("=:");
        if (at == std::string_view::npos || !at) continue;
        LogField f;
        f.key = str_trim(p.substr(0, at)), f.value = str_trim(p.substr(at + 1)), f.number = !whole_number(f.value).empty();
        out->push_back(std::move(f));
    }
}

}  // namespace

bool spec_run_trace(const SpecSteps& s, std::string_view language, const TraceIndex& ix, bool wall_clock, SpecRecorded* out) {
    Writer w{s, language, &out->atoms, {}};
    out->what = "spans";
    const bool starts = std::ranges::any_of(s.rules, [](const SpecRule& r) { return !r.end; }), ends = std::ranges::any_of(s.rules, &SpecRule::end);
    // Each span at its start, at its end, or both, and what has no length.
    struct At {
        u64 t;
        u32 n;
        u8 order;  // (at one time: what ends, what has no length, what begins)
        u32 track, name;
    };
    std::vector<At> all;
    const std::vector<TraceSpan>& spans = ix.spans();
    for (u32 i = 0; i < spans.size(); ++i) {
        if (starts) all.push_back({spans[i].t0, i, 2, spans[i].track, spans[i].name});
        if (ends) all.push_back({spans[i].t1, i, 0, spans[i].track, spans[i].name});
    }
    if (starts)
        for (u32 t = 0; t < ix.tracks().size(); ++t)
            for (const auto& [at, name] : ix.instants(t)) all.push_back({at, 0, 1, t, name});
    std::ranges::stable_sort(all, [](const At& a, const At& b) { return a.t != b.t ? a.t < b.t : a.order < b.order; });
    out->looked = spans.size();
    // (A rule that asks only for a text its name has not needs no more of a span.)
    std::map<u32, bool> none;
    for (const At& a : all) {
        const auto [known, fresh] = none.try_emplace(a.name, false);
        if (fresh)
            known->second = std::ranges::all_of(s.rules, [&](const SpecRule& r) {
                std::vector<LogField> holes;
                return !r.text.parts.empty() && !spec_shape_find(r.text, ix.name_of(a.name), &holes);
            });
        if (known->second) continue;
        LogEntry e;
        e.message = ix.name_of(a.name);
        if (a.order != 1) {
            detail_fields(ix.detail_of(spans[a.n].detail), &e.fields);
            if (spans[a.n].cat) e.fields.push_back({"category", ix.name_of(spans[a.n].cat)});
        }
        const TraceTrack& tr = ix.tracks()[a.track];
        e.fields.push_back({"thread", tr.name});
        if (tr.parent >= 0) e.fields.push_back({"process", ix.tracks()[static_cast<size_t>(tr.parent)].name});
        e.at = static_cast<i64>(a.t + (wall_clock ? ix.start() : 0)), e.clock = wall_clock ? kLogEpoch : kLogSince;
        e.time = moment_text(static_cast<i64>(a.t));
        for (const SpecRule& r : s.rules)
            if (r.end == (a.order == 0) && takes(r, &e)) {
                if (out->events.size() >= kMostEvents) return out->more = true;
                out->events.push_back(w.event(r, e));
                SpecRecord& is = out->events.back().is;
                is.kind = a.order == 1 ? SpecRecord::kTime : SpecRecord::kSpan, is.at = a.order == 1 ? a.t : a.n;
                if (a.order == 0) is.said += " ends";
                break;
            }
    }
    return true;
}

// ---- waves

namespace {

// The names a template asks for.
void names_in(std::string_view t, u32 line, std::map<std::string, u32>* out) {
    for (size_t i = 0; i < t.size();) {
        if (t[i] != '$') {
            ++i;
            continue;
        }
        if (i + 1 < t.size() && t[i + 1] == '$') {
            i += 2;
            continue;
        }
        const std::string_view n = hole_name(t, &i);
        if (n.empty()) ++i;
        else out->try_emplace(std::string(n), line);
    }
}

struct Signal {
    std::string name;  // as the steps file has it
    int side = 0;      // (side_of)
    const Lane* lane = nullptr;
    const std::vector<std::pair<u64, std::string>>* names = nullptr;  // (the dump's own, of its values)
    bool is_signed = false;

    // Its value just before a time (or: at it), as a field.
    LogField field(u64 t, bool at) const {
        LogField f;
        f.key = name, f.value = "x";
        const u64 n = at ? lane->count_through(t) : lane->count_before(t);
        if (!n) return f;
        const u64 i = n - 1;
        if (lane->kind() != LaneKind::kBits) {
            lane->format(i, &f.value);
            f.number = lane->kind() == LaneKind::kReal || !whole_number(f.value).empty();
            return f;
        }
        const u32 wide = lane->width();
        for (u32 b = 0; b < wide; b += 64)
            if (const u32 k = std::min(64u, wide - b); lane->xz(i, b, k)) {
                f.value = wide == 1 && lane->bit(i, 0) == Bit::kZ ? "z" : "x";
                return f;
            }
        if (wide > 64) {  // (more than any of them counts in: its bits)
            f.value.clear();
            lane->format(i, &f.value);
            return f;
        }
        const u64 v = lane->bits(i, 0, wide);
        if (names)
            if (const auto it = std::ranges::find(*names, v, &std::pair<u64, std::string>::first); it != names->end()) return f.value = it->second, f;
        f.number = true;
        f.value = is_signed && wide && (v >> (wide - 1)) & 1 ? std::to_string(static_cast<i64>(wide < 64 ? v | (~0ull << wide) : v)) : std::to_string(v);
        return f;
    }
};

}  // namespace

bool spec_run_wave(const SpecSteps& s, std::string_view language, const Wave& w, SpecRecorded* out, std::vector<BuildProblem>* wrong) {
    Writer writer{s, language, &out->atoms, {}};
    bool good = true;
    const auto bad = [&](u32 line, std::string message) {
        BuildProblem p;
        p.line = std::max(1u, line), p.message = std::move(message);
        wrong->push_back(std::move(p));
        good = false;
    };
    // A signal by its path, or by its end where only one has it.
    std::vector<std::string> paths;
    for (u32 v = 0; v < w.vars.size(); ++v) paths.push_back(w.path(v));
    const auto find = [&](const std::string& name, u32 line) -> i64 {
        i64 found = -1;
        for (u32 v = 0; v < paths.size(); ++v) {
            if (paths[v] == name) return v;
            if (!paths[v].ends_with("." + name)) continue;
            if (found >= 0 && w.vars[static_cast<size_t>(found)].lane != w.vars[v].lane)
                return bad(line, "several signals are called " + name + ": " + paths[static_cast<size_t>(found)] + ", " + paths[v] + "; write more of its path"), -1;
            if (found < 0) found = v;
        }
        if (found < 0) bad(line, "the dump has no signal " + name);
        return found;
    };
    std::map<std::string, u32> names;
    for (const SpecRule& r : s.rules) {
        if (!r.text.parts.empty()) bad(r.line, "a waveform dump has no texts to look for: say `when`, with its signals");
        for (const FilterTest& t : r.when.tests())
            if (!t.name.empty()) names.try_emplace(t.name, r.line);
            else bad(r.line, "`when` is of signals here: req=1 ack=1");
        names_in(r.does.text, r.does.line, &names);
        for (const SpecSaid& t : r.then) names_in(t.text, t.line, &names);
    }
    std::vector<Signal> signals;
    for (const auto& [name, line] : names)
        if (const i64 v = find(std::string(side_of(name).second), line); v >= 0) {
            const WaveVar& var = w.vars[static_cast<size_t>(v)];
            Signal g;
            g.name = name, g.side = side_of(name).first, g.lane = &w.lanes[var.lane];
            if (var.names) g.names = &w.names[var.names - 1];
            g.is_signed = var.kind == VarKind::kInteger || var.kind == VarKind::kInt || var.kind == VarKind::kShortInt || var.kind == VarKind::kLongInt || var.radix == DumpRadix::kSigned ||
                          std::ranges::any_of(s.is_signed, [&](const std::string& n) { return n == side_of(name).second || paths[static_cast<size_t>(v)] == n || paths[static_cast<size_t>(v)].ends_with("." + n); });
            signals.push_back(std::move(g));
        }
    const i64 clock = s.clock.text.empty() ? -1 : find(s.clock.text, s.clock.line);
    if (clock >= 0 && (w.lanes[w.vars[static_cast<size_t>(clock)].lane].kind() != LaneKind::kBits || w.vars[static_cast<size_t>(clock)].width != 1)) bad(s.clock.line, s.clock.text + " is no clock: it is not one bit");
    if (!good) return false;

    // The moments looked at: the clock's edges (what is there just before
    // one, as a register takes it; what came of that is there just before the
    // next), a capture's samples, else each change of the signals the rules
    // name (what is there after it).
    std::vector<u64> at;
    if (clock >= 0) {
        const Lane& c = w.lanes[w.vars[static_cast<size_t>(clock)].lane];
        const Bit from = s.falling ? Bit::k1 : Bit::k0, to = s.falling ? Bit::k0 : Bit::k1;
        for (u64 i = 1; i < c.size(); ++i)
            if (c.bit(i, 0) == to && c.bit(i - 1, 0) == from) at.push_back(c.time(i));
        out->what = "clock edges";
        if (at.empty()) return bad(s.clock.line, s.clock.text + " has no such edge in the dump"), false;
    } else if (w.samples) {
        for (u64 t = w.start; t <= w.end; ++t) at.push_back(t);
        out->what = "samples";
    } else {
        for (const Signal& g : signals)
            for (u64 i = 0; i < g.lane->size(); ++i) at.push_back(g.lane->time(i));
        std::ranges::sort(at);
        at.erase(std::unique(at.begin(), at.end()), at.end());
        out->what = "changes";
    }
    out->looked = at.size();
    const double unit_ns = static_cast<double>(w.unit_mult) * std::pow(10.0, w.unit_exp + 9);
    std::vector<u8> held(s.rules.size(), 0);  // (with no clock, a rule is of the moment it comes true)
    for (size_t n = 0; n < at.size(); ++n) {
        const u64 t = at[n];
        LogEntry e, after;
        // What a signal is on one side of the moment.
        const auto side = [&](const Signal& g, bool past) {
            if (clock < 0) return g.field(t, past || !g.side);
            return past ? n + 1 < at.size() ? g.field(at[n + 1], false) : g.field(w.end, true) : g.field(t, false);
        };
        for (const Signal& g : signals) {
            e.fields.push_back(side(g, g.side > 0));
            if (clock >= 0) after.fields.push_back(side(g, g.side >= 0));
        }
        // At one edge several things may happen: each rule that is so is a step, in the file's order.
        for (size_t k = 0; k < s.rules.size(); ++k) {
            const SpecRule& r = s.rules[k];
            const bool is = takes(r, &e);
            const bool was = std::exchange(held[k], static_cast<u8>(is));
            if (!is || (was && clock < 0 && !w.samples)) continue;
            if (out->events.size() >= kMostEvents) return out->more = true;
            e.message.clear();
            std::vector<std::string_view> said;
            for (const FilterTest& test : r.when.tests())
                if (const LogField* f = log_field(e, test.name); f && !std::ranges::contains(said, test.name)) {
                    e.message += (e.message.empty() ? "" : " ") + test.name + "=" + f->value;
                    said.push_back(test.name);
                }
            e.time = w.time_text(t);
            e.clock = w.samples ? kLogNoClock : kLogSince, e.at = w.samples ? 0 : static_cast<i64>(std::llround(static_cast<double>(t) * unit_ns));
            // (A rule with no step says what is seen at the edge, not after it.)
            SpecEvent v = writer.event(r, e, clock >= 0 && (r.start || !r.does.text.empty()) ? &after : nullptr);
            v.is.kind = SpecRecord::kTime, v.is.at = t;
            out->events.push_back(std::move(v));
            e.message.clear();
        }
    }
    return true;
}

std::vector<std::vector<SpecEvent>> spec_runs(const SpecSteps& s, std::vector<SpecEvent> events) {
    std::vector<std::vector<SpecEvent>> out;
    if (std::ranges::none_of(s.rules, &SpecRule::start)) {
        if (!events.empty()) out.push_back(std::move(events));
        return out;
    }
    for (SpecEvent& e : events) {
        if (e.start) out.emplace_back();
        if (!out.empty()) out.back().push_back(std::move(e));
    }
    return out;
}

// ---- parts

SpecPath spec_path(const SpecSteps& s, const SpecRecorded& r, const std::vector<SpecEvent>& run) {
    SpecPath p;
    p.hidden = s.hidden, p.init = s.init.text, p.scope = s.scope, p.atoms = r.atoms;
    for (u32 i = 0; i < run.size(); ++i) {
        const SpecEvent& e = run[i];
        if (!e.fault.empty()) break;  // (nothing after it can be asked about)
        const bool step = !e.is.does.empty();
        if (step) p.parts.push_back({SpecPathPart::kStep, i, e.does_code, e.is.does, e.rule});
        for (size_t k = 0; k < e.then.size(); ++k) p.parts.push_back({step || e.start ? SpecPathPart::kAfter : SpecPathPart::kSeen, i, e.then_code[k], e.then[k], e.rule});
    }
    return p;
}

}  // namespace blit
