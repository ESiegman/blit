// TLA+ (spec.hpp): TLC, which goes through every state, and Apalache, which
// looks at every run of a few steps with a solver. Both take what is to be
// checked from the module's .cfg. TLC is asked for its marked messages
// (-tool): each between lines that give its number.
#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "spec.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// ---- values

struct TlaReader {
    std::string_view s;
    size_t i = 0;
    bool ok = true;

    void blank() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    bool take(std::string_view what) {
        blank();
        if (!s.substr(i).starts_with(what)) return false;
        i += what.size();
        return true;
    }
    // A list's values up to what closes it.
    SpecValue list(u8 kind, std::string_view close) {
        SpecValue v{kind, {}, {}};
        if (take(close)) return v;
        while (ok) {
            v.parts.push_back({"", value()});
            if (take(close)) return v;
            if (!take(",")) ok = false;
        }
        return v;
    }
    SpecValue value() {
        blank();
        if (i >= s.size()) return ok = false, SpecValue{};
        if (take("<<")) return list(SpecValue::kList, ">>");
        if (take("{")) return list(SpecValue::kSet, "}");
        if (take("[")) {  // [a |-> 1, b |-> 2]: a record, or a function of strings (TLC prints both so)
            SpecValue v{SpecValue::kMap, {}, {}};
            if (take("]")) return v;
            while (ok) {
                blank();
                const size_t from = i;
                while (i < s.size() && !s.substr(i).starts_with("|->") && s[i] != '\n') ++i;
                const std::string name(str_trim(s.substr(from, i - from)));
                if (!take("|->")) return ok = false, v;
                v.parts.push_back({name, value()});
                if (take("]")) return v;
                if (!take(",")) ok = false;
            }
            return v;
        }
        if (take("(")) {  // (1 :> "a" @@ 2 :> "b"): any other function
            SpecValue v{SpecValue::kMap, {}, {}};
            while (ok) {
                const SpecValue key = value();
                if (!take(":>")) return ok = false, v;
                v.parts.push_back({spec_text(key), value()});
                if (take(")")) return v;
                if (!take("@@")) ok = false;
            }
            return v;
        }
        if (s[i] == '"') {
            std::string in;
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) ++i;
                in += s[i];
            }
            if (i++ >= s.size()) ok = false;
            return {SpecValue::kPlain, spec_string(in), {}};
        }
        const size_t from = i;
        while (i < s.size() && (word_char(s[i]) || (s[i] == '-' && i == from) || (s[i] == '.' && i > from))) ++i;  // (1..3 too)
        if (i == from) ok = false;
        std::string word(s.substr(from, i - from));
        return {SpecValue::kPlain, word == "TRUE" ? "true" : word == "FALSE" ? "false" : word, {}};
    }
};

// A state as TLC prints it: "/\ x = 1", each variable's from the line's
// start (one variable alone has no /\).
std::vector<SpecPart> state_vars(std::string_view text) {
    std::vector<SpecPart> out;
    std::string at;
    const auto put = [&] {
        const size_t eq = at.find(" = ");
        if (eq != std::string::npos) out.push_back({std::string(str_trim(std::string_view(at).substr(0, eq))), tla_value(std::string_view(at).substr(eq + 3))});
        at.clear();
    };
    for (const std::string_view line : str_split(text, '\n')) {
        if (line.starts_with("/\\ ")) put(), at = line.substr(3);
        else if (!str_trim(line).empty()) at += (at.empty() ? "" : "\n") + std::string(line);
    }
    put();
    return out;
}

u32 number_after(std::string_view s, std::string_view what, size_t from = 0) {
    const size_t at = s.find(what, from);
    if (at == std::string_view::npos) return 0;
    u32 n = 0;
    for (size_t i = at + what.size(); i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])); ++i) n = n * 10 + static_cast<u32>(s[i] - '0');
    return n;
}

// "line 16, col 3 to line 19, col 22 of module Bank": a place. A module's
// file is beside the one that is checked.
SpecPlace place_in(std::string_view s, const std::string& file) {
    SpecPlace p{{}, number_after(s, "line "), number_after(s, "col ")};
    if (!p.col) p.col = number_after(s, "column ");
    const size_t at = s.find("of module ");
    if (at == std::string_view::npos) return p;
    std::string_view name = s.substr(at + 10);
    size_t e = 0;
    while (e < name.size() && word_char(name[e])) ++e;
    name = name.substr(0, e);
    std::string_view stem = path_base(file);
    if (name != stem.substr(0, stem.rfind('.'))) p.file = std::string(path_dir(file)) + "/" + std::string(name) + ".tla";
    return p;
}

// SANY's errors, wherever they stand in what was printed.
std::vector<BuildProblem> faults(const SpecAsk& ask, std::string_view out) {
    std::vector<BuildProblem> found;
    const std::vector<std::string_view> lines = str_split(out, '\n');
    const auto add = [&](std::string_view where, std::string message, u8 severity) {
        const SpecPlace p = place_in(where, ask.file);
        BuildProblem b;
        b.path = p.file.empty() ? ask.file : p.file, b.line = std::max(1u, p.line), b.col = p.col, b.severity = severity, b.message = std::move(message);
        if (std::ranges::none_of(found, [&](const BuildProblem& f) { return f.path == b.path && f.line == b.line && f.message == b.message; })) found.push_back(std::move(b));
    };
    bool warnings = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = str_trim(lines[i]);
        if (l.starts_with("*** Errors:")) warnings = false;
        else if (l.starts_with("*** Warnings:")) warnings = true;
        else if (l.starts_with("***Parse Error***") || l.starts_with("Lexical error")) {
            // What it says, up to a blank line; the place is somewhere in it.
            std::string said(l.starts_with("Lexical") ? l : std::string_view());
            while (++i < lines.size() && !str_trim(lines[i]).empty() && !lines[i].starts_with("Residual")) said += (said.empty() ? "" : " ") + std::string(str_trim(lines[i]));
            std::string where = said;
            // ("Was expecting "X" / Encountered "Y" at line 5, column 3".)
            if (const size_t at = said.find(" at line "); at != std::string::npos) where = said.substr(at);
            add(where, said, 1);
        } else if (l.starts_with("line ") && l.find(" of module ") != std::string_view::npos && l.find(" to line ") != std::string_view::npos) {
            // A place by itself, then what is wrong there.
            const std::string_view after = l.substr(l.find(" of module ") + 11);
            if (after.find(' ') != std::string_view::npos) continue;
            size_t k = i + 1;
            while (k < lines.size() && str_trim(lines[k]).empty()) ++k;
            std::string said;
            for (; k < lines.size() && !str_trim(lines[k]).empty() && !lines[k].starts_with("@!@!@"); ++k) said += (said.empty() ? "" : " ") + std::string(str_trim(lines[k]));
            // (Apalache's log: its level and the time after the last word.)
            if (const size_t t = said.rfind(" E@"); t != std::string::npos) said.resize(t);
            if (!said.empty()) add(l, said, warnings ? 2 : 1);
            i = k;
        } else if (found.empty() && l.starts_with("Could not parse module ") && l.find(" from file ") != std::string_view::npos) {
            // (All that Apalache says of an error that SANY finds.)
            const std::string_view path = l.substr(l.find(" from file ") + 11);
            BuildProblem b;
            b.path = str_trim(path.substr(0, path.rfind(" E@"))), b.line = 1, b.message = "This does not parse: Apalache does not say where, and TLC does";
            found.push_back(std::move(b));
        } else if (l.starts_with("[") && l.find(".tla:") != std::string_view::npos && l.find("]: ") != std::string_view::npos) {
            // Apalache's types: "[Ap.tla:16:9-16:22]: An operator ... E@13:34:13.476"
            const std::string_view at = l.substr(1, l.find("]: ") - 1);
            const size_t c = at.find(".tla:") + 5;
            std::string said(l.substr(l.find("]: ") + 3));
            if (const size_t t = said.rfind(" E@"); t != std::string::npos) said.resize(t);
            if (said.starts_with("Error when computing")) continue;  // (the same again, of what it is in)
            const u32 line = number_after(at, "", c), col = number_after(at, ":", c);
            BuildProblem b;
            b.path = std::string(path_dir(ask.file)) + "/" + std::string(at.substr(0, c - 1)), b.line = std::max(1u, line), b.col = col, b.message = str_trim(said);
            found.push_back(std::move(b));
        }
    }
    return found;
}

// What the configuration says to check, each where the module defines it.
std::vector<SpecProperty> asked_for(const SpecAsk& ask) {
    std::vector<SpecProperty> out;
    for (const SpecDefined& d : tlc_config_read(ask.config_text)) {
        SpecProperty p;
        p.name = d.name, p.kind = d.kind;
        p.at.line = spec_defined_at(ask.text, {}, d.name);
        if (!p.at.line) p.at = {ask.config, d.line, 1};
        out.push_back(std::move(p));
    }
    return out;
}

// ---- TLC

// Its messages, each with its number (one inside another: after it).
struct TlcMessage {
    int code = 0;
    std::string text;
};
std::vector<TlcMessage> messages(std::string_view said) {
    std::vector<TlcMessage> out;
    std::vector<size_t> open;
    for (const std::string_view line : str_split(said, '\n')) {
        if (line.starts_with("@!@!@STARTMSG ")) {
            open.push_back(out.size());
            out.push_back({static_cast<int>(number_after(line, "STARTMSG ")), {}});
        } else if (line.starts_with("@!@!@ENDMSG ")) {
            if (!open.empty()) open.pop_back();
        } else if (!open.empty()) {
            out[open.back()].text.append(line).push_back('\n');
        }
    }
    return out;
}

std::string config_option(const SpecAsk& ask) { return ask.config.empty() ? std::string() : " -config " + sh_word(ask.config); }

std::string tlc_look(const SpecAsk& ask) { return spec_script(ask, spec_part("said", ask.read + " " + sh_word(std::string(path_base(ask.file))) + " 2>&1")); }

std::string tlc_check(const SpecAsk& ask) {
    const std::string cmd = ask.run + " -tool -metadir \"$d\"/states -workers auto" + (ask.way == "simulate" ? " -depth 100 -simulate num=10000" : "") + config_option(ask) + " " +
                            sh_word(std::string(path_base(ask.file)));
    return spec_script(ask, spec_part("said", cmd + " 2>&1"));
}

// "2: <Look("ann") line 16, col 3 to line 19, col 22 of module Bank>", then its variables.
void add_state(SpecTrace* t, const std::string& text, const std::string& file) {
    const size_t e = text.find('\n');
    const std::string_view head = std::string_view(text).substr(0, e);
    SpecState s;
    if (const size_t open = head.find('<'); open != std::string_view::npos) {
        const std::string_view in = head.substr(open + 1, head.rfind('>') - open - 1);
        const size_t line = in.find(" line ");
        if (!in.starts_with("Initial predicate") && line != std::string_view::npos) {
            for (const char c : in.substr(0, line))
                if (c != '"') s.action += c;
            s.at = place_in(in.substr(line), file);
        }
    }
    s.vars = state_vars(e == std::string::npos ? std::string_view() : std::string_view(text).substr(e + 1));
    t->states.push_back(std::move(s));
}

std::string first_line(const std::string& text) { return std::string(str_trim(std::string_view(text).substr(0, text.find('\n')))); }

bool tlc_report(const SpecAsk& ask, std::string_view out, SpecReport* r, std::string* why) {
    const std::string said = spec_parts(out)["said"];
    for (const std::string_view line : str_split(said, '\n'))
        if (!line.starts_with("@!@!@")) r->output.append(line).push_back('\n');
    r->checker = kSpecTlc.name;
    r->properties = asked_for(ask);
    SpecTrace trace;
    int broken = -1;
    bool finished = false;
    std::string fault;
    const auto named = [&](const std::string& name, u8 kind) {
        auto p = std::ranges::find(r->properties, name, &SpecProperty::name);
        if (p == r->properties.end()) {
            SpecProperty more;
            more.name = name, more.kind = kind, more.at.line = spec_defined_at(ask.text, {}, name);
            r->properties.push_back(std::move(more));
            p = std::prev(r->properties.end());
        }
        p->verdict = SpecProperty::kBroken;
        broken = static_cast<int>(p - r->properties.begin());
    };
    const auto between = [](const std::string& s, std::string_view a, std::string_view b) {
        const size_t from = s.find(a), to = from == std::string::npos ? from : s.find(b, from + a.size());
        return to == std::string::npos ? std::string() : std::string(str_trim(std::string_view(s).substr(from + a.size(), to - from - a.size())));
    };
    for (const TlcMessage& m : messages(said)) {
        switch (m.code) {
            case 2107:  // an invariant the first state breaks: the state is in the message
                if (broken >= 0) break;
                named(between(m.text, "Invariant ", " is violated"), SpecProperty::kInvariant);
                add_state(&trace, m.text, ask.file);
                break;
            case 2110:
                if (broken < 0) named(between(m.text, "Invariant ", " is violated"), SpecProperty::kInvariant);
                break;
            case 2112:
            case 2113:  // a step a property does not allow
                if (broken < 0) named(between(m.text, "Action property ", " is violated"), SpecProperty::kTemporal);
                break;
            case 2114:
                if (broken < 0) named("Deadlock", SpecProperty::kDeadlock);
                break;
            case 2116: {
                if (broken >= 0) break;
                std::string name = between(m.text, "Temporal property ", " was violated");
                if (name.empty()) {  // (older ones: which of them it was is not said)
                    std::vector<std::string> temporal;
                    for (const SpecProperty& p : r->properties)
                        if (p.kind == SpecProperty::kTemporal) temporal.push_back(p.name);
                    name = temporal.size() == 1 ? temporal[0] : "one of the temporal properties";
                }
                named(name, SpecProperty::kTemporal);
                break;
            }
            case 2132:  // an Assert(...) of the specification's
                if (broken < 0) named("Assert", SpecProperty::kAssertion), r->properties[static_cast<size_t>(broken)].said = str_trim(std::string_view(m.text).substr(m.text.find('\n') == std::string::npos ? 0 : m.text.find('\n')));
                break;
            case 2217: add_state(&trace, m.text, ask.file); break;
            case 2218: trace.stays = true; break;
            case 2122:  // "Back to state 2: <Next line ...>"
                trace.back = static_cast<int>(number_after(m.text, "ack to state ")) - 1;
                break;
            case 2193: finished = true; break;
            case 2199: r->counted = m.text; break;
            default: break;
        }
        // (Its errors that are no property's: evaluating the specification failed.)
        if (fault.empty() && (m.code == 1000 || m.code == 2103 || m.code == 2147 || m.code == 2111 || m.code == 2109 || m.code == 2104)) fault = str_trim(m.text);
        if (fault.empty() && broken < 0 && m.code >= 2221 && m.code <= 2249) fault = str_trim(m.text);  // (its configuration's)
    }
    // "13 states generated, 12 distinct states found, 3 states left on queue."
    if (const std::string n = r->counted; !n.empty()) {
        const std::vector<std::string_view> f = str_split(n, ',');
        const auto first = [](std::string_view s) { return std::string(str_trim(s.substr(0, str_trim_left(s).find(' ') + (s.size() - str_trim_left(s).size())))); };
        r->counted = f.size() > 1 && f[1].find("distinct") != std::string_view::npos ? first(f[1]) + " distinct states" : "";
    }
    if (broken < 0 && !finished && ask.way != "simulate") {
        r->faults = faults(ask, said);
        if (!r->faults.empty()) return false;
        if (fault.empty())
            for (const std::string_view line : str_split(r->output, '\n'))
                if (fault.empty() && (line.starts_with("Error") || line.find("rror:") != std::string_view::npos)) fault = str_trim(line);
        if (trace.states.empty()) {
            *why = fault.empty() ? (str_trim(r->output).empty() ? "it said nothing" : first_line(std::string(str_trim(r->output)))) : fault.substr(0, 400);
            return false;
        }
        // An error on the way: the run that leads there is worth as much.
        named("The specification cannot be evaluated", SpecProperty::kFault);
        r->properties.back().said = fault;
    }
    if (broken < 0 && ask.way == "simulate" && said.find("Finished in") == std::string::npos && said.find("states checked") == std::string::npos) {
        r->faults = faults(ask, said);
        if (r->faults.empty()) *why = fault.empty() ? "it ended early" : fault;
        return false;
    }
    if (broken >= 0 && !trace.states.empty()) {
        if (trace.back >= static_cast<int>(trace.states.size())) trace.back = -1;
        r->properties[static_cast<size_t>(broken)].trace = 0;
        r->traces.push_back(std::move(trace));
    }
    if (broken < 0)
        for (SpecProperty& p : r->properties) p.verdict = SpecProperty::kHolds, p.said = ask.way == "simulate" ? "in all the random runs tried: that is no proof" : "";
    if (r->properties.empty()) r->properties.push_back({.name = "Deadlock", .kind = SpecProperty::kDeadlock, .verdict = SpecProperty::kHolds, .said = "nothing else is asked for: name an INVARIANT or a PROPERTY in the .cfg", .at = {}});
    return true;
}

// "Progress(5) at 2026-12-24 13:28:49: 13 states generated (1,560 s/min), 12 distinct states found ..."
std::string tlc_doing(std::string_view line) {
    if (!line.starts_with("Progress(")) return {};
    const size_t at = line.find(" states generated"), from = line.find(": ");
    if (at == std::string_view::npos || from == std::string_view::npos || from > at) return {};
    return std::string(str_trim(line.substr(from + 2, at - from - 2))) + " states so far";
}

// ---- Apalache

std::string apalache_look(const SpecAsk& ask) {
    return spec_script(ask, spec_part("said", ask.read + " typecheck --out-dir=\"$d\"/out " + sh_word(std::string(path_base(ask.file))) + " 2>&1"));
}

std::string apalache_check(const SpecAsk& ask) {
    std::string cmd = ask.run + " check --length=10 --out-dir=\"$d\"/out --run-dir=\"$d\"/run";
    if (!ask.config.empty()) cmd += " --config=" + sh_word(ask.config);
    return spec_script(ask, spec_part("said", cmd + " " + sh_word(std::string(path_base(ask.file))) + " 2>&1") +
                                "[ -f \"$d\"/run/violation1.itf.json ] && {\n" + spec_part("trace", "cat \"$d\"/run/violation1.itf.json") + "}\n");
}

bool apalache_report(const SpecAsk& ask, std::string_view out, SpecReport* r, std::string* why) {
    std::map<std::string, std::string> parts = spec_parts(out);
    const std::string said = spec_plain(parts["said"]);
    r->output = said, r->checker = kSpecApalache.name;
    r->properties = asked_for(ask);
    const bool held = said.find("The outcome is: NoError") != std::string::npos, deadlock = said.find("The outcome is: Deadlock") != std::string::npos;
    if (!held && !deadlock && said.find("The outcome is: Error") == std::string::npos) {
        r->faults = faults(ask, said);
        for (std::string_view line : str_split(said, '\n'))
            if (const size_t e = line.rfind(" E@"); r->faults.empty() && why->empty() && e != std::string_view::npos) *why = str_trim(line.substr(0, e));
        if (r->faults.empty() && why->empty()) *why = "it ended early";
        return false;
    }
    // Which conditions each invariant was made into, by their number: "VCGen produced 2 verification condition(s)".
    std::vector<std::string> of;
    std::string making, broken;
    for (const std::string_view line : str_split(said, '\n')) {
        if (const size_t at = line.find("from the invariant "); at != std::string_view::npos) {
            making = str_trim(line.substr(at + 19));
            making = making.substr(0, making.find(' '));
        } else if (const size_t n = line.find("VCGen produced "); n != std::string_view::npos) {
            of.insert(of.end(), number_after(line, "VCGen produced "), making);
        } else if (const size_t v = line.find("state invariant "); v != std::string_view::npos && line.find(" violated") != std::string_view::npos && broken.empty()) {
            const size_t k = number_after(line, "state invariant ");
            broken = k < of.size() ? of[k] : "one of the invariants";
        }
    }
    if (deadlock) broken = "Deadlock";
    if (!held && broken.empty()) broken = "one of the properties";
    SpecTrace trace;
    const bool traced = spec_itf(str_trim(parts["trace"]), &trace);
    if (!held && std::ranges::find(r->properties, broken, &SpecProperty::name) == r->properties.end()) {
        SpecProperty p;
        p.name = broken, p.kind = deadlock ? SpecProperty::kDeadlock : SpecProperty::kInvariant, p.at.line = spec_defined_at(ask.text, {}, broken);
        r->properties.push_back(std::move(p));
    }
    for (SpecProperty& p : r->properties)
        if (held) p.verdict = SpecProperty::kHolds, p.said = "in every run of up to 10 steps";
        else if (p.name == broken) p.verdict = SpecProperty::kBroken, p.trace = traced ? 0 : -1;
    if (traced && !held) r->traces.push_back(std::move(trace));
    return !r->properties.empty();
}

// "State 3: Checking 2 state invariants"
std::string apalache_doing(std::string_view line) {
    if (!line.starts_with("State ") || line.find(": Checking ") == std::string_view::npos) return {};
    return "step " + std::string(line.substr(6, line.find(':') - 6));
}

// A module's or a configuration's text without its comments, its lines kept.
std::string without_comments(std::string_view t) {
    std::string out;
    int deep = 0;
    bool quoted = false;
    for (size_t i = 0; i < t.size(); ++i) {
        const std::string_view two = t.substr(i, 2);
        if (!quoted && two == "(*") ++deep, ++i, out += "  ";
        else if (deep && two == "*)") --deep, ++i, out += "  ";
        else if (deep) out += t[i] == '\n' ? '\n' : ' ';
        else if (!quoted && two == "\\*") {
            while (i < t.size() && t[i] != '\n') ++i;
            out += '\n';
        } else {
            if (t[i] == '"' || t[i] == '\n') quoted = t[i] == '"' && !quoted;
            out += t[i];
        }
    }
    return out;
}

}  // namespace

SpecValue tla_value(std::string_view text) {
    TlaReader r{str_trim(text)};
    SpecValue v = r.value();
    r.blank();
    if (r.ok && r.i >= r.s.size()) return v;
    std::string flat;  // (as it is, on one line)
    for (const char c : r.s)
        if (!std::isspace(static_cast<unsigned char>(c))) flat += c;
        else if (!flat.empty() && flat.back() != ' ') flat += ' ';
    return {SpecValue::kPlain, flat, {}};
}

std::vector<SpecDefined> tlc_config_read(std::string_view config) {
    static constexpr std::string_view kWords[] = {"SPECIFICATION", "INIT", "NEXT", "CONSTANT", "CONSTANTS", "CONSTRAINT", "CONSTRAINTS", "ACTION_CONSTRAINT", "ACTION_CONSTRAINTS",
                                                  "INVARIANT", "INVARIANTS", "PROPERTY", "PROPERTIES", "SYMMETRY", "VIEW", "ALIAS", "POSTCONDITION", "CHECK_DEADLOCK", "TYPE", "TYPE_CONSTRAINT"};
    std::vector<SpecDefined> out;
    const std::string bare = without_comments(config);
    std::string_view in;
    u32 no = 0;
    for (const std::string_view line : str_split(bare, '\n')) {
        ++no;
        for (size_t i = 0; i < line.size(); ++i) {
            if (!word_char(line[i])) continue;
            size_t e = i;
            while (e < line.size() && word_char(line[e])) ++e;
            const std::string_view w = line.substr(i, e - i);
            i = e;
            if (const auto k = std::ranges::find(kWords, w); k != std::end(kWords)) in = *k;
            else if (in.starts_with("INVARIANT")) out.push_back({std::string(w), SpecProperty::kInvariant, no, true});
            else if (in.starts_with("PROPERT")) out.push_back({std::string(w), SpecProperty::kTemporal, no, true});
        }
    }
    return out;
}

std::string tlc_config_first(std::string_view module) {
    const std::string bare = without_comments(module);
    std::vector<std::string> constants, defined;
    bool in = false;
    for (std::string_view line : str_split(bare, '\n')) {
        const bool starts = !line.empty() && !std::isspace(static_cast<unsigned char>(line[0]));
        std::string_view l = str_trim(line);
        if (starts) {
            in = false;
            for (const std::string_view w : {"CONSTANTS", "CONSTANT"})
                if (l.starts_with(w) && (l.size() == w.size() || !word_char(l[w.size()]))) {
                    in = true, l = str_trim(l.substr(w.size()));
                    break;
                }
        }
        if (in)
            for (const std::string_view c : str_split(l, ','))
                if (const std::string_view n = str_trim(c); !n.empty() && std::ranges::all_of(n, word_char)) constants.emplace_back(n);
        if (const size_t eq = l.find("=="); starts && !in && eq != std::string_view::npos)
            if (const std::string_view n = str_trim(l.substr(0, eq)); !n.empty() && std::ranges::all_of(n, word_char)) defined.emplace_back(n);
    }
    const auto has = [&](std::string_view n) { return std::ranges::find(defined, n) != defined.end(); };
    std::string out;
    if (has("Spec")) out = "SPECIFICATION Spec\n";
    else if (has("Init") && has("Next")) out = "INIT Init\nNEXT Next\n";
    else return {};
    for (const std::string& c : constants) out += "\\* Give it a value: a number, a set {a, b}, or a name of its own.\nCONSTANT " + c + " = " + c + "\n";
    std::string invariants;
    for (const std::string& d : defined)
        if (const std::string l = str_lower(d); d == "TypeOK" || l.ends_with("inv") || l.ends_with("invariant") || l.starts_with("safe")) invariants += "INVARIANT " + d + "\n";
    return out + (invariants.empty() ? "\\* What must be true in every state, by its name in the module:\n\\* INVARIANT TypeOK\n" : invariants);
}

const SpecChecker kSpecTlc = {
    .id = "tlc",
    .name = "TLC",
    .language = "tlaplus",
    .home = "https://github.com/tlaplus/tlaplus/releases (tla2tools.jar), run by Java",
    .commands = {"tlc", "tlc2"},
    .readers = {"tlasany", "sany", "tla2sany"},
    .jar = "tla2tools*.jar",
    .jar_run = "-XX:+UseParallelGC -cp JAR tlc2.TLC",
    .jar_read = "-cp JAR tla2sany.SANY",
    .ways = {{"check", "every state", "all the states there are, of the sizes the .cfg gives"}, {"simulate", "random runs", "for a design with too many states to go through"}},
    .look = tlc_look,
    .check = tlc_check,
    .faults = faults,
    .report = tlc_report,
    .doing = tlc_doing,
};

const SpecChecker kSpecApalache = {
    .id = "apalache",
    .name = "Apalache",
    .language = "tlaplus",
    .home = "https://apalache-mc.org",
    .commands = {"apalache-mc", "apalache"},
    .readers = {},
    .jar = "",
    .jar_run = "",
    .jar_read = "",
    .ways = {{"check", "every run of up to 10 steps", "with a solver, whatever the numbers' sizes; the variables need types"}},
    .look = apalache_look,
    .check = apalache_check,
    .faults = faults,
    .report = apalache_report,
    .doing = apalache_doing,
};

}  // namespace blit
