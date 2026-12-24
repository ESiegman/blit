#include "propcase.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <utility>

#include "strutil.hpp"

namespace blit {

constexpr std::string_view kReplayPytest = R"PY("""blit's: a failing case of a property-based test said so that it can be replayed, and one replayed."""
import os
import sys

import pytest

_case = os.environ.get("BLIT_REPLAY", "").split(" ")


def _marked(item):
    """What Hypothesis reads its settings and the case to replay from."""
    fn = getattr(item, "function", None)
    machine = getattr(fn, "_hypothesis_state_machine_class", None)
    if machine is not None:
        return machine, getattr(item, "cls", None), "settings"
    fn = getattr(fn, "__func__", fn)
    if getattr(fn, "is_hypothesis_test", False):
        return fn, fn, "_hypothesis_internal_use_settings"
    return None, None, ""


def pytest_collection_modifyitems(items):
    hypothesis = sys.modules.get("hypothesis")
    if hypothesis is None:
        return
    for item in items:
        try:
            of, holder, name = _marked(item)
            if of is None:
                continue
            if len(_case) == 2:
                hypothesis.reproduce_failure(_case[0], _case[1].encode())(of)
            # (print_blob: each failure ends with the case, in full: "@reproduce_failure(...)".)
            now = getattr(holder, name, None)
            if now is not None and not now.print_blob:
                setattr(holder, name, hypothesis.settings(now, print_blob=True))
        except Exception:
            pass


@pytest.hookimpl(hookwrapper=True)
def pytest_runtest_makereport(item, call):
    outcome = yield
    if len(_case) != 2 or call.when != "call" or call.excinfo is None:
        return
    # (The case itself went well, or is no longer one the test can be given: neither is a failure of the test's.)
    said = str(call.excinfo.value)
    if call.excinfo.type.__name__ != "DidNotReproduce" and "different version of Hypothesis" not in said:
        return
    report = outcome.get_result()
    if "completed successfully" in said:
        report.outcome, report.longrepr = "passed", None
    else:
        report.outcome = "skipped"
        report.longrepr = (str(item.path), item.location[1] or 0, "blit: this case cannot be replayed: " + said.split("\n")[0])
)PY";

namespace {

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool digit(char c) { return c >= '0' && c <= '9'; }

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        out.push_back(l);
        at = nl + 1;
    }
    return out;
}

// ---------------------------------------------------------------- Python's text, as far as is needed here

// Past the string that starts at s[i], a quote.
size_t string_end(std::string_view s, size_t i) {
    const char q = s[i];
    const bool three = i + 2 < s.size() && s[i + 1] == q && s[i + 2] == q;
    for (size_t k = i + (three ? 3 : 1); k < s.size(); ++k) {
        if (s[k] == '\\') ++k;
        else if (!three && s[k] == '\n') return k;
        else if (s[k] == q && !three) return k + 1;
        else if (s[k] == q && k + 2 < s.size() && s[k + 1] == q && s[k + 2] == q) return k + 3;
    }
    return s.size();
}

// The next byte at or after i that is in no string and no comment (a
// comment's end is its line's).
size_t code_from(std::string_view s, size_t i) {
    while (i < s.size() && (s[i] == '"' || s[i] == '\'' || s[i] == '#')) i = s[i] == '#' ? std::min(s.find('\n', i), s.size()) : string_end(s, i);
    return i;
}

bool opens(char c) { return c == '(' || c == '[' || c == '{'; }
bool closes(char c) { return c == ')' || c == ']' || c == '}'; }

// Past the bracket that closes the one at s[i]; npos: none does.
size_t bracket_end(std::string_view s, size_t i) {
    int deep = 0;
    for (size_t k = i; (k = code_from(s, k)) < s.size(); ++k) {
        if (opens(s[k])) ++deep;
        else if (closes(s[k]) && --deep == 0) return k + 1;
    }
    return std::string_view::npos;
}

// The parts of what is between two brackets, by its own commas.
std::vector<std::string_view> parts_of(std::string_view s) {
    std::vector<std::string_view> out;
    size_t from = 0;
    int deep = 0;
    auto put = [&](size_t to) {
        if (const std::string_view p = str_trim(s.substr(from, to - from)); !p.empty()) out.push_back(p);
        from = to + 1;
    };
    for (size_t k = 0; (k = code_from(s, k)) < s.size(); ++k) {
        if (opens(s[k])) ++deep;
        else if (closes(s[k])) --deep;
        else if (s[k] == ',' && deep == 0) put(k);
    }
    if (from < s.size()) put(s.size());
    return out;
}

// "name=value" ("": no name).
std::string_view keyword(std::string_view part, std::string_view* value) {
    size_t n = 0;
    while (n < part.size() && word(part[n])) ++n;
    size_t eq = n;
    while (eq < part.size() && part[eq] == ' ') ++eq;
    if (!n || eq >= part.size() || part[eq] != '=' || (eq + 1 < part.size() && part[eq + 1] == '=')) return {};
    *value = str_trim(part.substr(eq + 1));
    return part.substr(0, n);
}

// Lines put on one, without their comments and the comma before a bracket closes.
std::string on_a_line(std::string_view s) {
    std::string out;
    bool gap = false;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '#') {
            i = std::min(s.find('\n', i), s.size());
        } else if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
            gap = true, ++i;
        } else {
            if (closes(c) && out.ends_with(',')) out.pop_back(), gap = false;
            if (gap && !out.empty() && !opens(out.back()) && !closes(c)) out += ' ';
            gap = false;
            const size_t to = c == '"' || c == '\'' ? string_end(s, i) : i + 1;
            out += s.substr(i, to - i);
            i = to;
        }
    }
    return out;
}

struct Logical {  // a line of Python as it reads it: a bracket's lines are one
    size_t at = 0, to = 0;  // (from its first byte that is not a blank to before its line break)
    size_t start = 0;       // (the start of the line it begins on)
    u32 line = 0;
    std::string_view text;
};

std::vector<Logical> logical_lines(std::string_view s) {
    std::vector<Logical> out;
    u32 line = 0;
    size_t counted = 0;
    for (size_t start = 0; start < s.size();) {
        int deep = 0;
        size_t k = start;
        for (; (k = code_from(s, k)) < s.size(); ++k) {
            if (opens(s[k])) ++deep;
            else if (closes(s[k])) deep = std::max(0, deep - 1);
            else if (s[k] == '\n' && !deep && !(k && s[k - 1] == '\\')) break;
        }
        k = std::min(k, s.size());
        size_t at = start;
        while (at < k && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at;
        line += static_cast<u32>(std::count(s.begin() + static_cast<std::ptrdiff_t>(counted), s.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
        counted = at;
        if (at < k) {
            const size_t nl = s.rfind('\n', at);
            out.push_back({at, k, nl == std::string_view::npos || nl < start ? start : nl + 1, line, s.substr(at, k - at)});
        }
        start = k + 1;
    }
    return out;
}

// The words of a piece of code that name something of their own: not a
// member (".x"), not an argument's name ("x=").
struct Named {
    size_t at;
    std::string_view name;
};
std::vector<Named> names_in(std::string_view s) {
    std::vector<Named> out;
    for (size_t k = 0; (k = code_from(s, k)) < s.size();) {
        if (!word(s[k])) {
            ++k;
            continue;
        }
        size_t e = k;
        while (e < s.size() && word(s[e])) ++e;
        size_t after = e;
        while (after < s.size() && s[after] == ' ') ++after;
        const bool quote = e < s.size() && (s[e] == '\'' || s[e] == '"');  // (b'...', r"...")
        const bool argument = after < s.size() && s[after] == '=' && (after + 1 >= s.size() || s[after + 1] != '=');
        if (!digit(s[k]) && !quote && !argument && !(k && s[k - 1] == '.')) out.push_back({k, s.substr(k, e - k)});
        k = e;
    }
    return out;
}

bool has_word(std::string_view s, std::string_view w) {
    return std::ranges::any_of(names_in(s), [&](const Named& n) { return n.name == w; });
}

// Whether a file gives a name a meaning: imports it, defines it, sets it.
bool bound(const std::vector<Logical>& lines, std::string_view name) {
    for (const Logical& l : lines) {
        std::string_view t = l.text;
        if (t.starts_with("async ")) t.remove_prefix(6);
        if (t.starts_with("import ")) {
            // ("import a.b as c": c, else a.)
            for (const std::string_view p : parts_of(t.substr(7))) {
                const size_t as = p.find(" as ");
                if ((as == std::string_view::npos ? p.substr(0, p.find('.')) : str_trim(p.substr(as + 4))) == name) return true;
            }
        } else if (t.starts_with("from ")) {
            const size_t im = t.find(" import ");
            if (im == std::string_view::npos) continue;
            std::string_view what = str_trim(t.substr(im + 8));
            if (what.starts_with("*")) return true;  // (it may be)
            if (what.starts_with('(')) what = what.substr(1, std::min(bracket_end(what, 0), what.size()) - 2);
            for (const std::string_view p : parts_of(what)) {
                const size_t as = p.find(" as ");
                if (str_trim(as == std::string_view::npos ? p : p.substr(as + 4)) == name) return true;
            }
        } else if (t.starts_with("def ") || t.starts_with("class ")) {
            t.remove_prefix(t.starts_with("def ") ? 4 : 6);
            if (t.starts_with(name) && (t.size() == name.size() || !word(t[name.size()]))) return true;
        } else if (t.starts_with(name)) {
            t.remove_prefix(name.size());
            t = str_trim_left(t);
            if ((t.starts_with('=') && !t.starts_with("==")) || t.starts_with(':')) return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- Hypothesis

constexpr std::string_view kSaid[] = {"Falsifying example:", "Failing test case:", "Failing example:", "Falsifying explicit example:", "Failing explicit example:"};

std::vector<PropCase> hypothesis_read(std::string_view output) {
    std::vector<PropCase> out;
    const std::vector<std::string_view> lines = lines_of(output);
    std::string seed;
    for (const std::string_view before : {"--hypothesis-seed=", "@seed("})
        if (const size_t at = output.find(before); at != std::string_view::npos && seed.empty())
            for (size_t k = at + before.size(); k < output.size() && digit(output[k]); ++k) seed += output[k];
    for (size_t i = 0; i < lines.size(); ++i) {
        size_t at = std::string_view::npos;
        std::string_view mark;
        for (const std::string_view m : kSaid)
            if (at == std::string_view::npos) at = lines[i].find(m), mark = m;
        // (Before it, only what a report puts before each line: "E   ", "    | ".)
        const std::string_view prefix = lines[i].substr(0, at == std::string_view::npos ? 0 : at);
        if (at == std::string_view::npos || prefix.find_first_not_of(" E|+") != std::string_view::npos) continue;
        auto rest = [&](size_t k) -> std::optional<std::string_view> {
            if (k >= lines.size()) return {};
            if (lines[k].starts_with(prefix)) return lines[k].substr(prefix.size());
            if (str_trim_right(lines[k]) == str_trim_right(prefix)) return std::string_view();
            return {};
        };
        PropCase c;
        c.written = mark.find("explicit") != std::string_view::npos;
        for (size_t k = i; k-- > 0 && c.said.empty();) {
            const auto l = rest(k);
            if (!l) break;
            c.said = std::string(str_trim(*l));
        }
        std::string text(str_trim(lines[i].substr(at + mark.size())));
        const size_t open = text.find('(');
        size_t k = i + 1;
        if (open != std::string::npos && text.find_first_of("< ") > open) {
            for (; bracket_end(text, open) == std::string_view::npos; ++k) {
                const auto l = rest(k);
                if (!l) break;
                text += "\n" + std::string(*l);
            }
            const size_t end = bracket_end(text, open);
            if (end == std::string_view::npos) continue;  // (cut short)
            const std::string call = on_a_line(std::string_view(text).substr(0, end));
            c.shown = call;
            for (const std::string_view p : parts_of(std::string_view(call).substr(open + 1, call.size() - open - 2))) {
                std::string_view value;
                if (const std::string_view name = keyword(p, &value); !name.empty()) c.args.emplace_back(name, value);
            }
        } else {  // (a state machine's: the steps it took, a line each)
            c.drawn = true;
            for (; k < lines.size(); ++k) {
                const auto l = rest(k);
                if (!l || str_trim(*l).empty() || l->starts_with("You can reproduce") || l->starts_with("--")) break;
                c.shown += (c.shown.empty() ? "" : "; ") + std::string(str_trim(*l));
            }
            if (c.shown.empty()) continue;
        }
        for (; k < lines.size(); ++k) {  // (what else is said of it, up to the next one)
            const std::string_view l = lines[k];
            if (std::ranges::any_of(kSaid, [&](std::string_view m) { return l.find(m) != std::string_view::npos; })) break;
            if (const auto r = rest(k); r && r->starts_with("Draw ") && r->find(':') != std::string_view::npos) c.drawn = true;
            const size_t rf = l.find("@reproduce_failure(");
            if (rf == std::string_view::npos) continue;
            // ("@reproduce_failure('6.177.3', b'AEFk')": the version and the case.)
            const size_t close = bracket_end(l, rf + 18);
            if (close == std::string_view::npos) continue;
            const std::vector<std::string_view> two = parts_of(l.substr(rf + 19, close - rf - 20));
            if (two.size() != 2 || two[0].size() < 2 || two[1].size() < 3) continue;
            c.token = std::string(two[0].substr(1, two[0].size() - 2)) + " " + std::string(two[1].substr(2, two[1].size() - 3));
            break;
        }
        c.seed = seed;
        out.push_back(std::move(c));
        i = std::max(i, k - 1);
    }
    if (out.empty() && !seed.empty()) out.push_back({nullptr, "the cases of seed " + seed, {}, {}, {}, seed, false, true});  // (one that failed only at times: the whole run again)
    return out;
}

PropReplay hypothesis_replay(const PropCase& c) {
    if (c.token.empty()) return {{}, {"--hypothesis-seed=" + c.seed}};
    return {{"BLIT_REPLAY=" + c.token}, {}};
}

struct Import {
    std::string_view name, line;
};
// What Hypothesis's own strategies make, by the name it is printed with.
constexpr Import kImports[] = {
    {"Decimal", "from decimal import Decimal"},   {"Fraction", "from fractions import Fraction"}, {"UUID", "from uuid import UUID"},
    {"datetime", "import datetime"},              {"math", "import math"},                        {"zoneinfo", "import zoneinfo"},
    {"IPv4Address", "from ipaddress import IPv4Address"}, {"IPv6Address", "from ipaddress import IPv6Address"}, {"OrderedDict", "from collections import OrderedDict"},
    {"Counter", "from collections import Counter"}, {"deque", "from collections import deque"},   {"defaultdict", "from collections import defaultdict"},
    {"PosixPath", "from pathlib import PosixPath"}, {"struct", "import struct"},
};
constexpr std::string_view kBuiltin[] = {"True",  "False", "None",  "int",   "float",     "complex", "str",   "bytes", "bytearray", "bool", "list", "tuple", "set",
                                         "frozenset", "dict", "range", "slice", "object",  "type",    "Ellipsis", "NotImplemented", "for", "in", "if", "else", "not",
                                         "and",   "or",    "is",    "memoryview", "len", "chr", "ord", "iter", "Exception", "ValueError", "TypeError", "KeyError"};

// A value as code: what Python prints as nan and inf are no names of its own.
std::string value_code(std::string_view v, const std::vector<Logical>& lines) {
    std::string out;
    size_t from = 0;
    for (const Named& n : names_in(v)) {
        if ((n.name != "nan" && n.name != "inf") || bound(lines, n.name)) continue;
        out += std::string(v.substr(from, n.at - from)) + "float(\"" + std::string(n.name) + "\")";
        from = n.at + n.name.size();
    }
    return out + std::string(v.substr(from));
}

bool hypothesis_write(std::string_view text, u32 def, const PropCase& c, std::vector<TextChange>* changes, u32* line, std::string* why) {
    if (c.written) return *why = "It is written in the test's file already", false;
    if (c.args.empty()) return *why = "This case is a run of steps, not arguments: it can be replayed, not written as an @example", false;
    if (c.drawn) return *why = "The test draws some of its data as it runs, which an @example cannot give: it can be replayed", false;
    const std::vector<Logical> lines = logical_lines(text);
    size_t d = 0;
    while (d < lines.size() && lines[d].line != def) ++d;
    if (d == lines.size()) return *why = "The test is no longer where it was in its file", false;
    // Its @given, among the decorators above it, and the arguments that gives.
    size_t g = lines.size();
    std::string of;  // (what the decorator is written after: "hypothesis.")
    std::string_view given;
    for (size_t k = d; k-- > 0 && (lines[k].text.starts_with('@') || lines[k].text.starts_with('#'));) {
        size_t e = 1;
        while (e < lines[k].text.size() && (word(lines[k].text[e]) || lines[k].text[e] == '.')) ++e;
        const std::string_view name = lines[k].text.substr(1, e - 1);
        if ((name != "given" && !name.ends_with(".given")) || e >= lines[k].text.size() || lines[k].text[e] != '(') continue;
        g = k;
        of = std::string(name.substr(0, name.size() - 5));
        given = lines[k].text.substr(e + 1, std::min(bracket_end(lines[k].text, e), lines[k].text.size()) - e - 2);
        break;
    }
    if (g == lines.size()) return *why = "No @given is above the test", false;
    std::vector<std::string_view> takes, wanted;  // (the test's parameters; those @given has a strategy for)
    const std::string_view dt = lines[d].text;
    if (const size_t open = dt.find('('); open != std::string_view::npos)
        for (const std::string_view p : parts_of(dt.substr(open + 1, std::min(bracket_end(dt, open), dt.size()) - open - 2))) {
            size_t n = 0;
            while (n < p.size() && word(p[n])) ++n;
            if (n) takes.push_back(p.substr(0, n));  // (not "*", "/", "*args")
        }
    size_t plain = 0;
    bool all = false;
    for (const std::string_view p : parts_of(given)) {
        std::string_view value;
        if (const std::string_view name = keyword(p, &value); !name.empty()) wanted.push_back(name);
        else if (p == "..." || p.starts_with('*')) all = true;
        else if (!p.starts_with('#')) ++plain;
    }
    // (Strategies without names are the last parameters': the first may be self, or fixtures.)
    for (size_t k = all ? 0 : takes.size() - std::min(plain, takes.size()); k < takes.size() && (all || plain); ++k)
        if (takes[k] != "self" && std::ranges::find(wanted, takes[k]) == wanted.end()) wanted.push_back(takes[k]);
    std::vector<std::string> args;
    std::string imports;
    for (const std::string_view w : wanted) {
        const auto a = std::ranges::find(c.args, w, &std::pair<std::string, std::string>::first);
        if (a == c.args.end()) return *why = "The case has no " + std::string(w) + ": the test has changed since it failed", false;
        const std::string_view v = a->second;
        for (size_t k = 0; (k = code_from(v, k)) < v.size(); ++k)
            if (v.substr(k).starts_with("...") || (v[k] == '<' && (v.find(" at 0x", k) != std::string_view::npos || k == 0)))
                return *why = std::string(w) + " is " + std::string(v.substr(0, 80)) + ", which is not code that makes it: the case can be replayed", false;
        if (!has_word(v, "lambda"))
            for (const Named& n : names_in(v)) {
                if (n.name == "nan" || n.name == "inf" || std::ranges::find(kBuiltin, n.name) != std::end(kBuiltin)) continue;
                const auto known = std::ranges::find(kImports, n.name, &Import::name);
                if (bound(lines, n.name)) {
                    // (The module by this name here, where the file has the class.)
                    if (n.name == "datetime" && std::ranges::any_of(lines, [](const Logical& l) { return l.text.starts_with("from datetime import") && has_word(l.text.substr(20), "datetime"); }))
                        return *why = "The case names the module datetime, and in this file datetime is the class: import the module, then save it", false;
                    continue;
                }
                if (known == std::end(kImports)) return *why = std::string(w) + " is made with " + std::string(n.name) + ", which the test's file does not import", false;
                if (imports.find(known->line) == std::string::npos) imports += std::string(known->line) + "\n";
            }
        args.push_back(std::string(w) + "=" + value_code(v, lines));
    }
    // (One there already, however it is laid out.)
    std::string joined;
    for (const std::string& a : args) joined += (joined.empty() ? "" : ", ") + a;
    for (size_t k = d; k-- > 0 && (lines[k].text.starts_with('@') || lines[k].text.starts_with('#'));)
        if (on_a_line(lines[k].text) == "@" + of + "example(" + joined + ")") return *why = "It is written in the test's file already", false;
    // The name `example`, among those the file has from hypothesis.
    std::optional<TextChange> name;
    if (of.empty() && !bound(lines, "example")) {
        const auto from = std::ranges::find_if(lines, [](const Logical& l) { return l.text.starts_with("from hypothesis import "); });
        if (from == lines.end()) {
            imports += "from hypothesis import example\n";
        } else {
            std::string_view what = from->text.substr(23);
            size_t at = from->at + 23;
            if (const size_t open = what.find('('); open != std::string_view::npos) what = what.substr(open + 1, what.rfind(')') - open - 1), at += open + 1;
            const std::vector<std::string_view> names = parts_of(what);
            const auto place = [&](std::string_view n) { return at + static_cast<size_t>(n.data() - what.data()); };
            const auto next = std::ranges::find_if(names, [](std::string_view n) { return n > "example"; });  // (in its place, where they are sorted)
            if (names.empty()) return *why = "The file's import from hypothesis cannot be read", false;
            if (next != names.end()) name = TextChange{place(*next), place(*next), "example, "};
            else name = TextChange{place(names.back()) + names.back().size(), place(names.back()) + names.back().size(), ", example"};
        }
    }
    const std::string_view nl = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    auto with_ends = [&](const std::string& s) {
        std::string o;
        for (const char ch : s) ch == '\n' ? o += nl : o += ch;
        return o;
    };
    changes->clear();
    u32 added = 0;
    if (!imports.empty()) {
        // Before the file's first import (a __future__ one stays first), else above the test.
        const auto first = std::ranges::find_if(lines, [](const Logical& l) { return l.start == l.at && (l.text.starts_with("import ") || (l.text.starts_with("from ") && !l.text.starts_with("from __future__"))); });
        const size_t at = first == lines.end() || first->at > lines[g].at ? 0 : first->at;
        added = static_cast<u32>(std::ranges::count(imports, '\n'));
        changes->push_back({at, at, with_ends(imports)});
    }
    if (name) changes->push_back(std::move(*name));
    const std::string indent(text.substr(lines[g].start, lines[g].at - lines[g].start));
    std::string put = indent + "@" + of + "example(" + joined + ")\n";
    if (put.size() > 100 && args.size() > 1) {
        put = indent + "@" + of + "example(\n";
        for (const std::string& a : args) put += indent + "    " + a + ",\n";
        put += indent + ")\n";
    }
    changes->push_back({lines[g].start, lines[g].start, with_ends(put)});
    std::ranges::stable_sort(*changes, {}, &TextChange::at);
    *line = lines[g].line + added;
    return true;
}

// ---------------------------------------------------------------- RapidCheck

std::vector<PropCase> rapidcheck_read(std::string_view output) {
    std::vector<PropCase> out;
    const std::vector<std::string_view> lines = lines_of(output);
    std::string token, seed;
    if (const size_t at = output.find("RC_PARAMS=\"reproduce="); at != std::string_view::npos) {
        const std::string_view r = output.substr(at + 21);
        token = std::string(r.substr(0, r.find_first_of("\" \n")));
    }
    if (const size_t at = output.find("Using configuration: seed="); at != std::string_view::npos)
        for (size_t k = at + 26; k < output.size() && digit(output[k]); ++k) seed += output[k];
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!str_trim(lines[i]).starts_with("Falsifiable after ")) continue;
        PropCase c;
        // (Each argument's type and value, up to a blank line; then where it failed.)
        size_t k = i + 1;
        while (k < lines.size() && str_trim(lines[k]).empty()) ++k;
        for (; k < lines.size() && !str_trim(lines[k]).empty(); ++k) c.shown += (c.shown.empty() ? "" : " ") + std::string(str_trim(lines[k]));
        while (k < lines.size() && str_trim(lines[k]).empty()) ++k;
        for (; k < lines.size() && !str_trim(lines[k]).empty() && !lines[k].starts_with("RC_PARAMS"); ++k) c.said += (c.said.empty() ? "" : " ") + std::string(str_trim(lines[k]));
        c.token = token, c.seed = seed;
        out.push_back(std::move(c));
        i = k - 1;
    }
    return out;
}

PropReplay rapidcheck_replay(const PropCase& c) { return {{"RC_PARAMS=" + (c.token.empty() ? "seed=" + c.seed : "reproduce=" + c.token)}, {}}; }

}  // namespace

const std::vector<PropLibrary>& prop_libraries() {
    static const std::vector<PropLibrary> all = {
        {"Hypothesis", hypothesis_read, hypothesis_replay, hypothesis_write},
        {"RapidCheck", rapidcheck_read, rapidcheck_replay, nullptr},
    };
    return all;
}

std::vector<PropCase> prop_cases(std::string_view output) {
    std::vector<PropCase> out;
    for (const PropLibrary& l : prop_libraries())
        for (PropCase& c : l.read(output)) {
            c.library = &l;
            const auto same = std::ranges::find(out, c.shown, &PropCase::shown);  // (said twice: in the error, and in a section of its own)
            if (same == out.end()) out.push_back(std::move(c));
            else if (same->token.empty()) same->token = std::move(c.token);
        }
    return out;
}

std::string prop_run_lines(std::string_view output) {
    std::string out;
    for (const std::string_view l : lines_of(output))
        if (l.starts_with("RC_PARAMS=") || l.starts_with("Using configuration: seed=")) out += std::string(l) + "\n";
    return out;
}

bool prop_same_failure(std::string_view before, std::string_view after) {
    auto plain = [](std::string_view s) {
        std::string o;
        for (size_t i = 0; i < s.size();) {
            o += s[i];
            if (s.substr(i).starts_with("0x"))
                for (++i; i + 1 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1]));) ++i;
            ++i;
        }
        return o;
    };
    // (Hypothesis adds the case below the message of a failure it found itself, not of a replay's)
    const std::string a = plain(before), b = plain(after), &longer = a.size() > b.size() ? a : b, &shorter = a.size() > b.size() ? b : a;
    return longer.starts_with(shorter) && (longer.size() == shorter.size() || (!shorter.empty() && longer[shorter.size()] == '\n'));
}

}  // namespace blit
