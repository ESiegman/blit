// MATLAB's functions, their arguments blocks and calls read (mlargs.hpp).
#include "mlargs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <utility>

namespace blit {

namespace {

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool in_name(char c) { return letter(c) || digit(c); }
bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}
bool same_letters(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}
bool starts_like(std::string_view s, std::string_view start) { return s.size() >= start.size() && same_letters(s.substr(0, start.size()), start); }

// Whether the ' at `i` transposes what is before it.
bool transposes(std::string_view s, size_t i) {
    if (i == 0) return false;
    const char p = s[i - 1];
    return in_name(p) || p == ')' || p == ']' || p == '}' || p == '\'' || p == '.' || p == '"';
}
// Past the text that opens at `i` (its closing quote with it; the line's
// end if it has none: *shut false).
size_t text_end(std::string_view s, size_t i, bool* shut = nullptr) {
    const char q = s[i];
    size_t k = i + 1;
    for (; k < s.size() && s[k] != '\n'; ++k)
        if (s[k] == q) {
            if (k + 1 < s.size() && s[k + 1] == q) ++k;
            else {
                if (shut) *shut = true;
                return k + 1;
            }
        }
    if (shut) *shut = false;
    return k;
}
// The bracket that closes the one at `i` (npos: none).
size_t closing(std::string_view s, size_t i) {
    int depth = 0;
    for (size_t k = i; k < s.size(); ++k) {
        const char c = s[k];
        if (c == '"' || (c == '\'' && !transposes(s, k))) {
            k = text_end(s, k) - 1;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++depth;
        if ((c == ')' || c == ']' || c == '}') && --depth == 0) return k;
    }
    return std::string_view::npos;
}
// Cut at each separator outside brackets and texts.
std::vector<std::string_view> cut(std::string_view s, std::string_view separators) {
    std::vector<std::string_view> out;
    size_t from = 0;
    int depth = 0;
    for (size_t k = 0; k < s.size(); ++k) {
        const char c = s[k];
        if (c == '"' || (c == '\'' && !transposes(s, k))) {
            k = text_end(s, k) - 1;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth == 0 && separators.find(c) != std::string_view::npos) {
            out.push_back(trimmed(s.substr(from, k - from)));
            from = k + 1;
        }
    }
    out.push_back(trimmed(s.substr(from)));
    return out;
}
std::string_view name_at(std::string_view s, bool dotted) {
    size_t i = 0;
    while (i < s.size() && (i == 0 || s[i - 1] == '.' ? letter(s[i]) : in_name(s[i]) || (dotted && s[i] == '.' && i + 1 < s.size() && letter(s[i + 1])))) ++i;
    return s.substr(0, i);
}

std::string_view first_word(std::string_view s) { return name_at(s, false); }

// A statement with its "..." joined and its comment apart; a line of only a
// comment is one with no code.
struct Statement {
    std::string code, note;
    u64 at = 0;
};
std::vector<Statement> statements(std::string_view text) {
    std::vector<Statement> out;
    Statement now;
    int depth = 0;     // (brackets open: their lines are one statement)
    int hidden = 0;    // (%{ ... %} blocks)
    auto end = [&] {
        now.code = trimmed(now.code);
        if (!now.code.empty() || !now.note.empty()) out.push_back(std::move(now));
        now = {};
    };
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at), t = trimmed(l);
        const u64 line_at = at;
        at = nl + 1;
        if (t == "%{") {
            ++hidden;
            continue;
        }
        if (hidden) {
            if (t == "%}") --hidden;
            continue;
        }
        if (depth > 0 && (t == "end" || first_word(t) == "function" || first_word(t) == "classdef")) {  // (a bracket not closed yet: a call being typed)
            depth = 0;
            end();
        }
        const size_t code = matlab_code_end(l);
        const bool on = l.substr(code).starts_with("...");
        if (now.code.empty()) now.at = line_at;
        for (size_t k = 0; k < code; ++k) {
            const char c = l[k];
            if (c == '"' || (c == '\'' && !transposes(l, k))) {
                const size_t e = std::min(text_end(l, k), code);
                now.code += l.substr(k, e - k);
                k = e - 1;
                continue;
            }
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if (c == ')' || c == ']' || c == '}') depth = std::max(0, depth - 1);
            else if (depth == 0 && (c == ';' || c == ',')) {
                end();
                now.at = line_at + k + 1;
                continue;
            }
            now.code += c;
        }
        if (on) {
            now.code += ' ';
            continue;
        }
        if (std::string_view n = l.substr(code); n.starts_with('%')) {
            while (n.starts_with('%')) n.remove_prefix(1);
            n = trimmed(n);
            if (trimmed(now.code).empty() && depth == 0 && code > 0 && !trimmed(l.substr(0, code)).empty() && !out.empty() && out.back().note.empty()) {
                out.back().note = n;  // ("x = 1;  % this": the statement's, ended by its ;)
                now = {};
                continue;
            }
            if (now.note.empty()) now.note = n;
            if (trimmed(now.code).empty() && now.note.empty()) now.note = " ";  // (an empty comment line: still one)
        }
        if (depth > 0 && !trimmed(now.code).empty() && now.code.size() < 20'000) {
            now.code += ' ';
            continue;
        }
        depth = 0;
        end();
    }
    end();
    return out;
}

std::string unquoted(std::string_view s) {
    std::string out;
    if (s.size() < 2 || (s.front() != '"' && s.front() != '\'')) return std::string(s);
    const char q = s.front();
    for (size_t i = 1; i + 1 < s.size(); ++i) {
        out += s[i];
        if (s[i] == q && s[i + 1] == q) ++i;
    }
    return out;
}

// What mustBeMember(x, ["a", "b"]) lets a value be: a list written out there.
void members(std::string_view checks, MlParam* p) {
    const size_t at = checks.find("mustBeMember");
    if (at == std::string_view::npos) return;
    const size_t open = checks.find('(', at), shut = open == std::string_view::npos ? open : closing(checks, open);
    if (shut == std::string_view::npos) return;
    const std::vector<std::string_view> args = cut(checks.substr(open + 1, shut - open - 1), ",");
    if (args.size() < 2 || args[1].size() < 2 || (args[1].front() != '[' && args[1].front() != '{')) return;
    std::vector<std::string> values;
    bool texts = true;
    for (const std::string_view v : cut(args[1].substr(1, args[1].size() - 2), ",; ")) {
        if (v.empty()) continue;
        const bool text = v.front() == '"' || v.front() == '\'';
        if (!text && !digit(v.front()) && v.front() != '-' && v.front() != '.' && !letter(v.front())) return;
        texts = texts && text;
        values.push_back(text ? unquoted(v) : std::string(v));
    }
    p->values = std::move(values), p->quoted = texts;
}

// "opts.Mode (1,1) string {mustBeMember(...)} = "fast"": a line of an
// arguments or properties block.
std::optional<MlParam> declared(const Statement& s) {
    std::string_view c = s.code;
    const std::string_view name = name_at(c, true);
    if (name.empty()) return {};
    MlParam p;
    const size_t dot = name.rfind('.');
    p.name = name.substr(dot == std::string_view::npos ? 0 : dot + 1);
    if (dot != std::string_view::npos) p.group = name.substr(0, dot);
    c = trimmed(c.substr(name.size()));
    if (c.starts_with('(')) {
        const size_t e = closing(c, 0);
        if (e == std::string_view::npos) return {};
        p.size = c.substr(0, e + 1);
        c = trimmed(c.substr(e + 1));
    }
    const std::string_view type = name_at(c, true);
    p.type = type;
    c = trimmed(c.substr(type.size()));
    if (c.starts_with('{')) {
        const size_t e = closing(c, 0);
        if (e == std::string_view::npos) return {};
        p.checks = c.substr(0, e + 1);
        c = trimmed(c.substr(e + 1));
    }
    if (c.starts_with('=')) p.preset = trimmed(c.substr(1)), p.optional = true;
    else if (!c.empty()) return {};
    p.note = trimmed(s.note);
    members(p.checks, &p);
    if (p.values.empty() && p.type == "logical") p.values = {"true", "false"};
    if (p.values.empty() && p.type == "matlab.lang.OnOffSwitchState") p.values = {"on", "off"}, p.quoted = true;
    return p;
}

bool block_word(std::string_view w) {
    static constexpr std::array<std::string_view, 9> kWords{"if", "for", "while", "switch", "try", "parfor", "spmd", "function", "classdef"};
    return std::ranges::find(kWords, w) != kWords.end();
}

MlFunction header(std::string_view code) {
    MlFunction f;
    std::string_view s = trimmed(code.substr(8));
    if (s.starts_with('[')) {
        if (const size_t e = closing(s, 0); e != std::string_view::npos) {
            for (const std::string_view o : cut(s.substr(1, e - 1), ", "))
                if (!o.empty()) f.outputs.emplace_back(o);
            s = trimmed(s.substr(e + 1));
            if (s.starts_with('=')) s = trimmed(s.substr(1));
        }
    } else if (const std::string_view n = name_at(s, true); trimmed(s.substr(n.size())).starts_with('=')) {
        f.outputs.emplace_back(n);
        s = trimmed(s.substr(s.find('=') + 1));
    }
    const std::string_view n = name_at(s, true);
    f.name = n;
    s = trimmed(s.substr(n.size()));
    if (s.starts_with('(')) {
        const size_t e = std::min(closing(s, 0), s.size());
        for (const std::string_view a : cut(s.substr(1, e - 1), ",")) {
            if (a.empty()) continue;
            MlParam p;
            p.name = a;
            p.repeating = a == "varargin";
            f.params.push_back(std::move(p));
        }
    }
    return f;
}

// "MODE  Do it": the first line of help, without the name it starts with.
std::string help_line(std::string_view note, std::string_view name) {
    note = trimmed(note);
    if (const std::string_view w = name_at(note, true); same_letters(w, name)) note = trimmed(note.substr(w.size()));
    if (note.starts_with("- ")) note = trimmed(note.substr(2));
    return std::string(note);
}

bool settable(std::string_view attributes) {
    for (const std::string_view a : cut(attributes, ",")) {
        const size_t eq = a.find('=');
        const std::string_view k = trimmed(a.substr(0, eq)), v = eq == std::string_view::npos ? std::string_view("true") : trimmed(a.substr(eq + 1));
        const bool off = same_letters(v, "false");
        if ((same_letters(k, "Constant") || same_letters(k, "Hidden")) && !off) return false;
        if ((same_letters(k, "Access") || same_letters(k, "SetAccess")) && !same_letters(unquoted(v), "public")) return false;
    }
    return true;
}
// What is in the brackets after a block's word: "methods (Static)".
std::string_view attributes(std::string_view code, size_t word) {
    const std::string_view s = trimmed(code.substr(word));
    if (!s.starts_with('(')) return {};
    const size_t e = closing(s, 0);
    return e == std::string_view::npos ? std::string_view{} : s.substr(1, e - 1);
}
bool has_attribute(std::string_view all, std::string_view name) {
    return std::ranges::any_of(cut(all, ","), [&](std::string_view a) {
        const size_t eq = a.find('=');
        return same_letters(trimmed(a.substr(0, eq)), name) && (eq == std::string_view::npos || !same_letters(trimmed(a.substr(eq + 1)), "false"));
    });
}

// A call's argument as a name given: "Mode=x" (its =), or npos.
size_t named_at(std::string_view arg) {
    const std::string_view n = name_at(arg, false);
    if (n.empty()) return std::string_view::npos;
    size_t i = n.size();
    while (i < arg.size() && blank(arg[i])) ++i;
    return i < arg.size() && arg[i] == '=' && (i + 1 >= arg.size() || arg[i + 1] != '=') ? i : std::string_view::npos;
}

// The code of the function a place is in, up to it: where names are made.
std::string_view scope(std::string_view text, u64 at) {
    at = std::min<u64>(at, text.size());
    size_t from = 0;
    for (size_t k = 0; k < at;) {
        const size_t nl = std::min(text.find('\n', k), text.size());
        if (first_word(trimmed(text.substr(k, nl - k))) == "function") from = k;
        k = nl + 1;
    }
    size_t line = static_cast<size_t>(at);
    while (line > from && text[line - 1] != '\n') --line;
    size_t end = line;  // (and what is before the place's own statement on its line)
    int deep = 0;
    for (size_t k = line; k < at; ++k) {
        const char c = text[k];
        if (c == '"' || (c == '\'' && !transposes(text, k))) k = text_end(text, k) - 1;
        else if (c == '(' || c == '[' || c == '{') ++deep;
        else if (c == ')' || c == ']' || c == '}') --deep;
        else if ((c == ';' || c == ',') && deep <= 0) end = k + 1;
    }
    return text.substr(from, end - from);
}

// What a name was last given in some code: "Shape(3)" ("" nothing, or
// never given; *made: it was).
std::string given(std::string_view code, std::string_view name, bool* made) {
    std::string out;
    *made = false;
    for (const Statement& s : statements(code)) {
        std::string_view c = s.code;
        const std::string_view w = first_word(c);
        if (w == "function") {
            const MlFunction f = header(c);
            for (const MlParam& p : f.params)
                if (p.name == name) *made = true;
            continue;
        }
        if (w == "for" || w == "parfor") c = trimmed(c.substr(w.size()));
        if (c.starts_with('[')) {
            const size_t e = closing(c, 0);
            if (e == std::string_view::npos || !trimmed(c.substr(e + 1)).starts_with('=')) continue;
            if (std::ranges::any_of(cut(c.substr(1, e - 1), ", "), [&](std::string_view o) { return o == name; })) *made = true, out.clear();
            continue;
        }
        if (first_word(c) != name) continue;
        const std::string_view rest = trimmed(c.substr(name.size()));
        if (rest.starts_with('=') && !rest.starts_with("==")) *made = true, out = trimmed(rest.substr(1));
        else if (const std::optional<MlParam> p = declared(s); p && p->group.empty() && !(p->type.empty() && p->preset.empty())) *made = true, out = p->type;
    }
    return out;
}

const MlFunction* function_of(const MlFile& f, std::string_view name) {
    for (const MlFunction& x : f.functions)
        if (x.name == name) return &x;
    return nullptr;
}

std::string joined(std::string_view a, std::string_view b) { return std::string(a) + (a.empty() || b.empty() ? "" : ".") + std::string(b); }

// A class by its whole name, or as one of a package writes it.
const MlEntry* class_named(const MlProject& all, const std::string& name) {
    for (const MlEntry* e : all.named(name))
        if (e->file && !e->file->cls.empty()) return e;
    const size_t dot = name.rfind('.');
    for (const MlEntry* e : all.named(name + "." + name.substr(dot == std::string::npos ? 0 : dot + 1)))  // (@Class/Class.m)
        if (e->file && !e->cls.empty()) return e;
    return nullptr;
}

MlFound method_named(const MlProject& all, const std::string& cls, const std::string& method, int most = 8) {
    const MlEntry* c = class_named(all, cls);
    if (c)
        if (const MlFunction* f = function_of(*c->file, method); f && f->method) return {f, c->file, c->path, c->pkg, false};
    for (const MlEntry* e : all.named(cls + "." + method))  // (@Class/method.m)
        if (e->file && !e->cls.empty() && !e->file->functions.empty()) return {e->file->functions.data(), e->file, e->path, e->pkg, false};
    if (c && most > 0)
        for (const std::string& s : c->file->supers)
            if (MlFound f = method_named(all, s, method, most - 1)) return f;
    return {};
}

// The function a whole name is: a file's, a class's constructor, a class's
// method by the class's name.
MlFound function_named(const MlProject& all, const std::string& name, const std::string& from) {
    const std::string dir = from.substr(0, from.rfind('/') == std::string::npos ? 0 : from.rfind('/'));
    const MlEntry* best = nullptr;
    int rank = -1;
    for (const MlEntry* e : all.named(name)) {
        if (!e->file || !e->cls.empty()) continue;
        const bool sees = dir == e->inside || dir == e->inside + "/private";
        if (!e->inside.empty() && !sees) continue;
        const int r = !e->inside.empty() ? 2 : e->path == dir + "/" + e->stem + ".m" ? 1 : 0;  // (a private one before one of the same name)
        if (r > rank) best = e, rank = r;
    }
    if (best) {
        const MlFile& f = *best->file;
        if (f.cls.empty()) {
            if (!f.functions.empty()) return {f.functions.data(), best->file, best->path, best->pkg, false};
        } else if (const MlFunction* c = function_of(f, f.cls)) {
            return {c, best->file, best->path, best->pkg, false};
        }
        return {};
    }
    const size_t dot = name.rfind('.');
    if (MlFound f = method_named(all, name, name.substr(dot == std::string::npos ? 0 : dot + 1), 0)) return f;  // (@Class/Class.m)
    if (dot == std::string::npos) return {};
    return method_named(all, name.substr(0, dot), name.substr(dot + 1));
}

// The arguments a call may be given: by their places, then by name.
struct Slots {
    std::vector<const MlParam*> places, names;
    size_t need = 0;     // those by place that must be there
    size_t repeats = 0;  // (the last so many are given over and over)
};
Slots slots(const MlFunction& fn, bool bound) {
    Slots s;
    bool first = true;
    for (const MlParam& p : fn.params) {
        if (p.named()) {
            s.names.push_back(&p);
            continue;
        }
        if (std::exchange(first, false) && bound) continue;
        s.places.push_back(&p);
        if (p.repeating) ++s.repeats;
        else if (!p.optional) s.need = s.places.size();
    }
    return s;
}

struct Active {
    const MlParam* param = nullptr;
    bool value = true;          // what is typed is its value (else its name)
    bool may_name = false;      // a name may be begun here
    bool only_name = false;     // (and nothing else can)
    u64 from = 0;               // where that starts
    std::set<std::string> had;  // the names given in the call's other arguments
};
Active active(const Slots& s, const MlCall& call) {
    Active a;
    size_t place = 0;
    bool names = false;                 // (names have begun: only names follow)
    const MlParam* waits = nullptr;     // "Mode", ...: its value is next
    auto name_of = [&](std::string_view n) -> const MlParam* {
        for (const MlParam* p : s.names)
            if (same_letters(p->name, n)) return p;
        return nullptr;
    };
    for (size_t i = 0; i < call.args.size(); ++i) {
        const MlArg& arg = call.args[i];
        const bool here = i == call.arg;
        if (here) a.from = arg.from;
        if (waits) {
            if (here) a.param = waits;
            waits = nullptr;
            continue;
        }
        if (const size_t eq = named_at(arg.text); eq != std::string_view::npos) {
            const MlParam* p = name_of(name_at(arg.text, false));
            names = true;
            if (here) {
                a.param = p;
                size_t v = eq + 1;
                while (v < arg.text.size() && blank(arg.text[v])) ++v;
                a.from = arg.from + v;
            } else if (p) {
                a.had.insert(p->name);
            }
            continue;
        }
        const bool text = arg.text.size() > 1 && (arg.text.front() == '"' || arg.text.front() == '\'');
        if (const MlParam* p = text && place >= s.need && !s.names.empty() ? name_of(unquoted(arg.text)) : nullptr; p && !here) {
            names = true, waits = p;
            a.had.insert(p->name);
            continue;
        }
        const bool full = place >= s.places.size() && s.repeats == 0;
        if (here) {
            a.may_name = names || place >= s.need;
            a.only_name = names || full;
            if (a.only_name) a.value = false;
            else a.param = s.places[place < s.places.size() ? place : s.places.size() - s.repeats + (place - s.places.size()) % s.repeats];
        }
        ++place;
    }
    return a;
}

// An argument in full: "scale (1,1) double {mustBePositive} = 2".
std::string in_full(const MlParam& p) {
    std::string s = p.name;
    for (const std::string* x : {&p.size, &p.type, &p.checks})
        if (!x->empty()) s += " " + *x;
    if (!p.preset.empty()) s += " = " + p.preset;
    return s;
}

}  // namespace

size_t matlab_code_end(std::string_view line) {
    for (size_t k = 0; k < line.size(); ++k) {
        const char c = line[k];
        if (c == '%') return k;
        if (c == '"' || (c == '\'' && !transposes(line, k))) {
            bool shut = false;
            const size_t e = text_end(line, k, &shut);
            if (!shut) return line.size();
            k = e - 1;
        } else if (c == '.' && line.substr(k).starts_with("...")) {
            return k;
        }
    }
    return line.size();
}

MlFile matlab_outline(std::string_view text) {
    MlFile out;
    const std::vector<Statement> all = statements(text);
    std::vector<std::string_view> open;  // the blocks a statement is in
    bool fixed = false, set = false;
    for (size_t i = 0; i < all.size(); ++i) {
        const std::string_view c = all[i].code, w = first_word(c);
        const std::string_view in = open.empty() ? std::string_view{} : open.back();
        if (w == "end" && trimmed(c.substr(3)).empty()) {
            if (!open.empty()) open.pop_back();
            continue;
        }
        if (w == "import") {
            for (const std::string_view n : cut(c.substr(6), " "))
                if (!n.empty()) out.imports.emplace_back(n);
            continue;
        }
        if (w == "classdef" && out.cls.empty()) {
            std::string_view s = trimmed(c.substr(8));
            if (s.starts_with('(')) s = trimmed(s.substr(std::min(closing(s, 0), s.size() - 1) + 1));
            out.cls = first_word(s);
            if (const size_t lt = s.find('<'); lt != std::string_view::npos)
                for (const std::string_view p : cut(s.substr(lt + 1), "&"))
                    if (!p.empty()) out.supers.emplace_back(p);
            open.push_back("classdef");
            continue;
        }
        if (in == "classdef" && (w == "properties" || w == "methods" || w == "events" || w == "enumeration")) {
            const std::string_view a = attributes(c, w.size());
            fixed = w == "methods" && has_attribute(a, "Static");
            set = w == "properties" && settable(a);
            open.push_back(w);
            continue;
        }
        if (in == "properties") {
            if (set)
                if (std::optional<MlParam> p = declared(all[i]); p && p->group.empty()) out.props.push_back(std::move(*p));
            continue;
        }
        if (in == "enumeration") {
            for (const std::string_view m : cut(c, ", "))
                if (const std::string_view n = first_word(m); !n.empty()) out.enums.emplace_back(n);
            continue;
        }
        if (w == "function") {
            MlFunction f = header(c);
            f.method = in == "methods", f.fixed = f.method && fixed;
            std::vector<MlParam> told;
            size_t k = i + 1;
            auto notes = [&] {
                for (; k < all.size() && all[k].code.empty(); ++k)
                    if (f.help.empty()) f.help = help_line(all[k].note, f.name);
            };
            if (!all[i].note.empty()) f.help = help_line(all[i].note, f.name);
            for (notes(); k < all.size() && first_word(all[k].code) == "arguments"; notes()) {
                const std::string_view a = attributes(all[k].code, 9);
                if (a.empty() && trimmed(std::string_view(all[k].code).substr(9)) != "") break;  // (a variable of that name)
                const bool output = has_attribute(a, "Output"), again = has_attribute(a, "Repeating");
                f.block = f.block || !output;
                std::string above;
                for (++k; k < all.size() && all[k].code != "end"; ++k) {
                    const std::string_view l = all[k].code;
                    if (l.empty()) {
                        above = trimmed(all[k].note);
                        continue;
                    }
                    if (output) continue;
                    if (const size_t q = l.find(".?"); q != std::string_view::npos && first_word(l).size() == q) {
                        f.props_of.emplace_back(name_at(l.substr(q + 2), true));
                        MlParam p;  // (its place among the names: written out by matlab_whole)
                        p.group = l.substr(0, q);
                        told.push_back(std::move(p));
                        continue;
                    }
                    std::optional<MlParam> p = declared(all[k]);
                    if (!p) continue;
                    p->repeating = again;
                    if (p->note.empty()) p->note = above;
                    above.clear();
                    told.push_back(std::move(*p));
                }
                if (k < all.size()) ++k;
            }
            i = k - 1;
            if (f.block) {
                std::vector<MlParam> params;
                for (MlParam& p : f.params) {
                    bool group = false;
                    for (const MlParam& t : told)
                        if (t.group == p.name) {
                            group = true;
                            if (!t.name.empty()) params.push_back(t);
                        }
                    if (group) continue;
                    const auto t = std::ranges::find_if(told, [&](const MlParam& x) { return x.group.empty() && x.name == p.name; });
                    params.push_back(t == told.end() ? std::move(p) : *t);
                }
                f.params = std::move(params);
            }
            // (In a classdef's file every function has an end; in others it may not, and nothing here needs it.)
            if (!out.cls.empty()) open.push_back("function");
            out.functions.push_back(std::move(f));
            continue;
        }
        if (block_word(w) && !out.cls.empty()) open.push_back(w);
    }
    return out;
}

std::string MlEntry::name() const { return joined(joined(pkg, cls), stem); }

MlEntry matlab_entry(std::string_view path) {
    MlEntry e;
    e.path = path;
    size_t slash = path.rfind('/');
    std::string_view stem = slash == std::string_view::npos ? path : path.substr(slash + 1), dir = slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
    if (stem.ends_with(".m")) stem.remove_suffix(2);
    e.stem = stem;
    auto last = [&] { return dir.substr(dir.rfind('/') == std::string_view::npos ? 0 : dir.rfind('/') + 1); };
    auto up = [&] { dir = dir.substr(0, dir.rfind('/') == std::string_view::npos ? 0 : dir.rfind('/')); };
    if (last() == "private") {
        up();
        e.inside = dir;
        e.folder = dir;
        return e;  // (called by its own name alone, whatever its folder is in)
    }
    if (last().starts_with('@')) e.cls = last().substr(1), up();
    while (last().starts_with('+')) e.pkg = std::string(last().substr(1)) + (e.pkg.empty() ? "" : ".") + e.pkg, up();
    e.folder = dir;
    return e;
}

void MlProject::add(MlEntry e) {
    remove(e.path);
    auto kept = std::make_shared<const MlEntry>(std::move(e));
    by_path_[kept->path] = kept;
    by_name_.emplace(kept->name(), kept);
}
void MlProject::remove(const std::string& path) {
    const auto it = by_path_.find(path);
    if (it == by_path_.end()) return;
    for (auto [a, b] = by_name_.equal_range(it->second->name()); a != b; ++a)
        if (a->second == it->second) {
            by_name_.erase(a);
            break;
        }
    by_path_.erase(it);
}
const MlEntry* MlProject::at(const std::string& path) const {
    const auto it = by_path_.find(path);
    return it == by_path_.end() ? nullptr : it->second.get();
}
std::vector<const MlEntry*> MlProject::named(const std::string& name) const {
    std::vector<const MlEntry*> out;
    for (auto [a, b] = by_name_.equal_range(name); a != b; ++a) out.push_back(a->second.get());
    return out;
}

std::optional<MlCall> matlab_call(std::string_view text, u64 at) {
    if (at > text.size()) return {};
    // Back to the statement's first line: those before that a "..." carries on.
    size_t from = static_cast<size_t>(at);
    while (from > 0 && text[from - 1] != '\n') --from;
    for (int lines = 0; from > 0 && lines < 100; ++lines) {
        size_t before = from - 1;
        while (before > 0 && text[before - 1] != '\n') --before;
        const std::string_view l = text.substr(before, from - 1 - before);
        if (!l.substr(matlab_code_end(l)).starts_with("...")) break;
        from = before;
    }
    if (first_word(trimmed(text.substr(from, static_cast<size_t>(at) - from))) == "function") return {};
    struct Open {
        char c;
        std::string name;
        u64 at, start;            // the name; the argument being read
        std::vector<MlArg> args;
    };
    std::vector<Open> open;
    auto end_arg = [&](Open& o, size_t to) {
        size_t a = static_cast<size_t>(o.start), b = to;
        for (; a < b && (blank(text[a]) || text.substr(a).starts_with("...")); ++a)
            if (text[a] == '.') a = std::min(text.find('\n', a), b - 1);  // (carried on from the line before)
        while (b > a && blank(text[b - 1])) --b;
        o.args.push_back({a, b, std::string(text.substr(a, b - a))});
        o.start = to + 1;
    };
    std::optional<MlCall> out;
    size_t level = 0;  // (how deep the call the place is in is, once past it)
    size_t k = from;
    for (;; ++k) {
        if (k >= at && !out) {
            size_t i = open.size();
            while (i > 0 && open[i - 1].name.empty()) --i;
            if (i == 0) return {};
            out.emplace();
            out->name = open[i - 1].name, out->at = open[i - 1].at;
            out->arg = open[i - 1].args.size();
            out->nested = i != open.size();
            level = i;
        }
        if (k >= text.size() || (text[k] == '\n' && k >= at)) break;
        const char c = text[k];
        if (c == '"' || (c == '\'' && !transposes(text, k))) {
            const size_t e = text_end(text, k);
            if (at > k && at < e) {  // (the place is in the text: found before going past it)
                size_t i = open.size();
                while (i > 0 && open[i - 1].name.empty()) --i;
                if (i == 0) return {};
                out.emplace();
                out->name = open[i - 1].name, out->at = open[i - 1].at, out->arg = open[i - 1].args.size(), out->nested = i != open.size();
                level = i;
            }
            k = e - 1;
            continue;
        }
        if (c == '%') {
            if (k < at && std::min(text.find('\n', k), text.size()) >= at) return {};  // (the place is in the comment)
            break;
        }
        if (c == '.' && text.substr(k).starts_with("...")) {
            const size_t nl = std::min(text.find('\n', k), text.size());
            if (at > k + 3 && at <= nl) return {};
            if (nl >= text.size()) {
                k = text.size() - 1;
                continue;
            }
            if (out || at <= nl) break;
            k = nl;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') {
            Open o{c, {}, k, k + 1, {}};
            if (c == '(') {
                size_t n = k;
                while (n > from && (in_name(text[n - 1]) || (text[n - 1] == '.' && n > from + 1 && in_name(text[n - 2])))) --n;
                while (n < k && !letter(text[n])) ++n;
                const std::string_view name = text.substr(n, k - n);
                if (!name.empty() && name_at(name, true) == name && !block_word(name) && name != "elseif" && name != "case" && name != "end" && (n == from || text[n - 1] != '@')) o.name = name, o.at = n;
            }
            open.push_back(std::move(o));
        } else if (c == ')' || c == ']' || c == '}') {
            if (open.empty()) continue;
            if (out && open.size() == level) {
                end_arg(open.back(), k);
                out->args = std::move(open.back().args);
                return out;
            }
            open.pop_back();
        } else if (c == ',' && !open.empty()) {
            end_arg(open.back(), k);
        } else if (c == ';' && open.empty() && k >= at) {
            break;
        }
    }
    if (!out) return {};
    while (open.size() > level) open.pop_back();
    end_arg(open.back(), std::min(k, text.size()));
    out->args = std::move(open.back().args);
    return out;
}

std::optional<MlCall> matlab_name_at(std::string_view text, u64 at) {
    if (at >= text.size() || !in_name(text[static_cast<size_t>(at)])) return {};
    size_t a = static_cast<size_t>(at), b = a, from = a;
    while (from > 0 && text[from - 1] != '\n') --from;
    if (matlab_code_end(text.substr(from, std::min(text.find('\n', from), text.size()) - from)) <= at - from) return {};
    for (size_t k = from; k < at; ++k)  // (in a text there is no name)
        if (text[k] == '"' || (text[k] == '\'' && !transposes(text, k))) {
            k = text_end(text, k) - 1;
            if (k >= at) return {};
        }
    while (a > 0 && (in_name(text[a - 1]) || (text[a - 1] == '.' && a > 1 && in_name(text[a - 2])))) --a;
    while (b < text.size() && in_name(text[b])) ++b;
    const std::string_view name = text.substr(a, b - a);
    if (name.empty() || name_at(name, true) != name) return {};
    MlCall c;
    c.name = name, c.at = a;
    if (b < text.size() && text[b] == '(')
        if (std::optional<MlCall> whole = matlab_call(text, b + 1)) c.args = std::move(whole->args);
    return c;
}

MlFound matlab_find(const MlProject& all, const std::string& path, const std::shared_ptr<const MlFile>& front, std::string_view text, const MlCall& call) {
    const MlEntry here = matlab_entry(path);
    const size_t dot = call.name.find('.');
    const std::string head = call.name.substr(0, dot);
    const std::string_view before = scope(text, call.at);
    // The class of what a variable holds: made by Class(...), or said by the
    // arguments block; a method's own object.
    auto class_of = [&](std::string_view var, bool* made) -> std::string {
        const std::string was = given(before, var, made);
        std::string cls(name_at(was, true));
        if (cls.empty() && *made && front && !front->cls.empty()) {
            const std::vector<Statement> s = statements(before);
            if (!s.empty() && first_word(s.front().code) == "function") {
                const MlFunction f = header(s.front().code);
                const MlFunction* of = function_of(*front, f.name);
                if (of && of->method && !of->fixed && !f.params.empty() && f.params.front().name == var) return joined(here.pkg, front->cls);
            }
        }
        return cls;
    };
    auto names = [&](const std::string& n) {  // (as written, then as the file's imports have it)
        std::vector<std::string> some{n};
        if (front)
            for (const std::string& i : front->imports) {
                const size_t d = i.rfind('.');
                if (d == std::string::npos) continue;
                if (i.substr(d + 1) == "*") some.push_back(i.substr(0, d + 1) + n);
                else if (i.substr(d + 1) == n.substr(0, n.find('.'))) some.push_back(i.substr(0, d + 1) + n);
            }
        return some;
    };
    // (The class the front file is may have changed since it was read into the project.)
    auto method = [&](const std::string& cls, const std::string& name) -> MlFound {
        if (front && !front->cls.empty() && cls == joined(here.pkg, front->cls))
            if (const MlFunction* f = function_of(*front, name); f && f->method) return {f, front, path, here.pkg, false};
        for (const std::string& n : names(cls))
            if (MlFound f = method_named(all, n, name)) return f;
        return {};
    };
    bool made = false;
    if (dot == std::string::npos) {
        given(before, call.name, &made);
        if (made) return {};  // (a variable: an index)
        if (front)
            if (const MlFunction* f = function_of(*front, call.name)) return {f, front, path, here.pkg, false};
        for (const std::string& n : names(call.name))
            if (MlFound f = function_named(all, n, path)) return f;
        // (area(shape, ...): its first argument's class's method)
        if (!call.args.empty())
            if (const std::string_view v = name_at(call.args.front().text, false); !v.empty() && v == call.args.front().text)
                if (const std::string cls = class_of(v, &made); !cls.empty()) return method(cls, call.name);
        return {};
    }
    const std::string cls = class_of(head, &made);
    if (made) {
        if (cls.empty() || call.name.find('.', dot + 1) != std::string::npos) return {};
        MlFound f = method(cls, call.name.substr(dot + 1));
        if (f) f.bound = !f.fn->fixed;
        return f;
    }
    if (const size_t last = call.name.rfind('.'); front && !front->cls.empty())
        if (MlFound f = method(call.name.substr(0, last), call.name.substr(last + 1))) return f;
    for (const std::string& n : names(call.name))
        if (MlFound f = function_named(all, n, path)) return f;
    return {};
}

MlFunction matlab_whole(const MlProject& all, const MlFound& found) {
    MlFunction f = *found.fn;
    for (const std::string& c : f.props_of)
        if (const MlEntry* e = class_named(all, c))
            for (const MlParam& p : e->file->props) {
                if (std::ranges::any_of(f.params, [&](const MlParam& x) { return x.named() && x.name == p.name; })) continue;
                MlParam& n = f.params.emplace_back(p);
                n.group = "?", n.optional = true, n.preset.clear();
            }
    for (MlParam& p : f.params) {
        if (!p.values.empty() || p.type.empty()) continue;
        const MlEntry* e = class_named(all, p.type);
        if (!e) continue;
        for (const std::string& m : e->file->enums) p.values.push_back(p.type + "." + m);
    }
    return f;
}

MlHint matlab_hint(const MlFunction& fn, bool bound, const MlCall& call) {
    MlHint h;
    const Slots s = slots(fn, bound);
    const Active a = active(s, call);
    if (fn.outputs.size() == 1) h.label = fn.outputs[0] + " = ";
    if (fn.outputs.size() > 1) {
        h.label = "[";
        for (const std::string& o : fn.outputs) h.label += (h.label.size() > 1 ? ", " : "") + o;
        h.label += "] = ";
    }
    h.label += fn.name + "(";
    bool first = true;
    auto put = [&](const MlParam* p) {
        if (!std::exchange(first, false)) h.label += ", ";
        const u32 from = static_cast<u32>(h.label.size());
        h.label += p->named() ? p->name + "=" : p->repeating ? p->name + "..." : p->optional ? "[" + p->name + "]" : p->name;
        if (p == a.param) h.from = from, h.to = static_cast<u32>(h.label.size());
    };
    for (const MlParam* p : s.places) put(p);
    for (const MlParam* p : s.names) put(p);
    h.label += ")";
    if (a.param && (!a.param->type.empty() || !a.param->size.empty() || !a.param->checks.empty() || !a.param->preset.empty())) h.about.push_back(in_full(*a.param));
    if (a.param && !a.param->note.empty()) h.about.push_back(a.param->note);
    if (!fn.help.empty()) h.about.push_back(fn.help);
    return h;
}

std::vector<std::string> matlab_describe(const MlFunction& fn, bool bound) {
    std::vector<std::string> out{matlab_hint(fn, bound, {}).label};
    if (!fn.help.empty()) out.push_back(fn.help);
    const Slots s = slots(fn, bound);
    for (const auto* some : {&s.places, &s.names})
        for (const MlParam* p : *some) out.push_back("  " + in_full(*p) + (p->note.empty() ? "" : "  % " + p->note));
    return out;
}

std::vector<MlOffer> matlab_offers(const MlFunction& fn, bool bound, const MlCall& call, std::string_view text, u64 at, bool asked, u64* from, u32* tail) {
    std::vector<MlOffer> out;
    *from = at, *tail = 0;
    if (call.nested || call.arg >= call.args.size()) return out;
    const Active a = active(slots(fn, bound), call);
    const MlArg& arg = call.args[call.arg];
    const u64 start = std::min<u64>(a.from, at);
    std::string_view typed = text.substr(static_cast<size_t>(start), static_cast<size_t>(at - start));
    if (at < arg.from) typed = {};
    const char quote = !typed.empty() && (typed.front() == '"' || typed.front() == '\'') ? typed.front() : '\0';
    std::string_view word = quote ? typed.substr(1) : typed;
    if (quote ? word.find(quote) != std::string_view::npos : !std::ranges::all_of(word, [](char c) { return in_name(c) || c == '.' || c == '-'; })) return out;  // (past it, or an expression)
    // (Its other half, after the place: the rest of a text up to its closing quote, or of the word.)
    size_t e = static_cast<size_t>(at);
    if (quote) {
        while (e < text.size() && text[e] != '\n' && text[e] != quote && text[e] != ',' && text[e] != ')') ++e;
        e = e < text.size() && text[e] == quote ? e + 1 : static_cast<size_t>(at);
    } else {
        while (e < text.size() && in_name(text[e])) ++e;
    }
    if (word.empty() && !quote && e > at) return out;  // (at the start of what is there already)
    *from = quote || !word.empty() ? start : at;
    *tail = static_cast<u32>(e - at);
    auto add = [&](std::string label, std::string insert, std::string detail, bool value) {
        out.push_back({std::move(label), std::move(insert), std::move(detail), value});
    };
    if (a.param && a.value) {
        const MlParam& p = *a.param;
        for (const bool start_only : {true, false})  // (those that start with what is typed, then those that have it in them)
            for (const std::string& v : p.values) {
                const size_t dot = p.quoted ? std::string::npos : v.rfind('.');
                const bool starts = starts_like(v, word) || (dot != std::string::npos && starts_like(std::string_view(v).substr(dot + 1), word));
                const bool has = !word.empty() && std::search(v.begin(), v.end(), word.begin(), word.end(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); }) != v.end();
                if (start_only ? !starts : starts || !has) continue;
                if (quote && !p.quoted) continue;
                const std::string q(1, quote ? quote : '"');
                add(v, p.quoted ? q + v + q : v, p.name + (unquoted(p.preset) == v ? ", the default" : ""), true);
            }
    }
    if (a.may_name && (asked || a.only_name || !word.empty() || quote))
        for (const MlParam& p : fn.params) {
            if (!p.named() || a.had.contains(p.name) || !starts_like(p.name, word)) continue;
            std::string about = p.type;
            if (!p.preset.empty()) about += (about.empty() ? "= " : " = ") + p.preset;
            const std::string q(1, quote ? quote : '"');
            add(p.name + (quote ? "" : "="), quote ? q + p.name + q + ", " : p.name + "=", about, false);
        }
    if (out.size() == 1 && !asked && out[0].insert == text.substr(static_cast<size_t>(*from), e - static_cast<size_t>(*from))) out.clear();  // (it is all there)
    return out;
}

}  // namespace blit
